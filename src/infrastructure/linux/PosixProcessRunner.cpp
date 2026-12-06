#include "netchaos/infrastructure/IProcessRunner.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <limits>
#include <optional>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace netchaos::infrastructure {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

int remainingMillis(Clock::time_point deadline)
{
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (remaining <= 0) {
        return 0;
    }
    return remaining > std::numeric_limits<int>::max() ? std::numeric_limits<int>::max() : static_cast<int>(remaining);
}

std::optional<RunnerError> waitUntil(pid_t child, int& status, Clock::time_point deadline)
{
    while (true) {
        const auto waited = waitpid(child, &status, WNOHANG);
        if (waited == child) {
            return std::nullopt;
        }
        if (waited < 0 && errno != EINTR) {
            return RunnerError{RunnerStep::Wait, errno};
        }
        const int remaining = remainingMillis(deadline);
        if (!remaining) {
            return RunnerError{RunnerStep::Wait, ETIMEDOUT};
        }
        if (waited == 0 && poll(nullptr, 0, remaining < 10 ? remaining : 10) < 0 && errno != EINTR) {
            return RunnerError{RunnerStep::Wait, errno};
        }
    }
}

void stopChild(pid_t child)
{
    // A privileged descendant or an uninterruptible child need not exit on request.
    // Bound cleanup as well, and never infer a failed network write from a timeout.
    int status;
    const auto error = waitUntil(child, status, Clock::now());
    if (!error || error->error == ECHILD) {
        return;
    }
    kill(child, SIGKILL);
    waitUntil(child, status, Clock::now() + 100ms);
}

class Fd {
public:
    Fd() = default;
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() { reset(); }

    int get() const { return value_; }

    void reset(int value = -1)
    {
        if (value_ >= 0) {
            // On Linux close releases the descriptor even when interrupted.
            close(value_);
        }
        value_ = value;
    }

private:
    int value_ = -1;
};

struct Pipe {
    Fd readEnd;
    Fd writeEnd;

    int open()
    {
        int raw[2];
        if (pipe2(raw, O_CLOEXEC) < 0) {
            return errno;
        }
        readEnd.reset(raw[0]);
        writeEnd.reset(raw[1]);
        // Keep pipe ends clear of fd 0/1/2 even if the caller closed one of them.
        for (auto* end : {&readEnd, &writeEnd}) {
            if (end->get() <= STDERR_FILENO) {
                const int fd = fcntl(end->get(), F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
                if (fd < 0) {
                    return errno;
                }
                end->reset(fd);
            }
        }
        return 0;
    }
};

class SpawnActions {
public:
    SpawnActions() : error(posix_spawn_file_actions_init(&value)) {}
    SpawnActions(const SpawnActions&) = delete;
    SpawnActions& operator=(const SpawnActions&) = delete;
    ~SpawnActions()
    {
        if (!error) {
            posix_spawn_file_actions_destroy(&value);
        }
    }

    posix_spawn_file_actions_t value;
    const int error;
};

int prepareActions(SpawnActions& actions, const Pipe& out, const Pipe& err)
{
    if (actions.error) {
        return actions.error;
    }
    if (const int code = posix_spawn_file_actions_addopen(&actions.value, STDIN_FILENO, "/dev/null", O_RDONLY, 0)) {
        return code;
    }
    if (const int code = posix_spawn_file_actions_adddup2(&actions.value, out.writeEnd.get(), STDOUT_FILENO)) {
        return code;
    }
    // Original pipe descriptors are closed by exec (CLOEXEC).
    return posix_spawn_file_actions_adddup2(&actions.value, err.writeEnd.get(), STDERR_FILENO);
}

std::optional<RunnerError> drain(Fd& out, Fd& err, ProcessResult& result, Clock::time_point deadline)
{
    constexpr std::size_t maxStreamSize = 4 * 1024 * 1024;
    const std::array<Fd*, 2> ends{&out, &err};
    const std::array<std::string*, 2> texts{&result.stdoutText, &result.stderrText};
    std::array<char, 8192> buffer{};
    while (out.get() >= 0 || err.get() >= 0) {
        pollfd watched[] = {{out.get(), POLLIN, 0}, {err.get(), POLLIN, 0}};
        const int remaining = remainingMillis(deadline);
        if (!remaining) {
            return RunnerError{RunnerStep::Poll, ETIMEDOUT};
        }
        if (poll(watched, 2, remaining) < 0) {
            if (errno == EINTR) {
                continue;
            }
            return RunnerError{RunnerStep::Poll, errno};
        }
        for (std::size_t i = 0; i < ends.size(); ++i) {
            if (watched[i].revents & POLLNVAL) {
                return RunnerError{RunnerStep::Poll, EBADF};
            }
            if (!(watched[i].revents & (POLLIN | POLLHUP | POLLERR))) {
                continue;
            }
            // One read per ready pipe, including on HUP (there can still be data).
            const auto count = read(ends[i]->get(), buffer.data(), buffer.size());
            if (count > 0) {
                if (static_cast<std::size_t>(count) > maxStreamSize - texts[i]->size()) {
                    return RunnerError{RunnerStep::Read, EFBIG};
                }
                texts[i]->append(buffer.data(), static_cast<std::size_t>(count));
            } else if (count == 0) {
                ends[i]->reset();
            } else if (errno != EINTR) {
                return RunnerError{RunnerStep::Read, errno};
            }
        }
    }
    return std::nullopt;
}

} // namespace

ProcessResult PosixProcessRunner::run(const std::string& executable, const std::vector<std::string>& arguments)
{
    if (executable.empty() || executable.front() != '/' || executable.find('\0') != std::string::npos) {
        return {LaunchError{EINVAL}, {}, {}};
    }
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 2);
    // posix_spawn takes a mutable pointer array, but does not modify these strings.
    argv.push_back(const_cast<char*>(executable.c_str()));
    for (const auto& argument : arguments) {
        if (argument.find('\0') != std::string::npos) {
            return {LaunchError{EINVAL}, {}, {}};
        }
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);

    Pipe out;
    Pipe err;
    if (const int code = out.open()) {
        return {RunnerError{RunnerStep::Prepare, code}, {}, {}};
    }
    if (const int code = err.open()) {
        return {RunnerError{RunnerStep::Prepare, code}, {}, {}};
    }
    SpawnActions actions;
    if (const int code = prepareActions(actions, out, err)) {
        return {RunnerError{RunnerStep::Prepare, code}, {}, {}};
    }

    // Deterministic tc diagnostics; do not inherit settings such as TC_LIB_DIR.
    char locale[] = "LC_ALL=C";
    char* env[] = {locale, nullptr};
    pid_t child;
    if (const int code = posix_spawn(&child, executable.c_str(), &actions.value, nullptr, argv.data(), env)) {
        return {LaunchError{code}, {}, {}};
    }
    out.writeEnd.reset();
    err.writeEnd.reset();

    ProcessResult result{Exited{0}, {}, {}};
    const auto deadline = Clock::now() + timeout_;
    const auto ioError = drain(out.readEnd, err.readEnd, result, deadline);
    out.readEnd.reset();
    err.readEnd.reset();

    int status;
    if (ioError) {
        stopChild(child);
        result.outcome = *ioError;
    } else if (const auto error = waitUntil(child, status, deadline)) {
        if (error->error != ECHILD) {
            stopChild(child);
        }
        result.outcome = *error;
    } else if (WIFEXITED(status)) {
        result.outcome = Exited{WEXITSTATUS(status)};
    } else if (WIFSIGNALED(status)) {
        result.outcome = Signaled{WTERMSIG(status)};
    } else {
        result.outcome = RunnerError{RunnerStep::Wait, EIO};
    }
    return result;
}

} // namespace netchaos::infrastructure