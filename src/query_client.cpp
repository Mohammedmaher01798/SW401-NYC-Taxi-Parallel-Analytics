// query_client.cpp - Phase 2 bonus: client for query_server with a hard timeout.
//
// The whole request (connect + send + wait for the reply) must finish within --timeout-ms, otherwise the client
// gives up and reports TIMEOUT. It prints one machine-readable line:
//   RESULT,status=OK|TIMEOUT|REFUSED|CLOSED|ERROR,phase=connect|reply,elapsed_ms=..,reply=...
// Exit code: 0 OK, 2 TIMEOUT, 3 REFUSED/ERROR, 4 CLOSED (server closed the connection without replying).
//
// Build : g++ -O2 -std=c++17 src/query_client.cpp -o bin/query_client        (Windows/MinGW: add -lws2_32)
// Run   : bin/query_client <host> <port> "GET 132 18" [--timeout-ms 2000]
#include "net_common.h"

static int report(const char* status, const char* phase, double t0, const std::string& reply, int code) {
    printf("RESULT,status=%s,phase=%s,elapsed_ms=%.1f,reply=%s\n", status, phase, ms_now() - t0, reply.c_str());
    return code;
}

int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: %s <host> <port> \"<request>\" [--timeout-ms N]\n", argv[0]); return 3; }
    const char* host = argv[1]; const char* port = argv[2]; std::string req = argv[3];
    double timeout = 2000;
    for (int i = 4; i < argc; ++i)
        if (!strcmp(argv[i], "--timeout-ms") && i + 1 < argc) timeout = atof(argv[++i]);

    net_init();
    double t0 = ms_now();
    addrinfo hints; memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    addrinfo* ai = nullptr;
    if (getaddrinfo(host, port, &hints, &ai) != 0 || !ai) return report("ERROR", "resolve", t0, "", 3);
    sock_t s = socket(AF_INET, SOCK_STREAM, 0);

    // 1. connect, bounded by the timeout (non-blocking connect + select)
    set_nonblock(s, true);
    int rc = connect(s, ai->ai_addr, (int)ai->ai_addrlen);
    freeaddrinfo(ai);
    if (rc != 0) {
        int w = wait_ready(s, true, timeout - (ms_now() - t0));
        if (w == 0) { sock_close(s); return report("TIMEOUT", "connect", t0, "", 2); }
        int err = 0; socklen_t len = sizeof err;
        getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &len);
        if (w < 0 || err != 0) { sock_close(s); return report("REFUSED", "connect", t0, "", 3); }
    }
    set_nonblock(s, false);

    // 2. send the request, then wait for the reply line with the remaining time
    if (!send_all(s, req + "\n")) { sock_close(s); return report("ERROR", "send", t0, "", 3); }
    std::string line; char c;
    while (true) {
        int w = wait_ready(s, false, timeout - (ms_now() - t0));
        if (w == 0) { sock_close(s); return report("TIMEOUT", "reply", t0, line, 2); }
        if (w < 0) { sock_close(s); return report("ERROR", "reply", t0, line, 3); }
        int r = recv(s, &c, 1, 0);
        if (r <= 0) { sock_close(s); return report("CLOSED", "reply", t0, line, 4); }
        if (c == '\n') break;
        if (c != '\r') line.push_back(c);
    }
    send_all(s, "QUIT\n");
    sock_close(s);
    return report("OK", "reply", t0, line, 0);
}
