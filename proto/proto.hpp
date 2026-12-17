#pragma once

#include "../pp/pp.hpp"
#include "../pp/json.hpp"

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace fleet::proto {

enum class ParseError {
    InvalidJson,
    UnknownType,
    MissingField,
    TypeMismatch,
};

template <typename T>
using DecodeResult = std::expected<T, ParseError>;

struct KeyValue {
    std::string key;
    std::string value;
};

class Task {
public:
    std::string plugin;
    std::string url;
    std::string entry;
    std::vector<std::string> args;
    std::vector<KeyValue> props;

    std::string encode() const;
    nlohmann::json to_json() const;
    static DecodeResult<Task> decode(std::string_view line);
    static DecodeResult<Task> from_json(const nlohmann::json& j);
};

class Poll {
public:
    std::string nodefp;
    std::vector<KeyValue> props;

    std::string encode() const;
    nlohmann::json to_json() const;
    static DecodeResult<Poll> decode(std::string_view line);
    static DecodeResult<Poll> from_json(const nlohmann::json& j);
};

class PollReply {
public:
    std::optional<Task> task;
    std::string message;
    std::vector<KeyValue> props;

    std::string encode() const;
    nlohmann::json to_json() const;
    static DecodeResult<PollReply> decode(std::string_view line);
    static DecodeResult<PollReply> from_json(const nlohmann::json& j);
};

class Register {
public:
    std::string nodefp;
    std::vector<KeyValue> props;

    std::string encode() const;
    nlohmann::json to_json() const;
    static DecodeResult<Register> decode(std::string_view line);
    static DecodeResult<Register> from_json(const nlohmann::json& j);
};

class RegisterReply {
public:
    std::vector<KeyValue> props;

    std::string encode() const;
    nlohmann::json to_json() const;
    static DecodeResult<RegisterReply> decode(std::string_view line);
    static DecodeResult<RegisterReply> from_json(const nlohmann::json& j);
};

class PingPong {
public:
    fleet::pp::PingPong inner;

    PingPong(fleet::pp::MessageType kind, const fleet::pp::NodeState& state);
    PingPong(const fleet::pp::PingPong& pp);

    std::string encode() const;
    nlohmann::json to_json() const;
    static DecodeResult<PingPong> decode(std::string_view line);
    static DecodeResult<PingPong> from_json(const nlohmann::json& j);
};

using Message = std::variant<
    Task,
    Poll,
    PollReply,
    PingPong,
    Register,
    RegisterReply
>;

class ProtoParser {
public:
    static DecodeResult<Message> decode(std::string_view line);
    static std::string encode(const Message& msg);
    static std::string_view type_name(const Message& msg);
    static std::string error_str(ParseError err);
};

} // namespace fleet::proto
