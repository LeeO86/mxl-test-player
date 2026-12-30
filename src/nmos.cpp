#include "nmos.hpp"

#include "process.hpp"
#include "util.hpp"
#include "uuid_util.hpp"

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace mtp {
namespace {

std::string http_exchange(const std::string& host, int port, const std::string& method, const std::string& path, const std::string& body) {
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return {};
    const int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return {};
    }
    timeval tv{};
    tv.tv_sec = 2;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        close(fd);
        freeaddrinfo(res);
        return {};
    }
    freeaddrinfo(res);
    std::ostringstream req;
    req << method << " " << path << " HTTP/1.1\r\nHost: " << host << "\r\nContent-Type: application/json\r\nContent-Length: " << body.size()
        << "\r\nConnection: close\r\n\r\n"
        << body;
    const auto s = req.str();
    ::send(fd, s.data(), s.size(), 0);
    std::string out;
    char buf[2048];
    while (true) {
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        out.append(buf, buf + n);
    }
    close(fd);
    return out;
}

int http_status(const std::string& response) {
    const auto sp = response.find(' ');
    if (sp == std::string::npos) return 0;
    return std::atoi(response.c_str() + sp + 1);
}

// The body of an HTTP/1.1 response, with a chunked transfer coding undone.
std::string http_body(const std::string& response) {
    const auto end = response.find("\r\n\r\n");
    if (end == std::string::npos) return {};
    std::string head = response.substr(0, end);
    for (auto& c : head) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string body = response.substr(end + 4);
    if (head.find("transfer-encoding: chunked") == std::string::npos) return body;
    std::string out;
    std::size_t pos = 0;
    while (pos < body.size()) {
        const auto eol = body.find("\r\n", pos);
        if (eol == std::string::npos) break;
        const auto n = std::strtoul(body.substr(pos, eol - pos).c_str(), nullptr, 16);
        if (n == 0) break;
        out.append(body, eol + 2, n);
        pos = eol + 2 + n + 2;
    }
    return out;
}

bool http_ok(int code) { return code >= 200 && code < 300; }

std::string trim_slash(std::string path) {
    if (!path.empty() && path.back() == '/') path.pop_back();
    return path;
}

// The body of /staged and /active.
nlohmann::json sender_params(const NmosModel& m, const NmosSenderState& s, const nlohmann::json& master, const nlohmann::json& receiver,
                             const nlohmann::json& mode, const nlohmann::json& when) {
    return {{"sender_id", s.id},
            {"receiver_id", receiver},
            {"master_enable", master},
            {"activation", {{"mode", mode}, {"requested_time", nullptr}, {"activation_time", when}}},
            {"transport_file", {{"data", nullptr}, {"type", nullptr}}},
            {"transport_params", nlohmann::json::array({{{"mxl_domain_id", m.domain_id}, {"mxl_flow_id", s.flow_id}}})}};
}

std::string base_href(const NmosModel& m) { return "http://" + m.host + ":" + std::to_string(m.api_port); }

}  // namespace

nlohmann::json nmos_node_json(const NmosModel& m, const std::string& version) {
    return {{"id", m.node_id},
            {"version", version},
            {"label", m.label},
            {"description", "MXL test and demo source"},
            {"tags", m.tags},
            {"href", base_href(m) + "/x-nmos/node/v1.3/self"},
            {"hostname", m.host},
            {"api", {{"versions", {"v1.3"}}, {"endpoints", {{{"host", m.host}, {"port", m.api_port}, {"protocol", "http"}}}}}},
            {"caps", nlohmann::json::object()},
            {"services", nlohmann::json::array()},
            {"clocks", {{{"name", "clk0"}, {"ref_type", "internal"}}}},
            {"interfaces", nlohmann::json::array()}};
}

nlohmann::json nmos_device_json(const NmosModel& m, const std::string& version) {
    return {{"id", m.device_id},
            {"version", version},
            {"label", m.label},
            {"description", "MXL Test Player"},
            {"tags", m.tags},
            {"type", "urn:x-nmos:device:generic"},
            {"node_id", m.node_id},
            {"senders", nlohmann::json::array()},
            {"receivers", nlohmann::json::array()},
            {"controls", {{{"href", base_href(m) + "/x-nmos/connection/v1.1/"}, {"type", "urn:x-nmos:control:sr-ctrl/v1.1"}}}}};
}

nlohmann::json nmos_source_json(const NmosModel& m, const NmosSenderState& s, const std::string& version) {
    nlohmann::json j{{"id", s.source_id},
                     {"version", version},
                     {"label", s.label},
                     {"description", s.description},
                     {"tags", nlohmann::json::object()},
                     {"format", s.format},
                     {"caps", nlohmann::json::object()},
                     {"device_id", m.device_id},
                     {"parents", nlohmann::json::array()},
                     {"clock_name", "clk0"}};
    // Audio sources must list their channels (source_audio.json).
    if (s.format == "urn:x-nmos:format:audio") {
        auto channels = nlohmann::json::array();
        for (int c = 1; c <= s.flow.value("channel_count", 0); ++c) channels.push_back({{"label", "Channel " + std::to_string(c)}});
        j["channels"] = channels;
    }
    return j;
}

nlohmann::json nmos_flow_json(const NmosModel& m, const NmosSenderState& s, const std::string& version) {
    nlohmann::json j = s.flow;
    j["version"] = version;
    j["device_id"] = m.device_id;
    return j;
}

nlohmann::json nmos_sender_json(const NmosModel& m, const NmosSenderState& s, const std::string& version) {
    // The group hint of the flow, so that a controller can group the senders too (BCP-002-01).
    const auto tags = s.flow.is_object() ? s.flow.value("tags", nlohmann::json::object()) : nlohmann::json::object();
    return {{"id", s.id},
            {"version", version},
            {"label", s.label},
            {"description", s.description},
            {"tags", tags},
            {"flow_id", s.flow_id},
            {"transport", "urn:x-nmos:transport:mxl"},
            {"device_id", m.device_id},
            {"manifest_href", nullptr},
            {"interface_bindings", nlohmann::json::array()},
            {"subscription", {{"receiver_id", s.receiver_id}, {"active", s.master_enable}}}};
}

NmosRegistered nmos_resources(const NmosModel& m) {
    NmosRegistered r;
    for (const auto& s : m.senders) {
        r[s.source_id] = "sources";
        r[s.flow_id] = "flows";
        r[s.id] = "senders";
    }
    return r;
}

std::vector<std::pair<std::string, std::string>> nmos_stale_resources(const NmosRegistered& registered, const NmosModel& m) {
    const auto current = nmos_resources(m);
    std::vector<std::pair<std::string, std::string>> out;
    for (const char* type : {"senders", "flows", "sources"})
        for (const auto& [id, t] : registered)
            if (t == type && !current.count(id)) out.emplace_back(t, id);
    return out;
}

std::string NmosNode::version() const {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto sec = std::chrono::duration_cast<std::chrono::seconds>(now).count();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count() % 1000000000;
    return std::to_string(sec) + ":" + std::to_string(ns);
}

nlohmann::json NmosNode::versioned(nlohmann::json resource) {
    std::lock_guard lock(versions_mu_);
    resource.erase("version");
    auto body = resource.dump();
    auto& known = versions_[resource.at("id").get<std::string>()];
    if (known.first != body) known = {std::move(body), version()};
    resource["version"] = known.second;
    return resource;
}

void NmosNode::update(NmosModel model) {
    {
        std::lock_guard lock(mu_);
        for (auto& s : model.senders)
            for (const auto& old : model_.senders)
                if (old.id == s.id) s.receiver_id = old.receiver_id;
        model_ = std::move(model);
        dirty_ = true;
    }
    cv_.notify_all();  // register a changed output now, not at the next heartbeat
}

void NmosNode::start(const std::string& registry_host, int registry_port, const std::string& query_host, int query_port) {
    registry_host_ = registry_host;
    registry_port_ = registry_port;
    query_host_ = query_host.empty() ? registry_host : query_host;
    query_port_ = query_port;
    stop_ = false;
    registered_ = false;
    was_registered_ = false;
    if (!registry_host.empty()) reg_ = std::thread([this, registry_host, registry_port] { registry_loop(registry_host, registry_port); });
}

void NmosNode::stop() {
    {
        std::lock_guard lock(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (reg_.joinable()) reg_.join();
}

bool NmosNode::registry_configured() const { return !registry_host_.empty(); }

void NmosNode::deregister() {
    {
        std::lock_guard lock(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (reg_.joinable()) reg_.join();
    std::string node_id;
    {
        std::lock_guard lock(mu_);
        node_id = model_.node_id;
    }
    if (registry_host_.empty() || node_id.empty()) return;
    const auto resp = http_exchange(registry_host_, registry_port_, "DELETE", "/x-nmos/registration/v1.3/resource/nodes/" + node_id, "");
    const int code = http_status(resp);
    if (code >= 200 && code < 300) log_info("deregistered NMOS node " + node_id);
    else log_error("NMOS deregister of " + node_id + " returned " + std::to_string(code));
    registered_ = false;
}

bool NmosNode::master_enabled(const std::string& sender_id) const {
    std::lock_guard lock(mu_);
    for (const auto& s : model_.senders)
        if (s.id == sender_id) return s.master_enable;
    return true;
}

void NmosNode::registry_loop(std::string host, int port) {
    // What this node has registered, so a resource the model drops is DELETEd. A POST
    // only adds or updates: without this, an output's old flow (and, before 1.2.1, its
    // old sender) stayed in the registry after a format change.
    NmosRegistered registered;
    bool adopted = false;  // resources of this device from an earlier run (crash, no node DELETE)
    bool complete = false;  // the registry has everything as the model is
    std::map<std::string, std::chrono::steady_clock::time_point> delete_warned;
    const auto set_registered = [&](bool ok) {
        if (ok != registered_.load()) {
            if (ok) log_info("NMOS: registered at " + host + ":" + std::to_string(port));
            else log_warn("NMOS: registry " + host + ":" + std::to_string(port) + " lost, retrying every 5 s");
        }
        registered_ = ok;
        if (ok) was_registered_ = true;
    };
    const auto wait = [&] {
        // Heartbeat every 5 s; a model change (update()) or stop() wakes the loop at once.
        std::unique_lock lock(mu_);
        cv_.wait_for(lock, std::chrono::seconds(5), [this] { return stop_.load() || dirty_; });
    };
    while (!stop_) {
        NmosModel m;
        {
            std::lock_guard lock(mu_);
            m = model_;
            if (dirty_) complete = false;
            dirty_ = false;
        }
        if (!m.node_id.empty()) {
            if (complete) {
                const int code = http_status(http_exchange(host, port, "POST", "/x-nmos/registration/v1.3/health/nodes/" + m.node_id, ""));
                set_registered(http_ok(code));
                if (!http_ok(code)) complete = false;
                if (code != 404 && !http_ok(code)) {
                    wait();
                    continue;
                }
                // 404: the registry was restarted and is empty. Everything goes there again, now.
            }
            // The status, or 0 without an answer: a silent registry takes 2 s per request, so
            // nothing more is sent to it in this pass, nor after stop().
            bool answers = true;
            const auto post = [&](const char* type, const nlohmann::json& data) {
                if (!answers || stop_) return 0;
                const int code = http_status(http_exchange(host, port, "POST", "/x-nmos/registration/v1.3/resource",
                                                           nlohmann::json{{"type", type}, {"data", versioned(data)}}.dump()));
                answers = code != 0;
                if (!http_ok(code)) complete = false;
                return code;
            };
            if (!complete) {
                complete = true;
                const bool ok = http_ok(post("node", nmos_node_json(m, "")));
                if (stop_) break;
                set_registered(ok);
                if (!ok) {
                    complete = false;
                    wait();
                    continue;
                }
                post("device", nmos_device_json(m, ""));
                for (const auto& s : m.senders) {
                    if (http_ok(post("source", nmos_source_json(m, s, "")))) registered[s.source_id] = "sources";
                    if (http_ok(post("flow", nmos_flow_json(m, s, "")))) registered[s.flow_id] = "flows";
                    if (http_ok(post("sender", nmos_sender_json(m, s, "")))) registered[s.id] = "senders";
                }
                // A resource was refused and everything is sent again next time: only this keeps the node alive.
                if (!complete && answers && !stop_)
                    http_exchange(host, port, "POST", "/x-nmos/registration/v1.3/health/nodes/" + m.node_id, "");
            }
            if (answers && !adopted && !query_host_.empty()) {
                // The registry may still hold this node's children from a run that ended
                // without the node DELETE. Take them over, so the ones not in the model go.
                // Done only when all three lists came back; otherwise again at the next pass.
                bool all = true;
                for (const char* type : {"sources", "flows", "senders"}) {
                    if (!all || stop_) break;
                    const auto q = http_exchange(query_host_, query_port_, "GET",
                                                 std::string("/x-nmos/query/v1.3/") + type + "?device_id=" + m.device_id + "&paging.limit=1000", "");
                    try {
                        if (!http_ok(http_status(q))) throw std::runtime_error("status");
                        const auto body = http_body(q);
                        if (json_too_deep(body)) throw std::runtime_error("nested too deep");
                        const auto list = nlohmann::json::parse(body);
                        if (!list.is_array()) throw std::runtime_error("not a list");
                        for (const auto& r : list)
                            if (r.is_object() && r.value("device_id", "") == m.device_id && !r.value("id", "").empty())
                                registered.emplace(r.value("id", ""), type);
                    } catch (const std::exception&) {
                        all = false;
                    }
                }
                adopted = all;
            }
            // The senders now point at their current flows: remove what the model no longer has.
            for (const auto& [type, id] : nmos_stale_resources(registered, m)) {
                if (!answers || stop_) break;
                const int code = http_status(http_exchange(host, port, "DELETE", "/x-nmos/registration/v1.3/resource/" + type + "/" + id, ""));
                answers = code != 0;
                if (http_ok(code) || code == 404) {
                    registered.erase(id);
                    delete_warned.erase(id);
                    log_info("NMOS: deleted " + type.substr(0, type.size() - 1) + " " + id + " (no longer offered)");
                } else {
                    // Retried at every pass; warned once a minute per resource.
                    const auto now = std::chrono::steady_clock::now();
                    auto it = delete_warned.find(id);
                    if (it == delete_warned.end() || now - it->second >= std::chrono::minutes(1)) {
                        delete_warned[id] = now;
                        log_warn("NMOS: DELETE of " + type + "/" + id + " returned " + std::to_string(code) + ", retrying");
                    }
                }
            }
        }
        wait();
    }
}

void NmosNode::handle(const HttpRequest& req, HttpResponse& res) {
    if (req.method == "OPTIONS") {
        res.status = 204;
        res.body.clear();
        return;
    }
    NmosModel m;
    {
        std::lock_guard lock(mu_);
        m = model_;
    }
    const auto& path = req.path;
    auto text = [&](const std::string& s) { res.set_text(s); };
    if (path == "/" || path == "/x-nmos" || path == "/x-nmos/") {
        text(path == "/" ? "[\"x-nmos/\"]" : "[\"node/\",\"connection/\"]");
        return;
    }
    if (path == "/x-nmos/node/" || path == "/x-nmos/node") {
        text("[\"v1.3/\"]");
        return;
    }
    if (path == "/x-nmos/connection/" || path == "/x-nmos/connection") {
        text("[\"v1.1/\"]");
        return;
    }
    if (path == "/x-nmos/node/v1.3/" || path == "/x-nmos/node/v1.3") {
        text("[\"self/\",\"sources/\",\"flows/\",\"devices/\",\"senders/\",\"receivers/\"]");
        return;
    }
    if (path == "/x-nmos/connection/v1.1/" || path == "/x-nmos/connection/v1.1") {
        text("[\"single/\"]");
        return;
    }
    if (path == "/x-nmos/connection/v1.1/single/" || path == "/x-nmos/connection/v1.1/single") {
        text("[\"senders/\",\"receivers/\"]");
        return;
    }
    if (path == "/x-nmos/node/v1.3/self" || path == "/x-nmos/node/v1.3/self/") {
        text(versioned(nmos_node_json(m, "")).dump());
        return;
    }
    const auto not_found = [&] {
        res.status = 404;
        text("{\"code\":404,\"error\":\"not found\",\"debug\":null}");
    };
    // "/<type>" is the list, "/<type>/<id>" one of them.
    const std::string node_api = "/x-nmos/node/v1.3/";
    if (path.rfind(node_api, 0) == 0) {
        const auto parts = split(trim_slash(path.substr(node_api.size())), '/');
        auto all = nlohmann::json::array();
        if (parts[0] == "devices") all.push_back(nmos_device_json(m, ""));
        else if (parts[0] == "sources") for (const auto& s : m.senders) all.push_back(nmos_source_json(m, s, ""));
        else if (parts[0] == "flows") for (const auto& s : m.senders) all.push_back(nmos_flow_json(m, s, ""));
        else if (parts[0] == "senders") for (const auto& s : m.senders) all.push_back(nmos_sender_json(m, s, ""));
        else if (parts[0] != "receivers") return not_found();
        for (auto& r : all) r = versioned(std::move(r));
        if (parts.size() == 1) return text(all.dump());
        for (const auto& r : all)
            if (parts.size() == 2 && r.at("id") == parts[1]) return text(r.dump());
        return not_found();
    }
    const std::string single = "/x-nmos/connection/v1.1/single/";
    if (path.rfind(single, 0) == 0) {
        const auto parts = split(trim_slash(path.substr(single.size())), '/');
        if (parts.size() == 1 && parts[0] == "receivers") return text("[]");
        if (parts[0] != "senders" || parts.size() > 3) return not_found();
        if (parts.size() == 1) {
            auto ids = nlohmann::json::array();
            for (const auto& s : m.senders) ids.push_back(s.id + "/");
            return text(ids.dump());
        }
        for (const auto& s : m.senders)
            if (s.id == parts[1]) return handle_sender(req, res, m, s, parts.size() == 3 ? parts[2] : "");
    }
    not_found();
}

void NmosNode::handle_sender(const HttpRequest& req, HttpResponse& res, const NmosModel& m, const NmosSenderState& s, const std::string& leaf) {
    using nlohmann::json;
    const auto answer = [&](const json& j) { res.set_text(j.dump()); };
    if (leaf.empty()) return answer({"constraints/", "staged/", "active/", "transportfile/", "transporttype/"});
    if (leaf == "transporttype") return answer("urn:x-nmos:transport:mxl");
    if (leaf == "constraints")
        return answer(json::array({{{"mxl_domain_id", {{"enum", {m.domain_id}}}}, {"mxl_flow_id", {{"enum", {s.flow_id}}}}}}));
    if (leaf == "staged" && (req.method == "PATCH" || req.method == "PUT")) return patch_staged(req, res, m, s);
    if (leaf == "staged" || leaf == "active") {
        json master = s.master_enable;
        json receiver = s.receiver_id;
        json mode = nullptr;
        json when = nullptr;
        std::lock_guard lock(mu_);
        if (const auto it = staged_.find(s.id); leaf == "staged" && it != staged_.end()) {
            if (!it->second.master_enable.is_null()) master = it->second.master_enable;
            if (!it->second.receiver_id.is_discarded()) receiver = it->second.receiver_id;
        }
        if (const auto it = activated_.find(s.id); leaf == "active" && it != activated_.end()) {
            mode = "activate_immediate";
            when = it->second;
        }
        return answer(sender_params(m, s, master, receiver, mode, when));
    }
    res.status = 404;
    answer({{"code", 404}, {"error", leaf == "transportfile" ? "MXL senders have no transport file" : "not found"}, {"debug", nullptr}});
}

// Takes the whole PATCH or, with an error, nothing of it.
void NmosNode::patch_staged(const HttpRequest& req, HttpResponse& res, const NmosModel& m, NmosSenderState s) {
    using nlohmann::json;
    const auto refuse = [&](int code, const std::string& why) {
        res.status = code;
        res.set_text(json{{"code", code}, {"error", why}, {"debug", nullptr}}.dump());
    };
    if (json_too_deep({reinterpret_cast<const char*>(req.body.data()), req.body.size()})) return refuse(400, "more than 64 nested levels");
    const auto body = json::parse(req.body.begin(), req.body.end(), nullptr, false);
    if (!body.is_object()) return refuse(400, "the body is not a JSON object");
    json mode = nullptr;
    json master = nullptr;
    json receiver(json::value_t::discarded);
    for (const auto& [key, value] : body.items()) {
        if (key == "master_enable") {
            if (!value.is_boolean()) return refuse(400, "master_enable is not a boolean");
            master = value;
        } else if (key == "receiver_id") {
            if (!value.is_null() && !value.is_string()) return refuse(400, "receiver_id is not an id or null");
            receiver = value;
        } else if (key == "activation") {
            if (!value.is_object()) return refuse(400, "activation is not an object");
            mode = value.contains("mode") ? value.at("mode") : json(nullptr);
            if (mode == "activate_scheduled_absolute" || mode == "activate_scheduled_relative") return refuse(501, "scheduled activations are not supported");
            if (!mode.is_null() && mode != "activate_immediate") return refuse(400, "unknown activation mode");
        } else if (key == "transport_params") {
            if (!value.is_array() || value.size() > 1) return refuse(400, "transport_params is not a list of one object");
            for (const auto& leg : value) {
                if (!leg.is_object()) return refuse(400, "transport_params is not a list of one object");
                for (const auto& [name, v] : leg.items()) {
                    const bool domain = name == "mxl_domain_id";
                    if (!domain && name != "mxl_flow_id") return refuse(400, "unknown transport parameter " + name);
                    if (!v.is_null() && v != "auto" && !(v.is_string() && same_uuid(v.get<std::string>(), domain ? m.domain_id : s.flow_id))) return refuse(400, name + " of a sender cannot be changed");
                }
            }
        } else if (!(key == "sender_id" && value == s.id) && key != "transport_file") {  // both are in the answer of a GET
            return refuse(400, "unknown property " + key);
        }
    }
    json when = nullptr;
    bool enable = s.master_enable;
    {
        std::lock_guard lock(mu_);
        auto& staged = staged_.try_emplace(s.id, Staged{nullptr, json(json::value_t::discarded)}).first->second;
        if (!master.is_null()) staged.master_enable = master;
        if (!receiver.is_discarded()) staged.receiver_id = receiver;
        if (!staged.master_enable.is_null()) enable = staged.master_enable.get<bool>();
        if (!staged.receiver_id.is_discarded()) s.receiver_id = staged.receiver_id;
        if (!mode.is_null()) {
            for (auto& sender : model_.senders) {
                if (sender.id != s.id) continue;
                sender.master_enable = enable;
                sender.receiver_id = s.receiver_id;
            }
            staged_.erase(s.id);
            when = activated_[s.id] = version();
            dirty_ = true;  // the subscription goes to the registry now
        }
    }
    if (!mode.is_null()) {
        cv_.notify_all();
        if (on_master) on_master(s.id, enable, req.client);
    }
    res.set_text(sender_params(m, s, enable, s.receiver_id, mode, when).dump());
}

}  // namespace mtp
