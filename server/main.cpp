#include "../jobs/assign.hpp"
#include "../jobs/creds.hpp"
#include "../jobs/db.hpp"
#include "../jobs/http.hpp"
#include "../jobs/lord.hpp"
#include "../jobs/reg.hpp"
#include "../proto/proto.hpp"
#include "config.h"
#include "logger.hpp"
#include "tcpsv.hpp"

#include <csignal>
#include <string>
#include <utility>

namespace
{

fleet::server::TcpServer* g_server = nullptr;

void OnSigint(int)
{
    if (g_server)
    {
        g_server->stop();
    }
}

class Session
{
public:
    Session(fleet::server::TcpConnection& conn, fleet::jobs::Master::Registry& registry, fleet::jobs::JobAssigner& assigner, const std::string& poll_interval_str)
        : conn_(conn),
          registry_(registry),
          assigner_(assigner),
          poll_interval_str_(poll_interval_str)
    {
    }

    void Run()
    {
        using fleet::Server::Logger;

        while (true)
        {
            auto line = conn_.read_line();
            if (!line)
            {
                Logger::Warn("[read err] %s (%s)", conn_.peer().to_string().c_str(), line.error().str());
                break;
            }

            auto decoded = fleet::proto::ProtoParser::decode(*line);
            if (!decoded)
            {
                Logger::Warn("[proto err] %s: %s", conn_.peer().to_string().c_str(), fleet::proto::ProtoParser::error_str(decoded.error()).c_str());
                continue;
            }

            if (auto* reg = std::get_if<fleet::proto::Register>(&*decoded))
            {
                if (!OnRegister(*reg))
                {
                    break;
                }
            }
            else if (auto* poll = std::get_if<fleet::proto::Poll>(&*decoded))
            {
                if (!OnPoll(*poll))
                {
                    break;
                }
            }
            else if (auto* ping = std::get_if<fleet::proto::PingPong>(&*decoded))
            {
                if (!OnPing(*ping))
                {
                    break;
                }
            }
        }
    }

private:
    bool OnRegister(const fleet::proto::Register& reg)
    {
        using fleet::Server::Logger;
        Logger::Info("[register] %s nodefp=%s (%zu props)", conn_.peer().to_string().c_str(), reg.nodefp.c_str(), reg.props.size());

        auto res = registry_.register_node(reg);
        if (!res)
        {
            Logger::Error("[register err] %s: %s", reg.nodefp.c_str(), fleet::jobs::Master::Registry::error_str(res.error()).c_str());
            return true;
        }

        nodefp_ = reg.nodefp;
        fleet::proto::RegisterReply reply = std::move(*res);
        reply.props.push_back({"poll_interval_ms", poll_interval_str_});

        if (auto sent = conn_.send_line(reply.encode()); !sent)
        {
            Logger::Warn("[send err] %s", sent.error().str());
            return false;
        }
        return true;
    }

    bool OnPoll(const fleet::proto::Poll& poll)
    {
        using fleet::Server::Logger;
        Logger::Debug("[poll] %s nodefp=%s (%zu props)", conn_.peer().to_string().c_str(), poll.nodefp.c_str(), poll.props.size());

        if (!poll.nodefp.empty())
        {
            nodefp_ = poll.nodefp;
            if (auto hb = registry_.heartbeat(poll.nodefp); !hb)
            {
                fleet::proto::Register auto_reg{poll.nodefp, poll.props};
                (void)registry_.register_node(auto_reg);
            }
        }

        std::string payload;
        if (auto assigned = assigner_.assign(poll))
        {
            payload = assigned->encode();
        }
        else
        {
            fleet::proto::PollReply reply;
            reply.message = fleet::jobs::JobAssigner::error_str(assigned.error());
            payload = reply.encode();
        }

        if (auto sent = conn_.send_line(payload); !sent)
        {
            Logger::Warn("[send err] %s", sent.error().str());
            return false;
        }
        return true;
    }

    bool OnPing(fleet::proto::PingPong& ping)
    {
        using fleet::Server::Logger;
        Logger::Debug("[ping] %s ts=%llu stats=%zu", conn_.peer().to_string().c_str(), static_cast<unsigned long long>(ping.inner.state.ts), ping.inner.state.stats.size());

        if (!nodefp_.empty())
        {
            (void)registry_.heartbeat(nodefp_);
        }

        ping.inner.kind = fleet::pp::MSG_PONG;
        if (auto sent = conn_.send_line(ping.encode()); !sent)
        {
            Logger::Warn("[send err] %s", sent.error().str());
            return false;
        }
        return true;
    }

    fleet::server::TcpConnection& conn_;
    fleet::jobs::Master::Registry& registry_;
    fleet::jobs::JobAssigner& assigner_;
    const std::string& poll_interval_str_;
    std::string nodefp_;
};
class ServerApp
{
public:
    explicit ServerApp(x::Server::Config cfg)
        : cfg_(std::move(cfg)),
          poll_interval_str_(*cfg_.GetString("Jobs.poll_interval_ms")),
          db_(*cfg_.GetString("Database.Sqlite.path")),
          reg_store_(db_),
          registry_(reg_store_),
          assigner_(db_, *cfg_.GetUInt32("Jobs.poll_interval_ms"), *cfg_.GetUInt32("Jobs.expiry_sec")),
          lord_(db_, &assigner_),
          creds_(*cfg_.GetString("Auth.cred_path")),
          http_admin_(lord_, registry_, creds_, *cfg_.GetString("Web.www_dir")),
          tcp_server_({*cfg_.GetString("Server.bind_ip"), *cfg_.GetUInt16("Server.tcp_port")})
    {
    }

    ~ServerApp()
    {
        g_server = nullptr;
        http_admin_.stop();
        http_admin_.join();
        creds_.stop_watch();
        assigner_.stop();
        assigner_.join();
        db_.close();
    }

    static void InitLogger(const x::Server::Config& cfg)
    {
        if (auto lvl = cfg.GetString("Log.level"))
        {
            fleet::Server::Logger::SetLevel(*lvl);
        }
        if (auto file = cfg.GetString("Log.file"))
        {
            fleet::Server::Logger::SetFile(*file);
        }
    }

    bool InitDatabase()
    {
        using fleet::Server::Logger;

        if (auto res = db_.open(); !res)
        {
            Logger::Error("DB open failed: %s", fleet::jobs::db::SQLite::error_str(res.error()).c_str());
            return false;
        }
        if (auto res = db_.init_schema(); !res)
        {
            Logger::Error("DB init failed: %s", fleet::jobs::db::SQLite::error_str(res.error()).c_str());
            return false;
        }
        return true;
    }

    void StartAssigner()
    {
        assigner_.start();
    }

    bool InitCredStore()
    {
        using fleet::Server::Logger;

        if (auto res = creds_.load(); !res)
        {
            Logger::Info("[creds] %s not found, bootstrapping default admin user", cfg_.GetString("Auth.cred_path")->c_str());
            if (auto add_res = creds_.add_user("admin", "changeme"); !add_res)
            {
                Logger::Error("Failed to bootstrap creds: %s", fleet::jobs::Master::CredStore::error_str(add_res.error()).c_str());
                return false;
            }
        }

        creds_.set_on_reload([path = *cfg_.GetString("Auth.cred_path")](bool ok)
        {
            Logger::Info("[creds] live reload of %s %s", path.c_str(), ok ? "succeeded" : "failed");
        });
        if (auto wres = creds_.start_watch(); !wres)
        {
            Logger::Warn("[creds] warning: live watch failed (%s)", fleet::jobs::Master::CredStore::error_str(wres.error()).c_str());
        }
        return true;
    }

    bool StartHttpAdmin()
    {
        using fleet::Server::Logger;

        if (!http_admin_.start(*cfg_.GetString("Server.bind_ip"), *cfg_.GetUInt16("Server.http_port")))
        {
            Logger::Error("HTTP Admin failed to bind on %s:%u", cfg_.GetString("Server.bind_ip")->c_str(), *cfg_.GetUInt16("Server.http_port"));
            return false;
        }
        Logger::Info("[http] Admin dashboard listening on http://%s:%u/", cfg_.GetString("Server.bind_ip")->c_str(), *cfg_.GetUInt16("Server.http_port"));
        return true;
    }

    int StartProtoServer()
    {
        using fleet::Server::Logger;

        tcp_server_.set_on_sock_create([](fleet::server::TcpServer& srv)
        {
            Logger::Info("[socket] Created fd=%d", srv.sock_fd());
        });

        tcp_server_.set_on_bind([](fleet::server::TcpServer&, const fleet::server::Address& addr)
        {
            Logger::Info("[bind] Listening on %s", addr.to_string().c_str());
        });

        tcp_server_.set_on_disconnect([](fleet::server::TcpServer& srv, const fleet::server::Address& peer)
        {
            Logger::Info("[disconnect] %s (active: %zu)", peer.to_string().c_str(), srv.active_clients());
        });

        tcp_server_.set_on_close([](fleet::server::TcpServer&)
        {
            Logger::Info("[close] Server shut down");
        });

        tcp_server_.set_on_connect([this](fleet::server::TcpServer& srv, fleet::server::TcpConnection& conn)
        {
            Logger::Info("[connect] %s (active: %zu)", conn.peer().to_string().c_str(), srv.active_clients());
            Session(conn, registry_, assigner_, poll_interval_str_).Run();
        });

        g_server = &tcp_server_;
        std::signal(SIGINT, OnSigint);

        fleet::server::TcpStatus status = tcp_server_.run();
        if (!status.is_ok())
        {
            Logger::Error("Server failed: %s", status.str());
            return 1;
        }
        return 0;
    }

private:
    x::Server::Config cfg_;
    std::string poll_interval_str_;
    fleet::jobs::db::SQLite db_;
    fleet::jobs::Master::SqliteRegistryStore reg_store_;
    fleet::jobs::Master::Registry registry_;
    fleet::jobs::JobAssigner assigner_;
    fleet::jobs::JobLord lord_;
    fleet::jobs::Master::CredStore creds_;
    fleet::jobs::Master::HttpAdmin http_admin_;
    fleet::server::TcpServer tcp_server_;
};

}

int main(int argc, char** argv)
{
    auto cfg = x::Server::Config::Load("fleet.conf", argc, argv);
    if (!cfg)
    {
        fleet::Server::Logger::Error("Failed to load fleet.conf");
        return 1;
    }

    ServerApp::InitLogger(*cfg);

    ServerApp app(std::move(*cfg));
    if (!app.InitDatabase())
    {
        return 1;
    }

    app.StartAssigner();

    if (!app.InitCredStore())
    {
        return 1;
    }

    if (!app.StartHttpAdmin())
    {
        return 1;
    }

    return app.StartProtoServer();
}
