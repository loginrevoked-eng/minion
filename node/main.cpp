#include "logger.hpp"
#include "poll.hpp"
#include "startup.hpp"

int main(int argc, char* argv[])
{
    auto stuff = Node::Startup::SpinUpThisMF(argc, argv);
    if (stuff)
    {
        Node::Runtime::Poller poller(*stuff->cfg, *stuff->store, stuff->stop_token);
        poller.Join();

        Node::Logging::Logger::Trace("main: exiting");
        return 0;
    }
    return 1;
}
