#include "executor.hpp"

#include <cstdio>

namespace fleet::jobs::Intern {

std::string Executor::error_str(ExecError err) {
    switch (err) {
        case ExecError::InvalidTask:    return "InvalidTask";
        case ExecError::NotImplemented: return "NotImplemented";
    }
    return "Unknown";
}

std::expected<void, ExecError> Executor::execute(const fleet::proto::Task& task) {
    if (task.plugin.empty() || task.entry.empty()) {
        return std::unexpected(ExecError::InvalidTask);
    }

    std::printf("[executor] plugin=%s url=%s entry=%s args=%zu props=%zu\n",
                task.plugin.c_str(),
                task.url.c_str(),
                task.entry.c_str(),
                task.args.size(),
                task.props.size());

    for (std::size_t i = 0; i < task.args.size(); ++i) {
        std::printf("  arg[%zu]: %s\n", i, task.args[i].c_str());
    }

    for (const auto& prop : task.props) {
        std::printf("  prop: %s=%s\n", prop.key.c_str(), prop.value.c_str());
    }

    return {};
}

} // namespace fleet::jobs::Intern
