#pragma once

#include <chrono>
#include <string>
#include <variant>
#include <vector>

namespace netchaos::infrastructure {

struct LaunchError { int error; };
struct Exited { int code; };
struct Signaled { int signal; };
enum class RunnerStep { Prepare, Poll, Read, Wait };
struct RunnerError { RunnerStep step; int error; };

struct ProcessResult {
    std::variant<LaunchError, Exited, Signaled, RunnerError> outcome;
    std::string stdoutText;
    std::string stderrText;
};

class IProcessRunner {
public:
    virtual ~IProcessRunner() = default;
    virtual ProcessResult run(const std::string& executable, const std::vector<std::string>& arguments) = 0;
};

class PosixProcessRunner final : public IProcessRunner {
public:
    explicit PosixProcessRunner(std::chrono::milliseconds timeout = std::chrono::seconds{10}) : timeout_(timeout) {}
    ProcessResult run(const std::string& executable, const std::vector<std::string>& arguments) override;

private:
    std::chrono::milliseconds timeout_;
};

} // namespace netchaos::infrastructure