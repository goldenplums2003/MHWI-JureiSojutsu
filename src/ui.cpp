#define IMGUI_DEFINE_MATH_OPERATORS
#include "ui.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "keys.h"
#include "pad.h"
#include "panel.h"

#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>

namespace ui {
namespace {

// ---------------------------------------------------------------------------
//  配色（和 Better-IN-Q 一样）：怪猎菜单的深褐黑半透明底 + 金色
// ---------------------------------------------------------------------------
const ImU32 kGold     = IM_COL32(226, 194, 122, 255);
const ImU32 kGoldHot  = IM_COL32(238, 211, 148, 255);
const ImU32 kGoldDown = IM_COL32(201, 164, 92, 255);
const ImU32 kInk      = IM_COL32(26, 20, 11, 255);
const ImU32 kTitle    = IM_COL32(246, 236, 210, 255);
const ImU32 kText     = IM_COL32(237, 230, 214, 255);
const ImU32 kMuted    = IM_COL32(150, 140, 118, 255);
const ImU32 kFaint    = IM_COL32(111, 102, 86, 255);
const ImU32 kWarn     = IM_COL32(232, 140, 110, 255);
const ImU32 kSoft     = IM_COL32(237, 230, 214, 26);
const ImU32 kSoftHot  = IM_COL32(237, 230, 214, 44);
ImVec4 V(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

float S = 1.0f;
ImFont* fReg = nullptr;
ImFont* fBold = nullptr;
float szBody, szSmall, szPage, szBtn;

enum Page { kMoves, kAi, kCamera, kSettings, kPageCount };
Page g_page = kMoves;
float g_contentH[kPageCount] = {};
int g_focus = 2;            // 进页后把焦点放到默认项（连续两帧都设，见 Better-IN-Q 的说明）
bool g_focusUsed = false;
int g_stance = kL2;         // 招式页正在看哪个姿态
bool g_sideFocusedLast = false;
ImGuiID g_sideCurId = 0;
float g_animHc = 0;
bool g_popupLastFrame = false;
char g_msgBuf[kKinds][128] = {};   // 全队消息的输入框，每只怪一个
bool g_msgSynced = false;
bool g_focusMsg = false;    // 预览用：下一帧开始在输入框里打字

void Go(Page p)
{
    g_page = p;
    g_focus = 2;
}

bool NavVisible() { return GImGui->NavCursorVisible; }

void FocusDefault()
{
    if (g_focus <= 0) return;
    --g_focus;
    g_focusUsed = true;
    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
    ImGui::SetNavCursorVisible(true);
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const float cx = GImGui->LastItemData.NavRect.GetCenter().x - w->DC.CursorStartPos.x;
    w->RootWindowForNav->NavPreferredScoringPosRel[0] = ImVec2(cx, FLT_MAX);
}

void Text(ImFont* f, float size, ImU32 col, const char* s, bool wrap = false)
{
    ImGui::PushFont(f, size);
    ImGui::PushStyleColor(ImGuiCol_Text, V(col));
    if (wrap) ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(s);
    if (wrap) ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

ImVec2 TextSize(ImFont* f, float size, const char* s) { return f->CalcTextSizeA(size, FLT_MAX, 0.0f, s); }

void CenterText(ImDrawList* dl, ImFont* f, float size, ImVec2 center, ImU32 col, const char* s)
{
    const ImVec2 ts = TextSize(f, size, s);
    dl->AddText(f, size, ImVec2(std::floor(center.x - ts.x * 0.5f), std::floor(center.y - ts.y * 0.5f)), col, s);
}

void BeginCustom() { ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0)); }
void EndCustom() { ImGui::PopStyleColor(); }
bool Focused() { return ImGui::IsItemFocused() && NavVisible(); }

void Section(const char* s)
{
    ImGui::Dummy(ImVec2(0, 8 * S));
    Text(fReg, szSmall, kFaint, s);
    ImGui::Dummy(ImVec2(0, 2 * S));
}

// ---------------------------------------------------------------------------
//  线条图标
// ---------------------------------------------------------------------------
enum Icon { kIcKeys, kIcAi, kIcCam, kIcGear };

void DrawIcon(ImDrawList* dl, Icon ic, ImVec2 c, float r, ImU32 col)
{
    const float t = std::fmax(1.6f, r * 0.16f);
    auto P = [&](float x, float y) { return ImVec2(c.x + x * r, c.y + y * r); };
    switch (ic) {
    case kIcKeys:   // 四个键帽
        for (int i = 0; i < 4; ++i) {
            const float x = (i % 2) ? 0.12f : -0.82f, y = (i / 2) ? 0.12f : -0.82f;
            dl->AddRect(P(x, y), P(x + 0.70f, y + 0.70f), col, r * 0.14f, 0, t);
        }
        break;
    case kIcAi: {   // 盾牌里一个勾：放行
        const ImVec2 pts[] = {P(-0.62f, -0.70f), P(0.0f, -0.86f), P(0.62f, -0.70f), P(0.62f, 0.02f), P(0.0f, 0.82f), P(-0.62f, 0.02f)};
        dl->AddPolyline(pts, 6, col, ImDrawFlags_Closed, t);
        const ImVec2 ck[] = {P(-0.28f, -0.08f), P(-0.06f, 0.16f), P(0.30f, -0.30f)};
        dl->AddPolyline(ck, 3, col, 0, t);
        break;
    }
    case kIcCam:
        dl->AddRect(P(-0.82f, -0.45f), P(0.82f, 0.62f), col, r * 0.16f, 0, t);
        dl->AddCircle(P(0.0f, 0.08f), r * 0.30f, col, 20, t);
        dl->AddLine(P(-0.30f, -0.45f), P(-0.16f, -0.68f), col, t);
        dl->AddLine(P(-0.16f, -0.68f), P(0.16f, -0.68f), col, t);
        dl->AddLine(P(0.16f, -0.68f), P(0.30f, -0.45f), col, t);
        break;
    case kIcGear:
        dl->AddCircle(c, r * 0.48f, col, 24, t);
        dl->AddCircle(c, r * 0.16f, col, 12, t);
        for (int i = 0; i < 8; ++i) {
            const float a = i * 3.14159f / 4.0f;
            dl->AddLine(ImVec2(c.x + std::cos(a) * r * 0.50f, c.y + std::sin(a) * r * 0.50f),
                        ImVec2(c.x + std::cos(a) * r * 0.80f, c.y + std::sin(a) * r * 0.80f), col, t * 1.3f);
        }
        break;
    }
}

// ---------------------------------------------------------------------------
//  控件
// ---------------------------------------------------------------------------
enum BtnStyle { kPrimary, kSecondary };

bool PillButton(const char* id, const char* label, float w, float h, BtnStyle style)
{
    BeginCustom();
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    EndCustom();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rr = h * 0.5f;
    if (style == kPrimary) dl->AddRectFilled(a, b, act ? kGoldDown : (hov ? kGoldHot : kGold), rr);
    else dl->AddRectFilled(a, b, (hov || act) ? kSoftHot : kSoft, rr);
    if (Focused()) dl->AddRect(a - ImVec2(4, 4) * S, b + ImVec2(4, 4) * S, kGold, rr + 4 * S, 0, 2.0f * S);
    const float fs = style == kPrimary ? szBtn : szBody;
    CenterText(dl, fBold, fs, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), style == kPrimary ? kInk : kGold, label);
    return pressed;
}

// 一排芯片单选
bool SegRow(const char* id, const char* label, int* v, int count, const char* const* labels, bool takeFocus)
{
    ImGui::PushID(id);
    const float w = ImGui::GetContentRegionAvail().x;
    const float rowH = 48 * S, h = 36 * S, gap = 6 * S;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(fReg, szBody, ImVec2(p.x + 14 * S, p.y + (rowH - szBody) * 0.5f), kMuted, label);
    const float x0 = p.x + w * 0.30f;
    const float segW = (w * 0.70f - 6 * S - gap * (count - 1)) / count;
    bool changed = false;
    for (int i = 0; i < count; ++i) {
        ImGui::SetCursorScreenPos(ImVec2(x0 + i * (segW + gap), p.y + (rowH - h) * 0.5f));
        ImGui::PushID(i);
        BeginCustom();
        if (ImGui::InvisibleButton("##seg", ImVec2(segW, h), ImGuiButtonFlags_EnableNav)) { *v = i; changed = true; }
        EndCustom();
        if (takeFocus && i == *v) FocusDefault();
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const bool on = i == *v, hov = ImGui::IsItemHovered();
        dl->AddRectFilled(a, b, on ? kGold : (hov ? kSoftHot : kSoft), h * 0.5f);
        if (Focused()) dl->AddRect(a - ImVec2(3, 3) * S, b + ImVec2(3, 3) * S, kGold, h * 0.5f + 3 * S, 0, 2.0f * S);
        CenterText(dl, on ? fBold : fReg, szSmall, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), on ? kInk : kText, labels[i]);
        ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
    ImGui::Dummy(ImVec2(0, 0));
    ImGui::PopID();
    return changed;
}

// 开关行：左边文字，右边开关。按下返回 true（已经翻转了 *v）
bool ToggleRow(const char* id, const char* label, bool* v, bool dim = false)
{
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = 46 * S;
    BeginCustom();
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    EndCustom();
    if (pressed) *v = !*v;
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered() || Focused()) dl->AddRectFilled(a, b, IM_COL32(237, 230, 214, 12), 12 * S);
    if (Focused()) dl->AddRect(a, b, kGold, 12 * S, 0, 1.5f * S);
    dl->AddText(fReg, szBody, ImVec2(a.x + 14 * S, a.y + (h - szBody) * 0.5f), dim ? kFaint : kText, label);
    const float sw = 46 * S, sh = 26 * S;
    const ImVec2 sa(b.x - 14 * S - sw, (a.y + b.y - sh) * 0.5f);
    const ImU32 on = dim ? IM_COL32(226, 194, 122, 110) : kGold;
    dl->AddRectFilled(sa, sa + ImVec2(sw, sh), *v ? on : IM_COL32(237, 230, 214, 46), sh * 0.5f);
    const float kx = *v ? sa.x + sw - sh * 0.5f : sa.x + sh * 0.5f;
    dl->AddCircleFilled(ImVec2(kx, sa.y + sh * 0.5f), sh * 0.5f - 3 * S, *v ? kInk : kText, 24);
    return pressed;
}

// 滑条行：左边文字，右边滑条（手柄选中后左右调）
// decimals：滑条按几位小数取值（显示的写法 fmt 可以和它不同，比如拉满时显示「不限」）
bool SliderRow(const char* id, const char* label, float* v, float lo, float hi, bool focus = false, const char* fmt = "%.0f",
               int decimals = 0)
{
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float ty = p.y + 4 * S + ImGui::GetStyle().FramePadding.y;   // 和滑条里的字对齐
    dl->AddText(fReg, szBody, ImVec2(p.x + 14 * S, ty), kMuted, label);
    const float x0 = p.x + w * 0.42f;
    ImGui::SetCursorScreenPos(ImVec2(x0, p.y + 4 * S));
    ImGui::SetNextItemWidth(w * 0.58f - 6 * S);
    ImGui::PushFont(fReg, szBody);
    // 数值画在滑条左边：画在滑条正中的话，滑块停在中间（0）时会把它盖住
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    const bool changed = ImGui::SliderFloat(id, v, lo, hi, decimals > 0 ? "%.1f" : "%.0f",
                                            ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
    ImGui::PopStyleColor();
    if (focus) FocusDefault();   // 要在滑条刚画完时拿：后面的 Dummy 没有 ID
    ImGui::PopFont();
    char num[32];
    std::snprintf(num, sizeof(num), fmt, *v);
    const ImVec2 ns = TextSize(fReg, szBody, num);
    dl->AddText(fReg, szBody, ImVec2(x0 - 12 * S - ns.x, ty), kText, num);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 46 * S));
    ImGui::Dummy(ImVec2(0, 0));
    return changed;
}

void PageHeader(const char* title)
{
    Text(fBold, szPage, kTitle, title);
    ImGui::Dummy(ImVec2(0, 8 * S));
}

// ---------------------------------------------------------------------------
//  录键：选中一格按 A（或点一下），按下想用的键、全部松开就记住
// ---------------------------------------------------------------------------
enum CapKind { kCapMovePad, kCapMoveKey, kCapHotPad, kCapHotKey };
struct Capture {
    std::string id;                                     // 正在录哪一格（空 = 没在录）
    CapKind kind = kCapMovePad;
    std::function<void(Model&, unsigned, const std::vector<int>&)> apply;   // 录完写回（清除时两个都是空的）
    bool armed = false;                                 // 开始录之前按着的键都松开了
    unsigned padAcc = 0;
    std::vector<int> keyAcc;
    double lastInput = 0;
};
Capture g_cap;
std::string g_capWhy;

bool PadKind(CapKind k) { return k == kCapMovePad || k == kCapHotPad; }

void EndCapture()
{
    g_cap = Capture();
    g_capWhy.clear();
}

// 录到的这一组能不能用；不能用返回原因
std::string Problem(const Model& m, CapKind k, unsigned pad, const std::vector<int>& keys)
{
    const Config& c = *m.cfg;
    switch (k) {
    case kCapMovePad:
        if (pad & (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK))
            return c.psButtons ? "Options 和 Share 留给菜单和出招表" : "Menu 和 View 留给菜单和出招表";
        if (pad == c.toggle) return "和开始 / 停止操控的键重复";
        if (pad == c.panel) return "和打开设置的键重复";
        return std::string();
    case kCapMoveKey: {
        int mains = 0;
        for (int vk : keys) mains += !keys::IsModifier(vk);
        if (mains > 1) return "Shift / Ctrl / Alt 之外只能再按一个键";
        return std::string();
    }
    case kCapHotPad: {
        int n = 0;
        for (unsigned b = pad; b; b &= b - 1) ++n;
        if (n < 2) return "手柄至少要两个键一起按";
        return std::string();
    }
    case kCapHotKey:
        if (keys.size() != 1 || !keys::IsHotkey(keys[0])) return "只能用一个功能键，比如 F7";
        return std::string();
    }
    return std::string();
}

void UpdateCapture(Model& m)
{
    if (g_cap.id.empty()) return;
    const double now = ImGui::GetTime();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || now - g_cap.lastInput > 8.0) {
        EndCapture();
        return;
    }
    const bool pad = PadKind(g_cap.kind);
    // 录手柄时，键盘 Delete / Backspace = 清除
    if (pad && g_cap.armed && (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
        g_cap.apply(m, 0, std::vector<int>());
        m.reqSave = true;
        EndCapture();
        return;
    }
    const bool held = pad ? m.padHeld != 0 : !m.keysHeld.empty();
    if (!g_cap.armed) {
        if (!held) { g_cap.armed = true; g_cap.lastInput = now; }
        return;
    }
    if (held) {
        g_cap.lastInput = now;
        if (pad) g_cap.padAcc |= m.padHeld;
        else
            for (int vk : m.keysHeld)
                if (std::find(g_cap.keyAcc.begin(), g_cap.keyAcc.end(), vk) == g_cap.keyAcc.end()) g_cap.keyAcc.push_back(vk);
        return;
    }
    if (!g_cap.padAcc && g_cap.keyAcc.empty()) return;
    const bool clear = !pad && std::all_of(g_cap.keyAcc.begin(), g_cap.keyAcc.end(), [](int vk) { return vk == VK_DELETE || vk == VK_BACK; }) &&
                       !(g_cap.kind == kCapHotKey && g_cap.keyAcc.size() == 1 && g_cap.keyAcc[0] == VK_DELETE);
    const unsigned padAcc = g_cap.padAcc;
    std::vector<int> keyAcc = g_cap.keyAcc;
    g_cap.padAcc = 0;
    g_cap.keyAcc.clear();
    if (clear) {
        g_cap.apply(m, 0, std::vector<int>());
        m.reqSave = true;
        EndCapture();
        return;
    }
    keyAcc.erase(std::remove_if(keyAcc.begin(), keyAcc.end(), [&](int vk) { return vk == VK_BACK || (vk == VK_DELETE && g_cap.kind != kCapHotKey); }),
                 keyAcc.end());
    const std::string why = Problem(m, g_cap.kind, padAcc, keyAcc);
    if (!why.empty()) { g_capWhy = why; return; }   // 不能用：说明原因，接着录
    g_cap.apply(m, padAcc, keyAcc);
    m.reqSave = true;
    EndCapture();
}

constexpr float kLabelW = 0.34f;   // 键位行左边名字占的宽度

// 一格。text = 现在的键（空 = 不设）。按 A / 点一下开始录；选中时手柄 □ / X、键盘 Delete 清除
void Chip(Model& m, const std::string& id, CapKind kind, const std::string& text, float w, float h,
          const std::function<void(Model&, unsigned, const std::vector<int>&)>& apply, bool clearable)
{
    BeginCustom();
    const bool pressed = ImGui::InvisibleButton(id.c_str(), ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    EndCustom();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const bool focused = Focused(), hov = ImGui::IsItemHovered();
    bool mine = g_cap.id == id;
    if (pressed) {
        if (mine) EndCapture();
        else if (g_cap.id.empty()) {
            EndCapture();
            g_cap.id = id;
            g_cap.kind = kind;
            g_cap.apply = apply;
            g_cap.lastInput = ImGui::GetTime();
        }
        mine = g_cap.id == id;
    }
    if (focused && g_cap.id.empty() && clearable && !text.empty() &&
        (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) || ImGui::IsKeyPressed(ImGuiKey_Delete, false) ||
         ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
        apply(m, 0, std::vector<int>());
        m.reqSave = true;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rr = 12 * S;
    std::string shown;
    ImU32 col = kText;
    if (mine) {
        const float t = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 6.0f);
        dl->AddRectFilled(a, b, IM_COL32(226, 194, 122, (int)(22 + 28 * t)), rr);
        dl->AddRect(a, b, kGold, rr, 0, 2.0f * S);
        if (g_cap.armed) {
            if (PadKind(kind)) {
                const unsigned mask = g_cap.padAcc | m.padHeld;
                shown = mask ? ComboText(ComboSpec(mask, m.cfg->psButtons), m.cfg->psButtons) : std::string();
            } else {
                std::vector<int> ks = g_cap.keyAcc;
                for (int vk : m.keysHeld)
                    if (std::find(ks.begin(), ks.end(), vk) == ks.end()) ks.push_back(vk);
                shown = keys::Text(ks);
            }
        }
        if (shown.empty()) shown = g_cap.armed ? "请按键…" : "先松开…";
        col = kGold;
    } else {
        dl->AddRectFilled(a, b, hov ? kSoftHot : kSoft, rr);
        if (focused) dl->AddRect(a - ImVec2(3, 3) * S, b + ImVec2(3, 3) * S, kGold, rr + 3 * S, 0, 2.0f * S);
        shown = text.empty() ? "—" : text;
        col = text.empty() ? kFaint : kText;
    }
    float fs = szBody;
    if (TextSize(fReg, fs, shown.c_str()).x > w - 16 * S) fs = szSmall;
    dl->PushClipRect(a, b, true);
    CenterText(dl, fReg, fs, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), col, shown.c_str());
    dl->PopClipRect();
}

// 一行：名字 + 手柄格 + 键鼠格
struct RowCols { float x0, cw, gap; };
RowCols Cols(float w)
{
    const float gap = 8 * S;
    return {w * kLabelW, (w * (1.0f - kLabelW) - 6 * S - gap) * 0.5f, gap};
}

void ChipHeader(const char* left, const char* right)
{
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const RowCols c = Cols(w);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    CenterText(dl, fReg, szSmall, ImVec2(p.x + c.x0 + c.cw * 0.5f, p.y + szSmall * 0.6f), kFaint, left);
    CenterText(dl, fReg, szSmall, ImVec2(p.x + c.x0 + c.cw + c.gap + c.cw * 0.5f, p.y + szSmall * 0.6f), kFaint, right);
    ImGui::Dummy(ImVec2(0, szSmall * 1.3f));
}

// 行首的名字。放不下（比如「抓墙横扫激光（左，空气墙也是墙）」）就折成两行：先试在「（」前断开，不行按字断
void RowLabel(ImDrawList* dl, ImVec2 p, float rowH, float avail, const char* label)
{
    auto fits = [&](const std::string& t) { return TextSize(fReg, szBody, t.c_str()).x <= avail; };
    const std::string s = label;
    if (fits(s)) {
        dl->AddText(fReg, szBody, ImVec2(p.x, p.y + (rowH - szBody) * 0.5f), kText, label);
        return;
    }
    std::size_t cut = s.find("\xEF\xBC\x88");   // （
    if (cut == std::string::npos || cut == 0 || !fits(s.substr(0, cut)) || !fits(s.substr(cut))) {
        cut = 0;
        for (std::size_t i = 0; i < s.size();) {
            const unsigned char ch = static_cast<unsigned char>(s[i]);
            const std::size_t n = ch < 0x80 ? 1 : ch < 0xE0 ? 2 : ch < 0xF0 ? 3 : 4;
            if (!fits(s.substr(0, i + n))) break;
            i += n;
            cut = i;
        }
    }
    const float lh = szBody * 1.1f, top = p.y + (rowH - lh - szBody) * 0.5f;
    dl->AddText(fReg, szBody, ImVec2(p.x, top), kText, s.substr(0, cut).c_str());
    dl->AddText(fReg, szBody, ImVec2(p.x, top + lh), kText, s.substr(cut).c_str());
}

void ChipRow(Model& m, const std::string& id, const char* label, CapKind padKind, const std::string& padText, CapKind keyKind,
             const std::string& keyText, const std::function<void(Model&, unsigned, const std::vector<int>&)>& applyPad,
             const std::function<void(Model&, unsigned, const std::vector<int>&)>& applyKey, bool clearable, bool focusFirst)
{
    const float w = ImGui::GetContentRegionAvail().x;
    const float rowH = 46 * S, h = 36 * S;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const RowCols c = Cols(w);
    RowLabel(ImGui::GetWindowDrawList(), ImVec2(p.x + 14 * S, p.y), rowH, c.x0 - 22 * S, label);
    ImGui::PushID(id.c_str());
    ImGui::SetCursorScreenPos(ImVec2(p.x + c.x0, p.y + (rowH - h) * 0.5f));
    Chip(m, id + "/p", padKind, padText, c.cw, h, applyPad, clearable);
    if (focusFirst) FocusDefault();
    ImGui::SetCursorScreenPos(ImVec2(p.x + c.x0 + c.cw + c.gap, p.y + (rowH - h) * 0.5f));
    Chip(m, id + "/k", keyKind, keyText, c.cw, h, applyKey, clearable);
    ImGui::PopID();
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
    ImGui::Dummy(ImVec2(0, 0));
}

void CaptureHint()
{
    ImGui::Dummy(ImVec2(0, 4 * S));
    if (!g_capWhy.empty()) Text(fReg, szSmall, kWarn, g_capWhy.c_str(), true);
    else if (!g_cap.id.empty()) Text(fReg, szSmall, kFaint, "Esc 取消", true);
}

// ---------------------------------------------------------------------------
//  招式页
// ---------------------------------------------------------------------------
// 同一个招式名的几行（不同阶段、怒前怒后）共用一组键
struct MoveGroup {
    std::string label;
    std::vector<int> idx;   // cfg.keys[stance] 的下标
};

// 招式名（配置里这一行的注释）；没写的话：切换键叫「高台招式」/「返回」，招式叫「动作 编号」
std::string LabelOf(const Binding& b)
{
    if (!b.label.empty()) return b.label;
    if (b.mode >= 0) return b.mode == kHigh ? "高台招式" : "返回";
    return b.seq.empty() ? std::string() : "动作 " + std::to_string(b.seq[0]);
}

std::vector<MoveGroup> Groups(const Config& c, int stance)
{
    std::vector<int> order;
    for (int i = 0; i < (int)c.keys[stance].size(); ++i) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return c.keys[stance][a].order < c.keys[stance][b].order; });
    std::vector<MoveGroup> out;
    for (int i : order) {
        const Binding& b = c.keys[stance][i];
        const std::string label = LabelOf(b);
        auto it = std::find_if(out.begin(), out.end(), [&](const MoveGroup& g) { return g.label == label; });
        if (it == out.end()) out.push_back({label, {i}});
        else it->idx.push_back(i);
    }
    return out;
}

// 操控哪只：招式、AI、镜头、声音的设置跟着它换
const char* const kKindNames[kKinds] = {"黑龙", "金狮子", "煌黑龙", "冰呪龙"};
void KindRow(Model& m, bool focus, const char* label = "操控")
{
    if (SegRow("kind", label, &m.cfg->control, kKinds, kKindNames, focus)) m.reqSave = true;
}

void PageMoves(Model& m)
{
    Config& c = *m.cfg;
    PageHeader("招式");
    KindRow(m, true);
    const int first = FirstTable(c.control), count = TableCount(c.control);
    if (count > 1) {
        static const char* const kFatalisStances[] = {"两足", "四足", "飞行", "高台"};
        static const char* const kFlyerStances[] = {"地面", "飞行"};
        if (g_stance < 0 || g_stance >= count) g_stance = 0;
        SegRow("st", "姿态", &g_stance, count, c.control == kKindFatalis ? kFatalisStances : kFlyerStances, false);
    }
    ImGui::Dummy(ImVec2(0, 4 * S));
    ChipHeader("手柄", "键鼠");
    const int st = count > 1 ? first + g_stance : first;
    for (const MoveGroup& g : Groups(c, st)) {
        const Binding& first = c.keys[st][g.idx[0]];
        const std::string label = g.label;
        // 写回时按招式名找（面板改完键位后列表会重新排序，下标会变）
        auto applyPad = [st, label](Model& mm, unsigned mask, const std::vector<int>&) {
            for (Binding& b : mm.cfg->keys[st])
                if (LabelOf(b) == label) b.spec = mask ? ComboSpec(mask, mm.cfg->psButtons) : std::string();
            RefreshBindings(*mm.cfg);
        };
        auto applyKey = [st, label](Model& mm, unsigned, const std::vector<int>& ks) {
            for (Binding& b : mm.cfg->keys[st])
                if (LabelOf(b) == label) b.keySpec = keys::Spec(ks);
            RefreshBindings(*mm.cfg);
        };
        ChipRow(m, "mv" + std::to_string(st) + label, label.c_str(), kCapMovePad, first.spec.empty() ? std::string() : ComboText(first.spec, c.psButtons),
                kCapMoveKey, keys::Text(first.keys), applyPad, applyKey, true, false);
    }
    CaptureHint();
}

// ---------------------------------------------------------------------------
//  AI 页
// ---------------------------------------------------------------------------
struct AiGroup {
    const char* label;
    int lo, hi;
};
const AiGroup kAiFatalis[] = {
    {"进怒吼叫", 4, 6}, {"被动下压", 74, 74}, {"转阶段", 157, 179}, {"劫火", 180, 197}, {"硬直、倒地、骑乘", 217, 305},
};
const AiGroup kAiRajang[] = {
    {"抓取落空", 103, 104}, {"硬直、倒地、陷阱", 142, 204}, {"死亡", 205, 211}, {"骑乘", 212, 221}, {"红手解除", 347, 347},
};
const AiGroup kAiAlatreon[] = {
    {"受击、倒地、骑乘、死亡", 53, 107}, {"龙魂释放", 133, 136}, {"终结审判", 181, 182},
};
const AiGroup kAiVelkhana[] = {
    {"冰甲强化", 133, 134}, {"冰甲全开", 135, 137}, {"受击、倒地、骑乘", 141, 202}, {"死亡", 207, 209},
};

bool AllAllowed(const MonCfg& c, const std::vector<int>& ids)
{
    for (int id : ids)
        if (!AiAllowed(c, id)) return false;
    return !ids.empty();
}

void AiRow(Model& m, const std::string& id, const char* label, const std::vector<int>& ids, bool dim, bool focus)
{
    bool on = AllAllowed(m.cfg->Mon(), ids);
    if (ToggleRow(id.c_str(), label, &on, dim)) {
        SetAiAllowed(m.cfg->Mon(), ids, on);
        m.reqSave = true;
    }
    if (focus) FocusDefault();
}

void PageAi(Model& m)
{
    Config& c = *m.cfg;
    PageHeader("AI 放行");
    KindRow(m, true);
    MonCfg& mc = c.Mon();
    if (ToggleRow("##aion", "开启", &mc.aiFilter)) m.reqSave = true;
    const bool dim = !mc.aiFilter;
    Section("固定");
    std::vector<int> fixed;
    const AiGroup* fixedList = kAiFatalis;
    int fixedCount = (int)(sizeof(kAiFatalis) / sizeof(kAiFatalis[0]));
    if (c.control == kKindRajang) { fixedList = kAiRajang; fixedCount = (int)(sizeof(kAiRajang) / sizeof(kAiRajang[0])); }
    if (c.control == kKindAlatreon) { fixedList = kAiAlatreon; fixedCount = (int)(sizeof(kAiAlatreon) / sizeof(kAiAlatreon[0])); }
    if (c.control == kKindVelkhana) { fixedList = kAiVelkhana; fixedCount = (int)(sizeof(kAiVelkhana) / sizeof(kAiVelkhana[0])); }
    for (int k = 0; k < fixedCount; ++k) {
        const AiGroup& g = fixedList[k];
        std::vector<int> ids;
        for (int i = g.lo; i <= g.hi; ++i) ids.push_back(i);
        fixed.insert(fixed.end(), ids.begin(), ids.end());
        AiRow(m, std::string("##ai") + g.label, g.label, ids, dim, false);
    }
    static const char* const kStances[kTables] = {"两足", "四足", "飞行", "高台", "招式", "地面", "飞行", "地面", "飞行"};
    for (int st = FirstTable(c.control); st < FirstTable(c.control) + TableCount(c.control); ++st) {
        bool header = false;
        for (const MoveGroup& g : Groups(c, st)) {
            std::vector<int> ids;
            for (int i : g.idx)
                if (!c.keys[st][i].seq.empty()) ids.push_back(c.keys[st][i].seq[0]);
            if (ids.empty()) continue;   // 切换键（高台招式 / 返回）不是动作
            // 已经算在上面固定那几组里的（怒吼）不再列
            if (std::all_of(ids.begin(), ids.end(), [&](int id) { return std::find(fixed.begin(), fixed.end(), id) != fixed.end(); }))
                continue;
            if (!header) { Section(kStances[st]); header = true; }
            AiRow(m, "##ai" + std::to_string(st) + g.label, g.label.c_str(), ids, dim, false);
        }
    }
}

// ---------------------------------------------------------------------------
//  镜头页
// ---------------------------------------------------------------------------
void PageCamera(Model& m)
{
    PageHeader("镜头");
    KindRow(m, true);
    MonCfg& c = m.cfg->Mon();
    bool ch = false;
    ch |= SliderRow("##h", "高度", &c.camHeight, 0, 4000);
    ch |= SliderRow("##f", "前后", &c.camForward, -3000, 3000);
    ch |= SliderRow("##bf", "头侧距离", &c.bodyFront, 100, 8000);
    ch |= SliderRow("##bb", "尾侧距离", &c.bodyBack, 100, 8000);
    ch |= SliderRow("##bw", "两侧距离", &c.bodyWidth, 100, 8000);
    ch |= SliderRow("##mg", "离身体", &c.camMargin, 0, 4000);
    ch |= SliderRow("##sh", "左右偏移", &c.camShoulder, -3000, 3000);
    ch |= SliderRow("##pt", "俯仰跟随", &c.camPitch, 0, 100, false, "%.0f%%");
    if (ch) m.reqSave = true;
    ImGui::Dummy(ImVec2(0, 10 * S));
    if (PillButton("##camreset", "恢复默认", ImGui::GetContentRegionAvail().x - 6 * S, 44 * S, kSecondary)) {
        const MonCfg d = DefaultMon(m.cfg->control);
        c.camHeight = d.camHeight;
        c.camForward = d.camForward;
        c.bodyFront = d.bodyFront;
        c.bodyBack = d.bodyBack;
        c.bodyWidth = d.bodyWidth;
        c.camMargin = d.camMargin;
        c.camShoulder = d.camShoulder;
        c.camPitch = d.camPitch;
        m.reqSave = true;
    }
}

// ---------------------------------------------------------------------------
//  设置页
// ---------------------------------------------------------------------------
// 输入法正在打的拼音和候选词，画在输入框正下方（输入法自己的候选窗口在游戏里出不来）。照搬 Better-IN-Q
void ImeStrip(const Model& m, ImVec2 fieldMin, ImVec2 fieldMax)
{
    auto width = [](const std::string& s) { return fReg->CalcTextSizeA(szBody, FLT_MAX, 0.0f, s.c_str()).x; };
    const float padX = 12 * S, padY = 8 * S, gap = 18 * S, numGap = 5 * S, lineH = szBody + 6 * S;
    // 和输入框一样宽，候选一行放不下就换行（不伸到面板外面去）
    const float inner = std::max(fieldMax.x - fieldMin.x - padX * 2, 120 * S);
    struct Cell { std::string num; float numW, wordW, x; int row; };
    std::vector<Cell> cells;
    float x = 0, used = 0;
    int row = 0;
    for (std::size_t i = 0; i < m.imeCands.size(); ++i) {
        Cell c{std::to_string(i + 1), 0, 0, 0, 0};
        c.numW = width(c.num);
        c.wordW = width(m.imeCands[i]);
        const float cw = c.numW + numGap + c.wordW;
        if (x > 0 && x + cw > inner) { ++row; x = 0; }
        c.x = x;
        c.row = row;
        x += cw + gap;
        used = std::max(used, c.x + cw);
        cells.push_back(c);
    }
    const float compW = m.imeComp.empty() ? 0 : width(m.imeComp);
    const int lines = (compW > 0 ? 1 : 0) + (cells.empty() ? 0 : row + 1);
    if (!lines) return;
    const float w = std::max(compW, used) + padX * 2, h = lines * lineH + padY * 2 - 6 * S;
    const ImVec2 a(fieldMin.x, fieldMax.y + 6 * S);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), IM_COL32(24, 22, 18, 248), 10 * S);
    dl->AddRect(a, ImVec2(a.x + w, a.y + h), IM_COL32(226, 194, 122, 110), 10 * S, 0, 1.0f * S);
    float y = a.y + padY;
    if (compW > 0) {
        dl->AddText(fReg, szBody, ImVec2(a.x + padX, y), kGold, m.imeComp.c_str());
        y += lineH;
    }
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const Cell& c = cells[i];
        const ImVec2 q(a.x + padX + c.x, y + c.row * lineH);
        dl->AddText(fReg, szBody, q, kMuted, c.num.c_str());
        dl->AddText(fReg, szBody, ImVec2(q.x + c.numW + numGap, q.y), (int)i == m.imeSel ? kGold : kText, m.imeCands[i].c_str());
    }
}

void MessageField(Model& m, int kind)
{
    Config& c = *m.cfg;
    if (!g_msgSynced) {
        for (int k = 0; k < kKinds; ++k) std::snprintf(g_msgBuf[k], sizeof(g_msgBuf[k]), "%s", c.mon[k].partyText.c_str());
        g_msgSynced = true;
    }
    char* buf = g_msgBuf[kind];
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddText(fReg, szBody, ImVec2(p.x + 14 * S, p.y + 4 * S + ImGui::GetStyle().FramePadding.y), kMuted,
                                        KindName(kind));
    ImGui::SetCursorScreenPos(ImVec2(p.x + w * 0.22f, p.y + 4 * S));
    ImGui::SetNextItemWidth(w * 0.78f - 6 * S);
    ImGui::PushFont(fReg, szBody);
    // ; 是配置文件的注释符，不收
    auto noComment = [](ImGuiInputTextCallbackData* d) { return d->EventChar == ';' ? 1 : 0; };
    // 游戏的聊天缓冲区 128 字节
    if (g_focusMsg && kind == c.control) { ImGui::SetKeyboardFocusHere(); g_focusMsg = false; }
    ImGui::PushID(kind);
    const bool changed = ImGui::InputText("##msg", buf, sizeof(g_msgBuf[kind]), ImGuiInputTextFlags_CallbackCharFilter, noComment);
    ImGui::PopID();
    if (ImGui::IsItemActive()) {
        m.wantIme = true;   // 打字时挂上输入法，能打中文
        ImeStrip(m, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    }
    ImGui::PopFont();
    if (changed) {
        std::string t = buf;
        const std::size_t a = t.find_first_not_of(' '), b = t.find_last_not_of(' ');
        c.mon[kind].partyText = a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
        m.reqSave = true;
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 46 * S));
    ImGui::Dummy(ImVec2(0, 0));
}

void PageSettings(Model& m)
{
    Config& c = *m.cfg;
    PageHeader("设置");

    // 怪物选择下面只放这只怪自己的设置，切换怪物时跟着换
    KindRow(m, true);
    float* hp = c.control == kKindRajang ? &c.rajangHp : c.control == kKindAlatreon ? &c.alatreonHp
                : c.control == kKindVelkhana ? &c.velkhanaHp : &c.fatalisHp;
    if (SliderRow("##monhp", "血量", hp, 10, 500, false, "%.0f%%")) m.reqSave = true;
    float* flinch = c.control == kKindRajang ? &c.rajangFlinch : c.control == kKindAlatreon ? &c.alatreonFlinch
                    : c.control == kKindVelkhana ? &c.velkhanaFlinch : &c.fatalisFlinch;
    if (SliderRow("##flinch", "受击硬直", flinch, 0, 200, false, "%.0f%%")) m.reqSave = true;
    if (SliderRow("##snd", "声音放大", &c.Mon().soundBoost, 100, 500, false, "%.0f%%")) m.reqSave = true;
    if (SliderRow("##cancel", "取消后摇", &c.Mon().cancelPercent, 30, 100, false, "%.0f%%")) m.reqSave = true;
    float& pre = c.Mon().preInput;
    if (SliderRow("##preinput", "预输入窗口", &pre, kPreInputMin, kPreInputOff, false, pre >= kPreInputOff ? "不限" : "%.1f 秒", 1))
        m.reqSave = true;
    // 劫火、扇形火是原伤害的百分比，审判是对方最大血量的百分比
    if (c.control == kKindFatalis) {
        if (SliderRow("##snv", "转阶段劫火", &c.shiftNovaDamage, 0, 200, false, "%.0f%%")) m.reqSave = true;
        if (SliderRow("##nv", "P3 劫火", &c.novaDamage, 0, 200, false, "%.0f%%")) m.reqSave = true;
        if (SliderRow("##fan", "扇形火", &c.fanFireDamage, 0, 200, false, "%.0f%%")) m.reqSave = true;
    }
    if (c.control == kKindAlatreon) {
        if (SliderRow("##jd", "审判", &c.judgmentDamage, 0, 100, false, "%.0f%% 血量")) m.reqSave = true;
        if (ToggleRow("##climb", "再见了妈妈，今晚我就要远航", &c.novaClimb)) m.reqSave = true;
    }

    Section("猎人");
    if (ToggleRow("##inv", "操控时无敌", &c.invincible)) m.reqSave = true;
    if (ToggleRow("##hide", "操控时隐藏", &c.hideHunter)) m.reqSave = true;

    Section("显示");
    if (ToggleRow("##hp", "怪物血条", &c.hpBar)) m.reqSave = true;
    if (c.hpBar) {
        bool ch = false;
        ch |= SliderRow("##hx", "血条左右", &c.hpBarX, 0, 1600);
        ch |= SliderRow("##hy", "血条上下", &c.hpBarY, 0, 900);
        ch |= SliderRow("##hw", "血条长度", &c.hpBarWidth, 200, 1200);
        if (ch) m.reqSave = true;
    }
    if (ToggleRow("##mhp", "其他怪物血条", &c.monsterHpBar)) m.reqSave = true;
    int style = c.psButtons ? 0 : 1;
    static const char* const kStyles[] = {"PS", "Xbox"};
    if (SegRow("bs", "按键图标", &style, 2, kStyles, false)) {
        // 写法跟着换，配置文件里也是这一套名字
        const bool ps = style == 0;
        if (ps != c.psButtons) {
            c.psButtons = ps;
            for (auto& list : c.keys)
                for (Binding& b : list)
                    if (!b.spec.empty()) b.spec = ComboSpec(ParseCombo(b.spec), ps);
            m.reqSave = true;
        }
    }

    Section("全队消息");
    if (ToggleRow("##pm", "开始操控时发送", &c.partyMessage)) m.reqSave = true;
    if (c.partyMessage)
        for (int k = 0; k < kKinds; ++k) MessageField(m, k);

    Section("快捷键");
    ChipHeader("手柄", "键盘");
    auto padOf = [&](unsigned mask) { return mask ? ComboText(ComboSpec(mask, c.psButtons), c.psButtons) : std::string(); };
    ChipRow(m, "hkt", "开始 / 停止操控", kCapHotPad, padOf(c.toggle), kCapHotKey, keys::Label(c.toggleKey),
            [](Model& mm, unsigned mask, const std::vector<int>&) { if (mask) mm.cfg->toggle = mask; },
            [](Model& mm, unsigned, const std::vector<int>& ks) { if (!ks.empty()) mm.cfg->toggleKey = ks[0]; }, false, false);
    ChipRow(m, "hkp", "打开设置", kCapHotPad, padOf(c.panel), kCapHotKey, c.panelKey ? keys::Label(c.panelKey) : std::string(),
            [](Model& mm, unsigned mask, const std::vector<int>&) { if (mask || mm.cfg->panelKey) mm.cfg->panel = mask; },
            [](Model& mm, unsigned, const std::vector<int>& ks) { if (!ks.empty() || mm.cfg->panel) mm.cfg->panelKey = ks.empty() ? 0 : ks[0]; },
            true, false);
    CaptureHint();

    ImGui::Dummy(ImVec2(0, 14 * S));
    Text(fReg, szSmall, kFaint, ("咒灵操术 " + m.version).c_str());
}

// ---------------------------------------------------------------------------
//  左侧栏（同 Better-IN-Q）
// ---------------------------------------------------------------------------
bool Sidebar(float x, float y, float w, float h)
{
    struct It { Page p; Icon ic; const char* label; };
    static const It items[] = {{kMoves, kIcKeys, "招式"}, {kAi, kIcAi, "AI"}, {kCamera, kIcCam, "镜头"}, {kSettings, kIcGear, "设置"}};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetWindowPos();
    dl->AddLine(ImVec2(o.x + x + w, o.y + y + 14 * S), ImVec2(o.x + x + w, o.y + y + h - 14 * S), IM_COL32(201, 164, 92, 40), 1.0f);
    ImGuiID ids[4] = {};
    int focused = -1, pressed = -1, curIdx = 0;
    for (int k = 0; k < 4; ++k) {
        ImGui::PushID(items[k].label);
        ids[k] = ImGui::GetID("##side");
        ImGui::PopID();
        if (items[k].p == g_page) curIdx = k;
    }
    g_sideCurId = ids[curIdx];
    const bool inSide = std::find(ids, ids + 4, GImGui->NavId) != ids + 4;
    if (!inSide) ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    float iy = y + 18 * S;
    for (int k = 0; k < 4; ++k) {
        const It& it = items[k];
        const float bw = 60 * S, bh = 62 * S;
        ImGui::SetCursorPos(ImVec2(x + (w - bw) * 0.5f, iy));
        ImGui::PushID(it.label);
        BeginCustom();
        if (ImGui::InvisibleButton("##side", ImVec2(bw, bh), ImGuiButtonFlags_EnableNav)) pressed = k;
        EndCustom();
        if (ImGui::IsItemFocused()) focused = k;
        ImGui::PopID();
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const bool on = g_page == it.p;
        if (on) dl->AddRectFilled(a, b, IM_COL32(226, 194, 122, 40), 14 * S);
        else if (ImGui::IsItemHovered()) dl->AddRectFilled(a, b, IM_COL32(237, 230, 214, 14), 14 * S);
        if (focused == k && NavVisible()) dl->AddRect(a - ImVec2(3, 3) * S, b + ImVec2(3, 3) * S, kGold, 16 * S, 0, 2.0f * S);
        const ImU32 col = on ? kGold : kMuted;
        DrawIcon(dl, it.ic, ImVec2((a.x + b.x) * 0.5f, a.y + 22 * S), 10 * S, col);
        CenterText(dl, fReg, szSmall, ImVec2((a.x + b.x) * 0.5f, a.y + 46 * S), col, it.label);
        iy += bh + 6 * S;
    }
    if (!inSide) ImGui::PopItemFlag();
    const bool rightKey = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, false) || ImGui::IsKeyPressed(ImGuiKey_RightArrow, false);
    if (pressed >= 0) {
        Go(items[pressed].p);
        g_sideFocusedLast = false;
    } else if (focused >= 0 && rightKey) {
        g_focus = 2;
        g_sideFocusedLast = false;
    } else if (focused >= 0) {
        if (!g_sideFocusedLast && focused != curIdx) ImGui::SetFocusID(ids[curIdx], ImGui::GetCurrentWindow());
        else if (focused != curIdx) {
            g_page = items[focused].p;   // 在侧栏里上下移：直接切页，焦点留在侧栏
            g_focus = 0;
        }
        g_sideFocusedLast = true;
    } else {
        if (g_sideFocusedLast) g_focus = 2;
        g_sideFocusedLast = false;
    }
    ImGui::SetCursorPos(ImVec2(x, y + h - 28 * S));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    CenterText(dl, fReg, szSmall * 0.9f, ImVec2(p.x + w * 0.5f, p.y), kFaint, "B 关闭");
    return focused >= 0;
}

} // namespace

void Init(float scale)
{
    S = scale < 0.7f ? 0.7f : (scale > 2.5f ? 2.5f : scale);
    szBody = 19 * S;
    szSmall = 15 * S;
    szPage = 26 * S;
    szBtn = 22 * S;
    fReg = panel::Regular();
    fBold = panel::Bold();
    ImGuiIO& io = ImGui::GetIO();
    if (!fReg) fReg = io.Fonts->AddFontDefault();
    if (!fBold) fBold = fReg;
    io.FontDefault = fReg;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;

    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 22 * S;
    st.WindowBorderSize = 1.0f;
    st.WindowPadding = ImVec2(0, 0);
    st.ChildRounding = 0;
    st.ChildBorderSize = 0;
    st.PopupRounding = 16 * S;
    st.PopupBorderSize = 1.0f;
    st.FrameRounding = 12 * S;
    st.FramePadding = ImVec2(14 * S, 10 * S);
    st.ItemSpacing = ImVec2(8 * S, 6 * S);
    st.GrabRounding = 10 * S;
    st.GrabMinSize = 18 * S;
    st.ScrollbarSize = 6 * S;
    st.ScrollbarRounding = 6 * S;
    st.SelectableTextAlign = ImVec2(0, 0.5f);

    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = V(kText);
    c[ImGuiCol_TextDisabled] = V(kMuted);
    c[ImGuiCol_WindowBg] = ImVec4(0.063f, 0.051f, 0.035f, 0.92f);
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = ImVec4(0.094f, 0.078f, 0.055f, 0.97f);
    c[ImGuiCol_Border] = V(IM_COL32(201, 164, 92, 90));
    c[ImGuiCol_FrameBg] = ImVec4(0, 0, 0, 0.35f);
    c[ImGuiCol_FrameBgHovered] = V(IM_COL32(226, 194, 122, 30));
    c[ImGuiCol_FrameBgActive] = V(IM_COL32(226, 194, 122, 46));
    c[ImGuiCol_Header] = V(IM_COL32(226, 194, 122, 30));
    c[ImGuiCol_HeaderHovered] = V(IM_COL32(237, 230, 214, 18));
    c[ImGuiCol_HeaderActive] = V(IM_COL32(226, 194, 122, 56));
    c[ImGuiCol_SliderGrab] = V(kGold);
    c[ImGuiCol_SliderGrabActive] = V(kGoldHot);
    c[ImGuiCol_CheckMark] = V(kGold);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = V(IM_COL32(237, 230, 214, 40));
    c[ImGuiCol_ScrollbarGrabHovered] = V(IM_COL32(237, 230, 214, 70));
    c[ImGuiCol_ScrollbarGrabActive] = V(IM_COL32(226, 194, 122, 120));
    c[ImGuiCol_NavCursor] = V(kGold);
    c[ImGuiCol_TextSelectedBg] = V(IM_COL32(226, 194, 122, 80));
}

void DebugFocusMessage() { g_focusMsg = true; }

void DebugGo(int page, int stance)
{
    if (page < 0 || page >= kPageCount) return;
    g_stance = stance;
    Go((Page)page);
}

void OnOpen(Model& m)
{
    g_focus = 2;
    g_sideFocusedLast = false;
    g_animHc = 0;
    g_popupLastFrame = false;
    g_msgSynced = false;
    EndCapture();
    m.capture = 0;
    ImGui::SetNavCursorVisible(true);
}

void Draw(Model& m, float screenW, float screenH)
{
    if (!m.cfg || !fReg) return;
    m.wantIme = false;
    const float W = 640 * S;
    const float sideW = 86 * S;
    const float pad = 26 * S;
    const ImVec2 inPad(12 * S, 8 * S);
    const float statusH = m.status.empty() ? 0 : szSmall + 14 * S;
    const float maxHc = std::fmin(640 * S, screenH - 160 * S), minHc = 300 * S;
    const bool measured = g_contentH[g_page] > 0;
    const float hc = measured ? std::fmin(maxHc, std::fmax(minHc, g_contentH[g_page])) : maxHc;
    float target = measured ? hc : g_animHc;
    if (g_animHc <= 0) g_animHc = target;
    else g_animHc += (target - g_animHc) * (1.0f - std::exp(-ImGui::GetIO().DeltaTime * 16.0f));
    if (std::fabs(target - g_animHc) < 0.5f) g_animHc = target;
    const float H = (pad - inPad.y) + hc + statusH + pad;
    const float Hf = g_animHc > 0 ? (pad - inPad.y) + g_animHc + statusH + pad : 0.0f;
    const float cy = std::floor(screenH * 0.5f - 20 * S);
    const ImVec2 pos(std::floor((screenW - W) * 0.5f - sideW * 0.25f), std::floor(cy - H * 0.5f));
    const ImVec2 fMin(pos.x, std::floor(cy - Hf * 0.5f)), fMax(pos.x + W, std::floor(cy - Hf * 0.5f) + Hf);
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const ImGuiWindowFlags wf = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    const bool shown = ImGui::Begin("JureiSojutsu##settings", nullptr, wf);
    ImGui::PopStyleVar();
    if (!shown) { ImGui::End(); return; }
    if (ImGui::IsWindowAppearing()) ImGui::SetWindowFocus();
    ImGuiWindow* const panelWin = ImGui::GetCurrentWindow();
    {
        const ImGuiStyle& st = ImGui::GetStyle();
        ImDrawList* bdl = Hf > 0 ? ImGui::GetBackgroundDrawList() : nullptr;
        if (bdl) bdl->AddRectFilled(fMin, fMax, ImGui::ColorConvertFloat4ToU32(st.Colors[ImGuiCol_WindowBg]), st.WindowRounding);
        if (bdl) bdl->AddRect(fMin, fMax, ImGui::GetColorU32(ImGuiCol_Border), st.WindowRounding, 0, 1.0f);
    }

    // 录键时手柄、键盘不用来导航；录键鼠时鼠标也不点面板（点下去就是在录）
    UpdateCapture(m);
    const bool capturing = !g_cap.id.empty();
    ImGuiIO& io = ImGui::GetIO();
    const ImGuiConfigFlags navFlags = ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
    if (capturing) io.ConfigFlags &= ~navFlags;
    else io.ConfigFlags |= navFlags;
    if (capturing && g_cap.kind == kCapMoveKey) {
        for (int i = 0; i < IM_ARRAYSIZE(io.MouseDown); ++i) {
            io.MouseDown[i] = io.MouseClicked[i] = io.MouseReleased[i] = io.MouseDoubleClicked[i] = false;
            io.MouseClickedCount[i] = 0;
        }
        io.MouseWheel = io.MouseWheelH = 0;
    }

    // B / Esc 关面板（录键、打字时不算）
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || g_popupLastFrame;
    const bool typing = io.WantTextInput;
    const bool backKey = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (!popup && !typing && !capturing && backKey) m.reqClose = true;

    const bool sideNav = Sidebar(0, 0, sideW, H);
    if (sideNav) ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::SetCursorPos(ImVec2(sideW + pad - inPad.x, pad - inPad.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, inPad);
    ImGui::BeginChild("##content", ImVec2(W - sideW - pad * 2 + inPad.x * 2, hc),
                      ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding, 0);
    ImGui::PopStyleVar();
    g_focusUsed = false;
    const Page drawn = g_page;
    switch (g_page) {
    case kMoves: PageMoves(m); break;
    case kAi: PageAi(m); break;
    case kCamera: PageCamera(m); break;
    case kSettings: PageSettings(m); break;
    default: break;
    }
    if (!g_focusUsed && g_page == drawn) g_focus = 0;
    g_contentH[drawn] = ImGui::GetCursorPosY() + inPad.y;
    ImGui::EndChild();
    if (sideNav) ImGui::PopItemFlag();

    // 十字键往左、内容区里左边没有能去的控件：直接去侧栏当前页那一格
    ImGuiContext& g = *GImGui;
    if (!sideNav && !popup && g_sideCurId && g.NavMoveSubmitted && g.NavMoveScoringItems && g.NavMoveDir == ImGuiDir_Left &&
        !g.NavMoveResultLocal.ID && !g.NavMoveResultLocalVisible.ID && !g.NavMoveResultOther.ID) {
        ImGui::NavMoveRequestCancel();
        ImGui::SetFocusID(g_sideCurId, ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
    }
    m.capture = !capturing ? 0 : (g_cap.kind == kCapMoveKey ? 1 : (g_cap.kind == kCapHotKey ? 2 : 0));
    if (capturing && PadKind(g_cap.kind)) m.capture = 3;   // 录手柄：主循环只要填 padHeld
    g_popupLastFrame = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);

    if (!m.status.empty()) {
        ImGui::SetCursorPos(ImVec2(sideW + pad, (pad - inPad.y) + hc + 6 * S));
        Text(fReg, szSmall, kMuted, m.status.c_str());
    }
    ImGui::End();

    if (Hf < H - 0.5f)
        for (ImGuiWindow* w : GImGui->Windows)
            if (w->RootWindow == panelWin && w->WasActive && w->DrawList)
                for (ImDrawCmd& c : w->DrawList->CmdBuffer) {
                    c.ClipRect.y = std::fmax(c.ClipRect.y, fMin.y);
                    c.ClipRect.w = std::fmin(c.ClipRect.w, fMax.y);
                }
}

} // namespace ui
