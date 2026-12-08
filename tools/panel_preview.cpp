// 在游戏外把设置面板画出来存成 PNG，检查布局。离屏渲染，不开窗口。
//   panel_preview.exe <输出目录> [宽 高]
// 用法见 tools/preview.sh。面板用的字体平时由出招表（panel.cpp）载入，这里自己载。
#include <windows.h>
#include <d3d11.h>
#include <wincodec.h>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/config.h"
#include "../src/ui.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_dx11.h"

// ImGui 的断言（见 src/imgui_user.h）：插件里记日志，这里打出来，预览时就能看到用法错误
int g_asserts = 0;
void ImGuiAssertFailed(const char* expr, const char* file, int line)
{
    if (++g_asserts <= 20) std::printf("ImGui 断言失败：%s（%s:%d）\n", expr, file, line);
}

namespace {
ImFont* g_reg = nullptr;
ImFont* g_bold = nullptr;
}
namespace panel {
ImFont* Regular() { return g_reg; }
ImFont* Bold() { return g_bold; }
}

static ID3D11Device* dev = nullptr;
static ID3D11DeviceContext* ctx = nullptr;

static bool SavePng(ID3D11Texture2D* tex, int w, int h, const std::wstring& path)
{
    D3D11_TEXTURE2D_DESC d{};
    tex->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* st = nullptr;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &st))) return false;
    ctx->CopyResource(st, tex);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &map))) { st->Release(); return false; }
    IWICImagingFactory* f = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
    IWICStream* s = nullptr;
    f->CreateStream(&s);
    s->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    IWICBitmapEncoder* enc = nullptr;
    f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
    enc->Initialize(s, WICBitmapEncoderNoCache);
    IWICBitmapFrameEncode* fr = nullptr;
    enc->CreateNewFrame(&fr, nullptr);
    fr->Initialize(nullptr);
    fr->SetSize(w, h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    fr->SetPixelFormat(&fmt);
    fr->WritePixels(h, map.RowPitch, map.RowPitch * h, (BYTE*)map.pData);
    fr->Commit();
    enc->Commit();
    fr->Release(); enc->Release(); s->Release(); f->Release();
    ctx->Unmap(st, 0);
    st->Release();
    return true;
}

static void FakeScene(ImDrawList* dl, float W, float H)
{
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H * 0.55f), IM_COL32(120, 110, 100, 255), IM_COL32(150, 120, 100, 255),
                                IM_COL32(175, 120, 90, 255), IM_COL32(160, 110, 95, 255));
    dl->AddTriangleFilled(ImVec2(W * 0.05f, H * 0.55f), ImVec2(W * 0.30f, H * 0.18f), ImVec2(W * 0.55f, H * 0.55f), IM_COL32(95, 80, 75, 255));
    dl->AddRectFilledMultiColor(ImVec2(0, H * 0.55f), ImVec2(W, H), IM_COL32(70, 60, 55, 255), IM_COL32(85, 70, 60, 255),
                                IM_COL32(45, 40, 38, 255), IM_COL32(40, 35, 33, 255));
    dl->AddRectFilled(ImVec2(W * 0.60f, H * 0.42f), ImVec2(W * 0.70f, H * 0.47f), IM_COL32(240, 240, 235, 255), 6);
}

int wmain(int argc, wchar_t** argv)
{
    const std::wstring outDir = argc > 1 ? argv[1] : L".";
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const int W = argc > 3 ? _wtoi(argv[2]) : 1920, H = argc > 3 ? _wtoi(argv[3]) : 1080;
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (!dev) D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    D3D11_TEXTURE2D_DESC td{};
    td.Width = W; td.Height = H; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* rt = nullptr;
    dev->CreateTexture2D(&td, nullptr, &rt);
    ID3D11RenderTargetView* rtv = nullptr;
    dev->CreateRenderTargetView(rt, nullptr, &rtv);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)W, (float)H);
    io.IniFilename = nullptr;   // 别在当前目录写 imgui.ini
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    ImGui_ImplDX11_Init(dev, ctx);
    ImFontConfig fc;
    fc.Flags |= ImFontFlags_NoLoadError;
    g_reg = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\msyh.ttc", 18.0f, &fc);
    g_bold = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\msyhbd.ttc", 18.0f, &fc);
    ImFontConfig merge;
    merge.MergeMode = true;
    merge.Flags |= ImFontFlags_NoLoadError;
    io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\seguisym.ttf", 18.0f, &merge);
    ui::Init(H / 1080.0f);

    Config cfg = DefaultConfig();
    cfg.partyMessage = true;
    ui::Model m;
    m.cfg = &cfg;
    m.version = "0.2 测试版";

    struct Shot { int page, stance; const wchar_t* name; const char* status; float scroll = 0; };
    const Shot shots[] = {
        {0, 0, L"preview_moves_l2.png", ""},
        {0, 2, L"preview_moves_fly.png", ""},
        {0, 3, L"preview_moves_high.png", ""},
        {0, 0, L"preview_moves_rajang.png", ""},
        {0, 0, L"preview_moves_rajang_end.png", "", 99999},
        {0, 0, L"preview_moves_alatreon.png", ""},
        {0, 1, L"preview_moves_alatreon_fly.png", ""},
        {0, 0, L"preview_moves_velkhana.png", ""},
        {0, 0, L"preview_moves_velkhana_end.png", "", 99999},
        {0, 1, L"preview_moves_velkhana_fly.png", ""},
        {1, 0, L"preview_ai.png", ""},
        {1, 0, L"preview_ai_rajang.png", ""},
        {1, 0, L"preview_ai_alatreon.png", ""},
        {1, 0, L"preview_ai_velkhana.png", ""},
        {2, 0, L"preview_camera.png", ""},
        {2, 0, L"preview_camera_rajang.png", ""},
        {2, 0, L"preview_camera_alatreon.png", ""},
        {2, 0, L"preview_camera_velkhana.png", ""},
        {3, 0, L"preview_settings.png", "咒灵操术：开始操控（Share 显示 / 隐藏出招表）"},
        {3, 0, L"preview_ime.png", "", 99999},
        {3, 0, L"preview_settings_more.png", "", 600},
        {3, 0, L"preview_settings_end.png", "", 99999},
        {3, 0, L"preview_settings_alatreon.png", ""},
    };
    bool first = true;
    for (const Shot& s : shots) {
        m.status = s.status;
        const std::wstring sn = s.name;
        cfg.control = sn.find(L"rajang") != std::wstring::npos     ? kKindRajang
                      : sn.find(L"alatreon") != std::wstring::npos ? kKindAlatreon
                      : sn.find(L"velkhana") != std::wstring::npos ? kKindVelkhana
                                                                   : kKindFatalis;
        const bool ime = std::wstring(s.name) == L"preview_ime.png";
        m.imeComp = ime ? "hei'long" : "";
        m.imeCands = ime ? std::vector<std::string>{"\xE9\xBB\x91\xE9\xBE\x99", "\xE9\xBB\x91", "\xE5\x98\xBF",
                                                    "\xE9\xBB\x91\xE7\xAC\xBC", "\xE9\xBB\x91\xE9\xBE\x99\xE6\xB1\x9F"}
                         : std::vector<std::string>();
        m.imeSel = ime ? 0 : -1;
        for (int f = 0; f < 8; ++f) {
            io.DeltaTime = 1.0f / 60.0f;
            ImGui_ImplDX11_NewFrame();
            ImGui::NewFrame();
            if (f == 0) {
                if (first) { ui::OnOpen(m); first = false; }
                ui::DebugGo(s.page, s.stance);
                if (ime) ui::DebugFocusMessage();
            }
            ImGui::SetNavCursorVisible(true);
            FakeScene(ImGui::GetBackgroundDrawList(), (float)W, (float)H);
            ui::Draw(m, (float)W, (float)H);
            // 内容区滚到这张要的位置（下一帧生效）；没写的回到顶上，不沿用上一张的滚动
            for (ImGuiWindow* win : GImGui->Windows)
                if (std::string(win->Name).find("##content") != std::string::npos) ImGui::SetScrollY(win, s.scroll);
            ImGui::Render();
            const float clear[4] = {0, 0, 0, 1};
            ctx->OMSetRenderTargets(1, &rtv, nullptr);
            ctx->ClearRenderTargetView(rtv, clear);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
        const std::wstring path = outDir + L"\\" + s.name;
        std::wprintf(L"%ls %ls\n", SavePng(rt, W, H, path) ? L"saved" : L"FAILED", path.c_str());
    }
    std::printf("ImGui 断言失败 %d 次\n", g_asserts);
    ImGui_ImplDX11_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
