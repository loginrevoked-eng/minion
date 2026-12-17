#include "proto.hpp"

#include <cstring>

namespace fleet::proto {

namespace {

DecodeResult<nlohmann::json> parse_object(std::string_view line) {
    nlohmann::json j = nlohmann::json::parse(line, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        return std::unexpected(ParseError::InvalidJson);
    }
    return j;
}

DecodeResult<std::string> get_string(const nlohmann::json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) {
        return std::unexpected(ParseError::MissingField);
    }
    if (!it->is_string()) {
        return std::unexpected(ParseError::TypeMismatch);
    }
    return it->get<std::string>();
}

nlohmann::json kv_list_to_json(const std::vector<KeyValue>& items) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& kv : items) {
        arr.push_back({{"key", kv.key}, {"value", kv.value}});
    }
    return arr;
}

DecodeResult<std::vector<KeyValue>> parse_kv_list(const nlohmann::json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) {
        return std::vector<KeyValue>{};
    }
    if (!it->is_array()) {
        return std::unexpected(ParseError::TypeMismatch);
    }

    std::vector<KeyValue> out;
    for (const auto& elem : *it) {
        if (!elem.is_object()) {
            return std::unexpected(ParseError::TypeMismatch);
        }
        auto k = get_string(elem, "key");
        if (!k) return std::unexpected(k.error());

        auto v = get_string(elem, "value");
        if (!v) return std::unexpected(v.error());

        out.push_back(KeyValue{*k, *v});
    }
    return out;
}

gcont_t json_to_gcont(const nlohmann::json& val) {
    if (val.is_boolean()) {
        return gcont_from_u8(val.get<bool>() ? 1 : 0);
    }
    if (val.is_number_unsigned()) {
        return gcont_from_u64(val.get<uint64_t>());
    }
    if (val.is_number_integer()) {
        return gcont_from_ll(val.get<long long>());
    }
    if (val.is_string()) {
        std::string s = val.get<std::string>();
        char* dup = new char[s.size() + 1];
        std::memcpy(dup, s.c_str(), s.size() + 1);
        return gcont_from_pchar(dup);
    }
    return gcont_from_pvoid(nullptr);
}

} // namespace

// --- Task -------------------------------------------------------------------

nlohmann::json Task::to_json() const {
    return nlohmann::json{
        {"type", "task"},
        {"plugin", plugin},
        {"url", url},
        {"entry", entry},
        {"args", args},
        {"props", kv_list_to_json(props)}
    };
}

std::string Task::encode() const {
    return to_json().dump();
}

DecodeResult<Task> Task::from_json(const nlohmann::json& j) {
    auto plugin_res = get_string(j, "plugin");
    if (!plugin_res) return std::unexpected(plugin_res.error());

    auto url_res = get_string(j, "url");
    if (!url_res) return std::unexpected(url_res.error());

    auto entry_res = get_string(j, "entry");
    if (!entry_res) return std::unexpected(entry_res.error());

    std::vector<std::string> args_vec;
    auto it = j.find("args");
    if (it != j.end() && !it->is_null()) {
        if (!it->is_array()) return std::unexpected(ParseError::TypeMismatch);
        for (const auto& item : *it) {
            if (!item.is_string()) return std::unexpected(ParseError::TypeMismatch);
            args_vec.push_back(item.get<std::string>());
        }
    }

    auto props_res = parse_kv_list(j, "props");
    if (!props_res) return std::unexpected(props_res.error());

    return Task{*plugin_res, *url_res, *entry_res, args_vec, *props_res};
}

DecodeResult<Task> Task::decode(std::string_view line) {
    auto j = parse_object(line);
    if (!j) return std::unexpected(j.error());
    return from_json(*j);
}

// --- Poll -------------------------------------------------------------------

nlohmann::json Poll::to_json() const {
    return nlohmann::json{
        {"type", "poll"},
        {"nodefp", nodefp},
        {"props", kv_list_to_json(props)}
    };
}

std::string Poll::encode() const {
    return to_json().dump();
}

DecodeResult<Poll> Poll::from_json(const nlohmann::json& j) {
    auto nodefp_res = get_string(j, "nodefp");
    if (!nodefp_res) return std::unexpected(nodefp_res.error());

    auto props_res = parse_kv_list(j, "props");
    if (!props_res) return std::unexpected(props_res.error());

    return Poll{*nodefp_res, *props_res};
}

DecodeResult<Poll> Poll::decode(std::string_view line) {
    auto j = parse_object(line);
    if (!j) return std::unexpected(j.error());
    return from_json(*j);
}

// --- PollReply --------------------------------------------------------------

nlohmann::json PollReply::to_json() const {
    nlohmann::json j{
        {"type", "poll_reply"},
        {"message", message},
        {"props", kv_list_to_json(props)}
    };
    j["task"] = task ? task->to_json() : nlohmann::json(nullptr);
    return j;
}

std::string PollReply::encode() const {
    return to_json().dump();
}

DecodeResult<PollReply> PollReply::from_json(const nlohmann::json& j) {
    std::string msg_str;
    auto msg_it = j.find("message");
    if (msg_it != j.end() && !msg_it->is_null()) {
        if (!msg_it->is_string()) return std::unexpected(ParseError::TypeMismatch);
        msg_str = msg_it->get<std::string>();
    }

    std::optional<Task> task_opt;
    auto task_it = j.find("task");
    if (task_it != j.end() && !task_it->is_null()) {
        if (!task_it->is_object()) return std::unexpected(ParseError::TypeMismatch);
        auto t = Task::from_json(*task_it);
        if (!t) return std::unexpected(t.error());
        task_opt = *t;
    }

    auto props_res = parse_kv_list(j, "props");
    if (!props_res) return std::unexpected(props_res.error());

    return PollReply{task_opt, msg_str, *props_res};
}

DecodeResult<PollReply> PollReply::decode(std::string_view line) {
    auto j = parse_object(line);
    if (!j) return std::unexpected(j.error());
    return from_json(*j);
}


// --- Register ---------------------------------------------------------------

nlohmann::json Register::to_json() const {
    return nlohmann::json{
        {"type", "register"},
        {"nodefp", nodefp},
        {"props", kv_list_to_json(props)}
    };
}

std::string Register::encode() const {
    return to_json().dump();
}

DecodeResult<Register> Register::from_json(const nlohmann::json& j) {
    auto nodefp_res = get_string(j, "nodefp");
    if (!nodefp_res) return std::unexpected(nodefp_res.error());

    auto props_res = parse_kv_list(j, "props");
    if (!props_res) return std::unexpected(props_res.error());

    return Register{*nodefp_res, *props_res};
}

DecodeResult<Register> Register::decode(std::string_view line) {
    auto j = parse_object(line);
    if (!j) return std::unexpected(j.error());
    return from_json(*j);
}

// --- RegisterReply ----------------------------------------------------------

nlohmann::json RegisterReply::to_json() const {
    return nlohmann::json{
        {"type", "register_reply"},
        {"props", kv_list_to_json(props)}
    };
}

std::string RegisterReply::encode() const {
    return to_json().dump();
}

DecodeResult<RegisterReply> RegisterReply::from_json(const nlohmann::json& j) {
    auto props_res = parse_kv_list(j, "props");
    if (!props_res) return std::unexpected(props_res.error());

    return RegisterReply{*props_res};
}

DecodeResult<RegisterReply> RegisterReply::decode(std::string_view line) {
    auto j = parse_object(line);
    if (!j) return std::unexpected(j.error());
    return from_json(*j);
}

// --- PingPong ---------------------------------------------------------------

PingPong::PingPong(fleet::pp::MessageType kind, const fleet::pp::NodeState& state)
    : inner(kind, state) {}

PingPong::PingPong(const fleet::pp::PingPong& pp)
    : inner(pp) {}

nlohmann::json PingPong::to_json() const {
    return inner.tojson();
}

std::string PingPong::encode() const {
    return inner.dumpjs();
}

DecodeResult<PingPong> PingPong::from_json(const nlohmann::json& j) {
    auto type_res = get_string(j, "type");
    if (!type_res) return std::unexpected(type_res.error());

    fleet::pp::MessageType kind;
    if (*type_res == "ping") {
        kind = fleet::pp::MSG_PING;
    } else if (*type_res == "pong") {
        kind = fleet::pp::MSG_PONG;
    } else {
        return std::unexpected(ParseError::UnknownType);
    }

    auto state_it = j.find("state");
    if (state_it == j.end() || !state_it->is_object()) {
        return std::unexpected(ParseError::MissingField);
    }

    auto ts_it = state_it->find("ts");
    if (ts_it == state_it->end() || !ts_it->is_number_unsigned()) {
        return std::unexpected(ParseError::MissingField);
    }

    fleet::pp::NodeState ns;
    ns.ts = ts_it->get<uint64_t>();

    auto stats_it = state_it->find("stats");
    if (stats_it != state_it->end() && !stats_it->is_null()) {
        if (!stats_it->is_object()) {
            return std::unexpected(ParseError::TypeMismatch);
        }
        for (const auto& [k, v] : stats_it->items()) {
            fleet::pp::Stat st;
            st.name = k;
            st.value = json_to_gcont(v);
            st.getter = nullptr;
            ns.stats.push_back(st);
        }
    }

    return PingPong(kind, ns);
}

DecodeResult<PingPong> PingPong::decode(std::string_view line) {
    auto j = parse_object(line);
    if (!j) return std::unexpected(j.error());
    return from_json(*j);
}

// --- ProtoParser ------------------------------------------------------------

std::string ProtoParser::error_str(ParseError err) {
    switch (err) {
        case ParseError::InvalidJson:  return "InvalidJson";
        case ParseError::UnknownType:  return "UnknownType";
        case ParseError::MissingField: return "MissingField";
        case ParseError::TypeMismatch: return "TypeMismatch";
    }
    return "Unknown";
}

std::string_view ProtoParser::type_name(const Message& msg) {
    if (std::holds_alternative<Task>(msg))          return "task";
    if (std::holds_alternative<Poll>(msg))          return "poll";
    if (std::holds_alternative<PollReply>(msg))     return "poll_reply";
    if (std::holds_alternative<Register>(msg))      return "register";
    if (std::holds_alternative<RegisterReply>(msg)) return "register_reply";

    if (const auto* pp = std::get_if<PingPong>(&msg)) {
        return (pp->inner.kind == fleet::pp::MSG_PING) ? "ping" : "pong";
    }
    return "unknown";
}

std::string ProtoParser::encode(const Message& msg) {
    if (const auto* pp = std::get_if<PingPong>(&msg))      return pp->encode();
    if (const auto* t  = std::get_if<Task>(&msg))          return t->encode();
    if (const auto* p  = std::get_if<Poll>(&msg))          return p->encode();
    if (const auto* pr = std::get_if<PollReply>(&msg))     return pr->encode();
    if (const auto* r  = std::get_if<Register>(&msg))      return r->encode();
    if (const auto* rr = std::get_if<RegisterReply>(&msg)) return rr->encode();
    return "";
}

DecodeResult<Message> ProtoParser::decode(std::string_view line) {
    auto j = parse_object(line);
    if (!j) return std::unexpected(j.error());

    auto type = get_string(*j, "type");
    if (!type) return std::unexpected(type.error());

    if (*type == "ping" || *type == "pong") {
        auto res = PingPong::from_json(*j);
        if (!res) return std::unexpected(res.error());
        return Message{*res};
    }
    if (*type == "task") {
        auto res = Task::from_json(*j);
        if (!res) return std::unexpected(res.error());
        return Message{*res};
    }
    if (*type == "poll") {
        auto res = Poll::from_json(*j);
        if (!res) return std::unexpected(res.error());
        return Message{*res};
    }
    if (*type == "poll_reply") {
        auto res = PollReply::from_json(*j);
        if (!res) return std::unexpected(res.error());
        return Message{*res};
    }
    if (*type == "register") {
        auto res = Register::from_json(*j);
        if (!res) return std::unexpected(res.error());
        return Message{*res};
    }
    if (*type == "register_reply") {
        auto res = RegisterReply::from_json(*j);
        if (!res) return std::unexpected(res.error());
        return Message{*res};
    }

    return std::unexpected(ParseError::UnknownType);
}

} // namespace fleet::proto
