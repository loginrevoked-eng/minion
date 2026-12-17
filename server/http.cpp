#include "http.hpp"

#include <array>
#include <cstdio>
#include <nlohmann/json.hpp>

namespace fleet::jobs::Master {

namespace {

std::string base64_decode(const std::string& in) {
    static constexpr std::array<int, 256> kTable = []() {
        std::array<int, 256> t{};
        t.fill(-1);
        const char* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) {
            t[static_cast<unsigned char>(chars[i])] = i;
        }
        return t;
    }();

    std::string out;
    int val = 0;
    int valb = -8;
    for (unsigned char c : in) {
        if (kTable[c] == -1) break;
        val = (val << 6) + kTable[c];
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<char>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

fleet::proto::Task parse_task_json(const nlohmann::json& j) {
    fleet::proto::Task task;
    task.plugin = j.value("plugin", "");
    task.url    = j.value("url", "");
    task.entry  = j.value("entry", "");

    if (j.contains("args") && j["args"].is_array()) {
        for (const auto& item : j["args"]) {
            if (item.is_string()) {
                task.args.push_back(item.get<std::string>());
            }
        }
    }

    if (j.contains("props") && j["props"].is_array()) {
        for (const auto& item : j["props"]) {
            if (item.is_object() && item.contains("key") && item.contains("value") &&
                item["key"].is_string() && item["value"].is_string()) {
                task.props.push_back(fleet::proto::KeyValue{
                    item["key"].get<std::string>(),
                    item["value"].get<std::string>()
                });
            }
        }
    }

    return task;
}

nlohmann::json task_to_json(const fleet::proto::Task& task) {
    nlohmann::json args_j = nlohmann::json::array();
    for (const auto& a : task.args) {
        args_j.push_back(a);
    }

    nlohmann::json props_j = nlohmann::json::array();
    for (const auto& kv : task.props) {
        props_j.push_back({{"key", kv.key}, {"value", kv.value}});
    }

    return {
        {"plugin", task.plugin},
        {"url",    task.url},
        {"entry",  task.entry},
        {"args",   args_j},
        {"props",  props_j}
    };
}

nlohmann::json job_row_to_json(const fleet::jobs::db::JobRow& row) {
    return {
        {"id",            row.id},
        {"creation_date", row.creation_date},
        {"task",          task_to_json(row.task)}
    };
}

void set_json_error(httplib::Response& res, int status, const std::string& msg) {
    res.status = status;
    nlohmann::json err = {{"error", msg}};
    res.set_content(err.dump(), "application/json");
}

} // namespace

HttpAdmin::HttpAdmin(JobLord& lord,
                     Registry& registry,
                     CredStore& creds,
                     std::string ui_dir)
    : lord_(lord),
      registry_(registry),
      creds_(creds),
      ui_dir_(std::move(ui_dir)) {
    setup_routes();
}

HttpAdmin::~HttpAdmin() {
    stop();
    join();
}

bool HttpAdmin::add_static_dir(const std::string& mount_point, const std::string& dir) {
    return svr_.set_mount_point(mount_point, dir);
}

bool HttpAdmin::check_basic_auth(const httplib::Request& req) {
    if (!req.has_header("Authorization")) {
        return false;
    }

    std::string auth = req.get_header_value("Authorization");
    if (auth.rfind("Basic ", 0) != 0) {
        return false;
    }

    std::string decoded = base64_decode(auth.substr(6));
    auto sep = decoded.find(':');
    if (sep == std::string::npos) {
        return false;
    }

    std::string user = decoded.substr(0, sep);
    std::string pass = decoded.substr(sep + 1);
    return creds_.verify_password(user, pass).has_value();
}

void HttpAdmin::setup_routes() {
    svr_.set_pre_routing_handler([this](const httplib::Request& req, httplib::Response& res) {
        if (!check_basic_auth(req)) {
            res.status = 401;
            res.set_header("WWW-Authenticate", R"(Basic realm="JobLord")");
            res.set_content("Unauthorized", "text/plain");
            return httplib::Server::HandlerResponse::Handled;
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });

    if (!ui_dir_.empty()) {
        if (!add_static_dir("/", ui_dir_)) {
            std::fprintf(stderr, "[http] Failed to mount static UI dir: %s\n", ui_dir_.c_str());
        }
    }

    svr_.Get("/api/jobs", [this](const httplib::Request& req, httplib::Response& res) {
        auto result = req.has_param("plugin")
            ? lord_.list_by_plugin(req.get_param_value("plugin"))
            : lord_.list_all();

        if (!result) {
            set_json_error(res, 500, JobLord::error_str(result.error()));
            return;
        }

        nlohmann::json arr = nlohmann::json::array();
        for (const auto& row : *result) {
            arr.push_back(job_row_to_json(row));
        }
        res.set_content(arr.dump(), "application/json");
    });

    svr_.Get(R"(/api/jobs/(\d+))", [this](const httplib::Request& req, httplib::Response& res) {
        int64_t id = std::stoll(req.matches[1]);
        auto result = lord_.inspect(id);
        if (!result) {
            int code = (result.error() == LordError::NotFound) ? 404 : 500;
            set_json_error(res, code, JobLord::error_str(result.error()));
            return;
        }
        res.set_content(job_row_to_json(*result).dump(), "application/json");
    });

    svr_.Post("/api/jobs", [this](const httplib::Request& req, httplib::Response& res) {
        nlohmann::json body = nlohmann::json::parse(req.body, nullptr, false);
        if (body.is_discarded() || !body.is_object()) {
            set_json_error(res, 400, "InvalidJSON");
            return;
        }

        fleet::proto::Task task = parse_task_json(body);
        uint64_t creation_date = body.value("creation_date", uint64_t{0});

        auto inserted = lord_.decree(task, creation_date);
        if (!inserted) {
            int code = (inserted.error() == LordError::InvalidTask) ? 400 : 500;
            set_json_error(res, code, JobLord::error_str(inserted.error()));
            return;
        }

        res.status = 201;
        nlohmann::json out = {{"id", *inserted}, {"status", "decreed"}};
        res.set_content(out.dump(), "application/json");
    });
    svr_.Put(R"(/api/jobs/(\d+))", [this](const httplib::Request& req, httplib::Response& res) {
        int64_t id = std::stoll(req.matches[1]);
        nlohmann::json body = nlohmann::json::parse(req.body, nullptr, false);
        if (body.is_discarded() || !body.is_object()) {
            set_json_error(res, 400, "InvalidJSON");
            return;
        }

        fleet::proto::Task task = parse_task_json(body);
        auto updated = lord_.amend(id, task);
        if (!updated) {
            int code = 500;
            if (updated.error() == LordError::InvalidTask) code = 400;
            else if (updated.error() == LordError::NotFound) code = 404;
            set_json_error(res, code, JobLord::error_str(updated.error()));
            return;
        }

        nlohmann::json out = {{"id", id}, {"status", "amended"}};
        res.set_content(out.dump(), "application/json");
    });

    svr_.Delete(R"(/api/jobs/(\d+))", [this](const httplib::Request& req, httplib::Response& res) {
        int64_t id = std::stoll(req.matches[1]);
        auto revoked = lord_.revoke(id);
        if (!revoked) {
            int code = (revoked.error() == LordError::NotFound) ? 404 : 500;
            set_json_error(res, code, JobLord::error_str(revoked.error()));
            return;
        }

        nlohmann::json out = {{"id", id}, {"status", "revoked"}};
        res.set_content(out.dump(), "application/json");
    });

    svr_.Delete("/api/jobs", [this](const httplib::Request& req, httplib::Response& res) {
        auto result = req.has_param("plugin")
            ? lord_.revoke_by_plugin(req.get_param_value("plugin"))
            : lord_.nuke();

        if (!result) {
            set_json_error(res, 500, JobLord::error_str(result.error()));
            return;
        }

        nlohmann::json out = {{"deleted", *result}};
        res.set_content(out.dump(), "application/json");
    });

    svr_.Get("/api/nodes", [this](const httplib::Request& req, httplib::Response& res) {
        auto result = req.has_param("active_sec")
            ? registry_.list_active(static_cast<uint32_t>(std::stoul(req.get_param_value("active_sec"))))
            : registry_.list_all();

        if (!result) {
            set_json_error(res, 500, Registry::error_str(result.error()));
            return;
        }

        nlohmann::json arr = nlohmann::json::array();
        for (const auto& node : *result) {
            nlohmann::json props_j = nlohmann::json::array();
            for (const auto& kv : node.props) {
                props_j.push_back({{"key", kv.key}, {"value", kv.value}});
            }
            arr.push_back({
                {"nodefp",        node.nodefp},
                {"registered_at", node.registered_at},
                {"last_seen",     node.last_seen},
                {"props",         props_j}
            });
        }
        res.set_content(arr.dump(), "application/json");
    });

    svr_.Delete(R"(/api/nodes/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        std::string nodefp = req.matches[1];
        auto removed = registry_.remove(nodefp);
        if (!removed) {
            int code = (removed.error() == RegistryError::NotFound) ? 404 : 500;
            set_json_error(res, code, Registry::error_str(removed.error()));
            return;
        }

        nlohmann::json out = {{"nodefp", nodefp}, {"status", "removed"}};
        res.set_content(out.dump(), "application/json");
    });
}

bool HttpAdmin::start(const std::string& bind_ip, uint16_t port) {
    if (running_.exchange(true)) {
        return true;
    }

    if (!svr_.bind_to_port(bind_ip, port)) {
        running_.store(false);
        return false;
    }

    thread_ = std::thread([this]() {
        svr_.listen_after_bind();
        running_.store(false);
    });

    return true;
}

void HttpAdmin::stop() {
    if (running_.load()) {
        svr_.stop();
    }
}

void HttpAdmin::join() {
    if (thread_.joinable()) {
        thread_.join();
    }
}

} // namespace fleet::jobs::Master
