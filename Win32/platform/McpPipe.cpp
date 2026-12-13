// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/McpPipe.h"

#include <sddl.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "db/Database.h"  // Database::defaultDbPath — the data folder the pipe is named after

namespace rabbitears::mcppipe {

namespace {

// A tools/call is a few hundred bytes. Anything this long without a newline is not a client we speak to.
constexpr size_t kMaxMessage = 1u << 20;
constexpr DWORD kPipeBuffer = 64 * 1024;
// A client that stops reading its replies costs its connection, never the app: a write waits this long.
constexpr DWORD kWriteWaitMs = 5000;

// TOKEN_USER of a process, as a buffer; empty when it cannot be read.
std::vector<BYTE> processUser(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return {};
    DWORD n = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &n);
    std::vector<BYTE> buf(n);
    if (n == 0 || !GetTokenInformation(token, TokenUser, buf.data(), n, &n)) buf.clear();
    CloseHandle(token);
    return buf;
}

PSID userSid(std::vector<BYTE>& tokenUser) { return reinterpret_cast<TOKEN_USER*>(tokenUser.data())->User.Sid; }

std::string errorText(const char* what, DWORD e) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s (Windows error %lu)", what, static_cast<unsigned long>(e));
    return buf;
}

// Waits for an overlapped operation on `h` that is already pending: true once it completed successfully
// (`n` = bytes), false when it failed, `stop` was set or `timeoutMs` passed — in the last two cases the
// operation is cancelled and waited out, so `ov` and its buffer may be reused or freed afterwards.
bool finish(HANDLE h, OVERLAPPED& ov, HANDLE stop, DWORD timeoutMs, DWORD* n) {
    HANDLE ws[2] = {ov.hEvent, stop};
    const DWORD w = WaitForMultipleObjects(stop ? 2 : 1, ws, FALSE, timeoutMs);
    if (w != WAIT_OBJECT_0) {
        CancelIoEx(h, &ov);
        DWORD ignored = 0;
        GetOverlappedResult(h, &ov, &ignored, TRUE);
        return false;
    }
    return GetOverlappedResult(h, &ov, n, FALSE) != 0;
}

struct Conn {
    HANDLE                  pipe = INVALID_HANDLE_VALUE;
    HANDLE                  wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);  // auto-reset: replies queued
    std::mutex              m;
    std::deque<std::string> out;  // replies to write, in order
    std::atomic<bool>       done{false};
    std::thread             th;
    ~Conn() {
        if (wake) CloseHandle(wake);
    }
};

}  // namespace

// ---- names and identity ---------------------------------------------------------------------------

std::wstring currentUserSid() {
    std::vector<BYTE> me = processUser(GetCurrentProcess());
    if (me.empty()) return {};
    LPWSTR s = nullptr;
    if (!ConvertSidToStringSidW(userSid(me), &s)) return {};
    std::wstring r(s);
    LocalFree(s);
    return r;
}

std::wstring pipeNameFor(const std::wstring& dataDir) {
    // Canonical where it can be (junctions, 8.3 names, "..": the spellings of one folder give one pipe), as
    // the profile's mutex name is (platform/Profile.h profileKeyOf); else absolute.
    std::error_code ec;
    std::filesystem::path p = std::filesystem::weakly_canonical(dataDir, ec);
    if (ec || p.empty()) {
        ec.clear();
        p = std::filesystem::absolute(dataDir, ec);
        if (ec) p = dataDir;
    }
    std::wstring d = p.lexically_normal().wstring();
    while (d.size() > 3 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();  // keep "C:\"
    if (!d.empty()) CharLowerBuffW(d.data(), static_cast<DWORD>(d.size()));     // paths are case-blind
    std::uint32_t h = 2166136261u;  // FNV-1a over the UTF-16 units
    for (const wchar_t c : d) {
        h ^= static_cast<std::uint16_t>(c);
        h *= 16777619u;
    }
    wchar_t hex[16];
    swprintf_s(hex, L"%08x", static_cast<unsigned>(h));
    return L"\\\\.\\pipe\\RabbitEars-mcp-" + currentUserSid() + L"-" + hex;
}

std::wstring defaultPipeName() {
    return pipeNameFor(std::filesystem::path(Database::defaultDbPath()).parent_path().wstring());
}

bool isCurrentUserSid(PSID sid) {
    std::vector<BYTE> me = processUser(GetCurrentProcess());
    return sid && !me.empty() && EqualSid(userSid(me), sid);
}

bool processIsCurrentUser(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    std::vector<BYTE> them = processUser(h);
    CloseHandle(h);
    return !them.empty() && isCurrentUserSid(userSid(them));
}

namespace {
// The RID of a process's mandatory label (Low 0x1000, Medium 0x2000, High 0x3000, System 0x4000), or 0.
DWORD processIntegrity(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return 0;
    DWORD n = 0;
    GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &n);
    std::vector<BYTE> buf(n);
    DWORD rid = 0;
    if (n != 0 && GetTokenInformation(token, TokenIntegrityLevel, buf.data(), n, &n)) {
        const PSID label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf.data())->Label.Sid;
        const UCHAR subs = *GetSidSubAuthorityCount(label);
        if (subs > 0) rid = *GetSidSubAuthority(label, subs - 1u);
    }
    CloseHandle(token);
    return rid;
}
}  // namespace

DWORD processIntegrityLevel(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    const DWORD rid = processIntegrity(h);
    CloseHandle(h);
    return rid;
}

bool processAtLeastOurIntegrity(DWORD pid) {
    // What keeps a squatter out is refusing anything BELOW Medium (a sandboxed, Low process) — not demanding
    // elevation: a relay run from an elevated terminal still reaches the app the user started normally.
    const DWORD ours = std::min<DWORD>(processIntegrity(GetCurrentProcess()), SECURITY_MANDATORY_MEDIUM_RID);
    const DWORD theirs = processIntegrityLevel(pid);
    return ours != 0 && theirs >= ours;
}

// ---- the server -------------------------------------------------------------------------------------

struct Server::Impl {
    std::wstring                                               name;
    Notify                                                     notify;
    PSECURITY_DESCRIPTOR                                       sd = nullptr;
    SECURITY_ATTRIBUTES                                        sa{};
    HANDLE                                                     stopEv = nullptr;  // manual-reset
    HANDLE                                                     pending = INVALID_HANDLE_VALUE;  // accept thread's
    std::thread                                                acceptTh;
    std::atomic<bool>                                          running{false};
    std::mutex                                                 m;  // conns + inbox
    std::vector<std::shared_ptr<Conn>>                         conns;
    std::deque<std::pair<std::weak_ptr<Conn>, std::string>>    inbox;
    bool armed = false;  // (m) the app has been told lines are waiting, and no drain has found the inbox empty since
    bool                                                       draining = false;  // the draining thread's

    ~Impl() {
        if (pending != INVALID_HANDLE_VALUE) CloseHandle(pending);
        if (stopEv) CloseHandle(stopEv);
        if (sd) LocalFree(sd);
    }

    HANDLE makeInstance(bool first, DWORD* err) {
        const DWORD open = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
        const DWORD mode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
        const HANDLE h = CreateNamedPipeW(name.c_str(), open, mode, PIPE_UNLIMITED_INSTANCES, kPipeBuffer,
                                          kPipeBuffer, 0, &sa);
        if (h == INVALID_HANDLE_VALUE && err) *err = GetLastError();
        return h;
    }

    // Tell the app lines are waiting — once, until a drain finds the inbox empty: a drain already running
    // (or a notification already on its way) takes the rest. A wake-up that could not be sent (PostMessage
    // refused) leaves the inbox unannounced, so the next line tries again instead of every line waiting.
    void announce() {
        {
            std::lock_guard<std::mutex> lk(m);
            if (armed) return;
            armed = true;
        }
        if (!notify || !notify()) {
            std::lock_guard<std::mutex> lk(m);
            armed = false;
        }
    }

    void push(const std::shared_ptr<Conn>& c, std::string line) {
        {
            std::lock_guard<std::mutex> lk(m);
            inbox.emplace_back(c, std::move(line));
        }
        announce();
    }

    void acceptLoop() {
        HANDLE connEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        int failedConnects = 0;  // in a row, on the same waiting instance
        for (;;) {
            if (pending == INVALID_HANDLE_VALUE) {
                DWORD e = 0;
                pending = makeInstance(false, &e);
                if (pending == INVALID_HANDLE_VALUE) {
                    if (e == ERROR_ACCESS_DENIED) {
                        // The name lapsed (no instance could be made while a client held the last one) and
                        // another account's process took it: stop — the connections too — rather than retry
                        // for ever looking alive.
                        running = false;
                        SetEvent(stopEv);
                        break;
                    }
                    if (WaitForSingleObject(stopEv, 1000) == WAIT_OBJECT_0) break;  // out of resources: again soon
                    continue;
                }
            }
            OVERLAPPED ov{};
            ov.hEvent = connEv;
            ResetEvent(connEv);
            bool connected = false;
            if (ConnectNamedPipe(pending, &ov)) {
                connected = true;
            } else {
                const DWORD e = GetLastError();
                if (e == ERROR_PIPE_CONNECTED) {
                    connected = true;  // the client got in between CreateNamedPipe and ConnectNamedPipe
                } else if (e == ERROR_IO_PENDING) {
                    DWORD n = 0;
                    connected = finish(pending, ov, stopEv, INFINITE, &n);
                    if (WaitForSingleObject(stopEv, 0) == WAIT_OBJECT_0) break;
                }
            }
            if (!connected) {
                // A client that came and went at once (or a failed connect): wait again on the SAME instance.
                // Closing it could leave the name with no instance at all, free for anyone to create. Should
                // it keep failing, swap it for a fresh one — made first, so the name is held throughout.
                DisconnectNamedPipe(pending);
                if (++failedConnects >= 20) {
                    const HANDLE fresh = makeInstance(false, nullptr);
                    if (fresh != INVALID_HANDLE_VALUE) {
                        CloseHandle(pending);
                        pending = fresh;
                        failedConnects = 0;
                    }
                }
                if (WaitForSingleObject(stopEv, 50) == WAIT_OBJECT_0) break;
                continue;
            }
            failedConnects = 0;
            const HANDLE h = pending;
            // The next instance BEFORE this one is handed off: while it lives the name is ours, so no
            // other process can take it over between two clients.
            pending = makeInstance(false, nullptr);

            ULONG pid = 0;
            if (!GetNamedPipeClientProcessId(h, &pid) || !processIsCurrentUser(pid)) {  // same user only
                DisconnectNamedPipe(h);
                CloseHandle(h);
                continue;
            }
            auto c = std::make_shared<Conn>();
            c->pipe = h;
            {
                std::lock_guard<std::mutex> lk(m);
                for (auto it = conns.begin(); it != conns.end();) {  // reap finished connections
                    if ((*it)->done) {
                        if ((*it)->th.joinable()) (*it)->th.join();
                        it = conns.erase(it);
                    } else {
                        ++it;
                    }
                }
                conns.push_back(c);
            }
            c->th = std::thread([this, c] { serve(c); });
        }
        CloseHandle(connEv);
    }

    // Write every queued reply; false when the client is gone, stalls, or stop() was asked.
    bool flush(Conn& c, HANDLE writeEv) {
        for (;;) {
            std::string s;
            {
                std::lock_guard<std::mutex> lk(c.m);
                if (c.out.empty()) return true;
                s = std::move(c.out.front());
                c.out.pop_front();
            }
            size_t off = 0;
            while (off < s.size()) {
                OVERLAPPED wov{};
                wov.hEvent = writeEv;
                ResetEvent(writeEv);
                DWORD n = 0;
                if (!WriteFile(c.pipe, s.data() + off, static_cast<DWORD>(s.size() - off), nullptr, &wov) &&
                    GetLastError() != ERROR_IO_PENDING)
                    return false;
                if (!finish(c.pipe, wov, stopEv, kWriteWaitMs, &n)) return false;
                off += n;
            }
        }
    }

    void serve(std::shared_ptr<Conn> c) {
        HANDLE readEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE writeEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::string buf;
        char chunk[16384];
        OVERLAPPED rov{};
        bool reading = false;
        for (;;) {
            if (!reading) {
                rov = OVERLAPPED{};
                rov.hEvent = readEv;
                ResetEvent(readEv);
                if (!ReadFile(c->pipe, chunk, sizeof chunk, nullptr, &rov) && GetLastError() != ERROR_IO_PENDING)
                    break;  // the client has gone (a completed read signals readEv too)
                reading = true;
            }
            HANDLE ws[3] = {stopEv, readEv, c->wake};
            const DWORD w = WaitForMultipleObjects(3, ws, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0 + 2) {
                if (!flush(*c, writeEv)) break;
                continue;
            }
            if (w != WAIT_OBJECT_0 + 1) break;  // stop() (or a wait failure)
            reading = false;
            DWORD n = 0;
            if (!GetOverlappedResult(c->pipe, &rov, &n, FALSE)) break;  // broken pipe: the client left
            buf.append(chunk, n);
            size_t start = 0;
            for (size_t nl; (nl = buf.find('\n', start)) != std::string::npos; start = nl + 1) {
                std::string line = buf.substr(start, nl - start);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.find_first_not_of(" \t") == std::string::npos) continue;
                push(c, std::move(line));
            }
            buf.erase(0, start);
            if (buf.size() > kMaxMessage) break;  // no newline in a megabyte: not a client we speak to
        }
        if (reading) {  // the read still outstanding: cancel it and let it finish before rov/chunk go away
            CancelIoEx(c->pipe, &rov);
            DWORD ignored = 0;
            GetOverlappedResult(c->pipe, &rov, &ignored, TRUE);
        }
        c->done = true;  // drain() stops queueing replies for it
        DisconnectNamedPipe(c->pipe);
        CloseHandle(c->pipe);
        c->pipe = INVALID_HANDLE_VALUE;
        CloseHandle(readEv);
        CloseHandle(writeEv);
    }
};

Server::Server() = default;
Server::~Server() { stop(); }

bool Server::running() const { return impl_ && impl_->running; }

bool Server::start(const std::wstring& pipeName, Notify notify, std::string* error) {
    stop();
    auto setErr = [&](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };
    const std::wstring sid = currentUserSid();
    if (sid.empty()) return setErr(errorText("cannot read the current user's identity", GetLastError()));
    auto impl = std::make_shared<Impl>();
    impl->name = pipeName;
    impl->notify = std::move(notify);
    const std::wstring sddl = L"D:P(A;;GA;;;" + sid + L")";  // the current user, and nobody else
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &impl->sd, nullptr))
        return setErr(errorText("cannot build the pipe's security descriptor", GetLastError()));
    impl->sa.nLength = sizeof impl->sa;
    impl->sa.lpSecurityDescriptor = impl->sd;
    impl->sa.bInheritHandle = FALSE;
    DWORD err = 0;
    impl->pending = impl->makeInstance(true, &err);
    if (impl->pending == INVALID_HANDLE_VALUE)
        return setErr(err == ERROR_ACCESS_DENIED || err == ERROR_PIPE_BUSY
                          ? std::string("another process already has the agent-control pipe (is RabbitEars already "
                                        "running with agent control on?)")
                          : errorText("cannot create the agent-control pipe", err));
    impl->stopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl->stopEv) return setErr(errorText("cannot create an event", GetLastError()));
    impl->running = true;
    Impl* raw = impl.get();  // the threads are joined in stop(), before the Impl can go
    impl->acceptTh = std::thread([raw] { raw->acceptLoop(); });
    impl_ = std::move(impl);
    return true;
}

void Server::drain(const Handler& handler) {
    const std::shared_ptr<Impl> impl = impl_;
    if (!impl || !impl->running || impl->draining) return;
    impl->draining = true;
    // Every way out but "the inbox is empty" (stop(), or a throw from the handler) may leave lines behind
    // with the inbox still marked as announced: announce them again, or they would wait for good.
    struct Reset {
        Impl& i;
        ~Reset() {
            i.draining = false;
            bool left = false;
            {
                std::lock_guard<std::mutex> lk(i.m);
                left = !i.inbox.empty();
                i.armed = false;  // also when the throw came on the LAST line: the next one must be announced
            }
            if (left && i.running) i.announce();
        }
    } reset{*impl};
    for (;;) {
        std::weak_ptr<Conn> wc;
        std::string line;
        {
            std::lock_guard<std::mutex> lk(impl->m);
            if (impl->inbox.empty()) {
                impl->armed = false;  // the next line is announced afresh
                return;
            }
            wc = std::move(impl->inbox.front().first);
            line = std::move(impl->inbox.front().second);
            impl->inbox.pop_front();
        }
        // A line whose client has since gone still runs, as on mac; only its reply is dropped.
        std::string reply = handler(line);
        if (!impl->running) return;
        const std::shared_ptr<Conn> c = wc.lock();
        if (reply.empty() || !c || c->done) continue;
        reply += '\n';
        {
            std::lock_guard<std::mutex> lk(c->m);
            c->out.push_back(std::move(reply));
        }
        SetEvent(c->wake);
    }
}

void Server::stop() {
    if (!impl_) return;
    const std::shared_ptr<Impl> impl = std::move(impl_);
    impl->running = false;
    SetEvent(impl->stopEv);
    if (impl->acceptTh.joinable()) impl->acceptTh.join();
    std::vector<std::shared_ptr<Conn>> conns;
    {
        std::lock_guard<std::mutex> lk(impl->m);
        conns.swap(impl->conns);
        impl->inbox.clear();
    }
    for (const std::shared_ptr<Conn>& c : conns)
        if (c->th.joinable()) c->th.join();
}

// ---- the client -------------------------------------------------------------------------------------

HANDLE connect(const std::wstring& pipeName, int waitMs, std::string* why, DWORD* lastError) {
    auto failWith = [&](DWORD e, const std::string& msg) {
        if (lastError) *lastError = e;
        if (why) *why = msg;
        return INVALID_HANDLE_VALUE;
    };
    const ULONGLONG until = GetTickCount64() + static_cast<ULONGLONG>(waitMs < 0 ? 0 : waitMs);
    for (;;) {
        // SECURITY_IDENTIFICATION: the server may learn who we are, but never act as us.
        const HANDLE h = CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            ULONG pid = 0;
            if (!GetNamedPipeServerProcessId(h, &pid) || !processIsCurrentUser(pid)) {
                CloseHandle(h);
                return failWith(ERROR_ACCESS_DENIED,
                                "the agent-control pipe is held by a process that is not running as you");
            }
            if (!processAtLeastOurIntegrity(pid)) {  // e.g. a sandboxed (Low) process that named it first
                CloseHandle(h);
                return failWith(ERROR_ACCESS_DENIED,
                                "the agent-control pipe is held by a process running at a lower integrity level");
            }
            if (lastError) *lastError = ERROR_SUCCESS;
            return h;
        }
        const DWORD e = GetLastError();
        const ULONGLONG now = GetTickCount64();
        if (e == ERROR_PIPE_BUSY && now < until) {  // every instance taken: wait for one
            WaitNamedPipeW(pipeName.c_str(), static_cast<DWORD>(until - now));
            continue;
        }
        return failWith(e, e == ERROR_FILE_NOT_FOUND ? std::string("RabbitEars is not listening")
                                                     : errorText("cannot open the agent-control pipe", e));
    }
}

}  // namespace rabbitears::mcppipe
