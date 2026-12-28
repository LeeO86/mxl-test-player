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
    bool cors = true;  // the API's Access-Control-Allow-* headers; the widget routes leave them out
    void set_text(const std::string& s, const std::string& type = "application/json; charset=utf-8");
};

class HttpServer {
public:
    using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;
    HttpServer() = default;
    ~HttpServer();
    void start(int port, Handler handler);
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
    void add_ws(const std::shared_ptr<WsClient>& client);
    void drop_ws(const std::shared_ptr<WsClient>& client);

    int port_ = 0;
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
    };
    std::map<int, ConnInfo> conns_;
    std::uint64_t accepted_ = 0;
    std::mutex ws_mu_;
    std::vector<std::shared_ptr<WsClient>> ws_;
};

std::string query_get(const std::string& query, const std::string& key);

}  // namespace mtp
