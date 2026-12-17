#include "config.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace x::Server {

void DictValue::SetByDottedPath(std::string_view path, std::string value) {
  DictValue* current = this;

  while (!path.empty()) {
    const size_t dot = path.find('.');
    if (dot == std::string_view::npos) {
      Node& node = current->storage_[std::string(path)];
      node.dict.reset();
      node.leaf = std::move(value);
      return;
    }

    std::string_view segment = path.substr(0, dot);
    path.remove_prefix(dot + 1);

    Node& node = current->storage_[std::string(segment)];
    node.leaf.reset();
    if (!node.dict) {
      node.dict = std::make_unique<DictValue>();
    }
    current = node.dict.get();
  }
}

const std::string* DictValue::FindStringByDottedPath(
    std::string_view path) const {
  const DictValue* current = this;

  while (!path.empty()) {
    const size_t dot = path.find('.');
    if (dot == std::string_view::npos) {
      auto it = current->storage_.find(path);
      if (it != current->storage_.end() && it->second.leaf.has_value()) {
        return &(*it->second.leaf);
      }
      return nullptr;
    }

    std::string_view segment = path.substr(0, dot);
    path.remove_prefix(dot + 1);

    auto it = current->storage_.find(segment);
    if (it == current->storage_.end() || !it->second.dict) {
      return nullptr;
    }
    current = it->second.dict.get();
  }

  return nullptr;
}

const DictValue* DictValue::FindDictByDottedPath(std::string_view path) const {
  if (path.empty()) {
    return this;
  }

  const DictValue* current = this;
  while (!path.empty()) {
    const size_t dot = path.find('.');
    std::string_view segment =
        (dot == std::string_view::npos) ? path : path.substr(0, dot);

    auto it = current->storage_.find(segment);
    if (it == current->storage_.end() || !it->second.dict) {
      return nullptr;
    }
    current = it->second.dict.get();

    if (dot == std::string_view::npos) {
      break;
    }
    path.remove_prefix(dot + 1);
  }

  return current;
}

bool DictValue::RemoveByDottedPath(std::string_view path) {
  const size_t dot = path.find('.');
  if (dot == std::string_view::npos) {
    auto it = storage_.find(path);
    if (it == storage_.end()) {
      return false;
    }
    storage_.erase(it);
    return true;
  }

  std::string_view segment = path.substr(0, dot);
  auto it = storage_.find(segment);
  if (it == storage_.end() || !it->second.dict) {
    return false;
  }

  bool removed = it->second.dict->RemoveByDottedPath(path.substr(dot + 1));
  if (removed && it->second.dict->empty()) {
    storage_.erase(it);
  }
  return removed;
}

std::string_view Config::Trim(std::string_view s) {
  while (!s.empty() &&
         std::isspace(static_cast<unsigned char>(s.front())) != 0) {
    s.remove_prefix(1);
  }
  while (!s.empty() &&
         std::isspace(static_cast<unsigned char>(s.back())) != 0) {
    s.remove_suffix(1);
  }
  return s;
}

std::string_view Config::StripQuotes(std::string_view s) {
  if (s.size() >= 2 &&
      ((s.front() == '"' && s.back() == '"') ||
       (s.front() == '\'' && s.back() == '\''))) {
    return s.substr(1, s.size() - 2);
  }
  return s;
}

bool Config::ParseIni(std::string_view path) {
  std::ifstream file{std::string(path)};
  if (!file.is_open()) {
    return false;
  }

  std::string current_section;
  std::string raw_line;

  while (std::getline(file, raw_line)) {
    std::string_view line = raw_line;

    const size_t comment_pos = line.find_first_of(";#");
    if (comment_pos != std::string_view::npos) {
      line = line.substr(0, comment_pos);
    }

    line = Trim(line);
    if (line.empty()) {
      continue;
    }

    if (line.front() == '[' && line.back() == ']') {
      std::string_view section = Trim(line.substr(1, line.size() - 2));
      current_section.assign(section.data(), section.size());
      continue;
    }

    const size_t eq_pos = line.find('=');
    if (eq_pos != std::string_view::npos) {
      std::string_view key = Trim(line.substr(0, eq_pos));
      std::string_view val = StripQuotes(Trim(line.substr(eq_pos + 1)));

      std::string full_path;
      if (current_section.empty()) {
        full_path.assign(key.data(), key.size());
      } else {
        full_path.reserve(current_section.size() + 1 + key.size());
        full_path.append(current_section);
        full_path.push_back('.');
        full_path.append(key);
      }

      root_.SetByDottedPath(full_path, std::string(val));
    }
  }

  return true;
}

void Config::ParseCmdline(int argc, char** argv) {
  if (!argv) {
    return;
  }

  for (int i = 1; i < argc; ++i) {
    if (!argv[i]) {
      continue;
    }

    std::string_view arg(argv[i]);

    if (arg == "--") {
      break;
    }

    if (!arg.starts_with("--") || arg.size() <= 2) {
      continue;
    }
    arg.remove_prefix(2);

    const size_t eq_pos = arg.find('=');
    if (eq_pos != std::string_view::npos) {
      std::string_view path = Trim(arg.substr(0, eq_pos));
      std::string_view val = StripQuotes(Trim(arg.substr(eq_pos + 1)));
      if (!path.empty()) {
        root_.SetByDottedPath(path, std::string(val));
      }
    } else {
      std::string_view path = Trim(arg);
      if (!path.empty()) {
        root_.SetByDottedPath(path, "true");
      }
    }
  }
}

std::optional<std::string> Config::GetString(std::string_view path) const {
  const std::string* val = root_.FindStringByDottedPath(path);
  if (!val) {
    return std::nullopt;
  }
  return *val;
}

std::optional<double> Config::GetDouble(std::string_view path) const {
  const std::string* raw = root_.FindStringByDottedPath(path);
  if (!raw || raw->empty()) {
    return std::nullopt;
  }

  double val = 0.0;
  const char* begin = raw->data();
  const char* end = begin + raw->size();
  auto [ptr, ec] = std::from_chars(begin, end, val);

  if (ec == std::errc() && ptr == end) {
    return val;
  }
  return std::nullopt;
}

std::optional<bool> Config::GetBoolean(std::string_view path) const {
  const std::string* raw = root_.FindStringByDottedPath(path);
  if (!raw) {
    return std::nullopt;
  }

  std::string lower = *raw;
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });

  if (lower == "true" || lower == "yes" || lower == "on" || lower == "1") {
    return true;
  }
  if (lower == "false" || lower == "no" || lower == "off" || lower == "0") {
    return false;
  }
  return std::nullopt;
}

const DictValue* Config::GetDict(std::string_view path) const {
  return root_.FindDictByDottedPath(path);
}

bool Config::HasPrefPath(std::string_view path) const {
  return root_.FindStringByDottedPath(path) != nullptr ||
         root_.FindDictByDottedPath(path) != nullptr;
}

std::optional<Config> Config::Load(std::string_view conf_path, int argc,
                                   char** argv) {
  Config cfg;
  if (!cfg.ParseIni(conf_path)) {
    return std::nullopt;
  }

  cfg.ParseCmdline(argc, argv);
  return cfg;
}

}
