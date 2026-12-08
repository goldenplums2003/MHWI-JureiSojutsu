#pragma once
// ============================================================================
//  panel.h —— 右上角的出招表（操控时一直显示，Share / Tab 隐藏 / 显示）
//  画在游戏画面上、不拦输入（用画面挂钩的「特效层」）。左上角操控的怪的血条也在这里画。
// ============================================================================

struct ImFont;

namespace panel {

void Init(float scale);          // 画面挂钩建好 ImGui 之后（渲染线程）：载入字体
void Draw(float w, float h);     // 每帧（渲染线程）
// 载入的字体（设置面板共用）
ImFont* Regular();
ImFont* Bold();

} // namespace panel
