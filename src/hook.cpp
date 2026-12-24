#include "hook.h"

#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <string>
#include <vector>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace hook {
namespace {

std::uintptr_t g_arena = 0;
std::size_t g_arenaSize = 0;
std::size_t g_arenaUsed = 0;
bool g_far = false;
// 跳板区：[g_caveLo, g_caveNext + 16) 还没用，从高往低分（别的工具找空白一般从低往高）
std::uintptr_t g_caveLo = 0, g_caveNext = 0;
std::mutex g_mx;

bool AllZero(std::uintptr_t a, std::size_t n)
{
    const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(a);
    for (std::size_t i = 0; i < n; ++i)
        if (p[i]) return false;
    return true;
}

// .text 的 VirtualSize 之后到页尾：映射成和代码一样可执行、内容是 0、镜像里没人用
void SetCaveAfter(std::uintptr_t hi)
{
    const std::uintptr_t lo = (hi + 16 + 15) & ~std::uintptr_t(15);   // 和最后一条指令隔开 16 字节
    const std::uintptr_t end = (hi + 0xFFF) & ~std::uintptr_t(0xFFF);
    MEMORY_BASIC_INFORMATION mbi{};
    const bool exec = ::VirtualQuery(reinterpret_cast<void*>(hi), &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT &&
                      (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
    if (!exec || end < lo + 16) { g_caveLo = g_caveNext = 0; return; }
    g_caveLo = lo;
    g_caveNext = end - 16;
}

// 在跳板区放一条远跳，返回跳板地址（0 = 没地方了）。调用方持锁。
std::uintptr_t RelayLocked(std::uintptr_t to)
{
    for (; g_caveLo && g_caveNext >= g_caveLo; g_caveNext -= 16) {
        const std::uintptr_t a = g_caveNext;
        if (!AllZero(a, 16)) continue;   // 被别人用了：跳过
        std::uint8_t r[16] = {0xFF, 0x25, 0, 0, 0, 0};   // jmp [rip+0]
        std::memcpy(r + 6, &to, 8);
        r[14] = r[15] = 0xCC;
        DWORD old = 0;
        if (!::VirtualProtect(reinterpret_cast<void*>(a), 16, PAGE_EXECUTE_READWRITE, &old)) return 0;
        std::memcpy(reinterpret_cast<void*>(a), r, 16);
        DWORD tmp = 0;
        ::VirtualProtect(reinterpret_cast<void*>(a), 16, old, &tmp);
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(a), 16);
        g_caveNext -= 16;
        return a;
    }
    return 0;
}

bool InRel32(std::uintptr_t from, std::uintptr_t to)
{
    const std::int64_t d = (std::int64_t)to - (std::int64_t)from;
    return d >= INT32_MIN && d <= INT32_MAX;
}

std::uintptr_t TryAllocAt(std::uintptr_t addr, std::size_t size)
{
    void* p = ::VirtualAlloc(reinterpret_cast<void*>(addr), size,
                             MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    return reinterpret_cast<std::uintptr_t>(p);
}

int HexNibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

bool InitArena(std::uintptr_t lo, std::uintptr_t hi, std::size_t size, bool forceFar)
{
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_arena) return true;
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const std::uintptr_t gran = si.dwAllocationGranularity;   // 64KB

    // 先往模块下面找（CT 用的就是 0x13FF80000），再往上面找。整段都要在 rel32 内。
    const std::uintptr_t span = 0x70000000;   // 留余量，别贴着 2GB 边
    for (std::uintptr_t a = (lo - gran) & ~(gran - 1); !forceFar && a > gran && lo - a < span; a -= gran) {
        if (!InRel32(a, hi) || !InRel32(a + size, lo)) continue;
        if (std::uintptr_t p = TryAllocAt(a, size)) { g_arena = p; break; }
    }
    if (!g_arena && !forceFar) {
        for (std::uintptr_t a = (hi + gran) & ~(gran - 1); a - hi < span; a += gran) {
            if (!InRel32(lo, a + size)) break;
            if (std::uintptr_t p = TryAllocAt(a, size)) { g_arena = p; break; }
        }
    }
    if (!g_arena) {
        // 附近全被占了（游戏起来后会一大片一大片地预留）：内存随便放，挂钩走 .text 尾部的跳板
        g_arena = reinterpret_cast<std::uintptr_t>(
            ::VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT | MEM_TOP_DOWN, PAGE_EXECUTE_READWRITE));
        if (!g_arena) return false;
        g_far = true;
        SetCaveAfter(hi);
    }
    g_arenaSize = size;
    g_arenaUsed = 0;
    std::memset(reinterpret_cast<void*>(g_arena), 0xCC, size);
    return true;
}

std::uintptr_t ArenaBase() { return g_arena; }
bool ArenaFar() { return g_far; }

std::size_t CaveFree()
{
    std::lock_guard<std::mutex> lk(g_mx);
    return (g_caveLo && g_caveNext >= g_caveLo) ? g_caveNext + 16 - g_caveLo : 0;
}

void TestSetCave(std::uintptr_t lo, std::uintptr_t hi)
{
    std::lock_guard<std::mutex> lk(g_mx);
    g_caveLo = (lo + 15) & ~std::uintptr_t(15);
    g_caveNext = (hi & ~std::uintptr_t(15)) - 16;
}

std::uintptr_t Commit(const Emitter& e)
{
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_arena) return 0;
    const std::size_t at = (g_arenaUsed + 15) & ~std::size_t(15);
    if (at + e.size() > g_arenaSize) return 0;
    std::memcpy(reinterpret_cast<void*>(g_arena + at), e.bytes().data(), e.size());
    g_arenaUsed = at + e.size();
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(g_arena + at), e.size());
    return g_arena + at;
}

bool WriteMem(std::uintptr_t addr, const void* bytes, std::size_t n)
{
    // 别的插件可能同时在改同一页：它改完把页还原成只读，我们这时候直接写就崩（12-24 Better-IN-Q 和咒灵操术
    // 启动时前后几毫秒改同一张 DirectInput 虚表撞上过）。交给系统写，写不进去只返回失败，隔一会儿重来
    constexpr DWORD kExec = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    void* const at = reinterpret_cast<void*>(addr);
    for (int i = 0; i < 100; ++i) {
        DWORD old = 0, tmp = 0;
        if (!::VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old)) return false;
        SIZE_T done = 0;
        const bool ok = ::WriteProcessMemory(::GetCurrentProcess(), at, bytes, n, &done) && done == n;
        // 数据页不还原成只读：别的插件可能正写到一半，还原了崩的就是它
        ::VirtualProtect(at, n, (old & kExec) ? old : PAGE_READWRITE, &tmp);
        if (ok) {
            ::FlushInstructionCache(::GetCurrentProcess(), at, n);
            return true;
        }
        ::Sleep(i < 20 ? 0 : 1);
    }
    return false;
}

bool PatchJump(std::uintptr_t site, std::size_t len, std::uintptr_t stub)
{
    if (len < 5 || len > 16 || !stub) return false;
    if (!InRel32(site + 5, stub)) {   // arena 太远：经 .text 尾部的跳板过去
        std::lock_guard<std::mutex> lk(g_mx);
        stub = RelayLocked(stub);
        if (!stub || !InRel32(site + 5, stub)) return false;
    }
    std::uint8_t p[16];
    p[0] = 0xE9;
    const std::int32_t rel = (std::int32_t)((std::int64_t)stub - (std::int64_t)(site + 5));
    std::memcpy(p + 1, &rel, 4);
    for (std::size_t i = 5; i < len; ++i) p[i] = 0x90;
    return WriteMem(site, p, len);
}

bool InstallCtxHook(std::uintptr_t site, std::size_t len, Handler h,
                    const std::uint8_t* displaced, std::size_t dlen)
{
    Emitter e(256);
    // ---- 保存现场 ----
    e.b({0x9C});                                        // pushfq
    e.b({0x50, 0x51, 0x52, 0x53, 0x55, 0x56, 0x57});    // push rax rcx rdx rbx rbp rsi rdi
    for (std::uint8_t r = 0; r < 8; ++r) e.b({0x41, std::uint8_t(0x50 + r)});   // push r8..r15
    e.b({0x48, 0x89, 0xE5});                            // mov rbp, rsp      (rbp = &Ctx)
    e.b({0x48, 0x83, 0xEC, 0x60});                      // sub rsp, 0x60
    e.b({0x48, 0x83, 0xE4, 0xF0});                      // and rsp, -16
    for (std::uint8_t n = 0; n < 6; ++n)                // movdqa [rsp+n*16], xmmN
        e.b({0x66, 0x0F, 0x7F, std::uint8_t(0x44 | (n << 3)), 0x24, std::uint8_t(n * 16)});
    e.b({0x48, 0x83, 0xEC, 0x20});                      // sub rsp, 0x20     (shadow space)
    e.b({0x48, 0x89, 0xE9});                            // mov rcx, rbp
    e.b({0x48, 0xB8}).u64(reinterpret_cast<std::uint64_t>(h));   // mov rax, handler
    e.b({0xFF, 0xD0});                                  // call rax
    e.b({0x48, 0x83, 0xC4, 0x20});                      // add rsp, 0x20
    for (std::uint8_t n = 0; n < 6; ++n)                // movdqa xmmN, [rsp+n*16]
        e.b({0x66, 0x0F, 0x6F, std::uint8_t(0x44 | (n << 3)), 0x24, std::uint8_t(n * 16)});
    e.b({0x48, 0x89, 0xEC});                            // mov rsp, rbp
    for (int r = 7; r >= 0; --r) e.b({0x41, std::uint8_t(0x58 + r)});   // pop r15..r8
    e.b({0x5F, 0x5E, 0x5D, 0x5B, 0x5A, 0x59, 0x58});    // pop rdi rsi rbp rbx rdx rcx rax
    e.b({0x9D});                                        // popfq
    // ---- 被覆盖的原指令，然后回去 ----
    e.raw(displaced, dlen);
    e.jmpAbs(site + len);

    const std::uintptr_t stub = Commit(e);
    return stub && PatchJump(site, len, stub);
}

bool InstallEntryHook(std::uintptr_t site, std::size_t len, SkipHandler h,
                      const std::uint8_t* displaced, std::size_t dlen)
{
    // 恢复现场：两条出口共用（handler 改过的寄存器在这里写回）
    Emitter restore(128);
    for (std::uint8_t n = 0; n < 6; ++n)
        restore.b({0x66, 0x0F, 0x6F, std::uint8_t(0x44 | (n << 3)), 0x24, std::uint8_t(n * 16)});
    restore.b({0x48, 0x89, 0xEC});                                   // mov rsp, rbp
    for (int r = 7; r >= 0; --r) restore.b({0x41, std::uint8_t(0x58 + r)});
    restore.b({0x5F, 0x5E, 0x5D, 0x5B, 0x5A, 0x59, 0x58});
    restore.b({0x9D});

    Emitter go(64);                                                  // 照常执行：原指令 + 跳回
    go.raw(restore.bytes().data(), restore.size());
    go.raw(displaced, dlen);
    go.jmpAbs(site + len);

    Emitter e(320);
    e.b({0x9C});
    e.b({0x50, 0x51, 0x52, 0x53, 0x55, 0x56, 0x57});
    for (std::uint8_t r = 0; r < 8; ++r) e.b({0x41, std::uint8_t(0x50 + r)});
    e.b({0x48, 0x89, 0xE5});
    e.b({0x48, 0x83, 0xEC, 0x60});
    e.b({0x48, 0x83, 0xE4, 0xF0});
    for (std::uint8_t n = 0; n < 6; ++n)
        e.b({0x66, 0x0F, 0x7F, std::uint8_t(0x44 | (n << 3)), 0x24, std::uint8_t(n * 16)});
    e.b({0x48, 0x83, 0xEC, 0x20});
    e.b({0x48, 0x89, 0xE9});
    e.b({0x48, 0xB8}).u64(reinterpret_cast<std::uint64_t>(h));
    e.b({0xFF, 0xD0});
    e.b({0x48, 0x83, 0xC4, 0x20});
    e.b({0x84, 0xC0});                                               // test al, al
    e.b({0x0F, 0x85}).u32((std::uint32_t)go.size());                 // jnz 跳过 go 段 → 直接返回
    e.raw(go.bytes().data(), go.size());
    e.raw(restore.bytes().data(), restore.size());                   // 返回：rax 用 handler 写进 Ctx 的值
    e.b({0xC3});                                                     // ret（site 是函数开头，栈上就是返回地址）

    const std::uintptr_t stub = Commit(e);
    return stub && PatchJump(site, len, stub);
}

bool InstallBranchHook(std::uintptr_t site, std::size_t len, SkipHandler h,
                       const std::uint8_t* displaced, std::size_t dlen, std::uintptr_t alt)
{
    Emitter restore(128);
    for (std::uint8_t n = 0; n < 6; ++n)
        restore.b({0x66, 0x0F, 0x6F, std::uint8_t(0x44 | (n << 3)), 0x24, std::uint8_t(n * 16)});
    restore.b({0x48, 0x89, 0xEC});
    for (int r = 7; r >= 0; --r) restore.b({0x41, std::uint8_t(0x58 + r)});
    restore.b({0x5F, 0x5E, 0x5D, 0x5B, 0x5A, 0x59, 0x58});
    restore.b({0x9D});

    Emitter go(96);                                                  // 照常执行：原指令 + 跳回
    go.raw(restore.bytes().data(), restore.size());
    go.raw(displaced, dlen);
    go.jmpAbs(site + len);

    Emitter e(320);
    e.b({0x9C});
    e.b({0x50, 0x51, 0x52, 0x53, 0x55, 0x56, 0x57});
    for (std::uint8_t r = 0; r < 8; ++r) e.b({0x41, std::uint8_t(0x50 + r)});
    e.b({0x48, 0x89, 0xE5});
    e.b({0x48, 0x83, 0xEC, 0x60});
    e.b({0x48, 0x83, 0xE4, 0xF0});
    for (std::uint8_t n = 0; n < 6; ++n)
        e.b({0x66, 0x0F, 0x7F, std::uint8_t(0x44 | (n << 3)), 0x24, std::uint8_t(n * 16)});
    e.b({0x48, 0x83, 0xEC, 0x20});
    e.b({0x48, 0x89, 0xE9});
    e.b({0x48, 0xB8}).u64(reinterpret_cast<std::uint64_t>(h));
    e.b({0xFF, 0xD0});
    e.b({0x48, 0x83, 0xC4, 0x20});
    e.b({0x84, 0xC0});                                               // test al, al
    e.b({0x0F, 0x85}).u32((std::uint32_t)go.size());                 // jnz 跳过 go 段 → 改道
    e.raw(go.bytes().data(), go.size());
    e.raw(restore.bytes().data(), restore.size());
    e.jmpAbs(alt);

    const std::uintptr_t stub = Commit(e);
    return stub && PatchJump(site, len, stub);
}

bool InstallCallGate(std::uintptr_t site, volatile std::int32_t* flag,
                     std::int32_t skipWhen, std::int32_t setOnSkip)
{
    const std::uint8_t* s = reinterpret_cast<const std::uint8_t*>(site);
    if (s[0] != 0xE8) return false;
    std::int32_t rel = 0;
    std::memcpy(&rel, s + 1, 4);
    const std::uintptr_t target = site + 5 + (std::intptr_t)rel;
    if (skipWhen < -128 || skipWhen > 127) return false;

    Emitter e(64);
    e.b({0x50});                                                         // push rax
    e.b({0x48, 0xB8}).u64(reinterpret_cast<std::uint64_t>(flag));        // mov rax, flag
    e.b({0x83, 0x38, std::uint8_t(skipWhen)});                           // cmp dword [rax], skipWhen
    if (setOnSkip >= 0) {
        e.b({0x75, 0x06});                                               // jne +6
        e.b({0xC7, 0x00}).u32((std::uint32_t)setOnSkip);                 // mov dword [rax], setOnSkip
    }                                                                    // （mov 不动标志位）
    e.b({0x58});                                                         // pop rax
    e.b({0x74, 0x10});                                                   // je skip（跳过下面 16 字节）
    e.callAbs(target);                                                   // call 原目标
    e.jmpAbs(site + 5);                                                  // skip: 回去
    const std::uintptr_t stub = Commit(e);
    return stub && PatchJump(site, 5, stub);
}

namespace {

// ModRM（和后面的 SIB、位移）占几个字节；mod=00 rm=101 是 RIP 相对
std::size_t ModRmLength(const std::uint8_t* p, bool* ripRel)
{
    const std::uint8_t mod = p[0] >> 6, rm = p[0] & 7;
    std::size_t n = 1;
    if (mod == 3) return n;
    if (rm == 4) {
        const std::uint8_t base = p[1] & 7;
        ++n;
        if (mod == 0 && base == 5) n += 4;
    } else if (mod == 0 && rm == 5) {
        if (ripRel) *ripRel = true;
        n += 4;
    }
    if (mod == 1) n += 1;
    if (mod == 2) n += 4;
    return n;
}

} // namespace

std::size_t InsnLength(const std::uint8_t* p, bool* ripRel, bool* branch)
{
    if (ripRel) *ripRel = false;
    if (branch) *branch = false;
    const std::uint8_t* q = p;
    bool op16 = false;
    while (*q == 0x66 || *q == 0xF2 || *q == 0xF3) { op16 |= (*q == 0x66); ++q; }
    bool rexW = false;
    if ((*q & 0xF0) == 0x40) { rexW = (*q & 8) != 0; ++q; }
    const std::uint8_t op = *q++;
    const std::size_t imm32 = (op16 && !rexW) ? 2 : 4;   // REX.W 优先于 66：立即数还是 4 字节
    auto modrm = [&](std::size_t imm) { return (std::size_t)(q - p) + ModRmLength(q, ripRel) + imm; };
    auto jump = [&]() -> std::size_t { if (branch) *branch = true; return 0; };

    // VEX（AVX 指令，开头存 xmm 时会见到）：C5 一个字节、C4 两个字节，后面 opcode + ModRM
    if (op == 0xC5 || op == 0xC4) {
        int map = 1;
        if (op == 0xC4) { map = *q & 0x1F; q += 2; } else { q += 1; }
        const std::uint8_t vop = *q++;
        if (map == 1 && vop == 0x77) return q - p;                             // vzeroupper / vzeroall：没有 ModRM
        if (map == 3) return modrm(1);
        if (map == 1 && ((vop >= 0x70 && vop <= 0x73) || vop == 0xC2 || vop == 0xC4 || vop == 0xC5 || vop == 0xC6))
            return modrm(1);   // 带 imm8 的（vpshufd、vcmpps、vpinsrw、vpextrw、vshufps）
        if (map == 1 || map == 2) return modrm(0);
        return 0;
    }
    if (op == 0x0F) {
        const std::uint8_t o2 = *q++;
        if (o2 >= 0x80 && o2 <= 0x8F) return jump();                          // jcc rel32
        if (o2 == 0x77) return q - p;                                         // emms：没有 ModRM
        if (o2 == 0x38) { ++q; return modrm(0); }
        if (o2 == 0x3A) { ++q; return modrm(1); }
        if ((o2 >= 0x70 && o2 <= 0x73) || o2 == 0xC2 || o2 == 0xC6 || o2 == 0xBA) return modrm(1);
        if ((o2 >= 0x10 && o2 <= 0x18) || o2 == 0x1F || (o2 >= 0x28 && o2 <= 0x2F) || (o2 >= 0x40 && o2 <= 0x4F) ||
            (o2 >= 0x51 && o2 <= 0x7F) || (o2 >= 0x90 && o2 <= 0x9F) || o2 == 0xAF || o2 == 0xB6 || o2 == 0xB7 ||
            o2 == 0xBE || o2 == 0xBF || (o2 >= 0xD0 && o2 <= 0xFE))
            return modrm(0);
        return 0;
    }
    if (op >= 0x50 && op <= 0x5F) return q - p;                                // push / pop
    if (op >= 0x90 && op <= 0x99) return q - p;                                // nop / xchg / cdq
    if (op < 0x40 && (op & 7) <= 3) return modrm(0);                           // add/or/adc/sbb/and/sub/xor/cmp r/m
    if (op < 0x40 && (op & 7) == 4) return (q - p) + 1;                        //   al, imm8
    if (op < 0x40 && (op & 7) == 5) return (q - p) + imm32;                    //   eax, imm32
    if (op == 0x63 || (op >= 0x84 && op <= 0x8B) || op == 0x8D) return modrm(0);
    if (op == 0x68) return (q - p) + 4;
    if (op == 0x6A || op == 0xA8 || (op >= 0xB0 && op <= 0xB7)) return (q - p) + 1;
    if (op == 0x69 || op == 0x81 || op == 0xC7) return modrm(imm32);
    if (op == 0x6B || op == 0x80 || op == 0x83 || op == 0xC0 || op == 0xC1 || op == 0xC6) return modrm(1);
    if (op == 0xA9) return (q - p) + imm32;
    if (op >= 0xB8 && op <= 0xBF) return (q - p) + (rexW ? 8 : imm32);
    if (op >= 0xD0 && op <= 0xD3) return modrm(0);
    if (op == 0xF6 || op == 0xF7) {
        const std::uint8_t reg = (*q >> 3) & 7;
        return modrm(reg <= 1 ? (op == 0xF6 ? 1 : imm32) : 0);                 // test 带立即数，其余不带
    }
    if (op == 0xFE) return modrm(0);
    if (op == 0xFF) {
        const std::uint8_t reg = (*q >> 3) & 7;
        if (reg >= 2 && reg <= 5) return jump();                               // call / jmp r/m
        return modrm(0);
    }
    if ((op >= 0x70 && op <= 0x7F) || op == 0xC2 || op == 0xC3 || op == 0xE8 || op == 0xE9 || op == 0xEB ||
        op == 0xCC)
        return jump();
    return 0;
}

namespace {
bool CanRead(std::uintptr_t a, std::size_t n)
{
    MEMORY_BASIC_INFORMATION mi{};
    if (!::VirtualQuery(reinterpret_cast<const void*>(a), &mi, sizeof(mi)) || mi.State != MEM_COMMIT) return false;
    if (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    return a + n <= reinterpret_cast<std::uintptr_t>(mi.BaseAddress) + mi.RegionSize;
}

// 开头是别的模组写的跳转：jmp rel32（5 字节）、jmp [rip+x]（6 字节，后面常跟 8 字节目标地址）、jmp [绝对地址]（7 字节）。
// 是的话给出跳到哪、这条跳转占几个字节
bool ForeignJump(std::uintptr_t site, std::uintptr_t* target, std::size_t* len)
{
    const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(site);
    std::int32_t rel = 0;
    if (p[0] == 0xE9) {
        std::memcpy(&rel, p + 1, 4);
        *target = site + 5 + (std::intptr_t)rel;
        *len = 5;
        return true;
    }
    if (p[0] == 0xFF && p[1] == 0x25) {
        std::memcpy(&rel, p + 2, 4);
        const std::uintptr_t slot = site + 6 + (std::intptr_t)rel;
        if (!CanRead(slot, 8)) return false;
        std::memcpy(target, reinterpret_cast<const void*>(slot), 8);
        *len = 6;
        return *target != 0;
    }
    // jmp [绝对地址]（7 字节，地址在低 2GB）：SharpPluginLoader 用的 Reloaded.Hooks 写的是这种
    if (p[0] == 0xFF && p[1] == 0x24 && p[2] == 0x25) {
        std::memcpy(&rel, p + 3, 4);
        const std::uintptr_t slot = (std::uintptr_t)(std::intptr_t)rel;
        if (!CanRead(slot, 8)) return false;
        std::memcpy(target, reinterpret_cast<const void*>(slot), 8);
        *len = 7;
        return *target != 0;
    }
    return false;
}
} // namespace

std::size_t CopyPrologue(std::uintptr_t site, std::size_t need, std::vector<std::uint8_t>& displaced)
{
    displaced.clear();
    const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(site);
    std::uintptr_t to = 0;
    std::size_t jl = 0;
    if (ForeignJump(site, &to, &jl)) {   // 已经被别人挂了：接着跳到它的钩子
        Emitter e(16);
        e.jmpAbs(to);
        displaced = e.bytes();
        return jl;
    }
    std::size_t n = 0;
    while (n < need) {
        bool rip = false, br = false;
        const std::size_t len = InsnLength(p + n, &rip, &br);
        if (!len || rip || br || n + len > 16) { displaced.clear(); return 0; }
        n += len;
    }
    displaced.assign(p, p + n);
    return n;
}

namespace {
// RIP 相对寻址的位移在指令里的位置：跳过前缀、REX、操作码，ModRM 后面紧跟着就是（RIP 相对没有 SIB）
std::size_t RipDispOffset(const std::uint8_t* p)
{
    const std::uint8_t* q = p;
    while (*q == 0x66 || *q == 0xF2 || *q == 0xF3) ++q;
    if ((*q & 0xF0) == 0x40) ++q;
    if (*q == 0xC4 || *q == 0xC5) return 0;   // VEX 的不搬
    if (*q == 0x0F) {
        ++q;
        if (*q == 0x38 || *q == 0x3A) ++q;
    }
    ++q;                                      // 操作码
    return (std::size_t)(q - p) + 1;          // ModRM 之后
}
} // namespace

bool InstallDetour(std::uintptr_t site, const void* detour, void** orig)
{
    const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(site);
    struct Fix { std::size_t at, end; std::uintptr_t target; };   // 位移在跳板里的位置、指令末尾、原来指向哪
    std::vector<Fix> fixes;
    Emitter t(64);
    std::size_t n = 0;
    std::uintptr_t prev = 0;
    if (ForeignJump(site, &prev, &n)) {   // 已经被别人挂了：原函数 = 接着走它的钩子
        t.jmpAbs(prev);
    } else {
        while (n < 5) {
            bool rip = false, br = false;
            const std::size_t len = InsnLength(p + n, &rip, &br);
            if (!len || br || n + len > 16) return false;
            if (rip) {
                const std::size_t off = RipDispOffset(p + n);
                if (!off || off + 4 > len) return false;
                std::int32_t d = 0;
                std::memcpy(&d, p + n + off, 4);
                fixes.push_back({t.size() + off, t.size() + len, site + n + len + (std::intptr_t)d});
            }
            t.raw(p + n, len);
            n += len;
        }
        t.jmpAbs(site + n);
    }
    const std::uintptr_t tramp = Commit(t);
    if (!tramp) return false;
    for (const Fix& f : fixes) {
        const std::int64_t d = (std::int64_t)f.target - (std::int64_t)(tramp + f.end);
        if (d < INT32_MIN || d > INT32_MAX) return false;
        const std::int32_t d32 = (std::int32_t)d;
        if (!WriteMem(tramp + f.at, &d32, 4)) return false;
    }
    std::uintptr_t to = reinterpret_cast<std::uintptr_t>(detour);
    if (!InRel32(site + 5, to)) {   // detour 在我们的 DLL 里，一般远：arena 里放一条远跳
        Emitter r(16);
        r.jmpAbs(to);
        to = Commit(r);
        if (!to) return false;
    }
    *orig = reinterpret_cast<void*>(tramp);
    return PatchJump(site, n, to);
}

std::vector<std::uintptr_t> FindBits(std::uintptr_t begin, std::size_t len, const char* bits)
{
    std::vector<std::uint8_t> val, mask;
    std::uint8_t v = 0, m = 0;
    int nb = 0;
    for (const char* c = bits; *c; ++c) {
        if (*c != '0' && *c != '1' && *c != '.') continue;
        v = (std::uint8_t)((v << 1) | (*c == '1'));
        m = (std::uint8_t)((m << 1) | (*c != '.'));
        if (++nb == 8) { val.push_back(v); mask.push_back(m); v = m = 0; nb = 0; }
    }
    std::vector<std::uintptr_t> hits;
    if (val.empty() || nb || len < val.size()) return hits;
    // 锚点：挑一个完全确定、又不太常见的字节，用 memchr 跳着找
    std::size_t k = val.size();
    for (std::size_t i = 0; i < val.size(); ++i) {
        if (mask[i] != 0xFF) continue;
        const std::uint8_t b = val[i];
        const bool common = b == 0x00 || b == 0xFF || b == 0xCC || b == 0x48 || b == 0x89 || b == 0x8B;
        if (k == val.size() || !common) k = i;
        if (!common) break;
    }
    const std::uint8_t* base = reinterpret_cast<const std::uint8_t*>(begin);
    const std::size_t last = len - val.size();   // 最后一个可能的起点
    auto match = [&](const std::uint8_t* s) {
        for (std::size_t i = 0; i < val.size(); ++i)
            if ((s[i] & mask[i]) != val[i]) return false;
        return true;
    };
    if (k == val.size()) {
        for (std::size_t s = 0; s <= last; ++s)
            if (match(base + s)) hits.push_back(begin + s);
        return hits;
    }
    const std::uint8_t* q = base + k;
    const std::uint8_t* end = base + last + k + 1;
    while (q < end) {
        q = static_cast<const std::uint8_t*>(std::memchr(q, val[k], end - q));
        if (!q) break;
        if (match(q - k)) hits.push_back(reinterpret_cast<std::uintptr_t>(q - k));
        ++q;
    }
    return hits;
}

std::vector<std::uintptr_t> FindAll(std::uintptr_t begin, std::size_t len, const char* pattern)
{
    std::vector<int> pat;
    for (const char* p = pattern; *p;) {
        if (*p == ' ') { ++p; continue; }
        if (p[0] == '?') { pat.push_back(-1); p += (p[1] == '?') ? 2 : 1; continue; }
        const int hi = HexNibble(p[0]), lo = HexNibble(p[1]);
        if (hi < 0 || lo < 0) return {};
        pat.push_back(hi * 16 + lo);
        p += 2;
    }
    std::vector<std::uintptr_t> hits;
    if (pat.empty() || pat[0] < 0 || len < pat.size()) return hits;
    const std::uint8_t* base = reinterpret_cast<const std::uint8_t*>(begin);
    const std::uint8_t* end = base + len - pat.size() + 1;
    for (const std::uint8_t* q = base; q < end;) {
        q = static_cast<const std::uint8_t*>(std::memchr(q, pat[0], end - q));
        if (!q) break;
        bool ok = true;
        for (std::size_t i = 1; i < pat.size(); ++i)
            if (pat[i] >= 0 && q[i] != pat[i]) { ok = false; break; }
        if (ok) hits.push_back(reinterpret_cast<std::uintptr_t>(q));
        ++q;
    }
    return hits;
}

int ReplaceModulePointers(std::uintptr_t base, void* oldPtr, void* newPtr, const void* skipLo, const void* skipHi,
                          std::string* where)
{
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    int n = 0;
    for (WORD k = 0; k < nt->FileHeader.NumberOfSections; ++k) {
        if (sec[k].Characteristics & IMAGE_SCN_MEM_EXECUTE) continue;
        const std::uintptr_t a = base + sec[k].VirtualAddress;
        const std::size_t len = sec[k].Misc.VirtualSize & ~std::size_t(7);
        for (std::size_t o = 0; o < len; o += 8) {
            void** slot = reinterpret_cast<void**>(a + o);
            if (*slot != oldPtr) continue;
            if (skipLo && reinterpret_cast<const void*>(slot) >= skipLo && reinterpret_cast<const void*>(slot) < skipHi)
                continue;
            if (!WriteMem(reinterpret_cast<std::uintptr_t>(slot), &newPtr, sizeof(newPtr))) continue;   // 没写进去不算
            if (where) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.8s+%zx ", reinterpret_cast<const char*>(sec[k].Name), o);
                *where += buf;
            }
            ++n;
        }
    }
    return n;
}

bool TextRange(std::uintptr_t moduleBase, std::uintptr_t& begin, std::size_t& len)
{
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(moduleBase);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(moduleBase + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::memcmp(sec[i].Name, ".text", 5) == 0) {
            begin = moduleBase + sec[i].VirtualAddress;
            len = sec[i].Misc.VirtualSize;
            return true;
        }
    }
    return false;
}

namespace {

std::mutex g_chainMx;
std::vector<std::pair<void*, void*>> g_chain;   // (系统函数, 我们换成的函数)

std::string g_diag;   // 最近一次找别的插件的情况（找不到格子时给日志用）

// 进程里加载的模块。游戏开局时模块还在不停地加载，单靠一种枚举办法有时会失败或不全
// （实测游戏里两个插件谁也没找到谁，单独测却都能找到），所以几种办法都用上，结果合并：
// 已知的插件名直接找、K32EnumProcessModules、Toolhelp 快照
std::vector<HMODULE> ListModules(int& viaPsapi, int& viaSnap)
{
    std::vector<HMODULE> mods;
    auto add = [&](HMODULE m) {
        if (m && std::find(mods.begin(), mods.end(), m) == mods.end()) mods.push_back(m);
    };
    for (const wchar_t* n : {L"BetterINQ.dll", L"JureiSojutsu.dll", L"BeatHunt.dll"}) add(::GetModuleHandleW(n));
    viaPsapi = viaSnap = -1;
    typedef BOOL(WINAPI * EnumFn)(HANDLE, HMODULE*, DWORD, LPDWORD);
    static const EnumFn enumMods =
        reinterpret_cast<EnumFn>(::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "K32EnumProcessModules"));
    if (enumMods) {
        std::vector<HMODULE> buf(1024);
        DWORD need = 0;
        if (enumMods(::GetCurrentProcess(), buf.data(), (DWORD)(buf.size() * sizeof(HMODULE)), &need)) {
            const std::size_t n = std::min<std::size_t>(buf.size(), need / sizeof(HMODULE));
            viaPsapi = (int)n;
            for (std::size_t i = 0; i < n; ++i) add(buf[i]);
        }
    }
    for (int attempt = 0; attempt < 3; ++attempt) {   // 模块表正在变时会报 ERROR_BAD_LENGTH，按文档重试
        HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, ::GetCurrentProcessId());
        if (snap == INVALID_HANDLE_VALUE) continue;
        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        viaSnap = 0;
        for (BOOL ok = ::Module32FirstW(snap, &me); ok; ok = ::Module32NextW(snap, &me)) {
            ++viaSnap;
            add(me.hModule);
        }
        ::CloseHandle(snap);
        break;
    }
    return mods;
}

// 别的模块（插件）报出来的、它们换掉 api 用的函数
std::vector<void*> ForeignHooksFor(void* api, void* ours)
{
    std::vector<void*> out;
    HMODULE self = nullptr;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&ForeignHooksFor), &self);
    int viaPsapi = 0, viaSnap = 0, exporters = 0;
    const std::vector<HMODULE> mods = ListModules(viaPsapi, viaSnap);
    typedef void* (*HookForFn)(void*);
    std::string who;
    for (HMODULE m : mods) {
        if (m == self) continue;
        const HookForFn f = reinterpret_cast<HookForFn>(::GetProcAddress(m, "InputHookFor"));
        if (!f) continue;
        ++exporters;
        void* h = f(api);
        char name[MAX_PATH] = {};
        ::GetModuleFileNameA(m, name, MAX_PATH);
        const char* base = std::strrchr(name, '\\');
        who += std::string(base ? base + 1 : name) + (h ? "（有）" : "（无）") + " ";
        if (h && h != ours && h != api) out.push_back(h);
    }
    char d[160];
    std::snprintf(d, sizeof(d), "模块 %zu 个（K32Enum %d、快照 %d），导出 InputHookFor 的 %d 个：", mods.size(), viaPsapi,
                  viaSnap, exporters);
    g_diag = d + who;
    return out;
}

} // namespace

int ReplaceChained(std::uintptr_t base, void* api, void* newPtr, void** orig, std::string* where)
{
    // 先登记：别的插件这时来问，也能接到我们后面
    {
        std::lock_guard<std::mutex> lk(g_chainMx);
        g_chain.emplace_back(api, newPtr);
    }
    // 别的插件的钩子排前面：换到了它的，我们的「原函数」就是它（它再调系统的）。
    // 系统函数本身的指针也换（有的格子它没换到），这些格子经过我们以后同样走它那一层
    std::vector<void*> cands = ForeignHooksFor(api, newPtr);
    const bool foreign = !cands.empty();
    cands.push_back(api);
    void* chosen = nullptr;
    int total = 0;
    for (void* c : cands) {
        if (!chosen) *orig = c;   // 换之前就设好：换完的下一瞬间游戏就可能调进来
        const int n = ReplaceModulePointers(base, c, newPtr, orig, orig + 1, where);
        if (!n) continue;
        total += n;
        if (!chosen) chosen = c;
    }
    if (!chosen) {
        *orig = api;   // 一处都没找到：「原函数」还是系统的，调到也不出错
        std::lock_guard<std::mutex> lk(g_chainMx);
        for (auto it = g_chain.begin(); it != g_chain.end(); ++it)
            if (it->first == api && it->second == newPtr) { g_chain.erase(it); break; }
        return 0;
    }
    if (where && foreign && chosen != api) *where += "（接在别的插件后面）";
    return total;
}

std::string ChainDiag() { return g_diag; }

void* ChainHookFor(void* api)
{
    std::lock_guard<std::mutex> lk(g_chainMx);
    for (const auto& p : g_chain)
        if (p.first == api) return p.second;
    return nullptr;
}

std::string Describe(std::uintptr_t site)
{
    if (!CanRead(site, 16)) return "开头读不了";
    const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(site);
    std::string out = "开头字节";
    char buf[8];
    for (int i = 0; i < 16; ++i) {
        std::snprintf(buf, sizeof(buf), " %02X", p[i]);
        out += buf;
    }
    std::uintptr_t to = 0;
    std::size_t jl = 0;
    if (ForeignJump(site, &to, &jl)) {
        HMODULE h = nullptr;
        wchar_t path[MAX_PATH] = {};
        char name[MAX_PATH * 3] = {};
        if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 reinterpret_cast<LPCWSTR>(to), &h) && ::GetModuleFileNameW(h, path, MAX_PATH)) {
            const wchar_t* base = std::wcsrchr(path, L'\\');
            ::WideCharToMultiByte(CP_UTF8, 0, base ? base + 1 : path, -1, name, sizeof(name), nullptr, nullptr);
            out +=std::string("，跳到 ") + name;
        } else {
            char a[32];
            std::snprintf(a, sizeof(a), "%p", reinterpret_cast<void*>(to));
            out += std::string("，跳到 ") + a + "（不属于任何模块）";
        }
    }
    return out;
}

} // namespace hook
