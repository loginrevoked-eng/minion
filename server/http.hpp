#ifndef FLEET_JOBS_MASTER_HTTP_HPP
#define FLEET_JOBS_MASTER_HTTP_HPP

#include "creds.hpp"
#include "../jobs/lord.hpp"
#include "../reg/reg.hpp"

#include <atomic>
#include <cstdint>
#include <httplib.h>
#include <string>
#include <thread>

namespace fleet::jobs::Master {

class HttpAdmin {
public:
    HttpAdmin(JobLord& lord,
              Registry& registry,
              CredStore& creds,
              std::string ui_dir = "./www");
    ~HttpAdmin();

    HttpAdmin(const HttpAdmin&) = delete;
    HttpAdmin& operator=(const HttpAdmin&) = delete;

    bool add_static_dir(const std::string& mount_point, const std::string& dir);

    bool start(const std::string& bind_ip, uint16_t port);
    void stop();
    void join();

private:
    bool check_basic_auth(const httplib::Request& req);
    void setup_routes();

    JobLord& lord_;
    Registry& registry_;
    CredStore& creds_;
    std::string ui_dir_;

    httplib::Server svr_;
    std::thread thread_;
    std::atomic<bool> running_{false};
};

} // namespace fleet::jobs::Master

#endif // FLEET_JOBS_MASTER_HTTP_HPP
