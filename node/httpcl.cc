#include "httpcl.hpp"

#include <fstream>
#include <system_error>

#include <cpr/cpr.h>
#include "logger.hpp"

namespace Node::Network {

namespace {

using Log = Node::Logging::Logger;

struct ParsedUrl
{
    std::string base;
    std::string path;
};

std::expected<ParsedUrl, HttpError> SplitUrl(std::string_view url)
{
    const auto scheme_pos = url.find("://");
    if (scheme_pos == std::string_view::npos)
    {
        return std::unexpected(HttpError::InvalidUrl);
    }

    const auto host_start = scheme_pos + 3;
    const auto path_pos = url.find('/', host_start);

    if (path_pos == std::string_view::npos)
    {
        return ParsedUrl{
            .base = std::string(url),
            .path = "/"
        };
    }

    return ParsedUrl{
        .base = std::string(url.substr(0, path_pos)),
        .path = std::string(url.substr(path_pos))
    };
}

} 

std::expected<std::filesystem::path, HttpError> HttpClient::DownloadExtension(std::string_view name, std::string_view url, Node::Settings::KvStore& store)
{
    const std::filesystem::path safe_name{std::string(name)};
    if (name.empty() || safe_name.filename() != safe_name || safe_name.has_parent_path() || safe_name.has_extension())
    {
        Log::Error("HttpClient: invalid extension name '{}'", name);
        return std::unexpected(HttpError::InvalidUrl);
    }

    auto ext_dir = store.GetString("extensions.dir");
    if (!ext_dir || ext_dir->value.empty())
    {
        Log::Error("HttpClient: 'extensions.dir' not found in store");
        return std::unexpected(HttpError::MissingExtDir);
    }

    auto parsed = SplitUrl(url);
    if (!parsed)
    {
        Log::Error("HttpClient: invalid extension URL '{}'", url);
        return std::unexpected(parsed.error());
    }

    std::filesystem::path out_dir(ext_dir->value);

    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    if (ec)
    {
        Log::Error("HttpClient: failed to create directory '{}': {}", out_dir.string(), ec.message());
        return std::unexpected(HttpError::FileWriteFailed);
    }

    std::filesystem::path out_path = out_dir / (std::string(name) + ".dll");
    std::ofstream out_file(out_path, std::ios::binary | std::ios::trunc);
    if (!out_file)
    {
        Log::Error("HttpClient: failed to open '{}' for writing", out_path.string());
        return std::unexpected(HttpError::FileWriteFailed);
    }

    bool write_ok = true;
    cpr::Session session;
    session.SetUrl(cpr::Url(parsed->base + parsed->path));
    session.SetOption(cpr::Redirect{true});
    session.SetOption(cpr::ConnectTimeout{10000});
    session.SetOption(cpr::Timeout{30000});
    session.SetWriteCallback(cpr::WriteCallback([&](std::string_view data, intptr_t) {
        out_file.write(data.data(), static_cast<std::streamsize>(data.size()));
        if (!out_file)
        {
            write_ok = false;
            return false;
        }
        return true;
    }));
    auto res = session.Get();

    out_file.close();

    if (res.error)
    {
        std::filesystem::remove(out_path, ec);
        Log::Error("HttpClient: GET '{}' failed ({})", url, std::to_string(std::to_underlying(res.error.code)));
        return std::unexpected(HttpError::RequestFailed);
    }

    if (!write_ok)
    {
        std::filesystem::remove(out_path, ec);
        Log::Error("HttpClient: stream write failed for '{}'", out_path.string());
        return std::unexpected(HttpError::FileWriteFailed);
    }

    if (res.status_code != 200)
    {
        std::filesystem::remove(out_path, ec);
        Log::Error("HttpClient: HTTP {} downloading '{}'", res.status_code, url);
        return std::unexpected(HttpError::BadStatus);
    }

    Log::Info("HttpClient: saved extension '{}' to '{}'", name, out_path.string());
    return out_path;
}

} 
