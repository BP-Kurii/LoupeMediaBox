#pragma once

// Running external programs found at runtime (Ghostscript for EPS;
// the ffmpeg/ffprobe programs as the FFmpeg fallback). No shell is
// involved: arguments are passed as an argv list, so file names can't inject
// commands.

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace lmb::detail {

// The first of `names` found in PATH (Windows: also with ".exe"), "" if none.
std::string findExecutable(const std::vector<std::string>& names);

// Runs `argv` (argv[0] = program path) with stdin/stdout/stderr discarded and
// waits at most `timeoutMs` (then the process is killed). true if it exited with 0.
bool runProcess(const std::vector<std::string>& argv, int timeoutMs, std::string& error);

// A new, unique path in the temporary directory (the file is not created).
std::string temporaryPath(const std::string& suffix);

// A unique path in the temporary directory whose file (if any) is removed with this object.
// A new empty file with a random name in the temporary directory (see TemporaryFile).
std::string createTemporaryFile(const std::string& suffix);

// The file is created at once, exclusively and readable by its owner only (an existing file
// or link of that name is never reused), so nobody else can read or swap the data written to
// it; deleted by the destructor.
struct TemporaryFile {
    explicit TemporaryFile(const std::string& suffix) : path(createTemporaryFile(suffix)) {}
    ~TemporaryFile();
    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;
    const std::string path;
};

// A running program whose stdout is read through a pipe (stdin and stderr
// discarded). The destructor kills it if it still runs.
class ChildProcess {
public:
    static std::unique_ptr<ChildProcess> start(const std::vector<std::string>& argv, std::string& error);
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    // Reads up to `size` bytes, blocking until they are there or the output
    // ends; returns the bytes read (< size only at the end or on kill()).
    std::size_t read(void* buffer, std::size_t size);
    void kill(); // ends the program (any thread; read() returns)

private:
    ChildProcess() = default;
    struct Impl;
    std::unique_ptr<Impl> d_;
};

// Runs `argv` and returns its stdout (at most `maxBytes`); false if it
// can't start, times out or exits with an error.
bool captureOutput(const std::vector<std::string>& argv, int timeoutMs, std::size_t maxBytes, std::string& out, std::string& error);

} // namespace lmb::detail
