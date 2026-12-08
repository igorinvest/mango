#include "ChildProcess.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// Windows has no generic "ask nicely" signal for an arbitrary process, and a
// GUI app has no console to send Ctrl+Break through without popping one open
// for the child. Instead the child's stdin is piped, and a graceful stop
// writes "q" to it — the interactive-quit key ffmpeg/ffprobe read from stdin
// regardless of whether it's a real console. Force-kill still falls back to
// TerminateProcess() if that doesn't land in time.
namespace
{

constexpr auto kGracefulTimeout = std::chrono::seconds(3);
constexpr auto kPollInterval = std::chrono::milliseconds(100);

// Arguments are UTF-8 std::string throughout the engine; this assumes that
// convention holds all the way to a caller-supplied path. It does NOT hold
// for std::filesystem::path::string() on Windows, which yields the native
// ANSI codepage, not UTF-8 — any argument built that way needs converting via
// path::wstring() upstream instead, before it reaches here as narrow text.
std::wstring Utf8ToWide(std::string_view utf8)
{
    if (utf8.empty())
    {
        return {};
    }

    const int size =
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);

    std::wstring wide(static_cast<size_t>(size), L'\0');

    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), size);

    return wide;
}

// The MSVC CRT's argv-quoting algorithm: only quotes when necessary, and
// escapes backslashes/quotes so the child's own argv parsing round-trips.
std::wstring QuoteArgumentForWindows(const std::wstring& argument)
{
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
    {
        return argument;
    }

    std::wstring quoted = L"\"";

    for (auto it = argument.begin();; ++it)
    {
        size_t backslashCount = 0;

        while (it != argument.end() && *it == L'\\')
        {
            ++it;
            ++backslashCount;
        }

        if (it == argument.end())
        {
            quoted.append(backslashCount * 2, L'\\');

            break;
        }

        if (*it == L'"')
        {
            quoted.append(backslashCount * 2 + 1, L'\\');
            quoted.push_back(*it);
        }
        else
        {
            quoted.append(backslashCount, L'\\');
            quoted.push_back(*it);
        }
    }

    quoted.push_back(L'"');

    return quoted;
}

std::wstring BuildCommandLine(
    const std::filesystem::path& executablePath, const std::vector<std::string>& arguments)
{
    std::wstring commandLine = QuoteArgumentForWindows(executablePath.wstring());

    for (const auto& argument : arguments)
    {
        commandLine.push_back(L' ');
        commandLine += QuoteArgumentForWindows(Utf8ToWide(argument));
    }

    return commandLine;
}

struct SpawnResult
{
    HANDLE processHandle = nullptr;
    DWORD processId = 0;
    HANDLE stdinWriteHandle = nullptr;
    HANDLE stdoutReadHandle = nullptr;
};

// Every handle is created non-inheritable. The child's own ends become
// inheritable only while CreateProcess runs, under this lock, and the child
// gets exactly those (PROC_THREAD_ATTRIBUTE_HANDLE_LIST). A process another
// thread starts with inheritance on can only pick one up within that call;
// a copy of a pipe's write end there would keep the pipe open after this
// child exits.
std::mutex& SpawnMutex()
{
    static std::mutex mutex;
    return mutex;
}

void CloseIfSet(HANDLE handle)
{
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE)
    {
        CloseHandle(handle);
    }
}

// The child's three standard handles and the ends this process keeps.
// Closes whatever it holds when destroyed; Release hands the kept ends over.
struct ChildHandles
{
    HANDLE childStdin = nullptr;
    HANDLE childStdout = nullptr;
    HANDLE childStderr = nullptr;
    // Opened here for the child; the others are this process's own.
    bool ownsStdout = false;
    bool ownsStderr = false;

    HANDLE stdinWrite = nullptr;
    HANDLE stdoutRead = nullptr;

    ChildHandles() = default;
    ChildHandles(const ChildHandles&) = delete;
    ChildHandles& operator=(const ChildHandles&) = delete;

    ~ChildHandles()
    {
        CloseChildEnds();
        CloseIfSet(stdinWrite);
        CloseIfSet(stdoutRead);
    }

    // After CreateProcess: the child has its own copies.
    void CloseChildEnds()
    {
        CloseIfSet(std::exchange(childStdin, nullptr));
        if (ownsStdout)
        {
            CloseIfSet(std::exchange(childStdout, nullptr));
        }
        if (ownsStderr)
        {
            CloseIfSet(std::exchange(childStderr, nullptr));
        }
    }
};

bool CreateStdinPipe(ChildHandles& handles)
{
    return CreatePipe(&handles.childStdin, &handles.stdinWrite, nullptr, 0) != FALSE;
}

std::optional<HANDLE> OpenOutputFile(const std::filesystem::path& path)
{
    HANDLE file = CreateFileW(
        path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        return std::nullopt;
    }
    return file;
}

bool PrepareStdout(const ChildProcess::RedirectOptions& redirect, ChildHandles& handles)
{
    if (redirect.stdoutPipe)
    {
        handles.ownsStdout = true;
        return CreatePipe(&handles.stdoutRead, &handles.childStdout, nullptr, 0) != FALSE;
    }
    if (redirect.stdoutPath)
    {
        const auto file = OpenOutputFile(*redirect.stdoutPath);
        handles.ownsStdout = file.has_value();
        handles.childStdout = file.value_or(nullptr);
        return file.has_value();
    }
    handles.childStdout = GetStdHandle(STD_OUTPUT_HANDLE);
    return true;
}

bool PrepareStderr(const ChildProcess::RedirectOptions& redirect, ChildHandles& handles)
{
    if (redirect.stderrPath)
    {
        const auto file = OpenOutputFile(*redirect.stderrPath);
        handles.ownsStderr = file.has_value();
        handles.childStderr = file.value_or(nullptr);
        return file.has_value();
    }
    handles.childStderr = GetStdHandle(STD_ERROR_HANDLE);
    return true;
}

bool IsInheritable(HANDLE handle)
{
    DWORD flags = 0;
    return handle != nullptr && handle != INVALID_HANDLE_VALUE && GetHandleInformation(handle, &flags) &&
           (flags & HANDLE_FLAG_INHERIT) != 0;
}

// What the child inherits: the handles opened for it, made inheritable now,
// and this process's own standard handles where they already are. No
// duplicates: CreateProcess refuses them.
std::vector<HANDLE> InheritedHandles(const ChildHandles& handles)
{
    std::vector<HANDLE> inherited;
    const auto add = [&inherited](HANDLE handle, bool owned)
    {
        if (owned)
        {
            SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        }
        if (IsInheritable(handle) && std::ranges::find(inherited, handle) == inherited.end())
        {
            inherited.push_back(handle);
        }
    };
    add(handles.childStdin, true);
    add(handles.childStdout, handles.ownsStdout);
    add(handles.childStderr, handles.ownsStderr);
    return inherited;
}

// An attribute list naming the handles the child inherits.
class HandleListAttribute
{
   public:
    explicit HandleListAttribute(std::vector<HANDLE> handles) : m_handles(std::move(handles))
    {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        m_buffer.resize(size);
        auto* list = List();
        m_ready = InitializeProcThreadAttributeList(list, 1, 0, &size) &&
                  UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, m_handles.data(),
                      m_handles.size() * sizeof(HANDLE), nullptr, nullptr);
    }
    ~HandleListAttribute()
    {
        if (!m_buffer.empty())
        {
            DeleteProcThreadAttributeList(List());
        }
    }
    HandleListAttribute(const HandleListAttribute&) = delete;
    HandleListAttribute& operator=(const HandleListAttribute&) = delete;

    [[nodiscard]] bool Ready() const { return m_ready; }
    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST List()
    {
        return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(m_buffer.data());
    }

   private:
    std::vector<HANDLE> m_handles;
    std::vector<char> m_buffer;
    bool m_ready = false;
};

std::optional<PROCESS_INFORMATION> CreateChild(const std::filesystem::path& executablePath,
    const std::vector<std::string>& arguments, const ChildProcess::RedirectOptions& redirect,
    const ChildHandles& handles)
{
    HandleListAttribute attribute(InheritedHandles(handles));
    if (!attribute.Ready())
    {
        return std::nullopt;
    }

    STARTUPINFOEXW startupInfo{};
    startupInfo.StartupInfo.cb = sizeof(startupInfo);
    startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfo.StartupInfo.hStdInput = handles.childStdin;
    startupInfo.StartupInfo.hStdOutput = handles.childStdout;
    startupInfo.StartupInfo.hStdError = handles.childStderr;
    startupInfo.lpAttributeList = attribute.List();

    std::wstring commandLine = BuildCommandLine(executablePath, arguments);
    const std::wstring workingDirectory =
        redirect.workingDirectory ? redirect.workingDirectory->wstring() : std::wstring();
    const DWORD flags = CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT |
                        (redirect.lowestPriority ? IDLE_PRIORITY_CLASS : 0);

    PROCESS_INFORMATION processInfo{};
    if (!CreateProcessW(executablePath.c_str(), commandLine.data(), nullptr, nullptr, TRUE, flags, nullptr,
            workingDirectory.empty() ? nullptr : workingDirectory.c_str(), &startupInfo.StartupInfo, &processInfo))
    {
        return std::nullopt;
    }
    return processInfo;
}

std::optional<SpawnResult> SpawnProcess(const std::filesystem::path& executablePath,
    const std::vector<std::string>& arguments, const ChildProcess::RedirectOptions& redirect)
{
    ChildHandles handles;
    if (!CreateStdinPipe(handles) || !PrepareStdout(redirect, handles) || !PrepareStderr(redirect, handles))
    {
        return std::nullopt;
    }

    std::optional<PROCESS_INFORMATION> processInfo;
    {
        const std::lock_guard spawnLock(SpawnMutex());
        processInfo = CreateChild(executablePath, arguments, redirect, handles);
        handles.CloseChildEnds();
    }
    if (!processInfo)
    {
        return std::nullopt;
    }

    CloseHandle(processInfo->hThread);
    return SpawnResult{processInfo->hProcess, processInfo->dwProcessId, std::exchange(handles.stdinWrite, nullptr),
        std::exchange(handles.stdoutRead, nullptr)};
}

}  // namespace

struct ChildProcess::Impl
{
    HANDLE processHandle = nullptr;
    DWORD processId = 0;
    HANDLE stdinWriteHandle = nullptr;
    std::atomic<bool> exited{false};
    std::atomic<bool> exitedSuccessfully{false};
    std::thread monitorThread;
    std::unique_ptr<PipeReader> stdoutPipe;

    ~Impl()
    {
        if (monitorThread.joinable())
        {
            monitorThread.join();
        }

        if (stdinWriteHandle)
        {
            CloseHandle(stdinWriteHandle);
        }

        if (processHandle)
        {
            CloseHandle(processHandle);
        }
    }

    bool IsRunning() const
    {
        if (!processHandle)
        {
            return false;
        }

        if (monitorThread.joinable())
        {
            return !exited.load(std::memory_order_acquire);
        }

        return WaitForSingleObject(processHandle, 0) == WAIT_TIMEOUT;
    }

    void RequestGracefulExit()
    {
        if (!stdinWriteHandle)
        {
            return;
        }

        constexpr char quitCommand[] = "q\n";
        DWORD written = 0;

        WriteFile(stdinWriteHandle, quitCommand, sizeof(quitCommand) - 1, &written, nullptr);
    }

    void EscalateUntilStopped()
    {
        const auto start = std::chrono::steady_clock::now();

        while (IsRunning())
        {
            if (std::chrono::steady_clock::now() - start > kGracefulTimeout)
            {
                TerminateProcess(processHandle, 1);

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

        if (processHandle)
        {
            WaitForSingleObject(processHandle, INFINITE);

            DWORD exitCode = 1;
            GetExitCodeProcess(processHandle, &exitCode);

            exitedSuccessfully.store(exitCode == 0, std::memory_order_relaxed);
        }
    }

    void Stop()
    {
        if (processHandle && IsRunning())
        {
            RequestGracefulExit();

            EscalateUntilStopped();
        }

        ReapOrJoin();
    }

    bool Wait()
    {
        ReapOrJoin();

        return exitedSuccessfully.load(std::memory_order_relaxed);
    }

    void StartMonitorThread(std::function<void(bool)> onExit)
    {
        monitorThread = std::thread(
            [this, onExit = std::move(onExit)]
            {
                WaitForSingleObject(processHandle, INFINITE);

                DWORD exitCode = 1;
                GetExitCodeProcess(processHandle, &exitCode);

                const bool success = exitCode == 0;

                exitedSuccessfully.store(success, std::memory_order_relaxed);
                exited.store(true, std::memory_order_release);

                if (onExit)
                {
                    onExit(success);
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

    auto spawnResult = SpawnProcess(executablePath, arguments, redirect);

    if (!spawnResult)
    {
        return nullptr;
    }

    auto impl = std::make_unique<Impl>();
    impl->processHandle = spawnResult->processHandle;
    impl->processId = spawnResult->processId;
    impl->stdinWriteHandle = spawnResult->stdinWriteHandle;
    if (spawnResult->stdoutReadHandle)
    {
        impl->stdoutPipe = std::make_unique<PipeReader>(reinterpret_cast<std::intptr_t>(spawnResult->stdoutReadHandle));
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
