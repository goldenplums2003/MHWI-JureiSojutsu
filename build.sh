#!/bin/sh
# 用 w64devkit (MinGW-w64) 构建。  sh build.sh [dll|roar|net|netlocal|netplay|netproxy|quest|test|all]   默认 all
#   roar = 录宣传片用的特殊版 out/roar/JureiSojutsu.dll：开场定身中一开始操控，四只怪一起吼（不进发布包）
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
    g++ $COMMON -o out/link_test.exe tests/link_test.cpp src/link.cpp
    ./out/link_test.exe
fi

if [ "$WHAT" = "quest" ] || [ "$WHAT" = "all" ]; then
    echo "==> QuestLoaderFix.dll"
    g++ -shared $COMMON -s -o out/QuestLoaderFix.dll questfix/main.cpp questfix/locate.cpp src/hook.cpp
    ls -l out/QuestLoaderFix.dll
fi

if [ "$WHAT" = "roar" ]; then
    echo "==> out/roar/JureiSojutsu.dll（齐吼特殊版）"
    imgui_objs
    mkdir -p out/roar
    g++ -shared $COMMON -DJUREI_ROAR_ALL -s -I$IM -o out/roar/JureiSojutsu.dll src/main.cpp src/control.cpp src/monsters.cpp src/config.cpp src/pad.cpp \
        src/keys.cpp src/kbmfilter.cpp src/cursorfilter.cpp src/teamchat.cpp src/ui.cpp \
        src/panel.cpp src/overlay.cpp src/hook.cpp src/log.cpp src/link.cpp src/netplay.cpp $IMGUI_OBJS \
        -ld3d11 -ld3dcompiler -ldxgi -ldwmapi -limm32 -lgdi32 -lole32 -luuid -ldxguid
    ls -l out/roar/JureiSojutsu.dll
fi

if [ "$WHAT" = "dll" ] || [ "$WHAT" = "all" ]; then
    echo "==> JureiSojutsu.dll"
    imgui_objs
    g++ -shared $COMMON -s -I$IM -o out/JureiSojutsu.dll src/main.cpp src/control.cpp src/monsters.cpp src/config.cpp src/pad.cpp \
        src/keys.cpp src/kbmfilter.cpp src/cursorfilter.cpp src/teamchat.cpp src/ui.cpp \
        src/panel.cpp src/overlay.cpp src/hook.cpp src/log.cpp src/link.cpp src/netplay.cpp $IMGUI_OBJS \
        -ld3d11 -ld3dcompiler -ldxgi -ldwmapi -limm32 -lgdi32 -lole32 -luuid -ldxguid
    ls -l out/JureiSojutsu.dll
fi

if [ "$WHAT" = "net" ] || [ "$WHAT" = "all" ]; then
    echo "==> JureiNetTest.dll"
    g++ -shared $COMMON -s -o out/JureiNetTest.dll nettest/main.cpp nettest/netcore.cpp
    ls -l out/JureiNetTest.dll
fi

# 联机操控的本机联调：两个进程各带一份假 steam_api64.dll（甲旧版 SDK、乙新版），跑 netplay.cpp 的收发 16 秒（认领、按键、设置）
if [ "$WHAT" = "netplay" ]; then
    g++ -shared -O2 -std=c++17 -static -Wall -o out/fake_steam_api64.dll tests/fake_steam.cpp -lws2_32
    g++ -shared -O2 -std=c++17 -static -Wall -DFAKE_OLD_SDK -o out/fake_steam_api64_old.dll tests/fake_steam.cpp -lws2_32
    g++ $COMMON -municode -o out/netplay_host.exe tests/netplay_host.cpp src/netplay.cpp src/link.cpp src/config.cpp src/keys.cpp
    # 甲用旧版 SDK 的假 Steam（和怪猎带的一样），乙用新版
    for d in np_a np_b; do rm -rf out/$d; mkdir -p out/$d; done
    cp out/fake_steam_api64_old.dll out/np_a/steam_api64.dll
    cp out/fake_steam_api64.dll out/np_b/steam_api64.dll
    W=$(cygpath -w "$PWD/out")
    FAKE_ID=0x0110000100000001 FAKE_PEER_ID=0x0110000100000002 FAKE_PORT=47011 FAKE_PEER_PORT=47012 ./out/netplay_host.exe "$W\np_a" 16 甲 > out/np_a.log &
    FAKE_ID=0x0110000100000002 FAKE_PEER_ID=0x0110000100000001 FAKE_PORT=47012 FAKE_PEER_PORT=47011 ./out/netplay_host.exe "$W\np_b" 16 乙 > out/np_b.log
    wait
    for d in np_a np_b; do echo "== $d"; cat out/$d.log; done
fi

# steam_api64.dll 是转发层时（真正的库改名 steam_api64_o.dll）：甲的转发层一加载就填好指针，乙的晚 1.5 秒。
# 两边都不能崩，都要走旧版接口。只看能不能连上，跑 6 秒
if [ "$WHAT" = "netproxy" ] || [ "$WHAT" = "all" ]; then
    g++ -shared -O2 -std=c++17 -static -Wall -DFAKE_OLD_SDK -o out/fake_steam_api64_old.dll tests/fake_steam.cpp -lws2_32
    g++ -shared -O2 -std=c++17 -static -Wall -Wl,--export-all-symbols -o out/fake_steam_proxy.dll tests/fake_steam_proxy.cpp
    g++ $COMMON -municode -o out/netplay_host.exe tests/netplay_host.cpp src/netplay.cpp src/link.cpp src/config.cpp src/keys.cpp
    for d in px_a px_b; do
        rm -rf out/$d; mkdir -p out/$d
        cp out/fake_steam_proxy.dll out/$d/steam_api64.dll
        cp out/fake_steam_api64_old.dll out/$d/steam_api64_o.dll
    done
    W=$(cygpath -w "$PWD/out")
    FAKE_PROXY_DELAY=0 FAKE_ID=0x0110000100000001 FAKE_PEER_ID=0x0110000100000002 FAKE_PORT=47021 FAKE_PEER_PORT=47022 ./out/netplay_host.exe "$W\px_a" 6 甲 > out/px_a.log &
    PXA=$!
    FAKE_PROXY_DELAY=1500 FAKE_ID=0x0110000100000002 FAKE_PEER_ID=0x0110000100000001 FAKE_PORT=47022 FAKE_PEER_PORT=47021 ./out/netplay_host.exe "$W\px_b" 6 乙 > out/px_b.log
    wait $PXA
    for d in px_a px_b; do
        grep -q "Steam 就绪（旧版接口）" out/$d.log && grep -q "对方设置 收到且对" out/$d.log || { echo "FAIL $d"; cat out/$d.log; exit 1; }
    done
    echo "转发层：两边都连上了"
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
