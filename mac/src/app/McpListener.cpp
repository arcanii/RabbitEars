// SPDX-License-Identifier: GPL-3.0-or-later
#include "McpListener.h"

#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>

namespace rabbitears::mac {

namespace {

// A tools/call is a few hundred bytes. Anything this long without a newline is not a client we speak to.
constexpr size_t kMaxMessage = 1u << 20;

struct Conn {
    int               fd = -1;
    std::string       buf;     // bytes after the last newline
    dispatch_source_t src = nullptr;
    bool              closed = false;
};

bool fillAddress(const std::string& path, sockaddr_un* sa) {
    std::memset(sa, 0, sizeof *sa);
    sa->sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof sa->sun_path) return false;
    std::memcpy(sa->sun_path, path.c_str(), path.size() + 1);
    return true;
}

// Is a live process answering on `path`? (A file left by a crash refuses the connection.)
bool somebodyListening(const std::string& path) {
    sockaddr_un sa;
    if (!fillAddress(path, &sa)) return false;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return false;
    const bool live = ::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0;
    ::close(fd);
    return live;
}

// The socket is non-blocking, so a full send buffer means wait — bounded, so a client that stops
// reading costs us a connection, never the queue.
bool writeAll(int fd, const std::string& s) {
    size_t off = 0;
    while (off < s.size()) {
        const ssize_t n = ::write(fd, s.data() + off, s.size() - off);
        if (n > 0) {
            off += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) {
            pollfd p{fd, POLLOUT, 0};
            if (::poll(&p, 1, 5000) <= 0) return false;
            continue;
        }
        return false;
    }
    return true;
}

}  // namespace

struct McpListener::Impl : std::enable_shared_from_this<McpListener::Impl> {
    std::string                          path;
    Handler                              handler;
    Post                                 post;
    std::atomic<bool>                    running{false};
    int                                  listenFd = -1;
    dispatch_queue_t                     q = nullptr;
    dispatch_source_t                    acceptSrc = nullptr;
    std::map<int, std::shared_ptr<Conn>> conns;  // touched only on q

    // ---- everything below runs on q ----

    // By value: callers may pass the map's own entry, which the erase below destroys.
    void closeConn(std::shared_ptr<Conn> c) {
        if (c->closed) return;
        c->closed = true;
        conns.erase(c->fd);
        if (c->src) {
            dispatch_source_cancel(c->src);  // its cancel handler closes the fd
            dispatch_release(c->src);
            c->src = nullptr;
        }
    }

    void acceptAll() {
        for (;;) {
            const int fd = ::accept(listenFd, nullptr, nullptr);
            if (fd < 0) return;  // EAGAIN: drained
            // Same user only. The 0600 mode already stops anyone else; this is the belt to those braces.
            uid_t uid = 0;
            gid_t gid = 0;
            if (::getpeereid(fd, &uid, &gid) != 0 || uid != ::geteuid()) {
                ::close(fd);
                continue;
            }
            const int one = 1;
            ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);  // a vanished client is an error, not a signal
            ::fcntl(fd, F_SETFD, FD_CLOEXEC);
            ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);

            auto c = std::make_shared<Conn>();
            c->fd = fd;
            c->src = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, static_cast<uintptr_t>(fd), 0, q);
            std::weak_ptr<Impl> wself = shared_from_this();
            std::weak_ptr<Conn> wc = c;
            dispatch_source_set_event_handler(c->src, ^{
                auto self = wself.lock();
                auto conn = wc.lock();
                if (self && conn) self->readFrom(conn);
            });
            dispatch_source_set_cancel_handler(c->src, ^{ ::close(fd); });
            conns[fd] = c;
            dispatch_resume(c->src);
        }
    }

    void readFrom(const std::shared_ptr<Conn>& c) {
        char buf[16384];
        for (;;) {
            const ssize_t n = ::read(c->fd, buf, sizeof buf);
            if (n > 0) {
                c->buf.append(buf, static_cast<size_t>(n));
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && errno == EAGAIN) break;
            closeConn(c);  // EOF or error. Lines already dispatched still run; their replies are dropped.
            return;
        }
        size_t start = 0;
        for (size_t nl; (nl = c->buf.find('\n', start)) != std::string::npos; start = nl + 1) {
            std::string line = c->buf.substr(start, nl - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.find_first_not_of(" \t") == std::string::npos) continue;
            dispatchLine(c, std::move(line));
        }
        c->buf.erase(0, start);
        if (c->buf.size() > kMaxMessage) closeConn(c);
    }

    void dispatchLine(const std::shared_ptr<Conn>& c, std::string line) {
        std::weak_ptr<Impl> wself = shared_from_this();
        std::weak_ptr<Conn> wc = c;
        post([wself, wc, line = std::move(line)]() {
            auto self = wself.lock();
            if (!self || !self->running) return;  // stopped since: the handler's owner may be gone
            std::string reply = self->handler(line);
            if (reply.empty()) return;
            reply += '\n';
            dispatch_async(self->q, ^{
                auto conn = wc.lock();
                if (!conn || conn->closed) return;
                if (!writeAll(conn->fd, reply)) self->closeConn(conn);
            });
        });
    }
};

McpListener::McpListener() = default;
McpListener::~McpListener() { stop(); }

bool McpListener::running() const { return impl_ && impl_->running; }

bool McpListener::start(const std::string& socketPath, Handler handler, std::string* error, Post post) {
    stop();
    auto setErr = [&](const std::string& m) {
        if (error) *error = m;
        return false;
    };
    sockaddr_un sa;
    if (!fillAddress(socketPath, &sa)) return setErr("the socket path is too long: " + socketPath);
    if (somebodyListening(socketPath)) return setErr("another RabbitEars is already listening on " + socketPath);
    ::unlink(socketPath.c_str());  // a stale file from a crash (a live one was refused just above)

    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return setErr(std::string("socket: ") + std::strerror(errno));
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    // bind creates the file as 0777 & ~umask — with the usual 022 that already denies everyone else
    // the WRITE permission connecting needs; the chmod closes it to 0600 outright.
    if (::bind(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) != 0) {
        const std::string e = std::strerror(errno);
        ::close(fd);
        return setErr("bind " + socketPath + ": " + e);
    }
    if (::chmod(socketPath.c_str(), 0600) != 0 || ::listen(fd, 8) != 0) {
        const std::string e = std::strerror(errno);
        ::close(fd);
        ::unlink(socketPath.c_str());
        return setErr("listen " + socketPath + ": " + e);
    }
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);

    auto impl = std::make_shared<Impl>();
    impl->path = socketPath;
    impl->handler = std::move(handler);
    impl->post = post ? std::move(post) : Post([](std::function<void()> job) {
        dispatch_async(dispatch_get_main_queue(), ^{ job(); });
    });
    impl->listenFd = fd;
    impl->q = dispatch_queue_create("com.rabbitears.mcp", DISPATCH_QUEUE_SERIAL);
    impl->acceptSrc = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, static_cast<uintptr_t>(fd), 0, impl->q);
    std::weak_ptr<Impl> wself = impl;
    dispatch_source_set_event_handler(impl->acceptSrc, ^{
        if (auto self = wself.lock()) self->acceptAll();
    });
    dispatch_source_set_cancel_handler(impl->acceptSrc, ^{ ::close(fd); });
    impl->running = true;
    dispatch_resume(impl->acceptSrc);
    impl_ = std::move(impl);
    return true;
}

void McpListener::stop() {
    if (!impl_) return;
    std::shared_ptr<Impl> impl = std::move(impl_);
    impl->running = false;  // a line already posted to the handler's thread now does nothing
    // Never called from q itself (the app calls it on the main thread), so this cannot deadlock.
    dispatch_sync(impl->q, ^{
        if (impl->acceptSrc) {
            dispatch_source_cancel(impl->acceptSrc);
            dispatch_release(impl->acceptSrc);
            impl->acceptSrc = nullptr;
        }
        while (!impl->conns.empty()) impl->closeConn(impl->conns.begin()->second);
    });
    ::unlink(impl->path.c_str());
    dispatch_release(impl->q);
    impl->q = nullptr;
}

}  // namespace rabbitears::mac
