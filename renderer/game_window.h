#pragma once
#include "window_target.h"
#include "hud.h"
#include <cstdio>
#include <filesystem>

namespace an2 {
struct Mission {
    void* (*current)() = nullptr;
    bool (*setPause)(void*, bool) = nullptr;
};

class MenuPause {
public:
    explicit MenuPause(Mission mission) : mission_(mission) {
        if (!mission_.current || !mission_.setPause) return;
        auto* session = mission_.current();
        if (session && mission_.setPause(session, true)) session_ = session;
    }
    ~MenuPause() {
        if (session_ && mission_.current() == session_) mission_.setPause(session_, false);
    }
    MenuPause(const MenuPause&) = delete;
    MenuPause& operator=(const MenuPause&) = delete;
    bool active() const { return session_ != nullptr; }
private:
    Mission mission_;
    void* session_ = nullptr;
};

class GameWindow {
public:
    enum Mode : UINT { Windowed = 1, Borderless, Fullscreen };
    using Resize = bool (*)(SIZE);
    GameWindow(WindowTarget& output, UINT width, UINT height, std::filesystem::path settings,
               Resize resize = nullptr, Mission mission = {});
    ~GameWindow();
    GameWindow(const GameWindow&) = delete;
    GameWindow& operator=(const GameWindow&) = delete;
    static SIZE resolution(const std::filesystem::path& settings);
    static SIZE parseResolution(const wchar_t* text);
    void beginFrame(FILE* log = nullptr);
    std::optional<POINT> cursor() const;
    bool apply(Mode mode);
    UINT hudScale() const { return scale_; }
    bool smoothFonts() const { return smoothFonts_; }
    UINT fpsLimit() const { return fpsLimit_; }
    UINT pulseRate() const { return pulseRate_; }
    void afterPresent(Hud& hud);
    void requestResolution(SIZE size);

private:
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void menu(bool paused, FILE* log);
    void releaseCursor();
    std::optional<View> view() const;
    WindowTarget& output_;
    HWND hwnd_;
    UINT width_, height_;
    UINT scale_ = 100;
    UINT fpsLimit_ = 60, pulseRate_ = 60;
    bool smoothFonts_ = true;
    Hud visibleHud_;
    Resize resize_;
    Mission mission_;
    std::optional<SIZE> pendingSize_;
    bool posted_ = false;
    std::filesystem::path settings_;
    LONG originalStyle_;
    Mode mode_ = Windowed;
    bool clip_ = true, clipped_ = false, requested_ = false, inMenu_ = false;
#ifdef AN2_VULKAN
    UINT menuRefreshes_ = 0;
#endif
    RECT clipRect_{};
};
}
