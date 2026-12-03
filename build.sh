#!/bin/sh
# 用 w64devkit (MinGW-w64) 构建。  sh build.sh [dll|test|all]   默认 all
set -e
export PATH="/d/w64devkit/bin:$PATH"
cd "$(dirname "$0")"
mkdir -p out/obj
WHAT="${1:-all}"
# IMCFG：ImGui 的编译配置（断言不 abort，见 src/imgui_user.h），ImGui 本体和我们的代码都要带
IMCFG="-Isrc -DIMGUI_USER_CONFIG=\"imgui_user.h\""
COMMON="-O2 -std=c++17 -static -static-libgcc -static-libstdc++ -Wall -Wno-unused-function $IMCFG"
IM=third_party/imgui

# ImGui 本体和后端只在源码或配置变了时重编
imgui_objs() {
    for f in imgui imgui_draw imgui_tables imgui_widgets; do
        [ out/obj/$f.o -nt $IM/$f.cpp ] && [ out/obj/$f.o -nt src/imgui_user.h ] || g++ -c -O2 -std=c++17 $IMCFG -I$IM -o out/obj/$f.o $IM/$f.cpp
    done
    for f in imgui_impl_dx11 imgui_impl_dx12 imgui_impl_win32; do
        # WIDL_EXPLICIT_AGGREGATE_RETURNS：让 MinGW 的 d3d12.h 按 COM 的规矩返回结构体（见 src/overlay.cpp 开头）
        [ out/obj/$f.o -nt $IM/backends/$f.cpp ] && [ out/obj/$f.o -nt src/imgui_user.h ] ||
            g++ -c -O2 -std=c++17 $IMCFG -DWIDL_EXPLICIT_AGGREGATE_RETURNS -I$IM -o out/obj/$f.o $IM/backends/$f.cpp
    done
}
IMGUI_OBJS="out/obj/imgui.o out/obj/imgui_draw.o out/obj/imgui_tables.o out/obj/imgui_widgets.o out/obj/imgui_impl_dx11.o out/obj/imgui_impl_dx12.o out/obj/imgui_impl_win32.o"

if [ "$WHAT" = "test" ] || [ "$WHAT" = "all" ]; then
    echo "==> tests"
    g++ $COMMON -o out/hook_test.exe tests/hook_test.cpp src/hook.cpp
    ./out/hook_test.exe
    g++ $COMMON -o out/config_test.exe tests/config_test.cpp src/config.cpp src/keys.cpp
    ./out/config_test.exe
    g++ $COMMON -o out/reader_test.exe tests/reader_test.cpp
    ./out/reader_test.exe
    g++ $COMMON -o out/pad_test.exe tests/pad_test.cpp src/pad.cpp src/hook.cpp src/log.cpp
    ./out/pad_test.exe
fi

if [ "$WHAT" = "dll" ] || [ "$WHAT" = "all" ]; then
    echo "==> JureiSojutsu.dll"
    imgui_objs
    g++ -shared $COMMON -s -I$IM -o out/JureiSojutsu.dll src/main.cpp src/control.cpp src/config.cpp src/pad.cpp \
        src/keys.cpp src/kbmfilter.cpp src/cursorfilter.cpp src/teamchat.cpp src/ui.cpp \
        src/panel.cpp src/overlay.cpp src/hook.cpp src/log.cpp $IMGUI_OBJS \
        -ld3d11 -ld3dcompiler -ldxgi -ldwmapi -limm32 -lgdi32 -lole32 -luuid -ldxguid
    ls -l out/JureiSojutsu.dll
fi
