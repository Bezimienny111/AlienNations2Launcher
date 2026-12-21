#include "game_window.h"
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <stdexcept>

namespace an2 {
namespace {
constexpr wchar_t section[] = L"DX11";
#ifdef AN2_VULKAN
constexpr wchar_t title[] = L"Vulkan";
#else
constexpr wchar_t title[] = L"DX11";
#endif
constexpr UINT toggleClip = 4, resetSize = 5, toggleFonts = 6, firstSize = 10, firstScale = 100;
constexpr UINT scales[] = {100, 125, 150, 175, 200};
constexpr UINT firstLimit = 200, firstPulse = 300;
constexpr UINT limits[] = {30, 60, 75, 90, 120, 144, 165, 180, 240, 360, 0};
constexpr UINT pulseRates[] = {30, 60};
constexpr UINT applySize = WM_APP + 0x311;

MONITORINFO monitor(HWND hwnd) {
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info))
        throw std::runtime_error("No game monitor");
    return info;
}

std::wstring sizeLabel(SIZE size) {
    return std::to_wstring(size.cx) + L"x" + std::to_wstring(size.cy);
}

void saveSetting(HWND hwnd, const std::filesystem::path& path, const wchar_t* key, const std::wstring& value) {
    if (!WritePrivateProfileStringW(section, key, value.c_str(), path.c_str()))
        MessageBoxW(hwnd, L"Nie udało się zapisać ustawień obrazu.", title, MB_OK);
}
}

SIZE GameWindow::resolution(const std::filesystem::path& settings) {
    wchar_t text[48]{};
    GetPrivateProfileStringW(section, L"Resolution", L"", text, 48, settings.c_str());
    return parseResolution(text);
}

SIZE GameWindow::parseResolution(const wchar_t* text) {
    wchar_t extra;
    SIZE value{};
    if (swscanf_s(text, L"%5ldx%5ld%lc", &value.cx, &value.cy, &extra, 1u) != 2 ||
        value.cx < 800 || value.cy < 600 || value.cx > 16384 || value.cy > 16384) return {};
    return value;
}

GameWindow::GameWindow(WindowTarget& output, UINT width, UINT height, std::filesystem::path settings,
                       Resize resize, Mission mission)
    : output_(output), hwnd_(output.handle()), width_(width), height_(height), resize_(resize), mission_(mission),
      settings_(std::move(settings)), originalStyle_(GetWindowLongW(hwnd_, GWL_STYLE)) {
    clip_ = GetPrivateProfileIntW(section, L"ClipCursor", 1, settings_.c_str()) != 0;
    smoothFonts_ = GetPrivateProfileIntW(section, L"SmoothFonts", 1, settings_.c_str()) != 0;
    const UINT limit = GetPrivateProfileIntW(section, L"FpsLimit", 60, settings_.c_str());
    if (std::ranges::find(limits, limit) != std::end(limits)) fpsLimit_ = limit;
    if (GetPrivateProfileIntW(section, L"PulseRate", 60, settings_.c_str()) == 30) pulseRate_ = 30;
    const UINT saved = GetPrivateProfileIntW(section, L"HudScale", 100, settings_.c_str());
    for (UINT percent : scales)
        if (percent == saved && Hud::fits(width_, height_, percent)) scale_ = percent;
    const UINT mode = GetPrivateProfileIntW(section, L"Mode", Windowed, settings_.c_str());
    if (!apply(mode == Fullscreen ? Fullscreen : mode == Borderless ? Borderless : Windowed) &&
        !apply(Borderless))
        throw std::runtime_error("Cannot configure the game window");
    if (!SetWindowSubclass(hwnd_, procedure, 1, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Cannot attach window controls");
}

GameWindow::~GameWindow() {
    releaseCursor();
    if (IsWindow(hwnd_)) {
        RemoveWindowSubclass(hwnd_, procedure, 1);
        output_.setExclusive(false);
        SetWindowLongW(hwnd_, GWL_STYLE, originalStyle_);
    }
}

bool GameWindow::apply(Mode mode) {
    releaseCursor();
    if (!output_.setExclusive(false)) return false;
    const auto info = monitor(hwnd_);
    RECT rect = info.rcMonitor;
    const LONG frame = WS_OVERLAPPEDWINDOW;
    LONG style = (originalStyle_ & ~frame) | WS_POPUP;
    if (mode == Windowed) {
        style = (originalStyle_ & ~WS_POPUP) | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        const auto work = info.rcWork;
        RECT borders{};
        if (!AdjustWindowRectEx(&borders, style, FALSE, GetWindowLongW(hwnd_, GWL_EXSTYLE))) return false;
        const LONG bw = borders.right-borders.left, bh = borders.bottom-borders.top;
        const LONG maxW = work.right-work.left-bw, maxH = work.bottom-work.top-bh;
        if (maxW <= 0 || maxH <= 0) return false;
        const auto fit = View::fit(width_, height_, std::min(width_, UINT(maxW)), std::min(height_, UINT(maxH)));
        const LONG w = fit.pixelsX+bw, h = fit.pixelsY+bh;
        const LONG x = work.left + (work.right-work.left-w)/2;
        const LONG y = work.top + (work.bottom-work.top-h)/2;
        rect = {x, y, x+w, y+h};
    }
    SetLastError(0);
    if (!SetWindowLongW(hwnd_, GWL_STYLE, style) && GetLastError()) return false;
    if (!SetWindowPos(hwnd_, nullptr, rect.left, rect.top, rect.right-rect.left, rect.bottom-rect.top,
                      SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED)) return false;
    mode_ = mode == Windowed ? Windowed : Borderless;
    if (mode == Fullscreen) {
        if (!output_.setExclusive(true, width_, height_)) return false;
        mode_ = Fullscreen;
    }
    return true;
}

std::optional<View> GameWindow::view() const {
    RECT area{};
    if (!GetClientRect(hwnd_, &area) || !area.right || !area.bottom || IsIconic(hwnd_)) return {};
    return View::fit(width_, height_, area.right, area.bottom);
}

std::optional<POINT> GameWindow::cursor() const {
    POINT p{};
    if (GetForegroundWindow() != hwnd_ || !GetCursorPos(&p) || !ScreenToClient(hwnd_, &p)) return {};
    const auto v = view();
    return v ? v->mouse(p.x, p.y) : std::nullopt;
}

void GameWindow::releaseCursor() {
    RECT current{};
    if (clipped_ && GetClipCursor(&current) && EqualRect(&current, &clipRect_)) ClipCursor(nullptr);
    clipped_ = false;
}

void GameWindow::beginFrame(FILE* log) {
    if (requested_) {
        requested_ = false;
        if (!inMenu_ && GetForegroundWindow() == hwnd_) {
            MenuPause pause(mission_);
            menu(pause.active(), log);
        }
    }
    const auto v = view();
    if (!clip_ || !v || inMenu_ || GetForegroundWindow() != hwnd_ || (GetAsyncKeyState(VK_MENU) & 0x8000)) {
        releaseCursor();
        return;
    }
    POINT origin{LONG(v->x), LONG(v->y)}, p{};
    if (!ClientToScreen(hwnd_, &origin) || !GetCursorPos(&p)) return releaseCursor();
    const RECT bounds{origin.x, origin.y, origin.x+LONG(v->pixelsX), origin.y+LONG(v->pixelsY)};
    RECT current{};
    if (clipped_ && EqualRect(&bounds, &clipRect_) && GetClipCursor(&current) && EqualRect(&current, &bounds)) return;
    releaseCursor();
    if (PtInRect(&bounds, p) && WindowFromPoint(p) == hwnd_ && ClipCursor(&bounds)) {
        clipRect_ = bounds;
        clipped_ = true;
    }
}

void GameWindow::requestResolution(SIZE size) {
    if (resize_ && visibleHud_.visible()) pendingSize_ = size;
}

void GameWindow::afterPresent(Hud& hud) {
    std::swap(visibleHud_, hud);
    if (!visibleHud_.visible()) pendingSize_.reset();
    if (pendingSize_ && !posted_) posted_ = PostMessageW(hwnd_, applySize, 0, 0) != FALSE;
}

LRESULT CALLBACK GameWindow::procedure(HWND hwnd, UINT msg, WPARAM key, LPARAM pos,
                                        UINT_PTR id, DWORD_PTR data) {
    auto& self = *reinterpret_cast<GameWindow*>(data);
#ifdef AN2_VULKAN
    if (msg == WM_TIMER && key == data) {
        // TrackPopupMenuEx pumps messages while the simulation and render loop are paused.
        if (self.inMenu_) {
            try {
                if (self.output_.refreshMenuBackground()) ++self.menuRefreshes_;
            } catch (const std::exception&) {
                KillTimer(hwnd, key);
                EndMenu();
            }
        }
        return 0;
    }
#endif
    if (msg == applySize && self.posted_) {
        self.posted_ = false;
        if (!self.pendingSize_ || !self.visibleHud_.visible()) return 0;
        // The native reset can destroy this subclass and the driver while it runs.
        const auto size = *self.pendingSize_;
        self.pendingSize_.reset();
        const auto resize = self.resize_;
        const auto path = self.settings_;
        if (resize && resize(size))
            saveSetting(hwnd, path, L"Resolution", size.cx ? sizeLabel(size) : L"auto");
        else
            MessageBoxW(hwnd, L"Nie udało się przełączyć rozdzielczości gry.", title, MB_OK);
        return 0;
    }
    if ((msg == WM_KEYDOWN || msg == WM_KEYUP) && key == VK_F9) {
        if (msg == WM_KEYDOWN && !(pos & (1L << 30)) &&
            GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0) self.requested_ = true;
        return 0;
    }
    if (msg == WM_KILLFOCUS || msg == WM_ENTERSIZEMOVE || msg == WM_CANCELMODE ||
        msg == WM_ENTERMENULOOP || msg == WM_SIZE || msg == WM_MOVE || msg == WM_DESTROY ||
        (msg == WM_ACTIVATEAPP && !key) || (msg == WM_SYSKEYDOWN && key == VK_MENU))
        self.releaseCursor();
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, procedure, id);
    if (msg >= WM_MOUSEMOVE && msg <= WM_MBUTTONDBLCLK && !self.inMenu_) {
        if (const auto v = self.view()) {
            const auto mapped = v->mouse(GET_X_LPARAM(pos), GET_Y_LPARAM(pos));
            if (mapped) {
                const POINT input = self.visibleHud_.mouse(*mapped);
                pos = MAKELPARAM(input.x, input.y);
            }
            else if (msg != WM_LBUTTONUP && msg != WM_RBUTTONUP && msg != WM_MBUTTONUP) return 0;
        }
    }
    return DefSubclassProc(hwnd, msg, key, pos);
}

void GameWindow::menu(bool paused, FILE* log) {
    releaseCursor();
    const auto info = monitor(hwnd_);
    const LONG w = info.rcMonitor.right-info.rcMonitor.left, h = info.rcMonitor.bottom-info.rcMonitor.top;
    std::vector<SIZE> sizes;
    for (SIZE size : {SIZE{800,600}, {1024,768}, {1280,720}, {1280,800}, {1280,1024},
                      {1366,768}, {1440,900}, {1600,900}, {1680,1050}, {1920,1080},
                      {1920,1200}, {2560,1080}, {2560,1440}, {3440,1440}, {3840,2160}})
        if (size.cx <= w && size.cy <= h && (size.cx != w || size.cy != h)) sizes.push_back(size);
    sizes.push_back({w,h});
    const auto selected = resolution(settings_);
    std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)> popup(CreatePopupMenu(), DestroyMenu);
    if (!popup) return;
    auto item = [&](UINT id, const std::wstring& label, bool checked = false) {
        AppendMenuW(popup.get(), (id ? MF_STRING : MF_DISABLED) | (checked ? MF_CHECKED : 0), id, label.c_str());
    };
    RECT client{};
    GetClientRect(hwnd_, &client);
    const SIZE active{LONG(width_), LONG(height_)};
    const bool native = active.cx == client.right && active.cy == client.bottom;
    if (paused) item(0, L"Misja wstrzymana");
    item(0, std::wstring(title) + L"   •   Gra " + sizeLabel(active) + L"   •   Obraz " + sizeLabel({client.right, client.bottom}) +
            (native ? L"   •   1:1" : L"   •   skalowanie"));
    item(Windowed, L"Okno", mode_ == Windowed);
    item(Borderless, L"Pełny ekran bez ramki", mode_ == Borderless);
#ifndef AN2_VULKAN
    item(Fullscreen, L"Pełny ekran (wyłączny)", mode_ == Fullscreen);
#endif
    item(toggleClip, L"Trzymaj kursor w grze   (Alt zwalnia)", clip_);
    auto rates = [&](const std::wstring& label, UINT first, std::span<const UINT> values, UINT current) {
        const auto format = [](UINT n) { return n ? std::to_wstring(n) : std::wstring(L"Bez limitu"); };
        auto sub = CreatePopupMenu();
        if (!sub) return;
        if (!AppendMenuW(popup.get(), MF_POPUP, UINT_PTR(sub), (label + L"   •   " + format(current)).c_str())) {
            DestroyMenu(sub);
            return;
        }
        for (UINT i = 0; i < values.size(); ++i)
            AppendMenuW(sub, MF_STRING | (values[i] == current ? MF_CHECKED : 0), first+i, format(values[i]).c_str());
    };
    rates(L"Limit FPS", firstLimit, limits, fpsLimit_);
    rates(L"Pulsowanie zaznaczenia (kroki/s)", firstPulse, pulseRates, pulseRate_);
    AppendMenuW(popup.get(), MF_SEPARATOR, 0, nullptr);
    item(0, L"Skala paneli w misji");
    item(toggleFonts, L"Wygładzone czcionki powiększonych paneli", smoothFonts_);
    for (UINT i = 0; i < std::size(scales); ++i) {
        const auto percent = scales[i];
        if (Hud::fits(width_, height_, percent))
            item(firstScale+i, std::to_wstring(percent) + L"%", scale_ == percent);
    }
    AppendMenuW(popup.get(), MF_SEPARATOR, 0, nullptr);
    if (visibleHud_.visible() && resize_) {
        item(0, L"Rozdzielczość gry");
        item(resetSize, L"Domyślna gry", !selected.cx);
    } else {
        item(0, L"Zmiana rozdzielczości dostępna w misji");
        sizes.clear();
    }
    for (UINT i = 0; i < sizes.size(); ++i) {
        const auto size = sizes[i];
        const bool current = selected.cx == size.cx && selected.cy == size.cy;
        auto label = sizeLabel(size);
        if (size.cx == w && size.cy == h) label += L"   •   rozmiar pulpitu";
        if (size.cx == active.cx && size.cy == active.cy) label += L"   •   aktywna";
        item(firstSize+i, label, current);
    }
    const auto previous = mode_;
    if (previous == Fullscreen && !apply(Borderless)) return;
    inMenu_ = true;
    POINT point{};
    GetCursorPos(&point);
    const auto oldCursor = SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
    if (log) fprintf(log, "F9 open paused=%d mode=%u\n", paused, UINT(mode_));
#ifdef AN2_VULKAN
    menuRefreshes_ = 0;
    const auto timer = reinterpret_cast<UINT_PTR>(this);
    SetTimer(hwnd_, timer, 33, nullptr);
#endif
    const UINT action = TrackPopupMenuEx(popup.get(), TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                         point.x, point.y, hwnd_, nullptr);
#ifdef AN2_VULKAN
    KillTimer(hwnd_, timer);
    if (log) fprintf(log, "F9 background refreshes=%u\n", menuRefreshes_);
#endif
    if (log) fprintf(log, "F9 close action=%u\n", action);
    SetCursor(oldCursor);
    inMenu_ = false;
    if (!IsWindow(hwnd_)) return;
    const bool changeMode = action >= Windowed && action <= Fullscreen;
    const Mode next = changeMode ? Mode(action) : previous;
    if ((changeMode || previous == Fullscreen) && !apply(next)) {
        apply(Borderless);
        MessageBoxW(hwnd_, L"Tryb niedostępny. Wybrano pełny ekran bez ramki.", title, MB_OK);
    }
    if (changeMode) saveSetting(hwnd_, settings_, L"Mode", std::to_wstring(mode_));
    if (action == toggleClip) {
        clip_ = !clip_;
        saveSetting(hwnd_, settings_, L"ClipCursor", clip_ ? L"1" : L"0");
    }
    if (action == resetSize) requestResolution({});
    if (action >= firstLimit && action-firstLimit < std::size(limits)) {
        fpsLimit_ = limits[action-firstLimit];
        saveSetting(hwnd_, settings_, L"FpsLimit", std::to_wstring(fpsLimit_));
    }
    if (action >= firstPulse && action-firstPulse < std::size(pulseRates)) {
        pulseRate_ = pulseRates[action-firstPulse];
        saveSetting(hwnd_, settings_, L"PulseRate", std::to_wstring(pulseRate_));
    }
    if (action == toggleFonts) {
        smoothFonts_ = !smoothFonts_;
        saveSetting(hwnd_, settings_, L"SmoothFonts", smoothFonts_ ? L"1" : L"0");
    }
    if (action >= firstScale && action-firstScale < std::size(scales)) {
        scale_ = scales[action-firstScale];
        saveSetting(hwnd_, settings_, L"HudScale", std::to_wstring(scale_));
    }
    if (action >= firstSize && action-firstSize < sizes.size())
        requestResolution(sizes[action-firstSize]);
}
}
