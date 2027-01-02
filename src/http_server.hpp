#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mtp {

struct HttpRequest {
    std::string method;
    std::string path;
    std::string query;
    std::map<std::string, std::string> headers;
    std::vector<std::uint8_t> body;
    std::string client;  // address:port of the peer
};

struct HttpResponse {
    int status = 200;
    std::string content_type = "application/json; charset=utf-8";
    std::map<std::string, std::string> headers;
    std::vector<std::uint8_t> body;
    void set_text(const std::string& s, const std::string& type = "application/json; charset=utf-8");
};

// Whether a write or a WebSocket may come from this Origin: none (not a browser), or the host that the
// browser asked for (Host, or X-Forwarded-Host behind a proxy). Upper and lower case are the same, 80
// and 443 count as no port, and the scheme is not compared: behind an HTTPS proxy this server sees only
// HTTP. `null` and anything unreadable are refused.
bool origin_allowed(const std::string& origin, const std::string& host, const std::string& forwarded_host);

class HttpServer {
public:
    using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;
    HttpServer() = default;
    ~HttpServer();
    // any_origin: pages of other sites may use it (CORS), as the NMOS APIs need it.
    void start(int port, Handler handler, bool any_origin = false);
    void stop();
    void broadcast_text(const std::string& text);

private:
    // A web UI on /api/v1/events. broadcast_text() queues each message in `out` and sends what the
    // socket takes at once, never waiting; `mu` keeps serve() from closing the socket meanwhile.
    struct WsClient {
        int fd = -1;
        std::mutex mu;
        std::string out;
        bool closed = false;
        std::string peer;
    };
    void accept_loop();
    void serve(int fd);
    void end_conn(int fd);
    // Closed for a new connection in this order: no complete header, body not complete, web UI; Busy never.
    enum class Conn { Waiting, Receiving, WebSocket, Busy };
    void set_conn(int fd, Conn state);
    bool close_oldest();
    bool take_large_body(int fd);
    void add_ws(const std::shared_ptr<WsClient>& client);
    void drop_ws(const std::shared_ptr<WsClient>& client);

    int port_ = 0;
    bool any_origin_ = false;
    int listen_fd_ = -1;
    Handler handler_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
    // Open connections, one serve() thread each. stop() wakes them all and waits until the set is
    // empty, so no thread uses this object after stop().
    std::mutex conns_mu_;
    std::condition_variable conns_cv_;
    struct ConnInfo {
        std::uint64_t number = 0;  // counts up; the lowest is the oldest, in Receiving the one silent for longest
        Conn state = Conn::Waiting;
        bool closing = false;
        bool large_body = false;  // has one of the kMaxLargeBodies places
    };
    std::map<int, ConnInfo> conns_;
    std::uint64_t accepted_ = 0;
    int large_bodies_ = 0;
    std::mutex ws_mu_;
    std::vector<std::shared_ptr<WsClient>> ws_;
};

std::string query_get(const std::string& query, const std::string& key);

}  // namespace mtp
