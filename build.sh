#!/bin/sh
# 用 w64devkit (MinGW-w64) 构建。  sh build.sh [dll|net|netlocal|quest|test|all]   默认 all
#   net = 联机通道测试 JureiNetTest.dll；quest = 自制任务加载 QuestLoaderFix.dll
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
    g++ $COMMON -o out/netcore_test.exe tests/netcore_test.cpp nettest/netcore.cpp
    ./out/netcore_test.exe
    g++ $COMMON -o out/questfix_test.exe tests/questfix_test.cpp questfix/locate.cpp src/hook.cpp
    ./out/questfix_test.exe
fi

if [ "$WHAT" = "quest" ] || [ "$WHAT" = "all" ]; then
    echo "==> QuestLoaderFix.dll"
    g++ -shared $COMMON -s -o out/QuestLoaderFix.dll questfix/main.cpp questfix/locate.cpp src/hook.cpp
    ls -l out/QuestLoaderFix.dll
fi

if [ "$WHAT" = "dll" ] || [ "$WHAT" = "all" ]; then
    echo "==> JureiSojutsu.dll"
    imgui_objs
    g++ -shared $COMMON -s -I$IM -o out/JureiSojutsu.dll src/main.cpp src/control.cpp src/monsters.cpp src/config.cpp src/pad.cpp \
        src/keys.cpp src/kbmfilter.cpp src/cursorfilter.cpp src/teamchat.cpp src/ui.cpp \
        src/panel.cpp src/overlay.cpp src/hook.cpp src/log.cpp $IMGUI_OBJS \
        -ld3d11 -ld3dcompiler -ldxgi -ldwmapi -limm32 -lgdi32 -lole32 -luuid -ldxguid
    ls -l out/JureiSojutsu.dll
fi

if [ "$WHAT" = "net" ] || [ "$WHAT" = "all" ]; then
    echo "==> JureiNetTest.dll"
    g++ -shared $COMMON -s -o out/JureiNetTest.dll nettest/main.cpp nettest/netcore.cpp
    ls -l out/JureiNetTest.dll
fi

# 联机测试的本机联调：两个进程各带一份假 steam_api64.dll，用本机 UDP 互发 20 秒，看两边日志
if [ "$WHAT" = "netlocal" ]; then
    g++ -shared -O2 -std=c++17 -static -Wall -o out/fake_steam_api64.dll tests/fake_steam.cpp -lws2_32
    g++ -O2 -std=c++17 -static -municode -Wall -o out/nettest_host.exe tests/nettest_host.cpp
    for d in nt_a nt_b; do rm -rf out/$d; mkdir -p out/$d; cp out/fake_steam_api64.dll out/$d/steam_api64.dll; cp out/JureiNetTest.dll out/$d/; done
    W=$(cygpath -w "$PWD/out")
    FAKE_ID=0x0110000100000001 FAKE_PEER_ID=0x0110000100000002 FAKE_PORT=47001 FAKE_PEER_PORT=47002 ./out/nettest_host.exe "$W\nt_a" 20 &
    FAKE_ID=0x0110000100000002 FAKE_PEER_ID=0x0110000100000001 FAKE_PORT=47002 FAKE_PEER_PORT=47001 ./out/nettest_host.exe "$W\nt_b" 20
    wait
    for d in nt_a nt_b; do echo "== $d"; cat out/$d/JureiNetTest/JureiNetTest.log; done
fi
