// SPDX-License-Identifier: GPL-3.0-or-later
//
// McpListener — the app's end of agent control: a Unix-domain socket that carries MCP's
// newline-delimited JSON-RPC to an McpServer (common/mcp). The rabbitears-mcp relay, launched by an
// AI agent's MCP client, connects here. See docs/AGENT_CONTROL.md.
//
// WHO CAN CONNECT: only processes running as the same user. Three locks, any one of which suffices
// on its own: the socket is created mode 0600 (umask around bind), it lives in the user's own
// Application Support folder, and every accepted peer's uid is checked with getpeereid(). Nothing
// listens on TCP, so no web page and no other machine can reach it.
//
// THREADING: accept / read / write run on a private serial GCD queue; nothing blocks the UI. Each
// complete line is handed to `post` (default: the main queue), the handler runs THERE — which is
// what makes it safe for the tools to drive AppKit and the app's Database — and its reply is
// written back from the private queue. Replies leave in request order.
//
// Plain C++ (+ blocks), not Objective-C, on purpose: the self-test (a .cpp) and the app (.mm) both
// link it, and keeping libdispatch types out of this header keeps the two from disagreeing about
// what a dispatch_queue_t is.
#pragma once

#include <functional>
#include <memory>
#include <string>

namespace rabbitears::mac {

class McpListener {
public:
    // One message in (no newline); the reply out, or "" for none.
    using Handler = std::function<std::string(const std::string&)>;
    // Runs `job` on the thread the handler must use. Default: the main queue.
    using Post = std::function<void(std::function<void()>)>;

    McpListener();
    ~McpListener();  // stop()s
    McpListener(const McpListener&) = delete;
    McpListener& operator=(const McpListener&) = delete;

    // Bind `socketPath` and start accepting. False (with a reason in `error`) when the path is too
    // long for a socket address, the folder is not writable, or ANOTHER live process already
    // answers on it — a stale file left by a crash is replaced, a live one never is.
    bool start(const std::string& socketPath, Handler handler, std::string* error = nullptr, Post post = {});
    // Close every connection and remove the socket file. Safe to call twice, or without start().
    void stop();
    bool running() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace rabbitears::mac
