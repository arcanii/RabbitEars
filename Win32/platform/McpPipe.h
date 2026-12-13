// SPDX-License-Identifier: GPL-3.0-or-later
//
// McpPipe — agent control's transport on Windows (docs/AGENT_CONTROL.md): a named pipe carrying MCP's
// newline-delimited JSON-RPC between the rabbitears-mcp relay (Win32/tools/McpRelay.cpp — what an AI
// agent's MCP client launches) and the running app. The peer of mac/src/app/McpListener (a Unix socket).
//
// WHO CAN CONNECT: only processes running as the same user. A pipe name is machine-wide (unlike the
// mac socket, inside the user's 0700 ~/Library), so every lock is explicit:
//   • the name carries the user's SID and a hash of the data folder (pipeNameFor) — another account's
//     RabbitEars, or a RABBITEARS_DATA_DIR profile, gets a pipe of its own;
//   • the first instance is created with FILE_FLAG_FIRST_PIPE_INSTANCE, so when any process already holds
//     the name, start() fails loudly instead of sharing it. After that an instance is always waiting: the
//     next is created before a connected one is handed off, and one a client left at once is reused, not
//     closed. Only if Windows cannot create an instance at all can the name lapse (between clients); should
//     another account take it then, the server stops (running() false) rather than retry for ever;
//   • the DACL grants the current user alone (SDDL D:P(A;;GA;;;<SID>)), and the pipe has no integrity
//     label, so it is Medium: a Low-integrity process of the same user cannot open it for writing either;
//   • PIPE_REJECT_REMOTE_CLIENTS — never over the network;
//   • each client's process must run as the current user (GetNamedPipeClientProcessId + its token), and
//     the relay checks the SERVER the same way — and that it runs at Medium integrity or above (or at the
//     relay's own level, if that is lower) — so a squatter, a Low-integrity one included, can neither listen
//     nor answer, while an elevated relay still reaches the app the user runs normally.
//
// THREADING: one thread accepts; one per connection reads and writes, with overlapped I/O so stop() never
// waits on a client. A complete line goes into a queue and `notify` runs (on that I/O thread) once until a
// drain finds the queue empty — the app posts WM_APP_MCP, which carries nothing. drain() then runs each
// line through the handler on the CALLER's thread (the UI thread) and hands the reply back to its
// connection's thread to write. Replies leave in request order per connection. A notify that reports
// failure (the post could not be made) is tried again with the next line, and a drain() that ends with
// lines still waiting (a throw from the handler) notifies again, so no line waits for good. While
// stopped, nothing exists: no thread, no pipe.
//
// FRAMING, as mac's: one message per '\n'; a trailing '\r' is dropped; blank lines are ignored; a line
// over 1 MiB drops the connection.
#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

namespace rabbitears::mcppipe {

// The current user's SID ("S-1-5-21-…"); empty if it cannot be read.
std::wstring currentUserSid();
// \\.\pipe\RabbitEars-mcp-<user SID>-<8 hex digits: FNV-1a of the absolute data folder, lower-cased>.
std::wstring pipeNameFor(const std::wstring& dataDir);
// The pipe of this process's data folder — Database::defaultDbPath()'s folder, RABBITEARS_DATA_DIR
// honoured: what the app listens on and the relay connects to.
std::wstring defaultPipeName();
// Is `sid` the current user's SID? The one comparison every same-user check here makes.
bool isCurrentUserSid(PSID sid);
// Does process `pid` run as the current user (its token's user SID)? False when it cannot be opened.
bool processIsCurrentUser(DWORD pid);
// The RID of process `pid`'s mandatory integrity label (Low 0x1000, Medium 0x2000, High 0x3000, System
// 0x4000), or 0 when it cannot be read.
DWORD processIntegrityLevel(DWORD pid);
// Does process `pid` run at this process's integrity level or at Medium, whichever is lower, or above?
// False when it cannot be read. A Low-integrity process is never trusted by a Medium one; an elevated
// (High) process still trusts the user's normal (Medium) programs.
bool processAtLeastOurIntegrity(DWORD pid);

class Server {
public:
    using Notify = std::function<bool()>;  // lines are waiting (an I/O thread); false = the wake-up failed
    using Handler = std::function<std::string(const std::string&)>;  // one message in; the reply, or ""

    Server();
    ~Server();  // stop()s
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // Create the pipe and start accepting. False, with the reason in `error`, when the name is already
    // held (another RabbitEars, or anyone else) or the pipe cannot be created.
    bool start(const std::wstring& pipeName, Notify notify, std::string* error = nullptr);
    // Run every waiting line through `handler` on THIS thread, in arrival order, and queue each reply for
    // its connection (dropped if the client has gone). A call made while another drain() is running (a
    // nested message loop on the same thread) returns at once; the outer call takes the lines.
    void drain(const Handler& handler);
    // Close every connection and the pipe, and join every thread. Safe to call twice, or without start().
    void stop();
    bool running() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

// The relay's end: connect to `pipeName` — waiting up to `waitMs` for a free instance — and check that
// the process serving it runs as the current user, at Medium integrity or above (or this one's level, if
// lower) — ERROR_ACCESS_DENIED when not. Returns an overlapped-capable handle, or
// INVALID_HANDLE_VALUE with the reason in `why` and the Win32 error in `lastError`
// (ERROR_FILE_NOT_FOUND: nobody is listening).
HANDLE connect(const std::wstring& pipeName, int waitMs, std::string* why = nullptr, DWORD* lastError = nullptr);

}  // namespace rabbitears::mcppipe
