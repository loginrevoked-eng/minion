#ifndef FLEET_JOBS_EXECUTOR_HPP
#define FLEET_JOBS_EXECUTOR_HPP

#include "../proto/proto.hpp"

#include <expected>
#include <string>

namespace fleet::jobs::Intern {

enum class ExecError {
    InvalidTask,
    NotImplemented
};

class Executor {
public:
    static std::string error_str(ExecError err);
    static std::expected<void, ExecError> execute(const fleet::proto::Task& task);
};

} // namespace fleet::jobs::Intern

#endif // FLEET_JOBS_EXECUTOR_HPP
