// SPDX-License-Identifier: GPL-3.0-or-later
//
// rabbitears-mcp.exe — the MCP server an AI agent's client launches (Claude Code, Claude Desktop, …),
// installed beside RabbitEars.exe. See docs/AGENT_CONTROL.md. The Windows twin of mac/src/tools/McpRelay.cpp.
//
// It speaks MCP over stdio — one JSON-RPC message per line in, one per line out — using the SAME
// McpServer and tool table as the app (common/mcp), so what it lists is exactly what the app runs:
//   • initialize, ping and tools/list are answered HERE. An agent session starting up (which happens in
//     every project once the server is registered) never launches a TV app.
//   • tools/call is forwarded to the running app over its named pipe (platform/McpPipe). If the app is not
//     running and the user has agent control on, it is launched in the background and the call waits for
//     it. If agent control is off, the agent is told how the user turns it on — read from the app's own
//     settings, read-only, without launching it.
//
// ⚠ stdout IS the protocol channel: nothing else may ever be written to it. Both standard streams are
// switched to binary, or the CRT's text mode would turn every "\n" into "\r\n" (and swallow ^Z).
// Diagnostics go to stderr, which MCP clients keep as a log.
#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>

#include "core/Json.h"
#include "db/Database.h"  // Database::defaultDbPath — the data folder the app uses
#include "mcp/JsonWriter.h"
#include "mcp/McpServer.h"
#include "mcp/McpTools.h"
#include "platform/Encoding.h"
#include "platform/McpPipe.h"
#include "platform/Profile.h"  // profileMutexName — whether the app is running at all
#include "sqlite3.h"

#if __has_include("version.h")
#include "version.h"
#endif
#ifndef RE_VERSION_FULL
#define RE_VERSION_FULL "dev"
#endif

using namespace rabbitears;

// Core code logs through diag::write; the relay has no log file, and stdout is taken.
namespace rabbitears::diag {
void write(const wchar_t*, const std::wstring&) {}
}  // namespace rabbitears::diag

namespace {

constexpr int kLaunchWaitMs = 30000;  // a cold first launch (plugin scan, DB migration) can take a while
constexpr int kRunningWaitMs = 10000; // the app is running but not (yet) listening: still starting, or a dialog
constexpr int kReplyWaitMs = 60000;   // one tool call; search_guide on a huge guide is the slow one
constexpr DWORD kSendWaitMs = 10000;

std::filesystem::path dataDir() { return std::filesystem::path(Database::defaultDbPath()).parent_path(); }

void note(const std::string& s) { std::fprintf(stderr, "rabbitears-mcp: %s\n", s.c_str()); }

// The app's "agent_control" setting, read straight from its database (opened read-only and never created —
// though Database::defaultDbPath creates the FOLDER if it is missing).
enum class AgentSetting { On, Off, NoLibrary, Unknown };
AgentSetting readAgentSetting() {
    const std::filesystem::path path = dataDir() / L"rabbitears.db";
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return AgentSetting::NoLibrary;
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(utf8FromWide(path.wstring()).c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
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

// Is RabbitEars running (for this data folder)? Its single-instance mutex exists. A second copy launched
// while it runs would bounce off that mutex — after restoring and bringing forward the user's window.
bool appRunning() {
    const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, profileMutexName().c_str());
    if (!m) return GetLastError() == ERROR_ACCESS_DENIED;  // it exists, just not open to us
    CloseHandle(m);
    return true;
}

// RabbitEars.exe, beside this program, started in the background: not brought in front of whatever the
// user is typing into. The environment — RABBITEARS_DATA_DIR included — is inherited.
bool launchApp(std::string* why) {
    wchar_t self[4 * MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    const std::filesystem::path dir = std::filesystem::path(std::wstring(self, n)).parent_path();
    const std::filesystem::path exe = dir / L"RabbitEars.exe";
    std::error_code ec;
    if (!std::filesystem::exists(exe, ec)) {
        *why = "RabbitEars is not running, and RabbitEars.exe is not beside rabbitears-mcp.exe to launch. Ask the "
               "user to open RabbitEars.";
        return false;
    }
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION pi{};
    const DWORD flags = DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP;
    // Out of the MCP client's job object when it allows that: a client (Node's child processes) can kill
    // its whole job on exit, and the TV app must outlive the agent session that happened to open it.
    BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, flags | CREATE_BREAKAWAY_FROM_JOB,
                             nullptr, dir.c_str(), &si, &pi);
    if (!ok && GetLastError() == ERROR_ACCESS_DENIED) {  // a job that forbids breaking away
        note("the MCP client's job does not allow breaking away; RabbitEars may close with the agent session");
        ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, dir.c_str(), &si, &pi);
    }
    if (!ok) {
        *why = "RabbitEars is not running and could not be launched (Windows error " +
               std::to_string(GetLastError()) + "). Ask the user to open it.";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// One overlapped I/O on the pipe, waited for at most `ms`; cancelled (and waited out) when it overruns.
bool waitIo(HANDLE h, OVERLAPPED& ov, DWORD ms, DWORD* n) {
    if (WaitForSingleObject(ov.hEvent, ms) != WAIT_OBJECT_0) {
        CancelIoEx(h, &ov);
        DWORD ignored = 0;
        GetOverlappedResult(h, &ov, &ignored, TRUE);
        return false;
    }
    return GetOverlappedResult(h, &ov, n, FALSE) != 0;
}

// The connection to the app. Opened on the first tools/call and kept; reopened (once per call) if the
// app went away in between.
class AppLink {
public:
    AppLink() : ev_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~AppLink() {
        drop();
        if (ev_) CloseHandle(ev_);
    }

    std::string call(const std::string& name, const JsonValue& args) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (pipe_ == INVALID_HANDLE_VALUE) {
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
    // Connected, and to a process running as us — or false. `fatal` = somebody else holds the pipe.
    bool connectNow(bool* fatal, std::string* why) {
        DWORD e = 0;
        const HANDLE h = mcppipe::connect(mcppipe::defaultPipeName(), 2000, why, &e);
        if (h == INVALID_HANDLE_VALUE) {
            *fatal = e == ERROR_ACCESS_DENIED;
            return false;
        }
        pipe_ = h;
        buf_.clear();
        return true;
    }

    bool open(std::string* why) {
        bool fatal = false;
        std::string connWhy;
        if (connectNow(&fatal, &connWhy)) return true;
        if (fatal) {  // anti-squatting: never talk to a pipe served by another account's process
            note(connWhy);
            *why = "RabbitEars' agent connection is held by another program, so it was not used. Ask the user to "
                   "restart RabbitEars.";
            return false;
        }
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
        bool running = appRunning();
        if (running) {
            note("RabbitEars is running but not listening yet; waiting");
        } else {
            note("RabbitEars is not running; launching it");
            if (!launchApp(why)) return false;
        }
        auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(running ? kRunningWaitMs
                                                                                           : kLaunchWaitMs);
        while (std::chrono::steady_clock::now() < until) {
            if (connectNow(&fatal, &connWhy)) return true;
            if (running && !appRunning()) {  // it was closing, not starting: open it again
                running = false;
                note("RabbitEars closed while we waited; launching it");
                if (!launchApp(why)) return false;
                until = std::chrono::steady_clock::now() + std::chrono::milliseconds(kLaunchWaitMs);
            }
            if (fatal) {
                note(connWhy);
                *why = "RabbitEars' agent connection is held by another program, so it was not used. Ask the user "
                       "to restart RabbitEars.";
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        *why = std::string(running ? "RabbitEars is open" : "RabbitEars was opened") +
               " but is not accepting agent connections yet. If it is showing a dialog (such as the Terms of Use, "
               "shown on first launch and after an update), ask the user to answer it; otherwise check that "
               "Settings > AI Agents > Allow Agent Control is on. Then try again.";
        return false;
    }

    bool send(const std::string& s) {
        size_t off = 0;
        while (off < s.size()) {
            OVERLAPPED ov{};
            ov.hEvent = ev_;
            ResetEvent(ev_);
            DWORD n = 0;
            if (!WriteFile(pipe_, s.data() + off, static_cast<DWORD>(s.size() - off), nullptr, &ov) &&
                GetLastError() != ERROR_IO_PENDING)
                return false;
            if (!waitIo(pipe_, ov, kSendWaitMs, &n)) return false;
            off += n;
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
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
            if (left.count() <= 0) return false;
            char chunk[16384];
            OVERLAPPED ov{};
            ov.hEvent = ev_;
            ResetEvent(ev_);
            DWORD n = 0;
            if (!ReadFile(pipe_, chunk, sizeof chunk, nullptr, &ov) && GetLastError() != ERROR_IO_PENDING)
                return false;  // the app closed the pipe
            if (!waitIo(pipe_, ov, static_cast<DWORD>(left.count()), &n) || n == 0) return false;
            buf_.append(chunk, n);
        }
    }

    void drop() {
        if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
        buf_.clear();
    }

    HANDLE      pipe_ = INVALID_HANDLE_VALUE;
    HANDLE      ev_ = nullptr;  // manual-reset, one I/O at a time
    std::string buf_;
    long long   nextId_ = 1;
};

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && (std::wcscmp(argv[1], L"--version") == 0 || std::wcscmp(argv[1], L"--help") == 0)) {
        std::printf("rabbitears-mcp %s - the RabbitEars agent-control (MCP) server.\n"
                    "An MCP client runs this; it is not meant to be used by hand. Register it with:\n"
                    "  claude mcp add --scope user rabbitears -- \"<path to this program>\"\n",
                    RE_VERSION_FULL);
        return 0;
    }
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    // A relative RABBITEARS_DATA_DIR would be read against this process's folder here and against
    // RabbitEars.exe's in the app it launches: two pipe names. Pin it before anything reads it.
    if (const wchar_t* dd = _wgetenv(L"RABBITEARS_DATA_DIR"); dd && *dd && std::filesystem::path(dd).is_relative()) {
        std::error_code ec;
        const std::wstring abs = std::filesystem::absolute(dd, ec).wstring();
        if (!ec) _wputenv_s(L"RABBITEARS_DATA_DIR", abs.c_str());
    }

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
