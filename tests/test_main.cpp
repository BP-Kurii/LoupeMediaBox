#include <cstdlib>
#include <string>

#ifndef _WIN32
#  include <csignal>
#  include <cstdio>
#  include <execinfo.h>
#  include <sys/prctl.h>
#  include <ucontext.h>
#  include <unistd.h>
#endif

#include "lmbtest.h"

#ifndef _WIN32
namespace {
// A crash prints its call stack (no debugger needed; resolve the addresses with
// addr2line -e lmb_tests -f -C <address - load base>).
void onCrash(int sig, siginfo_t* info, void* context) {
    char line[256];
#  if defined(__x86_64__)
    // where it happened, even when the stack can't be unwound (a jump to a bad address):
    // the instruction pointer and the return address on the stack (the call site)
    const auto* uc = static_cast<const ucontext_t*>(context);
    const auto rip = static_cast<unsigned long long>(uc->uc_mcontext.gregs[REG_RIP]);
    const auto rsp = static_cast<unsigned long long>(uc->uc_mcontext.gregs[REG_RSP]);
    const int len = std::snprintf(line, sizeof line, "\n*** crash: signal %d, address %p, rip 0x%llx, [rsp] 0x%llx\n", sig, info->si_addr, rip,
                                  *reinterpret_cast<const unsigned long long*>(rsp));
#  else
    (void)context;
    const int len = std::snprintf(line, sizeof line, "\n*** crash: signal %d, address %p\n", sig, info->si_addr);
#  endif
    (void)!write(2, line, static_cast<std::size_t>(len));
#  if defined(__x86_64__)
    // the frame pointer chain (debug builds keep it): the callers even after a jump to 0
    auto rbp = static_cast<unsigned long long>(uc->uc_mcontext.gregs[REG_RBP]);
    for (int i = 0; i < 16 && rbp > 4096 && (rbp & 7) == 0; ++i) {
        const auto* fp = reinterpret_cast<const unsigned long long*>(rbp);
        const int l2 = std::snprintf(line, sizeof line, "  caller 0x%llx\n", fp[1]);
        (void)!write(2, line, static_cast<std::size_t>(l2));
        if (fp[0] <= rbp)
            break;
        rbp = fp[0];
    }
    {
        char maps[256];
        char name[17] = {};
        prctl(PR_GET_NAME, name, 0, 0, 0);
        const int l3 = std::snprintf(maps, sizeof maps, "  (thread %ld \"%s\"%s)\n", static_cast<long>(gettid()), name,
                                     gettid() == getpid() ? ", the main thread" : "");
        (void)!write(2, maps, static_cast<std::size_t>(l3));
    }
    // the stack around the crash: return addresses in it show where the code came from
    // (compare with the load base printed by the backtrace below)
    {
        const auto* sp = reinterpret_cast<const unsigned long long*>(rsp);
        for (int i = 0; i < 24; i += 4) {
            const int l4 = std::snprintf(line, sizeof line, "  rsp+%03x: %016llx %016llx %016llx %016llx\n", i * 8, sp[i], sp[i + 1],
                                         sp[i + 2], sp[i + 3]);
            (void)!write(2, line, static_cast<std::size_t>(l4));
        }
    }
#  endif
    void* frames[64];
    backtrace_symbols_fd(frames, backtrace(frames, 64), 2);
    signal(sig, SIG_DFL);
    raise(sig);
}
} // namespace
#endif

int main(int argc, char** argv) {
#ifndef _WIN32
    struct sigaction sa {};
    sa.sa_sigaction = onCrash;
    sa.sa_flags = SA_SIGINFO;
    for (int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT})
        sigaction(sig, &sa, nullptr);
#endif
    // tests never make sound: the audio mixer runs against the silent null device.
    // Tests never touch the GPU either (an ML training may be using it): hardware
    // decoding is off for the whole run unless LMB_TEST_HWDEC=1 asks for the
    // hardware tests (run by hand only, see test_hwdec.cpp)
    const char* hw = std::getenv("LMB_TEST_HWDEC");
    const bool gpu = hw && std::string(hw) == "1";
#ifdef _WIN32
    _putenv_s("LMB_AUDIO", "none");
    if (!gpu)
        _putenv_s("LMB_HWDEC", "");
#else
    setenv("LMB_AUDIO", "none", 1);
    if (!gpu)
        unsetenv("LMB_HWDEC");
#endif
    return lmbtest::runAll(argc, argv);
}
