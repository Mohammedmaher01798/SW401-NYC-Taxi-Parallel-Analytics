// net_common.h - tiny portable TCP helpers (POSIX sockets on Linux, Winsock on Windows) for the
// Phase 2 query service bonus (query_server.cpp / query_client.cpp).
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <chrono>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define BAD_SOCK INVALID_SOCKET
inline void net_init() { WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); }
inline void sock_close(sock_t s) { closesocket(s); }
inline int last_err() { return WSAGetLastError(); }
inline void set_nonblock(sock_t s, bool on) { u_long m = on ? 1 : 0; ioctlsocket(s, FIONBIO, &m); }
inline void sleep_ms(int ms) { Sleep(ms); }
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>
typedef int sock_t;
#define BAD_SOCK (-1)
inline void net_init() { signal(SIGPIPE, SIG_IGN); }
inline void sock_close(sock_t s) { close(s); }
inline int last_err() { return errno; }
inline void set_nonblock(sock_t s, bool on) {
    int f = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, on ? (f | O_NONBLOCK) : (f & ~O_NONBLOCK));
}
inline void sleep_ms(int ms) { usleep((useconds_t)ms * 1000); }
#endif

inline double ms_now() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// Wait until s is readable (want_write=false) or writable (true). Returns 1 ready, 0 timeout, -1 error.
inline int wait_ready(sock_t s, bool want_write, double timeout_ms) {
    if (timeout_ms < 0) timeout_ms = 0;
    fd_set fs, ex; FD_ZERO(&fs); FD_SET(s, &fs); FD_ZERO(&ex); FD_SET(s, &ex);
    timeval tv; tv.tv_sec = (long)(timeout_ms / 1000); tv.tv_usec = (long)((timeout_ms - tv.tv_sec * 1000.0) * 1000);
    // exceptfds: Windows reports a failed non-blocking connect there instead of in writefds
    int r = select((int)s + 1, want_write ? nullptr : &fs, want_write ? &fs : nullptr, &ex, &tv);
    return r > 0 ? 1 : (r == 0 ? 0 : -1);
}

// Blocking: read one '\n'-terminated line (without the '\n'). Returns false on EOF/error.
inline bool recv_line(sock_t s, std::string& line) {
    line.clear(); char c;
    while (true) {
        int r = recv(s, &c, 1, 0);
        if (r <= 0) return false;
        if (c == '\n') return true;
        if (c != '\r') line.push_back(c);
        if (line.size() > 4096) return false;
    }
}

inline bool send_all(sock_t s, const std::string& msg) {
    size_t off = 0;
    while (off < msg.size()) {
        int r = send(s, msg.data() + off, (int)(msg.size() - off), 0);
        if (r <= 0) return false;
        off += (size_t)r;
    }
    return true;
}
