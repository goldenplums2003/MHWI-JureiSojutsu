// 借游戏 exe 里静态链接的 Oodle 解压：把内存镜像映射回 0x140000000，直接调 OodleLZ_Decompress
//   oodle_run <镜像> <输入> <输出>
// 输入：若干条 { u32 压缩长度, u32 原始长度, 数据 }；输出：每条 { i32 返回值, 原始长度字节 }
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

typedef long long (*DecompressFn)(const void* comp, long long compLen, void* raw, long long rawLen,
                                  int fuzzSafe, int checkCrc, int verbosity, void* decBufBase, long long decBufSize,
                                  void* cb, void* cbData, void* decoderMem, long long decoderMemSize, int threadPhase);

static std::vector<char> ReadAll(const char* p)
{
    std::vector<char> v;
    FILE* f = std::fopen(p, "rb");
    if (!f) return v;
    std::fseek(f, 0, SEEK_END);
    v.resize(std::ftell(f));
    std::fseek(f, 0, SEEK_SET);
    if (!v.empty() && std::fread(v.data(), 1, v.size(), f) != v.size()) v.clear();
    std::fclose(f);
    return v;
}

int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    std::vector<char> img = ReadAll(argv[1]);
    if (img.empty()) { std::printf("读不到镜像\n"); return 1; }
    void* base = ::VirtualAlloc(reinterpret_cast<void*>(0x140000000ull), img.size(), MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (base != reinterpret_cast<void*>(0x140000000ull)) { std::printf("0x140000000 被占用（%p）\n", base); return 1; }
    std::memcpy(base, img.data(), img.size());
    img.clear();
    img.shrink_to_fit();
    auto fn = reinterpret_cast<DecompressFn>(0x142825900ull);

    std::vector<char> in = ReadAll(argv[2]);
    FILE* out = std::fopen(argv[3], "wb");
    if (!out) return 1;
    std::vector<char> mem(16 << 20);
    std::size_t pos = 0;
    int n = 0;
    while (pos + 8 <= in.size()) {
        std::uint32_t cl, rl;
        std::memcpy(&cl, &in[pos], 4);
        std::memcpy(&rl, &in[pos + 4], 4);
        pos += 8;
        if (pos + cl > in.size()) break;
        std::vector<char> raw(rl);
        const long long r = fn(&in[pos], cl, raw.data(), rl, 1, 0, 0, nullptr, 0, nullptr, nullptr, mem.data(), (long long)mem.size(), 3);
        pos += cl;
        const std::int32_t r32 = static_cast<std::int32_t>(r);
        std::fwrite(&r32, 4, 1, out);
        std::fwrite(raw.data(), 1, rl, out);
        ++n;
    }
    std::fclose(out);
    std::printf("解压 %d 块\n", n);
    return 0;
}
