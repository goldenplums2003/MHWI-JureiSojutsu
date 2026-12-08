#include "hwwatch.h"
#include "log.h"

#include <windows.h>
#include <atomic>
#include <cstring>
#include <string>
#include <vector>

namespace hwwatch {
namespace {

constexpr std::uintptr_t kTextLo = 0x140001000, kTextHi = 0x142D00000;   // 游戏代码段（无 ASLR）
constexpr int kMaxHits = 48;

struct Hit {
    std::uintptr_t rip;
    std::uintptr_t stack[4];
    float value;
};
Hit g_hits[kMaxHits];
std::atomic<int> g_count{0};
int g_flushed = 0;
std::atomic<std::uintptr_t> g_addr{0};
std::string g_what;
PVOID g_veh = nullptr;

LONG CALLBACK OnException(EXCEPTION_POINTERS* e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = e->ContextRecord;
    if (!(c->Dr6 & 1)) return EXCEPTION_CONTINUE_SEARCH;   // 不是 DR0 触发的
    c->Dr6 &= ~0xFULL;
    int n = g_count.load();
    if (n < kMaxHits && g_count.compare_exchange_strong(n, n + 1)) {
        Hit& h = g_hits[n];
        h.rip = c->Rip;                         // 写断点是陷阱：Rip 是写之后的下一条指令
        h.value = *reinterpret_cast<const float*>(g_addr.load());
        int k = 0;
        const std::uintptr_t* sp = reinterpret_cast<const std::uintptr_t*>(c->Rsp);
        for (int i = 0; i < 64 && k < 4; ++i)   // 栈上像返回地址的值（落在游戏代码段里的）
            if (sp[i] >= kTextLo && sp[i] < kTextHi) h.stack[k++] = sp[i];
        for (; k < 4; ++k) h.stack[k] = 0;
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

// 本进程的线程 ID。Toolhelp 快照在这个游戏里被 mhw.dll 改成返回失败，用 NtQuerySystemInformation
std::vector<DWORD> Threads()
{
    using Fn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
    static const Fn q = reinterpret_cast<Fn>(::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    std::vector<DWORD> out;
    if (!q) return out;
    std::vector<unsigned char> buf(1 << 20);
    ULONG need = 0;
    for (int tries = 0; tries < 4; ++tries) {
        const LONG st = q(5 /* SystemProcessInformation */, buf.data(), static_cast<ULONG>(buf.size()), &need);
        if (st == 0) break;
        if (st != static_cast<LONG>(0xC0000004)) return out;   // 不是 STATUS_INFO_LENGTH_MISMATCH
        buf.resize(need + (1 << 16));
    }
    const DWORD pid = ::GetCurrentProcessId();
    std::size_t off = 0;
    for (;;) {
        const unsigned char* p = buf.data() + off;
        ULONG next, nThreads;
        std::uintptr_t procId;
        std::memcpy(&next, p, 4);
        std::memcpy(&nThreads, p + 4, 4);
        std::memcpy(&procId, p + 0x50, 8);
        if (procId == pid) {
            for (ULONG i = 0; i < nThreads; ++i) {   // SYSTEM_THREAD_INFORMATION 每个 0x50 字节，ClientId.UniqueThread 在 +0x30
                std::uintptr_t tid;
                std::memcpy(&tid, p + 0x100 + i * 0x50 + 0x30, 8);
                out.push_back(static_cast<DWORD>(tid));
            }
            break;
        }
        if (!next) break;
        off += next;
    }
    return out;
}

int SetAll(std::uintptr_t addr)
{
    int ok = 0;
    const DWORD self = ::GetCurrentThreadId();
    for (DWORD tid : Threads()) {
        if (tid == self) continue;
        HANDLE t = ::OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, tid);
        if (!t) continue;
        if (::SuspendThread(t) != static_cast<DWORD>(-1)) {
            CONTEXT c{};
            c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (::GetThreadContext(t, &c)) {
                c.Dr7 &= ~(0x3ULL | (0xFULL << 16));                       // DR0 的使能、类型、长度
                if (addr) {
                    c.Dr0 = addr;
                    c.Dr7 |= 0x1ULL | (0x1ULL << 16) | (0x3ULL << 18);    // 本地使能，写，4 字节
                } else {
                    c.Dr0 = 0;
                }
                if (::SetThreadContext(t, &c)) ++ok;
            }
            ::ResumeThread(t);
        }
        ::CloseHandle(t);
    }
    return ok;
}

} // namespace

bool Arm(std::uintptr_t addr, const char* what)
{
    if (!addr || (addr & 3) || g_addr.load()) return false;
    if (!g_veh) g_veh = ::AddVectoredExceptionHandler(1, OnException);
    if (!g_veh) return false;
    g_what = what;
    g_addr = addr;
    const int n = SetAll(addr);
    Log("诊断：%s 上已下写断点（%p，%d 个线程）", what, reinterpret_cast<void*>(addr), n);
    return n > 0;
}

void Disarm()
{
    if (!g_addr.load()) return;
    const int n = SetAll(0);
    Flush();
    Log("诊断：%s 上的写断点已撤（%d 个线程）", g_what.c_str(), n);
    g_addr = 0;
}

std::uintptr_t Armed() { return g_addr.load(); }

void Flush()
{
    const int n = g_count.load();
    for (; g_flushed < n; ++g_flushed) {
        const Hit& h = g_hits[g_flushed];
        Log("诊断：%s 被写成 %.1f，写入指令之后 %p，栈上 %p %p %p %p", g_what.c_str(), h.value, reinterpret_cast<void*>(h.rip),
            reinterpret_cast<void*>(h.stack[0]), reinterpret_cast<void*>(h.stack[1]), reinterpret_cast<void*>(h.stack[2]),
            reinterpret_cast<void*>(h.stack[3]));
    }
}

} // namespace hwwatch
