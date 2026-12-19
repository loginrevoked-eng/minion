#ifndef CLIENT_HTTPCL_HPP
#define CLIENT_HTTPCL_HPP

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "store.hpp"

namespace Node::Network {

enum class HttpError
{
    MissingExtDir,
    InvalidUrl,
    RequestFailed,
    BadStatus,
    FileWriteFailed
};

class HttpClient
{
public:
    static std::expected<std::filesystem::path, HttpError> DownloadExtension(std::string_view name, std::string_view url, Node::Settings::KvStore& store);
};

} 

#endif 
