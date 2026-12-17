#include "../jobs/assign.hpp"
#include "../jobs/creds.hpp"
#include "../jobs/db.hpp"
#include "../jobs/http.hpp"
#include "../jobs/lord.hpp"
#include "../jobs/reg.hpp"
#include "../proto/proto.hpp"
#include "tcpsv.hpp"

#include <csignal>
#include <cstdio>
#include <cstdlib>

fleet::server::TcpServer* g_server = nullptr;
fleet::jobs::JobAssigner* g_assigner = nullptr;
fleet::jobs::Master::Registry* g_registry = nullptr;

void on_sigint(int) {
    if (g_server) {
        g_server->stop();
    }
}

void on_sock_create(fleet::server::TcpServer& srv) {
    std::printf("[socket] Created fd=%d\n", srv.sock_fd());
}

void on_bind(fleet::server::TcpServer&, const fleet::server::Address& addr) {
    std::printf("[bind] Listening on %s\n", addr.to_string().c_str());
}

void on_connect(fleet::server::TcpServer& srv, fleet::server::TcpConnection& conn) {
    std::printf("[connect] %s (active: %zu)\n",
                conn.peer().to_string().c_str(),
                srv.active_clients());

    std::string session_nodefp;

    while (true) {
        auto line = conn.read_line();
        if (!line) {
            std::printf("[read err] %s (%s)\n",
                        conn.peer().to_string().c_str(),
                        line.error().str());
            break;
        }

        auto decoded = fleet::proto::ProtoParser::decode(*line);
        if (!decoded) {
            std::printf("[proto err] %s: %s\n",
                        conn.peer().to_string().c_str(),
                        fleet::proto::ProtoParser::error_str(decoded.error()).c_str());
            continue;
        }

        if (auto* reg = std::get_if<fleet::proto::Register>(&*decoded)) {
            std::printf("[register] %s nodefp=%s (%zu props)\n",
                        conn.peer().to_string().c_str(),
                        reg->nodefp.c_str(),
                        reg->props.size());

            fleet::proto::RegisterReply reply;
            if (g_registry) {
                auto reg_res = g_registry->register_node(*reg);
                if (reg_res) {
                    session_nodefp = reg->nodefp;
                    reply = std::move(*reg_res);
                    reply.props.push_back({"poll_interval_ms", "5000"});
                } else {
                    std::printf("[register err] %s: %s\n",
                                reg->nodefp.c_str(),
                                fleet::jobs::Master::Registry::error_str(reg_res.error()).c_str());
                    continue;
                }
            } else {
                session_nodefp = reg->nodefp;
                reply.nodefp = reg->nodefp;
                reply.props = {{"poll_interval_ms", "5000"}};
            }

            if (auto sent = conn.send_line(reply.encode()); !sent) {
                std::printf("[send err] %s\n", sent.error().str());
                break;
            }

        } else if (auto* poll = std::get_if<fleet::proto::Poll>(&*decoded)) {
            std::printf("[poll] %s nodefp=%s (%zu props)\n",
                        conn.peer().to_string().c_str(),
                        poll->nodefp.c_str(),
                        poll->props.size());

            if (!poll->nodefp.empty()) {
                session_nodefp = poll->nodefp;
            }

            if (g_registry && !poll->nodefp.empty()) {
                if (auto hb = g_registry->heartbeat(poll->nodefp); !hb) {
                    fleet::proto::Register auto_reg;
                    auto_reg.nodefp = poll->nodefp;
                    auto_reg.props = poll->props;
                    (void)g_registry->register_node(auto_reg);
                }
            }

            std::string payload;
            if (g_assigner) {
                auto assigned = g_assigner->assign(*poll);
                if (assigned) {
                    payload = assigned->encode();
                } else {
                    fleet::proto::PollReply reply;
                    reply.message = fleet::jobs::JobAssigner::error_str(assigned.error());
                    payload = reply.encode();
                }
            } else {
                fleet::proto::PollReply reply;
                reply.message = "assigner unavailable";
                payload = reply.encode();
            }

            if (auto sent = conn.send_line(payload); !sent) {
                std::printf("[send err] %s\n", sent.error().str());
                break;
            }

        } else if (auto* ping = std::get_if<fleet::proto::PingPong>(&*decoded)) {
            std::printf("[ping] %s ts=%llu stats=%zu\n",
                        conn.peer().to_string().c_str(),
                        static_cast<unsigned long long>(ping->inner.state.ts),
                        ping->inner.state.stats.size());

            if (g_registry && !session_nodefp.empty()) {
                (void)g_registry->heartbeat(session_nodefp);
            }

            ping->inner.kind = fleet::pp::MSG_PONG;
            if (auto sent = conn.send_line(ping->encode()); !sent) {
                std::printf("[send err] %s\n", sent.error().str());
                break;
            }
        }
    }
}

void on_disconnect(fleet::server::TcpServer& srv, const fleet::server::Address& peer) {
    std::printf("[disconnect] %s (active: %zu)\n",
                peer.to_string().c_str(),
                srv.active_clients());
}

void on_close(fleet::server::TcpServer&) {
    std::printf("[close] Server shut down\n");
}



int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "Usage: %s <bind_ip> [db_path] [cred_ini] [www_dir] [http_port]\n", argv[0]);
        return 1;
    }

    const char* bind_ip   = argv[1];
    const char* db_path   = (argc >= 3) ? argv[2] : "fleet.db";
    const char* cred_path = (argc >= 4) ? argv[3] : "creds.ini";
    const char* www_dir   = (argc >= 5) ? argv[4] : "./www";
    uint16_t http_port    = (argc >= 6) ? static_cast<uint16_t>(std::strtoul(argv[5], nullptr, 10)) : 8080;

    // 1. Open SQLite and initialize both jobs and nodes tables
    fleet::jobs::db::SQLite db(db_path);
    if (auto res = db.open(); !res) {
        std::fprintf(stderr, "DB open failed: %s\n",
                     fleet::jobs::db::SQLite::error_str(res.error()).c_str());
        return 1;
    }
    if (auto res = db.init_schema(); !res) {
        std::fprintf(stderr, "DB init failed: %s\n",
                     fleet::jobs::db::SQLite::error_str(res.error()).c_str());
        db.close();
        return 1;
    }

    // 2. Initialize Node Registry
    fleet::jobs::Master::SqliteRegistryStore reg_store(db);
    fleet::jobs::Master::Registry registry(reg_store);
    g_registry = &registry;

    // 3. Start JobAssigner
    fleet::jobs::JobAssigner assigner(db, 1000, 3600);
    g_assigner = &assigner;
    assigner.start();

    // 4. Initialize JobLord
    fleet::jobs::JobLord lord(db, &assigner);

    // 5. Load CredStore and start live POSIX inotify watcher
    fleet::jobs::Master::CredStore creds(cred_path);
    if (auto res = creds.load(); !res) {
        std::printf("[creds] %s not found, bootstrapping default admin user\n", cred_path);
        if (auto add_res = creds.add_user("admin", "changeme"); !add_res) {
            std::fprintf(stderr, "Failed to bootstrap creds: %s\n",
                         fleet::jobs::Master::CredStore::error_str(add_res.error()).c_str());
            assigner.stop();
            assigner.join();
            db.close();
            return 1;
        }
    }

    creds.set_on_reload([cred_path](bool ok) {
        std::printf("[creds] live reload of %s %s\n",
                    cred_path, ok ? "succeeded" : "failed");
    });
    if (auto wres = creds.start_watch(); !wres) {
        std::fprintf(stderr, "[creds] warning: live watch failed (%s)\n",
                     fleet::jobs::Master::CredStore::error_str(wres.error()).c_str());
    }

    // 6. Start HTTP Admin Dashboard (Basic Auth + Static UI + JobLord/Registry APIs)
    fleet::jobs::Master::HttpAdmin http_admin(lord, registry, creds, www_dir);
    if (!http_admin.start(bind_ip, http_port)) {
        std::fprintf(stderr, "HTTP Admin failed to bind on %s:%u\n", bind_ip, http_port);
        creds.stop_watch();
        assigner.stop();
        assigner.join();
        db.close();
        return 1;
    }
    std::printf("[http] Admin dashboard listening on http://%s:%u/\n", bind_ip, http_port);

    // 7. Run Fleet TCP Server (blocking until SIGINT)
    fleet::server::TcpServer server({bind_ip, 4389});
    g_server = &server;
    std::signal(SIGINT, on_sigint);

    server.set_on_sock_create(on_sock_create);
    server.set_on_bind(on_bind);
    server.set_on_connect(on_connect);
    server.set_on_disconnect(on_disconnect);
    server.set_on_close(on_close);

    fleet::server::TcpStatus status = server.run();

    // 8. Clean Shutdown in reverse startup order
    http_admin.stop();
    http_admin.join();

    creds.stop_watch();

    g_registry = nullptr;
    g_assigner = nullptr;
    assigner.stop();
    assigner.join();

    db.close();

    if (!status.is_ok()) {
        std::fprintf(stderr, "Server failed: %s\n", status.str());
        return 1;
    }

    return 0;
}
