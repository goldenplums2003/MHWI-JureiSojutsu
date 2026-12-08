#pragma once
// ============================================================================
//  feed.h —— 一个人的操作：现在按住的状态 + 还没被取走的按键
//
//  本机玩家的由主循环每帧读手柄键鼠放进来，队友的由联机线程收到操作包时放进来；
//  怪物的 AI 更新里（控制器决定这一帧做什么时）取走。
// ============================================================================
#include <bitset>
#include <cstdint>
#include <mutex>

#include "link.h"

class Feed {
public:
    struct Taken {
        link::Frame frame;
        unsigned pressed = 0;             // 这段时间新按下的手柄按钮
        std::bitset<256> keysPressed;     // 新按下的键盘键、鼠标键
        bool fresh = false;               // 最近更新过（没过期）
    };

    void Set(const link::Frame& f, std::uint64_t nowMs)
    {
        std::lock_guard<std::mutex> lk(mx_);
        frame_ = f;
        at_ = nowMs;
    }

    void Push(const link::Press& p)
    {
        std::lock_guard<std::mutex> lk(mx_);
        pressed_ |= p.pad;
        keys_ |= p.keys;
    }

    // 取这一帧的：当前状态 + 攒下的按键（取走）。超过 staleMs 没更新：当作什么都没按
    Taken Take(std::uint64_t nowMs, std::uint64_t staleMs)
    {
        std::lock_guard<std::mutex> lk(mx_);
        Taken t;
        t.fresh = at_ && nowMs >= at_ && nowMs - at_ <= staleMs;
        if (t.fresh) {
            t.frame = frame_;
            t.pressed = pressed_;
            t.keysPressed = keys_;
        }
        pressed_ = 0;
        keys_.reset();
        return t;
    }

    // 丢掉攒下的按键（放特殊动作时按的不算预输入）
    void Drop()
    {
        std::lock_guard<std::mutex> lk(mx_);
        pressed_ = 0;
        keys_.reset();
    }

    void Clear()
    {
        std::lock_guard<std::mutex> lk(mx_);
        frame_ = link::Frame();
        at_ = 0;
        pressed_ = 0;
        keys_.reset();
    }

    std::uint64_t At() const
    {
        std::lock_guard<std::mutex> lk(mx_);
        return at_;
    }

private:
    mutable std::mutex mx_;
    link::Frame frame_;
    std::uint64_t at_ = 0;
    unsigned pressed_ = 0;
    std::bitset<256> keys_;
};
