// query_server.cpp - Phase 2 bonus: a small TCP query service in front of the MPI results.
//
// Loads the per-(zone,hour) table written by   mpirun ... bin/mpi_analytics <csv> --out <results.csv>
// and answers one-line text requests over TCP (one request per line, one reply line each):
//   PING                 -> PONG
//   GET <zone> <hour>    -> OK zone=.. hour=.. trips=.. avg_distance=.. total_fare=.. total_revenue=..
//                              avg_tip_pct=.. avg_fare_per_mile=.. anomalies=..     |  NOTFOUND
//   TOP <k>              -> OK <zone>:<hour>:<anomalies>,...   (k bins with most z-score anomalies)
//   STATS                -> OK bins=.. trips=.. total_revenue=.. anomalies=..
//   QUIT                 -> closes the connection
// --delay-ms N makes the server sleep N ms before every reply (to play a "slow server").
//
// Build : g++ -O2 -std=c++17 src/query_server.cpp -o bin/query_server        (Windows/MinGW: add -lws2_32)
// Run   : bin/query_server results/phase2/zone_hour_results.csv [port=5401] [--delay-ms N] [--bind 127.0.0.1]
#include "net_common.h"
#include <vector>
#include <map>
#include <algorithm>
#include <sstream>

struct Row {
    int zone, hour; unsigned long long trips, anomalies;
    double avg_dist, total_fare, total_rev, avg_tip, avg_fpm;
};

static bool load_table(const char* path, std::vector<Row>& rows) {
    FILE* f = fopen(path, "r");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return false; }
    char line[512];
    if (!fgets(line, sizeof line, f)) { fclose(f); return false; }   // header
    while (fgets(line, sizeof line, f)) {
        Row r;
        if (sscanf(line, "%d,%d,%llu,%lf,%lf,%lf,%lf,%lf,%llu", &r.zone, &r.hour, &r.trips, &r.avg_dist,
                   &r.total_fare, &r.total_rev, &r.avg_tip, &r.avg_fpm, &r.anomalies) == 9)
            rows.push_back(r);
    }
    fclose(f);
    return !rows.empty();
}

static std::string answer(const std::string& req, const std::vector<Row>& rows,
                          const std::map<std::pair<int, int>, size_t>& idx) {
    std::istringstream in(req);
    std::string cmd; in >> cmd;
    char buf[512];
    if (cmd == "PING") return "PONG";
    if (cmd == "GET") {
        int z = -1, h = -1; in >> z >> h;
        auto it = idx.find({z, h});
        if (it == idx.end()) return "NOTFOUND";
        const Row& r = rows[it->second];
        snprintf(buf, sizeof buf, "OK zone=%d hour=%d trips=%llu avg_distance=%.6f total_fare=%.2f total_revenue=%.2f "
                 "avg_tip_pct=%.6f avg_fare_per_mile=%.6f anomalies=%llu", r.zone, r.hour, r.trips, r.avg_dist,
                 r.total_fare, r.total_rev, r.avg_tip, r.avg_fpm, r.anomalies);
        return buf;
    }
    if (cmd == "TOP") {
        int k = 5; in >> k; if (k < 1) k = 1; if (k > 50) k = 50;
        std::vector<const Row*> v; for (auto& r : rows) v.push_back(&r);
        std::sort(v.begin(), v.end(), [](const Row* a, const Row* b) {
            return a->anomalies != b->anomalies ? a->anomalies > b->anomalies
                                                : (a->zone != b->zone ? a->zone < b->zone : a->hour < b->hour); });
        std::string s = "OK ";
        for (int i = 0; i < k && i < (int)v.size(); ++i) {
            snprintf(buf, sizeof buf, "%s%d:%d:%llu", i ? "," : "", v[i]->zone, v[i]->hour, v[i]->anomalies);
            s += buf;
        }
        return s;
    }
    if (cmd == "STATS") {
        unsigned long long t = 0, a = 0; double rev = 0;
        for (auto& r : rows) { t += r.trips; a += r.anomalies; rev += r.total_rev; }
        snprintf(buf, sizeof buf, "OK bins=%zu trips=%llu total_revenue=%.2f anomalies=%llu", rows.size(), t, rev, a);
        return buf;
    }
    return "ERR unknown command (use PING | GET <zone> <hour> | TOP <k> | STATS | QUIT)";
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <results.csv> [port=5401] [--delay-ms N] [--bind ADDR]\n", argv[0]); return 1; }
    int port = 5401, delay_ms = 0; const char* bind_addr = "0.0.0.0";
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--delay-ms") && i + 1 < argc) delay_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--bind") && i + 1 < argc) bind_addr = argv[++i];
        else port = atoi(argv[i]);
    }
    std::vector<Row> rows;
    if (!load_table(argv[1], rows)) { fprintf(stderr, "no rows loaded from %s\n", argv[1]); return 1; }
    std::map<std::pair<int, int>, size_t> idx;
    for (size_t i = 0; i < rows.size(); ++i) idx[{rows[i].zone, rows[i].hour}] = i;

    net_init();
    sock_t ls = socket(AF_INET, SOCK_STREAM, 0);
    int yes = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof yes);
    sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; inet_pton(AF_INET, bind_addr, &a.sin_addr); a.sin_port = htons((unsigned short)port);
    if (bind(ls, (sockaddr*)&a, sizeof a) != 0 || listen(ls, 16) != 0) {
        fprintf(stderr, "bind/listen on port %d failed (error %d)\n", port, last_err()); return 1;
    }
    printf("SERVER,listening,addr=%s,port=%d,bins=%zu,delay_ms=%d\n", bind_addr, port, rows.size(), delay_ms);
    fflush(stdout);

    // Iterative server: one client at a time is enough for a query demo and keeps the code simple.
    while (true) {
        sockaddr_in ca; socklen_t cl = sizeof ca;
        sock_t c = accept(ls, (sockaddr*)&ca, &cl);
        if (c == BAD_SOCK) continue;
        std::string req;
        while (recv_line(c, req)) {
            if (req == "QUIT") break;
            if (delay_ms > 0) sleep_ms(delay_ms);
            std::string rep = answer(req, rows, idx);
            printf("SERVER,request=\"%s\",reply_bytes=%zu\n", req.c_str(), rep.size());
            fflush(stdout);
            if (!send_all(c, rep + "\n")) break;
        }
        sock_close(c);
    }
}
