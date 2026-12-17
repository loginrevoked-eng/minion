#ifndef X_SERVER_CONFIG_H_
#define X_SERVER_CONFIG_H_

#include <charconv>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace x::Server {

class DictValue {
 public:
  struct Node {
    std::optional<std::string> leaf;
    std::unique_ptr<DictValue> dict;
  };

  void SetByDottedPath(std::string_view path, std::string value);

  const std::string* FindStringByDottedPath(std::string_view path) const;
  const DictValue* FindDictByDottedPath(std::string_view path) const;
  bool RemoveByDottedPath(std::string_view path);

  bool empty() const { return storage_.empty(); }

 private:
  std::map<std::string, Node, std::less<>> storage_;
};

class Config {
 public:
  static std::optional<Config> Load(std::string_view conf_path, int argc,
                                    char** argv);

  std::optional<std::string> GetString(std::string_view path) const;

  template <typename T = int64_t>
  std::optional<T> GetInteger(std::string_view path) const {
    static_assert(std::is_integral_v<T> && !std::is_same_v<T, bool>,
                  "T must be an integral type");
    const std::string* raw = root_.FindStringByDottedPath(path);
    if (!raw || raw->empty()) {
      return std::nullopt;
    }

    T val{};
    const char* begin = raw->data();
    const char* end = begin + raw->size();
    auto [ptr, ec] = std::from_chars(begin, end, val, 10);

    if (ec == std::errc() && ptr == end) {
      return val;
    }
    return std::nullopt;
  }

  std::optional<int> GetInt(std::string_view path) const {
    return GetInteger<int>(path);
  }
  std::optional<unsigned int> GetUInt(std::string_view path) const {
    return GetInteger<unsigned int>(path);
  }
  std::optional<int32_t> GetInt32(std::string_view path) const {
    return GetInteger<int32_t>(path);
  }
  std::optional<uint32_t> GetUInt32(std::string_view path) const {
    return GetInteger<uint32_t>(path);
  }
  std::optional<int64_t> GetInt64(std::string_view path) const {
    return GetInteger<int64_t>(path);
  }
  std::optional<uint64_t> GetUInt64(std::string_view path) const {
    return GetInteger<uint64_t>(path);
  }
  std::optional<uint16_t> GetUInt16(std::string_view path) const {
    return GetInteger<uint16_t>(path);
  }

  std::optional<double> GetDouble(std::string_view path) const;
  std::optional<bool> GetBoolean(std::string_view path) const;

  const DictValue* GetDict(std::string_view path) const;

  bool HasPrefPath(std::string_view path) const;

 private:
  static std::string_view Trim(std::string_view s);
  static std::string_view StripQuotes(std::string_view s);

  bool ParseIni(std::string_view path);
  void ParseCmdline(int argc, char** argv);

  DictValue root_;
};

}

#endif
