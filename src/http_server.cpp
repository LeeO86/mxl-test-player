#include "http_server.hpp"

#include "util.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <sstream>
#include <system_error>
#include <utility>

namespace mtp {
namespace {

std::uint32_t rol(std::uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

void sha1(const std::uint8_t* msg, std::size_t len, std::uint8_t out[20]) {
    std::uint32_t h0 = 0x67452301u, h1 = 0xEFCDAB89u, h2 = 0x98BADCFEu, h3 = 0x10325476u, h4 = 0xC3D2E1F0u;
    const std::uint64_t bit_len = static_cast<std::uint64_t>(len) * 8ull;
    const std::size_t padded = ((len + 9 + 63) / 64) * 64;
    std::vector<std::uint8_t> buf(padded, 0);
    std::memcpy(buf.data(), msg, len);
    buf[len] = 0x80;
    for (int i = 0; i < 8; ++i) buf[padded - 1 - i] = static_cast<std::uint8_t>(bit_len >> (8 * i));
    for (std::size_t off = 0; off < padded; off += 64) {
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (std::uint32_t(buf[off + 4 * i]) << 24) | (std::uint32_t(buf[off + 4 * i + 1]) << 16) |
                   (std::uint32_t(buf[off + 4 * i + 2]) << 8) | buf[off + 4 * i + 3];
        }
        for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f, k;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            const std::uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rol(b, 30);
            b = a;
            a = t;
        }
        h0 += a;
        h1 += b;
        h2 += c;
        h3 += d;
        h4 += e;
    }
    const std::uint32_t hs[5] = {h0, h1, h2, h3, h4};
    for (int i = 0; i < 5; ++i) {
        out[i * 4] = hs[i] >> 24;
        out[i * 4 + 1] = hs[i] >> 16;
        out[i * 4 + 2] = hs[i] >> 8;
        out[i * 4 + 3] = hs[i];
    }
}

std::string b64(const std::uint8_t* data, std::size_t n) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (std::size_t i = 0; i < n; i += 3) {
        const unsigned v = (data[i] << 16) | ((i + 1 < n ? data[i + 1] : 0) << 8) | (i + 2 < n ? data[i + 2] : 0);
        o.push_back(t[(v >> 18) & 63]);
        o.push_back(t[(v >> 12) & 63]);
        o.push_back(i + 1 < n ? t[(v >> 6) & 63] : '=');
        o.push_back(i + 2 < n ? t[v & 63] : '=');
    }
    return o;
}

std::string ws_accept(const std::string& key) {
    const std::string src = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::uint8_t dig[20];
    sha1(reinterpret_cast<const std::uint8_t*>(src.data()), src.size(), dig);
    return b64(dig, 20);
}

std::string header_get(const std::map<std::string, std::string>& h, const std::string& key) {
    for (const auto& kv : h)
        if (strcasecmp(kv.first.c_str(), key.c_str()) == 0) return kv.second;
    return {};
}

void write_all(int fd, const char* p, std::size_t n) {
    while (n) {
        const ssize_t w = ::send(fd, p, n, MSG_NOSIGNAL);
        if (w <= 0) return;
        p += w;
        n -= static_cast<std::size_t>(w);
    }
}

// A web UI that falls this far behind with the ticks is dropped (its UI reconnects).
constexpr std::size_t kMaxQueuedBytes = 1 << 20;

// Connections that send nothing must not use up the file descriptors, /livez needs one: a request has
// this long to arrive, and beyond the limit the oldest connection makes room for a new one.
constexpr int kRequestTimeoutS = 10;
constexpr std::size_t kMaxConnections = 128;

// A body is held in memory. Only the chunks of an upload may be larger than kMaxBody, and only some of
// them are received at once; the others wait for their turn.
constexpr std::size_t kMaxHead = 64 << 10;
constexpr std::size_t kMaxBody = 1 << 20;
constexpr std::size_t kMaxChunk = 16 << 20;
constexpr int kMaxLargeBodies = 8;
constexpr int kLargeBodyWaitS = 30;

bool is_upload_chunk(const HttpRequest& req) {
    return req.method == "PUT" && starts_with(req.path, "/api/v1/uploads/") && req.path.find("/chunks/") != std::string::npos;
}

// An answer that is given before the body was read.
void refuse(int fd, const std::string& status, const std::string& error) {
    const std::string body = "{\"error\":\"" + error + "\"}";
    const std::string msg = "HTTP/1.1 " + status + "\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) +
                            "\r\nConnection: close\r\n\r\n" + body;
    write_all(fd, msg.data(), msg.size());
}

std::string peer_of(int fd) {
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
    char text[INET_ADDRSTRLEN] = "?";
    if (getpeername(fd, reinterpret_cast<sockaddr*>(&addr), &len) == 0 && addr.sin_family == AF_INET) {
        inet_ntop(AF_INET, &addr.sin_addr, text, sizeof(text));
        return std::string(text) + ":" + std::to_string(ntohs(addr.sin_port));
    }
    return text;
}

// One WebSocket text frame (server to client, unmasked).
std::string ws_frame(const std::string& text) {
    std::string frame;
    frame.push_back(static_cast<char>(0x81));
    if (text.size() < 126) frame.push_back(static_cast<char>(text.size()));
    else if (text.size() <= 65535) {
        frame.push_back(static_cast<char>(126));
        frame.push_back(static_cast<char>((text.size() >> 8) & 0xFF));
        frame.push_back(static_cast<char>(text.size() & 0xFF));
    } else {
        frame.push_back(static_cast<char>(127));
        for (int i = 7; i >= 0; --i) frame.push_back(static_cast<char>((text.size() >> (8 * i)) & 0xFF));
    }
    frame += text;
    return frame;
}

}  // namespace

void HttpResponse::set_text(const std::string& s, const std::string& type) {
    content_type = type;
    body.assign(s.begin(), s.end());
}

std::string query_get(const std::string& query, const std::string& key) {
    std::size_t i = 0;
    while (i < query.size()) {
        auto amp = query.find('&', i);
        if (amp == std::string::npos) amp = query.size();
        auto eq = query.find('=', i);
        if (eq != std::string::npos && eq < amp) {
            if (query.substr(i, eq - i) == key) return query.substr(eq + 1, amp - eq - 1);
        }
        i = amp + 1;
    }
    return {};
}

bool origin_allowed(const std::string& origin, const std::string& host, const std::string& forwarded_host) {
    if (origin.empty()) return true;
    const auto scheme = origin.find("://");
    if (scheme == std::string::npos || origin.find_first_of(", \t") != std::string::npos) return false;
    // Lower case, the first host of a proxy's list, without the default ports.
    const auto normal = [](std::string s) {
        s.erase(std::min(s.find_first_of(", \t"), s.size()));
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const std::string port : {":80", ":443"})
            if (s.ends_with(port)) return s.substr(0, s.size() - port.size());
        return s;
    };
    const auto site = normal(origin.substr(scheme + 3));
    return !site.empty() && (site == normal(host) || site == normal(forwarded_host));
}

HttpServer::~HttpServer() { stop(); }

void HttpServer::start(int port, Handler handler, bool any_origin) {
    port_ = port;
    any_origin_ = any_origin;
    handler_ = std::move(handler);
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) throw Error("socket failed");
    int opt = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(listen_fd_);
        listen_fd_ = -1;
        throw Error("bind failed on port " + std::to_string(port));
    }
    if (listen(listen_fd_, 64) != 0) throw Error("listen failed");
    stop_ = false;
    thread_ = std::thread([this] { accept_loop(); });
}

void HttpServer::stop() {
    stop_ = true;
    if (listen_fd_ >= 0) {
        shutdown(listen_fd_, SHUT_RDWR);
        close(listen_fd_);
        listen_fd_ = -1;
    }
    if (thread_.joinable()) thread_.join();
    // Wake every serve() thread (web UIs and requests still waiting for data) and wait until all
    // have ended: until then they use this object's locks and handler.
    std::unique_lock lock(conns_mu_);
    for (auto& [fd, info] : conns_) {
        info.closing = true;
        shutdown(fd, SHUT_RDWR);  // its serve() thread closes it
    }
    conns_cv_.notify_all();
    conns_cv_.wait(lock, [this] { return conns_.empty(); });
}

// The end of a connection: forget it, then close it. In this order stop() never shuts down a
// number that was closed and handed out again.
void HttpServer::end_conn(int fd) {
    {
        std::lock_guard lock(conns_mu_);
        if (const auto it = conns_.find(fd); it != conns_.end() && it->second.large_body) --large_bodies_;
        conns_.erase(fd);
        conns_cv_.notify_all();
    }
    close(fd);
}

void HttpServer::set_conn(int fd, Conn state) {
    std::lock_guard lock(conns_mu_);
    if (const auto it = conns_.find(fd); it != conns_.end()) {
        it->second.state = state;
        if (state == Conn::Receiving) it->second.number = ++accepted_;
    }
}

// Ends the oldest connection without a complete request (a body that still arrives comes after the
// silent ones), else the oldest web UI (it reconnects).
// Its serve() thread closes it. False when every connection is being answered.
bool HttpServer::close_oldest() {
    std::lock_guard lock(conns_mu_);
    auto oldest = conns_.end();
    for (auto it = conns_.begin(); it != conns_.end(); ++it) {
        if (it->second.closing || it->second.state == Conn::Busy) continue;
        if (oldest == conns_.end() || std::pair(it->second.state, it->second.number) < std::pair(oldest->second.state, oldest->second.number)) oldest = it;
    }
    if (oldest == conns_.end()) return false;
    oldest->second.closing = true;
    conns_cv_.notify_all();  // it may wait in take_large_body()
    shutdown(oldest->first, SHUT_RDWR);
    return true;
}

// Waits for one of the kMaxLargeBodies places; end_conn() gives it back. False when none got free in
// time or the connection was closed meanwhile.
bool HttpServer::take_large_body(int fd) {
    std::unique_lock lock(conns_mu_);
    auto& info = conns_.at(fd);  // only this thread erases it
    conns_cv_.wait_for(lock, std::chrono::seconds(kLargeBodyWaitS), [&] { return info.closing || large_bodies_ < kMaxLargeBodies; });
    if (info.closing || large_bodies_ >= kMaxLargeBodies) return false;
    info.large_body = true;
    ++large_bodies_;
    return true;
}

void HttpServer::accept_loop() {
    while (!stop_) {
        const int fd = accept(listen_fd_, nullptr, nullptr);
        if (fd < 0) {
            if (stop_) break;
            if (errno == EMFILE || errno == ENFILE) close_oldest();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        std::size_t open = 0;
        {
            std::lock_guard lock(conns_mu_);
            open = conns_.size();
            conns_[fd] = ConnInfo{++accepted_, Conn::Busy, false};
        }
        if (open >= kMaxConnections && !close_oldest()) {
            end_conn(fd);
            continue;
        }
        set_conn(fd, Conn::Waiting);
        try {
            std::thread([this, fd] {
                try {
                    serve(fd);
                } catch (const std::exception& ex) {  // no memory: this connection ends, not the player
                    log_warn(std::string("http connection ended: ") + ex.what());
                    end_conn(fd);
                }
            }).detach();
        } catch (const std::system_error&) {  // no more threads
            end_conn(fd);
        }
    }
}

void HttpServer::add_ws(const std::shared_ptr<WsClient>& client) {
    std::lock_guard lock(ws_mu_);
    ws_.push_back(client);
}

void HttpServer::drop_ws(const std::shared_ptr<WsClient>& client) {
    std::lock_guard lock(ws_mu_);
    ws_.erase(std::remove(ws_.begin(), ws_.end(), client), ws_.end());
}

void HttpServer::broadcast_text(const std::string& text) {
    const std::string frame = ws_frame(text);
    std::vector<std::shared_ptr<WsClient>> clients;
    {
        std::lock_guard lock(ws_mu_);
        clients = ws_;
    }
    // Never wait for a client: each message is queued and sent as far as the socket takes it now;
    // the rest goes with the next tick. Before, one browser that stopped reading (asleep, a frozen
    // tab, a slow link) blocked this thread and the meters of every other UI stopped.
    for (auto& client : clients) {
        std::lock_guard lock(client->mu);
        if (client->closed) continue;
        if (client->out.size() + frame.size() > kMaxQueuedBytes) {
            log_warn("websocket client " + client->peer + " dropped: " + std::to_string(client->out.size()) + " bytes not taken");
            client->out.clear();
            shutdown(client->fd, SHUT_RDWR);  // its serve() thread sees the end and closes it
            client->closed = true;
            continue;
        }
        client->out += frame;
        while (!client->out.empty()) {
            const ssize_t n = ::send(client->fd, client->out.data(), client->out.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;  // the socket is full (EAGAIN) or gone: keep the rest or let serve() end it
            client->out.erase(0, static_cast<std::size_t>(n));
        }
    }
}

void HttpServer::serve(int fd) {
    // A client that stops reading its answer holds this thread 2 s at most.
    timeval timeout{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    timeout = {kRequestTimeoutS, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(kRequestTimeoutS);
    std::string header;
    char buf[4096];
    while (header.find("\r\n\r\n") == std::string::npos) {
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            end_conn(fd);
            return;
        }
        header.append(buf, buf + n);
        if (header.size() > kMaxHead || std::chrono::steady_clock::now() > deadline) {
            end_conn(fd);
            return;
        }
    }
    const auto split = header.find("\r\n\r\n");
    const std::string head = header.substr(0, split);
    std::string rest = header.substr(split + 4);
    std::istringstream hs(head);
    std::string reqline;
    std::getline(hs, reqline);
    if (!reqline.empty() && reqline.back() == '\r') reqline.pop_back();
    HttpRequest req;
    {
        auto sp1 = reqline.find(' ');
        auto sp2 = reqline.find(' ', sp1 == std::string::npos ? 0 : sp1 + 1);
        if (sp1 == std::string::npos || sp2 == std::string::npos) {
            end_conn(fd);
            return;
        }
        req.method = reqline.substr(0, sp1);
        auto target = reqline.substr(sp1 + 1, sp2 - sp1 - 1);
        auto q = target.find('?');
        if (q == std::string::npos) req.path = target;
        else {
            req.path = target.substr(0, q);
            req.query = target.substr(q + 1);
        }
    }
    std::string line;
    while (std::getline(hs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto c = line.find(':');
        if (c == std::string::npos) continue;
        auto key = trim(line.substr(0, c));
        auto val = trim(line.substr(c + 1));
        req.headers[key] = val;
    }
    const auto upgrade = header_get(req.headers, "Upgrade");
    const bool events = req.method == "GET" && strcasecmp(upgrade.c_str(), "websocket") == 0 && req.path == "/api/v1/events";
    const bool reads = req.method == "GET" || req.method == "HEAD" || req.method == "OPTIONS";
    if ((events || !reads) && !any_origin_ &&
        !origin_allowed(header_get(req.headers, "Origin"), header_get(req.headers, "Host"), header_get(req.headers, "X-Forwarded-Host"))) {
        refuse(fd, "403 Forbidden", "origin not allowed");
        end_conn(fd);
        return;
    }
    if (events) {
        const auto key = header_get(req.headers, "Sec-WebSocket-Key");
        std::string resp = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                           ws_accept(key) + "\r\n\r\n";
        write_all(fd, resp.data(), resp.size());
        timeout = {0, 0};  // a UI sends nothing
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        set_conn(fd, Conn::WebSocket);
        auto client = std::make_shared<WsClient>();
        client->fd = fd;
        client->peer = peer_of(fd);
        add_ws(client);
        // Drain client frames until the socket closes. Payloads are ignored; the UI is push-only.
        while (!stop_) {
            const ssize_t n = recv(fd, buf, sizeof(buf), 0);
            if (n <= 0) break;
        }
        drop_ws(client);
        std::lock_guard lock(client->mu);  // not while broadcast_text() sends to it
        client->closed = true;
        end_conn(fd);
        return;
    }
    std::size_t content_length = 0;
    if (auto cl = header_get(req.headers, "Content-Length"); !cl.empty()) content_length = static_cast<std::size_t>(std::strtoull(cl.c_str(), nullptr, 10));
    if (content_length > (is_upload_chunk(req) ? kMaxChunk : kMaxBody)) {
        refuse(fd, "413 Payload Too Large", is_upload_chunk(req) ? "a chunk has at most 16 MiB" : "a request has at most 1 MiB");
        end_conn(fd);
        return;
    }
    if (content_length > kMaxBody && !take_large_body(fd)) {
        refuse(fd, "503 Service Unavailable", "too many uploads at once");
        end_conn(fd);
        return;
    }
    req.body.reserve(content_length);
    req.body.assign(rest.begin(), rest.end());
    while (req.body.size() < content_length) {
        set_conn(fd, Conn::Receiving);  // again after every part
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {  // cut off: a part of a body is not handled
            end_conn(fd);
            return;
        }
        req.body.insert(req.body.end(), buf, buf + n);
    }
    if (req.body.size() > content_length) req.body.resize(content_length);
    set_conn(fd, Conn::Busy);
    HttpResponse res;
    try {
        req.client = peer_of(fd);
        if (handler_) handler_(req, res);
    } catch (const std::exception& ex) {
        res.status = 500;
        res.set_text(std::string("{\"error\":\"") + ex.what() + "\"}");
    }
    std::string status_text = "OK";
    if (res.status == 201) status_text = "Created";
    else if (res.status == 204) status_text = "No Content";
    else if (res.status == 400) status_text = "Bad Request";
    else if (res.status == 404) status_text = "Not Found";
    else if (res.status == 405) status_text = "Method Not Allowed";
    else if (res.status == 409) status_text = "Conflict";
    else if (res.status == 413) status_text = "Payload Too Large";
    else if (res.status == 500) status_text = "Error";
    else if (res.status == 501) status_text = "Not Implemented";
    else if (res.status == 503) status_text = "Service Unavailable";
    else if (res.status == 507) status_text = "Insufficient Storage";
    std::ostringstream os;
    os << "HTTP/1.1 " << res.status << " " << status_text << "\r\n";
    os << "Content-Type: " << res.content_type << "\r\n";
    os << "Content-Length: " << res.body.size() << "\r\n";
    if (any_origin_) {
        os << "Access-Control-Allow-Origin: *\r\n";
        os << "Access-Control-Allow-Methods: GET,POST,PUT,PATCH,DELETE,OPTIONS\r\n";
        os << "Access-Control-Allow-Headers: Content-Type\r\n";
    }
    os << "Connection: close\r\n";
    for (const auto& kv : res.headers) os << kv.first << ": " << kv.second << "\r\n";
    os << "\r\n";
    const auto hdr = os.str();
    write_all(fd, hdr.data(), hdr.size());
    if (!res.body.empty()) write_all(fd, reinterpret_cast<char*>(res.body.data()), res.body.size());
    end_conn(fd);
}

}  // namespace mtp
