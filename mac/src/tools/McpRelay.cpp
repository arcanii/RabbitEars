// SPDX-License-Identifier: GPL-3.0-or-later
//
// rabbitears-mcp — the MCP server an AI agent's client launches (Claude Code, Claude Desktop, …),
// shipped inside the app at RabbitEars.app/Contents/Helpers/rabbitears-mcp. See docs/AGENT_CONTROL.md.
//
// It speaks MCP over stdio — one JSON-RPC message per line in, one per line out — using the SAME
// McpServer and tool table as the app (common/mcp), so what it lists is exactly what the app runs:
//   • initialize, ping and tools/list are answered HERE. An agent session starting up (which
//     happens in every project once the server is registered) never launches a TV app.
//   • tools/call is forwarded to the running app over its Unix socket (mac/src/app/McpListener).
//     If the app is not running and the user has agent control on, it is launched in the
//     background and the call waits for it. If agent control is off, the agent is told how the
//     user turns it on — read from the app's own settings, without launching it.
//
// ⚠ stdout IS the protocol channel: nothing else may ever be written to it (the child `open` gets
// /dev/null). Diagnostics go to stderr, which MCP clients keep as a log.
#include <fcntl.h>
#include <mach-o/dyld.h>  // _NSGetExecutablePath
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "core/Json.h"
#include "db/Database.h"  // Database::defaultDbPath — the data folder the app uses
#include "mcp/JsonWriter.h"
#include "mcp/McpServer.h"
#include "mcp/McpTools.h"
#include "platform/Encoding.h"
#include "sqlite3.h"

#if __has_include("generated/version.h")
#include "generated/version.h"
#endif
#ifndef RE_VERSION_FULL
#define RE_VERSION_FULL "dev"
#endif

extern char** environ;

using namespace rabbitears;

// Core code logs through diag::write; the relay has no log file, and stdout is taken.
namespace rabbitears::diag {
void write(const wchar_t*, const std::wstring&) {}
}  // namespace rabbitears::diag

namespace {

constexpr int kLaunchWaitMs = 30000;  // a cold first launch (plugin scan, DB migration) can take a while
constexpr int kReplyWaitMs = 60000;   // one tool call; search_guide on a huge guide is the slow one

std::filesystem::path dataDir() { return std::filesystem::path(Database::defaultDbPath()).parent_path(); }

void note(const std::string& s) { std::fprintf(stderr, "rabbitears-mcp: %s\n", s.c_str()); }

// The app's "agent_control" setting, read straight from its database (read-only, never created).
enum class AgentSetting { On, Off, NoLibrary, Unknown };
AgentSetting readAgentSetting() {
    const std::string path = (dataDir() / "rabbitears.db").string();
    if (!std::filesystem::exists(path)) return AgentSetting::NoLibrary;
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        return AgentSetting::Unknown;
    }
    sqlite3_busy_timeout(db, 2000);
    AgentSetting r = AgentSetting::Unknown;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT value FROM settings WHERE key='agent_control'", -1, &st, nullptr) == SQLITE_OK) {
        const int rc = sqlite3_step(st);
        if (rc == SQLITE_ROW) {
            const unsigned char* v = sqlite3_column_text(st, 0);
            r = (v && std::strcmp(reinterpret_cast<const char*>(v), "1") == 0) ? AgentSetting::On : AgentSetting::Off;
        } else if (rc == SQLITE_DONE) {
            r = AgentSetting::Off;  // never switched on
        }
    }
    sqlite3_finalize(st);
    sqlite3_close(db);
    return r;
}

// RabbitEars.app, from our own path (…/RabbitEars.app/Contents/Helpers/rabbitears-mcp); empty when
// this copy is not inside a bundle (a development build run from the build folder).
std::string ourBundle() {
    char buf[PATH_MAX];
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) != 0) return {};
    char real[PATH_MAX];
    if (!realpath(buf, real)) return {};
    const std::filesystem::path app = std::filesystem::path(real).parent_path().parent_path().parent_path();
    return app.extension() == ".app" ? app.string() : std::string();
}

// `open -g` the app: launched, but not brought in front of whatever the user is typing into.
bool launchApp() {
    const std::string app = ourBundle();
    std::vector<std::string> args = {"/usr/bin/open", "-g"};
    if (const char* dd = std::getenv("RABBITEARS_DATA_DIR")) {  // a development profile: hand it on
        args.push_back("--env");
        args.push_back(std::string("RABBITEARS_DATA_DIR=") + dd);
    }
    if (!app.empty()) {
        args.push_back(app);
    } else {
        args.push_back("-b");
        args.push_back("com.rabbitears.RabbitEars");
    }
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);  // never onto the protocol channel
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, "/usr/bin/open", &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0) return false;
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// The connection to the app. Opened on the first tools/call and kept; reopened (once per call)
// if the app went away in between.
class AppLink {
public:
    std::string call(const std::string& name, const JsonValue& args) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (fd_ < 0) {
                std::string why;
                if (!open(&why)) return mcp::toolError(why);
            }
            const long long id = nextId_++;
            JsonWriter w;
            w.beginObject()
                .key("jsonrpc").value("2.0")
                .key("id").value(id)
                .key("method").value("tools/call")
                .key("params").beginObject().key("name").value(name).key("arguments");
            if (args.isObject()) w.value(args);
            else w.beginObject().endObject();
            w.endObject().endObject();
            if (!send(w.str() + "\n")) {
                drop();
                continue;  // the app quit since the last call: reconnect (relaunching if allowed)
            }
            for (;;) {
                std::string line;
                if (!readLine(&line)) {
                    drop();
                    return mcp::toolError("RabbitEars stopped responding (it may have quit). Try again.");
                }
                JsonValue reply;
                if (!parseJson(line, reply) || reply["id"].asInt64(-1) != id) continue;  // not ours
                if (reply.has("result")) {
                    JsonWriter r;
                    r.value(reply["result"]);
                    return r.str();
                }
                return mcp::toolError("RabbitEars refused the call: " + reply["error"]["message"].asString());
            }
        }
        return mcp::toolError("Lost the connection to RabbitEars. Try again.");
    }

private:
    bool connectNow() {
        const std::string path = (dataDir() / "mcp.sock").string();
        sockaddr_un sa{};
        sa.sun_family = AF_UNIX;
        if (path.size() >= sizeof sa.sun_path) return false;
        std::memcpy(sa.sun_path, path.c_str(), path.size() + 1);
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) return false;
        if (::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) != 0) {
            ::close(fd);
            return false;
        }
        const int one = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
        fd_ = fd;
        buf_.clear();
        return true;
    }

    bool open(std::string* why) {
        if (connectNow()) return true;
        switch (readAgentSetting()) {
            case AgentSetting::NoLibrary:
                *why = "RabbitEars hasn't been set up on this computer yet. Ask the user to open RabbitEars, add a "
                       "playlist, and turn on Settings (the gear) > AI Agents > Allow Agent Control.";
                return false;
            case AgentSetting::Off:
                *why = "Agent control is turned off in RabbitEars. Ask the user to turn it on in RabbitEars: "
                       "Settings (the gear) > AI Agents > Allow Agent Control.";
                return false;
            default:
                break;  // on (or unreadable): the app is simply not running — start it
        }
        note("RabbitEars is not running; launching it");
        if (!launchApp()) {
            *why = "RabbitEars is not running and could not be launched. Ask the user to open it.";
            return false;
        }
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(kLaunchWaitMs);
        while (std::chrono::steady_clock::now() < until) {
            if (connectNow()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        *why = "RabbitEars was opened but is not accepting agent connections yet. If it is showing a dialog (such "
               "as the Terms of Use on first launch), ask the user to answer it; otherwise check that Settings > "
               "AI Agents > Allow Agent Control is on. Then try again.";
        return false;
    }

    bool send(const std::string& s) {
        size_t off = 0;
        while (off < s.size()) {
            const ssize_t n = ::write(fd_, s.data() + off, s.size() - off);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            off += static_cast<size_t>(n);
        }
        return true;
    }

    bool readLine(std::string* line) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(kReplyWaitMs);
        for (;;) {
            const size_t nl = buf_.find('\n');
            if (nl != std::string::npos) {
                *line = buf_.substr(0, nl);
                buf_.erase(0, nl + 1);
                return true;
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
            if (left.count() <= 0) return false;
            pollfd p{fd_, POLLIN, 0};
            const int pr = ::poll(&p, 1, static_cast<int>(left.count()));
            if (pr < 0 && errno == EINTR) continue;
            if (pr <= 0) return false;
            char chunk[16384];
            const ssize_t n = ::read(fd_, chunk, sizeof chunk);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            buf_.append(chunk, static_cast<size_t>(n));
        }
    }

    void drop() {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
        buf_.clear();
    }

    int         fd_ = -1;
    std::string buf_;
    long long   nextId_ = 1;
};

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && (std::strcmp(argv[1], "--version") == 0 || std::strcmp(argv[1], "--help") == 0)) {
        std::printf("rabbitears-mcp %s — the RabbitEars agent-control (MCP) server.\n"
                    "An MCP client runs this; it is not meant to be used by hand. Register it with:\n"
                    "  claude mcp add --scope user rabbitears -- <path to this program>\n",
                    RE_VERSION_FULL);
        return 0;
    }
    std::signal(SIGPIPE, SIG_IGN);

    AppLink app;
    mcp::Server server(
        mcp::toolSpecs(), [&app](const std::string& name, const JsonValue& args) { return app.call(name, args); },
        mcp::serverInfo(RE_VERSION_FULL));

    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find_first_not_of(" \t") == std::string::npos) continue;
        const std::string reply = server.handle(line);
        if (reply.empty()) continue;
        std::fwrite(reply.data(), 1, reply.size(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    }
    return 0;
}
