// Running external programs (Ghostscript, ffmpeg, ffprobe): no shell, an argument list,
// pipes, a timeout, and temporary files.

#include "io/process.h"

#include "io/file_io.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace lmb::detail {

namespace fs = std::filesystem;

namespace {
std::string toUtf8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
} // namespace

#ifdef _WIN32
namespace {
std::wstring widen(const std::string& s) {
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
// Quoting for CommandLineToArgvW / the MSVC runtime
std::wstring quote(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos)
        return arg;
    std::wstring out = L"\"";
    std::size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"')
            out.append(backslashes * 2 + 1, L'\\');
        else
            out.append(backslashes, L'\\');
        backslashes = 0;
        out += c;
    }
    out.append(backslashes * 2, L'\\');
    out += L'"';
    return out;
}
} // namespace
#endif

std::string findExecutable(const std::vector<std::string>& names) {
    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv)
        return {};
    const std::string path = pathEnv;
#ifdef _WIN32
    const char sep = ';';
#else
    const char sep = ':';
#endif
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t end = path.find(sep, start);
        const std::string dir = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!dir.empty())
            for (const std::string& name : names) {
                std::error_code ec;
                fs::path candidate = pathFromUtf8(dir) / pathFromUtf8(name);
#ifdef _WIN32
                if (candidate.extension().empty())
                    candidate += ".exe";
#endif
                if (fs::is_regular_file(candidate, ec)) {
#ifndef _WIN32
                    if (::access(candidate.c_str(), X_OK) != 0)
                        continue;
#endif
                    return toUtf8(candidate);
                }
            }
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return {};
}

std::string temporaryPath(const std::string& suffix) {
    static std::atomic<unsigned> counter{0};
    std::random_device rd;
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec);
    const std::string name = "lmb-" + std::to_string(rd()) + "-" + std::to_string(counter++) + suffix;
    return toUtf8((ec ? fs::path(".") : dir) / name);
}

std::string createTemporaryFile(const std::string& suffix) {
    std::string path;
    for (int attempt = 0; attempt < 32; ++attempt) {
        path = temporaryPath(suffix);
#ifdef _WIN32
        const HANDLE h = CreateFileW(pathFromUtf8(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                     FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (h != INVALID_HANDLE_VALUE) { // (the account's temporary folder is private to it)
            CloseHandle(h);
            return path;
        }
#else
        const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0) {
            ::close(fd);
            return path;
        }
#endif
    }
    return path; // (writing to it reports the error)
}

TemporaryFile::~TemporaryFile() {
    std::error_code ec;
    fs::remove(pathFromUtf8(path), ec);
}

bool runProcess(const std::vector<std::string>& argv, int timeoutMs, std::string& error) {
    if (argv.empty()) {
        error = "no program";
        return false;
    }
#ifdef _WIN32
    std::wstring cmd;
    for (const std::string& a : argv) {
        if (!cmd.empty())
            cmd += L' ';
        cmd += quote(widen(a));
    }
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    const std::wstring app = widen(argv[0]);
    if (!CreateProcessW(app.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        error = "cannot start " + argv[0];
        return false;
    }
    const DWORD wait = WaitForSingleObject(pi.hProcess, static_cast<DWORD>(timeoutMs));
    DWORD code = 1;
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
        error = argv[0] + " timed out";
    } else {
        GetExitCodeProcess(pi.hProcess, &code);
        if (code != 0)
            error = argv[0] + " failed (exit code " + std::to_string(code) + ")";
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return wait != WAIT_TIMEOUT && code == 0;
#else
    std::vector<char*> args;
    for (const std::string& a : argv)
        args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, argv[0].c_str(), &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (rc != 0) {
        error = "cannot start " + argv[0];
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    int status = 0;
    for (;;) {
        const pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid)
            break;
        if (r < 0) {
            error = "waiting for " + argv[0] + " failed";
            return false;
        }
        if (std::chrono::steady_clock::now() > deadline) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            error = argv[0] + " timed out";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        error = argv[0] + " failed";
        return false;
    }
    return true;
#endif
}

// ---- ChildProcess -----------------------------------------------------------------

#ifdef _WIN32
struct ChildProcess::Impl {
    HANDLE process = nullptr;
    HANDLE out = nullptr; // read end of the stdout pipe
};

std::unique_ptr<ChildProcess> ChildProcess::start(const std::vector<std::string>& argv, std::string& error) {
    if (argv.empty()) {
        error = "no program";
        return nullptr;
    }
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 1 << 20)) {
        error = "cannot create a pipe";
        return nullptr;
    }
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0); // only the write end goes to the child
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    std::wstring cmd;
    for (const std::string& a : argv) {
        if (!cmd.empty())
            cmd += L' ';
        cmd += quote(widen(a));
    }
    STARTUPINFOEXW six{};
    STARTUPINFOW& si = six.StartupInfo;
    si.cb = sizeof six;
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nul;
    si.hStdOutput = writeEnd;
    si.hStdError = nul;
    // The child inherits only its own handles. Without the list it would inherit every
    // inheritable handle of this process, among them the write ends of other children's
    // pipes (two decoders start at once): such a pipe reports its end only when every
    // process holding its write end has exited, so a killed ffmpeg's reader would block.
    HANDLE inherit[2] = {writeEnd, nul};
    const DWORD inheritCount = nul != INVALID_HANDLE_VALUE ? 2 : 1;
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrBuffer(attrSize);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuffer.data());
    const bool initialized = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) != FALSE;
    const bool listed = initialized &&
                        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, inheritCount * sizeof(HANDLE), nullptr, nullptr);
    if (listed)
        six.lpAttributeList = attrs;
    PROCESS_INFORMATION pi{};
    const std::wstring app = widen(argv[0]);
    const BOOL ok = CreateProcessW(app.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | (listed ? EXTENDED_STARTUPINFO_PRESENT : 0), nullptr, nullptr, &si, &pi);
    if (initialized)
        DeleteProcThreadAttributeList(attrs);
    CloseHandle(writeEnd);
    if (nul != INVALID_HANDLE_VALUE)
        CloseHandle(nul);
    if (!ok) {
        CloseHandle(readEnd);
        error = "cannot start " + argv[0];
        return nullptr;
    }
    CloseHandle(pi.hThread);
    std::unique_ptr<ChildProcess> p(new ChildProcess());
    p->d_ = std::make_unique<Impl>();
    p->d_->process = pi.hProcess;
    p->d_->out = readEnd;
    return p;
}

ChildProcess::~ChildProcess() {
    kill();
    WaitForSingleObject(d_->process, 5000);
    CloseHandle(d_->out);
    CloseHandle(d_->process);
}

std::size_t ChildProcess::read(void* buffer, std::size_t size) {
    std::size_t done = 0;
    auto* p = static_cast<char*>(buffer);
    while (done < size) {
        DWORD n = 0;
        const DWORD want = static_cast<DWORD>(std::min<std::size_t>(size - done, 1u << 30));
        if (!ReadFile(d_->out, p + done, want, &n, nullptr) || n == 0)
            break; // end of output (broken pipe) or killed
        done += n;
    }
    return done;
}

void ChildProcess::kill() { TerminateProcess(d_->process, 1); }
#else
struct ChildProcess::Impl {
    pid_t pid = 0;
    int out = -1; // read end of the stdout pipe
    std::atomic<bool> reaped{false};
};

std::unique_ptr<ChildProcess> ChildProcess::start(const std::vector<std::string>& argv, std::string& error) {
    if (argv.empty()) {
        error = "no program";
        return nullptr;
    }
    // (posix_spawn reports a missing program only where the C library learns of the failed
    // exec; under emulators like qemu-user, and with some older C libraries, it does not)
    if (::access(argv[0].c_str(), X_OK) != 0) {
        error = "cannot start " + argv[0];
        return nullptr;
    }
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) {
        error = "cannot create a pipe";
        return nullptr;
    }
    std::vector<char*> args;
    for (const std::string& a : argv)
        args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, fds[1], 1); // dup2 clears close-on-exec on the new descriptor
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, argv[0].c_str(), &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(fds[1]);
    if (rc != 0) {
        ::close(fds[0]);
        error = "cannot start " + argv[0];
        return nullptr;
    }
    std::unique_ptr<ChildProcess> p(new ChildProcess());
    p->d_ = std::make_unique<Impl>();
    p->d_->pid = pid;
    p->d_->out = fds[0];
    return p;
}

ChildProcess::~ChildProcess() {
    kill();
    int status = 0;
    waitpid(d_->pid, &status, 0);
    ::close(d_->out);
}

std::size_t ChildProcess::read(void* buffer, std::size_t size) {
    std::size_t done = 0;
    auto* p = static_cast<char*>(buffer);
    while (done < size) {
        const ssize_t n = ::read(d_->out, p + done, size - done);
        if (n > 0) {
            done += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        break; // end of output, or killed
    }
    return done;
}

void ChildProcess::kill() { ::kill(d_->pid, SIGKILL); } // the pid stays ours until the destructor reaps it
#endif

bool captureOutput(const std::vector<std::string>& argv, int timeoutMs, std::size_t maxBytes, std::string& out, std::string& error) {
    out.clear();
    std::unique_ptr<ChildProcess> p = ChildProcess::start(argv, error);
    if (!p)
        return false;
    // a watchdog ends a hanging program
    std::mutex m;
    std::condition_variable cv;
    bool finished = false, timedOut = false;
    std::thread watchdog([&] {
        std::unique_lock<std::mutex> lock(m);
        if (!cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return finished; })) {
            timedOut = true;
            p->kill();
        }
    });
    char buf[4096];
    for (;;) {
        const std::size_t n = p->read(buf, sizeof buf);
        if (out.size() < maxBytes)
            out.append(buf, std::min(n, maxBytes - out.size()));
        if (n < sizeof buf)
            break;
    }
    {
        std::lock_guard<std::mutex> lock(m);
        finished = true;
    }
    cv.notify_all();
    watchdog.join();
    if (timedOut) {
        error = argv[0] + " timed out";
        return false;
    }
    return true;
}

} // namespace lmb::detail
