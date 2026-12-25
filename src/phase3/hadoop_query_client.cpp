// hadoop_query_client.cpp
// Client for hadoop_query_server.cpp. Sends one line-oriented request and
// waits up to the configured timeout for one response line.

#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

namespace {

bool wait_for(int fd, short events, int timeout_ms) {
    pollfd descriptor{};
    descriptor.fd = fd;
    descriptor.events = events;
    while (true) {
        const int result = ::poll(&descriptor, 1, timeout_ms);
        if (result > 0) return (descriptor.revents & (events | POLLERR | POLLHUP)) != 0;
        if (result == 0) return false;
        if (errno != EINTR) return false;
    }
}

int connect_with_timeout(const char* host, const char* port, int timeout_ms) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* addresses = nullptr;
    const int lookup = getaddrinfo(host, port, &hints, &addresses);
    if (lookup != 0) {
        std::cerr << "ERROR,getaddrinfo," << gai_strerror(lookup) << '\n';
        return -1;
    }

    int connected_fd = -1;
    for (addrinfo* address = addresses; address; address = address->ai_next) {
        const int fd = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (fd < 0) continue;
        const int old_flags = fcntl(fd, F_GETFL, 0);
        if (old_flags < 0 || fcntl(fd, F_SETFL, old_flags | O_NONBLOCK) < 0) {
            ::close(fd);
            continue;
        }

        int status = ::connect(fd, address->ai_addr, address->ai_addrlen);
        if (status < 0 && errno == EINPROGRESS && wait_for(fd, POLLOUT, timeout_ms)) {
            int socket_error = 0;
            socklen_t length = sizeof(socket_error);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &socket_error, &length) == 0 && socket_error == 0) {
                status = 0;
            } else {
                errno = socket_error;
            }
        }

        if (status == 0) {
            fcntl(fd, F_SETFL, old_flags);
            connected_fd = fd;
            break;
        }
        ::close(fd);
    }
    freeaddrinfo(addresses);
    return connected_fd;
}

bool send_request(int fd, const std::string& request, int timeout_ms) {
    const std::string line = request + "\n";
    std::size_t sent = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (sent < line.size()) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (remaining <= 0 || !wait_for(fd, POLLOUT, static_cast<int>(remaining))) return false;
        const ssize_t n = ::send(fd, line.data() + sent, line.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

bool receive_line(int fd, std::string& response, int timeout_ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    char ch = 0;
    while (response.size() < 4096) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (remaining <= 0 || !wait_for(fd, POLLIN, static_cast<int>(remaining))) return false;
        const ssize_t n = ::recv(fd, &ch, 1, 0);
        if (n == 1) {
            if (ch == '\n') return true;
            if (ch != '\r') response.push_back(ch);
        } else if (n == 0) {
            return !response.empty();
        } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
            return false;
        }
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "Usage: " << argv[0]
                  << " <host> <port> <PING|SUMMARY|GET zone hour> [--timeout-ms N]\n";
        return 2;
    }

    int timeout_ms = 2000;
    int request_end = argc;
    if (argc >= 6 && std::string(argv[argc - 2]) == "--timeout-ms") {
        timeout_ms = std::atoi(argv[argc - 1]);
        request_end -= 2;
    }
    if (timeout_ms <= 0 || request_end < 4) {
        std::cerr << "ERROR,invalid_timeout_or_request\n";
        return 2;
    }

    std::string request;
    for (int i = 3; i < request_end; ++i) {
        if (!request.empty()) request += ' ';
        request += argv[i];
    }

    const auto start = std::chrono::steady_clock::now();
    const auto deadline = start + std::chrono::milliseconds(timeout_ms);
    const int fd = connect_with_timeout(argv[1], argv[2], timeout_ms);
    if (fd < 0) {
        std::cerr << "CLIENT_STATUS,CONNECT_FAILED_OR_TIMEOUT\n";
        return 3;
    }

    auto remaining_ms = [&]() -> int {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        return remaining > 0 ? static_cast<int>(remaining) : 0;
    };

    int remaining = remaining_ms();
    if (remaining == 0 || !send_request(fd, request, remaining)) {
        std::cerr << "CLIENT_STATUS,SEND_FAILED_OR_TIMEOUT\n";
        ::close(fd);
        return 4;
    }

    std::string response;
    remaining = remaining_ms();
    if (remaining == 0 || !receive_line(fd, response, remaining)) {
        std::cerr << "CLIENT_STATUS,TIMEOUT_OR_CONNECTION_CLOSED\n";
        ::close(fd);
        return 5;
    }
    ::shutdown(fd, SHUT_RDWR);
    ::close(fd);

    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
    std::cout << "RESPONSE," << response << '\n';
    std::cout << "CLIENT_STATUS,OK,elapsed_us=" << elapsed << '\n';
    return 0;
}
