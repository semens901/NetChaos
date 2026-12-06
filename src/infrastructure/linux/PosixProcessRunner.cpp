#include "netchaos/infrastructure/IProcessRunner.hpp"

#include <array>
#include <cerrno>
#include <optional>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace netchaos::infrastructure {
namespace {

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

std::optional<RunnerError> drain(Fd& out, Fd& err, ProcessResult& result)
{
    const std::array<Fd*, 2> ends{&out, &err};
    const std::array<std::string*, 2> texts{&result.stdoutText, &result.stderrText};
    std::array<char, 8192> buffer{};
    while (out.get() >= 0 || err.get() >= 0) {
        pollfd watched[] = {{out.get(), POLLIN, 0}, {err.get(), POLLIN, 0}};
        if (poll(watched, 2, -1) < 0) {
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
    const auto ioError = drain(out.readEnd, err.readEnd, result);
    out.readEnd.reset();
    err.readEnd.reset();

    int status;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited < 0) {
        result.outcome = RunnerError{RunnerStep::Wait, errno};
    } else if (ioError) {
        result.outcome = *ioError;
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