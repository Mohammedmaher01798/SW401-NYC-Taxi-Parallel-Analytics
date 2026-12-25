// hadoop_query_server.cpp
// Phase 3 optional bonus: a small TCP query service over the Hadoop result CSV.
// The input is the nine-column CSV produced by scripts/phase3/merge_results.py.
// Protocol (one request per TCP connection): PING | SUMMARY | GET <zone> <hour>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

struct QueryRow {
    int zone = 0;
    int hour = 0;
    std::uint64_t trips = 0;
    double avg_distance = 0.0;
    double total_fare = 0.0;
    double total_revenue = 0.0;
    double avg_tip_pct = 0.0;
    double avg_fare_per_mile = 0.0;
    std::uint64_t anomalies = 0;
};

volatile std::sig_atomic_t g_running = 1;

void handle_signal(int) { g_running = 0; }

std::vector<std::string> split_csv_line(const std::string& line) {
    // Phase 3 result files contain numeric, unquoted fields only.
    std::vector<std::string> fields;
    std::stringstream stream(line);
    std::string field;
    while (std::getline(stream, field, ',')) fields.push_back(field);
    if (!line.empty() && line.back() == ',') fields.emplace_back();
    return fields;
}

template <typename T>
bool parse_integer(const std::string& text, T& value) {
    try {
        std::size_t used = 0;
        const long long parsed = std::stoll(text, &used);
        if (used != text.size() || parsed < 0) return false;
        value = static_cast<T>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_double_value(const std::string& text, double& value) {
    try {
        std::size_t used = 0;
        value = std::stod(text, &used);
        return used == text.size() && std::isfinite(value);
    } catch (...) {
        return false;
    }
}

bool load_results(const std::string& path,
                  std::map<std::pair<int, int>, QueryRow>& rows,
                  std::string& error) {
    std::ifstream input(path);
    if (!input) {
        error = "cannot open result CSV: " + path;
        return false;
    }

    std::string line;
    if (!std::getline(input, line)) {
        error = "result CSV is empty";
        return false;
    }
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::string expected =
        "zone,hour,trips,avg_distance,total_fare,total_revenue,avg_tip_pct,avg_fare_per_mile,anomalies";
    if (line != expected) {
        error = "unexpected CSV header; expected the Phase 1/2 nine-column result schema";
        return false;
    }

    std::size_t line_number = 1;
    while (std::getline(input, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const auto f = split_csv_line(line);
        if (f.size() != 9) {
            error = "line " + std::to_string(line_number) + ": expected 9 CSV fields";
            return false;
        }

        QueryRow row;
        if (!parse_integer(f[0], row.zone) || !parse_integer(f[1], row.hour) ||
            !parse_integer(f[2], row.trips) || !parse_double_value(f[3], row.avg_distance) ||
            !parse_double_value(f[4], row.total_fare) ||
            !parse_double_value(f[5], row.total_revenue) ||
            !parse_double_value(f[6], row.avg_tip_pct) ||
            !parse_double_value(f[7], row.avg_fare_per_mile) ||
            !parse_integer(f[8], row.anomalies)) {
            error = "line " + std::to_string(line_number) + ": invalid numeric field";
            return false;
        }
        if (row.zone < 0 || row.zone >= 266 || row.hour < 0 || row.hour >= 24) {
            error = "line " + std::to_string(line_number) + ": zone/hour outside supported range";
            return false;
        }
        if (row.trips == 0) {
            error = "line " + std::to_string(line_number) + ": trips must be positive";
            return false;
        }
        const auto key = std::make_pair(row.zone, row.hour);
        if (!rows.emplace(key, row).second) {
            error = "line " + std::to_string(line_number) + ": duplicate zone/hour row";
            return false;
        }
    }

    if (rows.empty()) {
        error = "result CSV contains a header but no data rows";
        return false;
    }
    return true;
}

bool send_all(int fd, const std::string& text) {
    std::size_t sent = 0;
    while (sent < text.size()) {
        const ssize_t n = ::send(fd, text.data() + sent, text.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

std::string handle_request(const std::string& request,
                           const std::map<std::pair<int, int>, QueryRow>& rows) {
    std::istringstream input(request);
    std::string command;
    input >> command;

    if (command == "PING") return "PONG\n";

    if (command == "SUMMARY") {
        std::uint64_t trips = 0;
        std::uint64_t anomalies = 0;
        double fare = 0.0;
        double revenue = 0.0;
        for (const auto& entry : rows) {
            trips += entry.second.trips;
            anomalies += entry.second.anomalies;
            fare += entry.second.total_fare;
            revenue += entry.second.total_revenue;
        }
        std::ostringstream out;
        out << std::fixed << std::setprecision(2)
            << "OK bins=" << rows.size()
            << " trips=" << trips
            << " total_fare=" << fare
            << " total_revenue=" << revenue
            << " statistical_anomalies=" << anomalies << '\n';
        return out.str();
    }

    if (command == "GET") {
        int zone = -1;
        int hour = -1;
        std::string extra;
        if (!(input >> zone >> hour) || (input >> extra) || zone < 0 || zone >= 266 ||
            hour < 0 || hour >= 24) {
            return "ERR usage: GET <zone> <hour>\n";
        }
        const auto found = rows.find({zone, hour});
        if (found == rows.end()) return "NOTFOUND\n";

        const QueryRow& r = found->second;
        std::ostringstream out;
        out << std::fixed << std::setprecision(6)
            << "OK zone=" << r.zone
            << " hour=" << r.hour
            << " trips=" << r.trips
            << " avg_distance=" << r.avg_distance
            << " total_fare=" << std::setprecision(2) << r.total_fare
            << " total_revenue=" << r.total_revenue
            << " avg_tip_pct=" << std::setprecision(6) << r.avg_tip_pct
            << " avg_fare_per_mile=" << r.avg_fare_per_mile
            << " anomalies=" << r.anomalies << '\n';
        return out.str();
    }

    return "ERR commands: PING | SUMMARY | GET <zone> <hour>\n";
}

int create_server_socket(const char* port) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    addrinfo* addresses = nullptr;
    const int status = getaddrinfo(nullptr, port, &hints, &addresses);
    if (status != 0) {
        std::cerr << "getaddrinfo: " << gai_strerror(status) << '\n';
        return -1;
    }

    int server_fd = -1;
    for (addrinfo* address = addresses; address; address = address->ai_next) {
        server_fd = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (server_fd < 0) continue;
        int reuse = 1;
        setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        if (::bind(server_fd, address->ai_addr, address->ai_addrlen) == 0 &&
            ::listen(server_fd, 16) == 0) {
            break;
        }
        ::close(server_fd);
        server_fd = -1;
    }
    freeaddrinfo(addresses);
    return server_fd;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) {
        std::cerr << "Usage: " << argv[0] << " <hadoop_results.csv> [port=5050]\n";
        return 2;
    }
    const std::string csv_path = argv[1];
    const char* port = argc == 3 ? argv[2] : "5050";

    std::map<std::pair<int, int>, QueryRow> rows;
    std::string error;
    if (!load_results(csv_path, rows, error)) {
        std::cerr << "ERROR: " << error << '\n';
        return 1;
    }

    const int server_fd = create_server_socket(port);
    if (server_fd < 0) {
        std::cerr << "ERROR: could not bind/listen on port " << port << '\n';
        return 1;
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);
    std::cout << "HADOOP_QUERY_SERVER_READY,host=0.0.0.0,port=" << port
              << ",rows=" << rows.size() << ",csv=" << csv_path << std::endl;
    std::cout << "Commands: PING | SUMMARY | GET <zone> <hour>\n";

    while (g_running) {
        // Poll with a short timeout so SIGINT/SIGTERM can stop the foreground server cleanly.
        pollfd listener{};
        listener.fd = server_fd;
        listener.events = POLLIN;
        const int ready = ::poll(&listener, 1, 500);
        if (ready == 0) continue;
        if (ready < 0) {
            if (errno == EINTR) continue;
            std::cerr << "WARNING: poll failed: " << std::strerror(errno) << '\n';
            continue;
        }
        if (!(listener.revents & POLLIN)) continue;

        sockaddr_storage client_address{};
        socklen_t address_length = sizeof(client_address);
        const int client_fd = ::accept(server_fd,
                                       reinterpret_cast<sockaddr*>(&client_address),
                                       &address_length);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            if (!g_running) break;
            std::cerr << "WARNING: accept failed: " << std::strerror(errno) << '\n';
            continue;
        }

        std::string request;
        char buffer[512];
        bool received_line = false;
        while (request.size() < 4096) {
            const ssize_t n = ::recv(client_fd, buffer, sizeof(buffer), 0);
            if (n < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (n == 0) break;
            for (ssize_t i = 0; i < n; ++i) {
                if (buffer[i] == '\n') {
                    received_line = true;
                    break;
                }
                if (buffer[i] != '\r') request.push_back(buffer[i]);
            }
            if (received_line) break;
        }

        const std::string response = received_line
            ? handle_request(request, rows)
            : "ERR expected one newline-terminated request\n";
        send_all(client_fd, response);
        ::shutdown(client_fd, SHUT_RDWR);
        ::close(client_fd);
    }

    ::close(server_fd);
    std::cout << "HADOOP_QUERY_SERVER_STOPPED\n";
    return 0;
}
