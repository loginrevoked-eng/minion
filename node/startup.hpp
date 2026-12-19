#ifndef CLIENT_INTERN_STARTUP_HPP
#define CLIENT_INTERN_STARTUP_HPP

#include <memory>
#include <optional>
#include <filesystem>
#include <stop_token>

#include "chan.hpp"
#include "store.hpp"
#include "tcpcl.hpp"

namespace Node::Startup {

class Stuff {
public:
    std::stop_token stop_token;
    std::unique_ptr<Node::Settings::KvStore> cfg;
    std::unique_ptr<Node::Settings::KvStore> store;
    std::unique_ptr<Node::Protocol::Channel::Session> session;
    std::unique_ptr<Node::Network::TcpServer> server;
};

void RegisterDefaultPrefs(Node::Settings::KvStore& cfg);
std::optional<Stuff> SpinUpThisMF(int argc, char* argv[]);

} 

#endif 
