#include "panel.h"
#include "config.h"
#include "control.h"
#include "game.h"
#include "keys.h"
#include "monsters.h"

#include <windows.h>
#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <string>
#include <vector>

#include "imgui.h"

namespace panel {
namespace {

ImFont* g_reg = nullptr;
ImFont* g_bold = nullptr;

const ImU32 kBg = IM_COL32(14, 12, 10, 170);
const ImU32 kBorder = IM_COL32(226, 194, 122, 70);
const ImU32 kGold = IM_COL32(226, 194, 122, 255);
const ImU32 kText = IM_COL32(237, 230, 214, 255);
const ImU32 kLine = IM_COL32(226, 194, 122, 40);
const ImU32 kCover = IM_COL32(14, 12, 10, 235);     // 血条底板：要盖住猎人自己的血条，几乎不透明
const ImU32 kHpBack = IM_COL32(44, 16, 13, 255);
const ImU32 kHpTop = IM_COL32(222, 70, 50, 255);
const ImU32 kHpBottom = IM_COL32(150, 30, 22, 255);
const ImU32 kTrail = IM_COL32(236, 196, 120, 220);  // 刚掉的那段血，停一下再缩回去

// 掉血残影：刚掉的那段停 0.6 秒再缩回去。每条血条一份
struct Trail {
    std::uintptr_t who = 0;
    float len = -1;          // 残影的长度（0..1）
    float lastHp = -1;
    double hold = 0;
};
Trail g_selfTrail;
Trail g_otherTrail[3];

float HpBoxHeight(float S) { return 8 * S * 2 + 18 * S + 5 * S + 14 * S; }

// 一条血条：x0, y0 是框内左上（不含左右边距），返回框的高度
float DrawHpBar(Trail& t, std::uintptr_t who, const char* name, float cur, float max, float x0, float y0, float w, float S)
{
    if (t.who != who) t = Trail{who};
    const float pct = std::min(1.0f, std::max(0.0f, cur / max));
    const double now = ImGui::GetTime();
    if (t.lastHp >= 0 && cur < t.lastHp) t.hold = now + 0.6;
    t.lastHp = cur;
    if (t.len < pct) t.len = pct;
    else if (now > t.hold) t.len = std::max(pct, t.len - ImGui::GetIO().DeltaTime * 0.3f);

    const float pad = 8 * S, nameH = 18 * S, numH = 15 * S, barH = 14 * S;
    const float barY = y0 + pad + nameH + 5 * S;
    const float boxH = HpBoxHeight(S);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(x0 - pad, y0), ImVec2(x0 + w + pad, y0 + boxH), kCover, 8 * S);
    dl->AddRect(ImVec2(x0 - pad, y0), ImVec2(x0 + w + pad, y0 + boxH), kBorder, 8 * S, 0, 1.0f);
    dl->AddText(g_bold, nameH, ImVec2(x0, y0 + pad * 0.5f), kGold, name);
    char num[48];
    std::snprintf(num, sizeof(num), "%.0f / %.0f", cur, max);
    const float numW = g_reg->CalcTextSizeA(numH, FLT_MAX, 0, num).x;
    dl->AddText(g_reg, numH, ImVec2(x0 + w - numW, y0 + pad * 0.5f + (nameH - numH)), kText, num);
    dl->AddRectFilled(ImVec2(x0, barY), ImVec2(x0 + w, barY + barH), kHpBack, 3 * S);
    if (t.len > pct) dl->AddRectFilled(ImVec2(x0 + w * pct, barY), ImVec2(x0 + w * t.len, barY + barH), kTrail);
    if (pct > 0)
        dl->AddRectFilledMultiColor(ImVec2(x0, barY), ImVec2(x0 + w * pct, barY + barH), kHpTop, kHpTop, kHpBottom, kHpBottom);
    dl->AddRect(ImVec2(x0, barY), ImVec2(x0 + w, barY + barH), kBorder, 3 * S, 0, 1.0f);
    return boxH;
}

// 左上：被操控的怪（盖住猎人血条）
void DrawSelfHp(const Config& c, float S)
{
    float cur = 0, max = 0;
    if (!control::Health(cur, max)) return;
    const std::uintptr_t m = control::Monster();
    DrawHpBar(g_selfTrail, m, mons::Name(game::Rd<std::uint32_t>(m + game::kMonType)), cur, max, c.hpBarX * S, c.hpBarY * S,
              c.hpBarWidth * S, S);
}

// 右上：别的大型怪物（操控中才画），一条接一条往下排。返回最下面一条的底边（没画返回 0）
float DrawOtherHp(const Config& c, float w, float S)
{
    if (!control::Monster()) return 0;
    const std::uintptr_t self = control::Monster();
    const float barW = c.hpBarWidth * S, pad = 8 * S, margin = 24 * S;
    float y = c.hpBarY * S, bottom = 0;
    int n = 0;
    for (const mons::Mon& x : mons::List()) {
        if (x.m == self || n >= 3) continue;
        float cur = 0, max = 0;
        if (!mons::Health(x.m, cur, max) || cur <= 0) continue;
        const float h = DrawHpBar(g_otherTrail[n], x.m, mons::Name(x.type), cur, max, w - margin - pad - barW, y, barW, S);
        bottom = y + h;
        y = bottom + 10 * S;
        ++n;
    }
    for (; n < 3; ++n) g_otherTrail[n] = Trail{};
    return bottom;
}

ImFont* Load(ImGuiIO& io, const std::string& dir, std::initializer_list<const char*> names)
{
    ImFontConfig fc;
    fc.OversampleH = 1;
    fc.Flags |= ImFontFlags_NoLoadError;   // 字体文件不在：换下一个
    for (const char* n : names) {
        if (ImFont* f = io.Fonts->AddFontFromFileTTF((dir + n).c_str(), 18.0f, &fc)) {
            // ○ □ △ ↑ ↓ 这些符号雅黑里不一定有：从 Segoe UI Symbol 补
            ImFontConfig merge;
            merge.MergeMode = true;
            merge.Flags |= ImFontFlags_NoLoadError;
            io.Fonts->AddFontFromFileTTF((dir + "seguisym.ttf").c_str(), 18.0f, &merge);
            return f;
        }
    }
    return nullptr;
}

} // namespace

ImFont* Regular() { return g_reg; }
ImFont* Bold() { return g_bold; }

void Init(float)
{
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    wchar_t win[MAX_PATH] = {};
    ::GetWindowsDirectoryW(win, MAX_PATH);
    char buf[MAX_PATH * 3] = {};
    ::WideCharToMultiByte(CP_UTF8, 0, win, -1, buf, sizeof(buf), nullptr, nullptr);
    const std::string dir = std::string(buf) + "\\Fonts\\";
    g_reg = Load(io, dir, {"msyh.ttc", "msyh.ttf", "simhei.ttf", "simsun.ttc"});
    g_bold = Load(io, dir, {"msyhbd.ttc", "msyhbd.ttf"});
    if (!g_reg) g_reg = io.Fonts->AddFontDefault();
    if (!g_bold) g_bold = g_reg;
}

void Draw(float w, float h)
{
    const auto cfg = control::CurrentConfig();
    if (!cfg || !g_reg) return;
    const float S = std::max(0.6f, h / 1080.0f);
    if (cfg->hpBar) DrawSelfHp(*cfg, S);
    const float otherBottom = cfg->monsterHpBar ? DrawOtherHp(*cfg, w, S) : 0;
    if (!control::PanelVisible()) return;
    const int stance = control::Stance();
    if (stance < 0 || stance >= kTables) return;
    static const char* const kStanceName[kTables] = {"两足", "四足", "飞行", "高台", "金狮子", "地面", "飞行", "地面", "飞行"};

    const int phase = control::Phase();
    std::vector<const Binding*> list;
    for (const Binding& b : cfg->keys[stance])
        if (control::BindingUsable(b)) list.push_back(&b);   // 只列现在能用的（阶段、怒）
    std::sort(list.begin(), list.end(), [](const Binding* a, const Binding* b) { return a->order < b->order; });

    const float title = 22 * S, body = 18 * S, rowH = 25 * S, pad = 14 * S, gap = 18 * S;

    std::vector<std::pair<std::string, std::string>> rows;
    float keyW = 0, nameW = 0;
    const bool kbm = control::UsingKeyboard();
    for (const Binding* b : list) {
        const std::string k = kbm ? keys::Text(b->keys) : ComboText(b->spec, cfg->psButtons);
        if (k.empty()) continue;   // 这个设备上没设键
        const std::string n = !b->label.empty() ? b->label : b->seq.empty() ? std::string() : std::to_string(b->seq[0]);
        keyW = std::max(keyW, g_reg->CalcTextSizeA(body, FLT_MAX, 0, k.c_str()).x);
        nameW = std::max(nameW, g_reg->CalcTextSizeA(body, FLT_MAX, 0, n.c_str()).x);
        rows.emplace_back(k, n);
    }
    const std::string head = std::string(kStanceName[stance]) +
                             (KindOfTable(stance) == kKindFatalis ? "  P" + std::to_string(phase) : std::string()) +
                             (control::Enraged() ? "  \xE6\x80\x92" : "");   // 怒
    const float titleW = g_bold->CalcTextSizeA(title, FLT_MAX, 0, head.c_str()).x;
    const float panelW = std::max(titleW, keyW + gap + nameW) + pad * 2;
    const float panelH = pad + title + 8 * S + rows.size() * rowH + pad * 0.6f;
    const float x0 = w - panelW - 24 * S, y0 = otherBottom > 0 ? otherBottom + 12 * S : 24 * S;   // 右上有怪物血条就排在下面

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + panelW, y0 + panelH), kBg, 12 * S);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + panelW, y0 + panelH), kBorder, 12 * S, 0, 1.0f);
    dl->AddText(g_bold, title, ImVec2(x0 + pad, y0 + pad * 0.8f), kGold, head.c_str());
    float y = y0 + pad + title + 8 * S;
    dl->AddLine(ImVec2(x0 + pad, y - 4 * S), ImVec2(x0 + panelW - pad, y - 4 * S), kLine, 1.0f);
    for (const auto& r : rows) {
        const float ty = y + (rowH - body) * 0.5f;
        dl->AddText(g_reg, body, ImVec2(x0 + pad, ty), kGold, r.first.c_str());
        dl->AddText(g_reg, body, ImVec2(x0 + pad + keyW + gap, ty), kText, r.second.c_str());
        y += rowH;
    }
}

} // namespace panel
