#include "tcpsv.hpp"

#include <csignal>
#include <cstdio>

TcpServer* g_server = nullptr;

void on_sigint(int) {
    if (g_server) {
        g_server->stop();
    }
}

void on_sock_create(TcpServer& srv) {
    std::printf("[socket] Created fd=%d\n", srv.sock_fd());
}

void on_bind(TcpServer&, const Address& addr) {
    std::printf("[bind] Listening on %s\n", addr.to_string().c_str());
}

void on_connect(TcpServer& srv, TcpConnection& conn) {
    std::printf("[connect] %s (active: %zu)\n",
                conn.peer().to_string().c_str(),
                srv.active_clients());

    while (true) {
        auto line = conn.read_line();
        if (!line) {
            std::printf("[read err] %s (%s)\n",
                        conn.peer().to_string().c_str(),
                        line.error().str());
            break;
        }

        if (*line == "quit") {
            conn.send_line("bye");
            break;
        }

        auto sent = conn.send_line("echo: " + *line);
        if (!sent) {
            std::printf("[send err] %s\n", sent.error().str());
            break;
        }

        std::printf("[%s] \"%s\" (%zu bytes sent)\n",
                    conn.peer().to_string().c_str(),
                    line->c_str(),
                    *sent);
    }
}

void on_disconnect(TcpServer& srv, const Address& peer) {
    std::printf("[disconnect] %s (active: %zu)\n",
                peer.to_string().c_str(),
                srv.active_clients());
}

void on_close(TcpServer&) {
    std::printf("[close] Server shut down\n");
}

int main(int argc, char **argv) 
{
    TcpServer server({argv[1], argv[2]});
    g_server = &server;
    std::signal(SIGINT, on_sigint);

    server.set_on_sock_create(on_sock_create);
    server.set_on_bind(on_bind);
    server.set_on_connect(on_connect);
    server.set_on_disconnect(on_disconnect);
    server.set_on_close(on_close);

    TcpStatus status = server.run();
    if (!status.is_ok()) {
        std::fprintf(stderr, "Server failed: %s\n", status.str());
        return 1;
    }

    return 0;
}
