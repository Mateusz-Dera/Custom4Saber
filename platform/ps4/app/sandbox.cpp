#include "sandbox.hpp"

#include <cstdint>
#include <cstring>
#include <mutex>

// Indirect system call (number in the first argument). Returns -1 on an error.
extern "C" long c4s_syscall(long number, ...);
__asm__(".att_syntax prefix\n"
        ".globl c4s_syscall\n"
        "c4s_syscall:\n"
        "  movq $0, %rax\n"
        "  movq %rcx, %r10\n"
        "  syscall\n"
        "  jb 1f\n"
        "  retq\n"
        "1:\n"
        "  movq $-1, %rax\n"
        "  retq\n");

namespace {

// GoldHEN's command call and the saved state it fills (GoldHEN Plugins SDK, GoldHEN.h).
constexpr long kGoldhenCall = 500, kJailbreak = 2, kUnjailbreak = 3;
struct JailbreakBackup {
    uint32_t uid, ruid, rgid, groups;
    uint64_t paid;
    uint64_t caps[2];
    void* prison;
    void* cdir;
    void* jdir;
    void* rdir;
};

std::mutex g_mu;
JailbreakBackup g_backup;

}  // namespace

OutsideSandbox::OutsideSandbox() {
    g_mu.lock();
    std::memset(&g_backup, 0, sizeof(g_backup));
    ok_ = c4s_syscall(kGoldhenCall, kJailbreak, &g_backup) == 0;
}

OutsideSandbox::~OutsideSandbox() {
    if (ok_) c4s_syscall(kGoldhenCall, kUnjailbreak, &g_backup);
    g_mu.unlock();
}
