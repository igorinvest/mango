#include "ChildProcess.hpp"

#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/syscall.h>
#endif

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <mutex>
#include <thread>
#include <tuple>

namespace
{

constexpr auto kGracefulTimeout = std::chrono::seconds(3);
constexpr auto kPollInterval = std::chrono::milliseconds(100);

// Where closing inherited descriptors one by one stops, when the OS can't
// close them all in one call.
constexpr int kMaxDescriptorScan = 65536;

std::vector<char*> BuildArgv(
    const std::filesystem::path& executablePath, const std::vector<std::string>& arguments)
{
    std::vector<char*> argv;

    argv.reserve(arguments.size() + 2);

    argv.push_back(const_cast<char*>(executablePath.c_str()));

    for (const auto& argument : arguments)
    {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }

    argv.push_back(nullptr);

    return argv;
}

void RedirectOutputOrExit(const std::filesystem::path& path, int targetFd)
{
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);

    if (fd < 0)
    {
        _exit(EXIT_FAILURE);
    }

    dup2(fd, targetFd);
    close(fd);
}

// The child reads nothing from this process's stdin. ffmpeg takes a
// console's keystrokes as its own commands ("q" ends it) and switches the
// terminal to raw mode; the console needs them for its own commands.
void RedirectStdinOrExit()
{
    const int fd = open("/dev/null", O_RDONLY);

    if (fd < 0)
    {
        _exit(EXIT_FAILURE);
    }

    if (fd != STDIN_FILENO)
    {
        dup2(fd, STDIN_FILENO);
        close(fd);
    }
}

// The highest descriptor number the child closes one by one. Read before
// fork: getrlimit isn't on the list of calls a forked child may make.
int DescriptorScanLimit()
{
    rlimit limit{};

    if (getrlimit(RLIMIT_NOFILE, &limit) != 0 || limit.rlim_cur == RLIM_INFINITY)
    {
        return kMaxDescriptorScan;
    }

    return static_cast<int>(std::min<rlim_t>(limit.rlim_cur, kMaxDescriptorScan));
}

// Everything but stdin, stdout and stderr: the engine's sockets and files
// (and those of the libraries it uses) aren't the child's, and a copy there
// keeps them open as long as the child runs.
void CloseInheritedDescriptors(int scanLimit)
{
#if defined(__linux__) && defined(SYS_close_range)
    if (syscall(SYS_close_range, 3U, ~0U, 0U) == 0)
    {
        return;
    }
#endif

    for (int fd = 3; fd < scanLimit; ++fd)
    {
        close(fd);
    }
}

// Ignored signals stay ignored across exec: on macOS this process ignores
// SIGTERM and SIGINT (ShutdownCoordinator), and a child would too.
void RestoreDefaultSignals()
{
    signal(SIGTERM, SIG_DFL);
    signal(SIGINT, SIG_DFL);
}

// In the child, before exec: CPU, and where the OS has it, disk priority.
// Failures are ignored: the child then just runs at normal priority.
void LowerPriority()
{
    std::ignore = setpriority(PRIO_PROCESS, 0, 19);
#if defined(__APPLE__)
    std::ignore = setiopolicy_np(IOPOL_TYPE_DISK, IOPOL_SCOPE_PROCESS, IOPOL_THROTTLE);
#elif defined(__linux__)
    constexpr int kWhoProcess = 1;  // IOPRIO_WHO_PROCESS
    constexpr int kClassIdle = 3;   // IOPRIO_CLASS_IDLE
    constexpr int kClassShift = 13;
    std::ignore = syscall(SYS_ioprio_set, kWhoProcess, 0, kClassIdle << kClassShift);
#endif
}

// A pipe for the child's stdout; both ends close on exec, so no other
// child inherits them (the child's own stdout is a dup2'd copy).
struct StdoutPipe
{
    int readFd = -1;
    int writeFd = -1;
};

// Taken around making a pipe and forking: a child forked by another thread
// in between would hold a pipe's write end, and the pipe wouldn't end when
// its own child exits.
std::mutex& SpawnMutex()
{
    static std::mutex mutex;
    return mutex;
}

// Linux makes the pipe close-on-exec as it's made. macOS has no pipe2: a
// process started outside ChildProcess (so without SpawnMutex) between
// pipe() and fcntl() could still inherit an end.
std::optional<StdoutPipe> OpenStdoutPipe()
{
    int fds[2] = {-1, -1};
#if defined(__linux__)
    if (pipe2(fds, O_CLOEXEC) != 0)
    {
        return std::nullopt;
    }
#else
    if (pipe(fds) != 0)
    {
        return std::nullopt;
    }
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
#endif
    return StdoutPipe{.readFd = fds[0], .writeFd = fds[1]};
}

void ClosePipe(const std::optional<StdoutPipe>& stdoutPipe)
{
    if (stdoutPipe)
    {
        close(stdoutPipe->readFd);
        close(stdoutPipe->writeFd);
    }
}

void RedirectStdoutToPipe(const StdoutPipe& stdoutPipe)
{
    close(stdoutPipe.readFd);
    if (dup2(stdoutPipe.writeFd, STDOUT_FILENO) < 0)
    {
        _exit(EXIT_FAILURE);
    }
    close(stdoutPipe.writeFd);
}

[[noreturn]] void RunChildOrExit(const std::filesystem::path& executablePath, std::vector<char*>& argv,
    const ChildProcess::RedirectOptions& redirect, const std::optional<StdoutPipe>& stdoutPipe, int scanLimit)
{
    RedirectStdinOrExit();

    if (stdoutPipe)
    {
        RedirectStdoutToPipe(*stdoutPipe);
    }
    else if (redirect.stdoutPath)
    {
        RedirectOutputOrExit(*redirect.stdoutPath, STDOUT_FILENO);
    }

    if (redirect.stderrPath)
    {
        RedirectOutputOrExit(*redirect.stderrPath, STDERR_FILENO);
    }

    if (redirect.workingDirectory && chdir(redirect.workingDirectory->c_str()) != 0)
    {
        _exit(EXIT_FAILURE);
    }

    if (redirect.lowestPriority)
    {
        LowerPriority();
    }

    RestoreDefaultSignals();
    CloseInheritedDescriptors(scanLimit);

    execv(executablePath.c_str(), argv.data());

    _exit(EXIT_FAILURE);
}

}  // namespace

// The real implementation: fork/exec plus the graceful-stop/reap machinery
// shared by every child process this engine spawns. ChildProcess itself just
// forwards to this.
struct ChildProcess::Impl
{
    pid_t pid = -1;
    std::atomic<bool> exited{false};
    std::atomic<bool> exitedSuccessfully{false};
    std::thread monitorThread;
    std::unique_ptr<PipeReader> stdoutPipe;

    void RecordExit(bool success)
    {
        exitedSuccessfully.store(success, std::memory_order_relaxed);
        exited.store(true, std::memory_order_release);
    }

    // waitpid, again when a signal interrupts it. False only while the child
    // still runs (WNOHANG). Otherwise the child is gone and how it ended is
    // recorded; one that can't be waited for counts as failed.
    bool Reap(int options)
    {
        int status = 0;
        pid_t result = -1;

        do
        {
            result = waitpid(pid, &status, options);
        } while (result < 0 && errno == EINTR);

        if (result == 0)
        {
            return false;
        }

        RecordExit(result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);

        return true;
    }

    bool IsRunning()
    {
        if (pid <= 0 || exited.load(std::memory_order_acquire))
        {
            return false;
        }

        // With a monitor thread, its blocking waitpid() is the only reap —
        // polling here again would race it. Without one, this WNOHANG poll
        // both checks and reaps.
        if (monitorThread.joinable())
        {
            return true;
        }

        return !Reap(WNOHANG);
    }

    void EscalateUntilStopped()
    {
        const auto start = std::chrono::steady_clock::now();

        while (IsRunning())
        {
            if (std::chrono::steady_clock::now() - start > kGracefulTimeout)
            {
                kill(pid, SIGKILL);

                break;
            }

            std::this_thread::sleep_for(kPollInterval);
        }
    }

    void ReapOrJoin()
    {
        if (monitorThread.joinable())
        {
            monitorThread.join();

            return;
        }

        if (pid > 0 && !exited.load(std::memory_order_acquire))
        {
            Reap(0);
        }
    }

    void Stop()
    {
        if (pid > 0 && IsRunning())
        {
            kill(pid, SIGTERM);

            EscalateUntilStopped();
        }

        ReapOrJoin();

        pid = -1;
    }

    bool Wait()
    {
        ReapOrJoin();

        pid = -1;

        return exitedSuccessfully.load(std::memory_order_relaxed);
    }

    void StartMonitorThread(std::function<void(bool)> onExit)
    {
        monitorThread = std::thread(
            [this, onExit = std::move(onExit)]
            {
                Reap(0);

                if (onExit)
                {
                    onExit(exitedSuccessfully.load(std::memory_order_relaxed));
                }
            });
    }
};

std::unique_ptr<ChildProcess> ChildProcess::Start(const std::filesystem::path& executablePath,
    const std::vector<std::string>& arguments, RedirectOptions redirect,
    std::function<void(bool)> onExit)
{
    if (!std::filesystem::exists(executablePath))
    {
        return nullptr;
    }

    auto argv = BuildArgv(executablePath, arguments);
    const int scanLimit = DescriptorScanLimit();

    std::unique_lock spawnLock(SpawnMutex());

    const auto stdoutPipe = redirect.stdoutPipe ? OpenStdoutPipe() : std::nullopt;
    if (redirect.stdoutPipe && !stdoutPipe)
    {
        return nullptr;
    }

    const pid_t pid = fork();

    if (pid < 0)
    {
        ClosePipe(stdoutPipe);
        return nullptr;
    }

    if (pid == 0)
    {
        RunChildOrExit(executablePath, argv, redirect, stdoutPipe, scanLimit);
    }

    if (stdoutPipe)
    {
        close(stdoutPipe->writeFd);
    }
    spawnLock.unlock();

    auto impl = std::make_unique<Impl>();
    impl->pid = pid;
    if (stdoutPipe)
    {
        impl->stdoutPipe = std::make_unique<PipeReader>(stdoutPipe->readFd);
    }

    auto process = std::unique_ptr<ChildProcess>(new ChildProcess(std::move(impl)));

    if (onExit)
    {
        process->m_impl->StartMonitorThread(std::move(onExit));
    }

    return process;
}

ChildProcess::ChildProcess(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

ChildProcess::~ChildProcess() { Stop(); }

void ChildProcess::Stop() { m_impl->Stop(); }

bool ChildProcess::Wait() { return m_impl->Wait(); }

bool ChildProcess::IsRunning() const { return m_impl->IsRunning(); }

std::unique_ptr<PipeReader> ChildProcess::TakeStdoutPipe() { return std::move(m_impl->stdoutPipe); }
