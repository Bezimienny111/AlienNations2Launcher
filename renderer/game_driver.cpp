#include "game_driver.h"
#include "game_window.h"
#include "hud_fonts.h"
#include "render_driver.h"
#include <intrin.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <share.h>
#include <stdexcept>
#include <system_error>

namespace {
using namespace an2;
constexpr UINT side = RenderDriver::side;
constexpr UINT cursorSide = 64;

// The original options dialog calls these two routines in order. The first
// replaces the driver, the second updates the running mission if one is active.
struct VideoMode {
    UINT* dimensions = nullptr;
    SIZE initial{}, switching{};
    using Reset = BYTE (__cdecl*)();
    using Refresh = void (__cdecl*)();
    using SetPause = BYTE (__thiscall*)(void*, UINT);
    SetPause setPause = nullptr;
    UINT application = 0, missionHandler = 0;
    Reset reset = nullptr;
    Refresh refresh = nullptr;
    BYTE* initialized = nullptr;
    double* phase = nullptr;
    bool created = false;

    void bind(UINT* size, bool gold) {
        const auto base = UINT(GetModuleHandleW(nullptr));
        if (UINT(size) != base + (gold ? 0x8dfd20u : 0x7b7a00u)) return;
        const auto matches = [base](UINT call, UINT target) {
            const auto code = reinterpret_cast<const BYTE*>(base + call);
            UINT offset;
            std::memcpy(&offset, code+1, sizeof(offset));
            return code[0] == 0xe8 && call+5+offset == target;
        };
        const UINT init = gold ? 0x7a7b60 : 0x6869a0;
        const UINT update = gold ? 0x6879b0 : 0x2a0010;
        if (!matches(gold ? 0x687b80 : 0x2a017e, init) ||
            !matches(gold ? 0x687be2 : 0x2a01b1, update)) return;
        if (gold) {
            // Gold's own reset at 0xB43AA7 clears "already initialized" before calling init.
            if (!matches(0x743aae, init) ||
                std::memcmp(reinterpret_cast<const void*>(base + 0x743aa7), "\xc6\x05\x68\x18\xce\x00\x00", 7)) return;
            initialized = reinterpret_cast<BYTE*>(base + 0x8e1868);
        }
        if (!dimensions) initial = {LONG(size[0]), LONG(size[1])};
        dimensions = size;
        const UINT pause = gold ? 0x1a5860 : 0x180280;
        if (matches(gold ? 0x744acf : 0x41b230, pause) &&
            matches(gold ? 0x726687 : 0x3ff490, pause)) {
            application = base + (gold ? 0x8dfd04 : 0x7b79e4);
            missionHandler = base + (gold ? 0x744a10 : 0x41b180);
            setPause = reinterpret_cast<SetPause>(base + pause);
        }
        const UINT phaseAddress = base + (gold ? 0x872100u : 0x75f1e0u);
        const auto store = reinterpret_cast<const BYTE*>(base + (gold ? 0x2d4dfd : 0x675d76));
        if (store[0] == 0xdd && store[1] == 0x15 && !std::memcmp(store+2, &phaseAddress, sizeof(UINT)))
            phase = reinterpret_cast<double*>(phaseAddress);
        reset = reinterpret_cast<Reset>(base + init);
        refresh = reinterpret_cast<Refresh>(base + update);
    }

    bool apply(SIZE size) {
        switching = size;
        dimensions[0] = size.cx;
        dimensions[1] = size.cy;
        created = false;
        if (initialized) *initialized = 0;
        const bool ok = reset() && created;
        switching = {};
        if (ok) refresh();
        return ok;
    }
};
VideoMode video;

void* currentMission() {
    if (!video.setPause) return nullptr;
    const auto pointer = [](UINT address, UINT offset = 0) {
        UINT value = 0;
        if (address) std::memcpy(&value, reinterpret_cast<const void*>(address + offset), sizeof(value));
        return value;
    };
    // Both mission window variants share the same first virtual method.
    const UINT window = pointer(pointer(video.application), 0x10);
    if (pointer(pointer(window)) != video.missionHandler) return nullptr;
    return reinterpret_cast<void*>(pointer(window, 0x6c));
}

bool setMissionPause(void* session, bool pause) {
    return video.setPause(session, pause ? 1u : 0u) != 0;
}

bool resizeGame(SIZE requested) {
    if (!video.dimensions || video.switching.cx) return false;
    const SIZE previous{LONG(video.dimensions[0]), LONG(video.dimensions[1])};
    if (!requested.cx) requested = video.initial;
    if (requested.cx == previous.cx && requested.cy == previous.cy) return true;
    if (video.apply(requested)) return true;
    video.apply(previous);
    return false;
}

using Clock = FrameClock;
using Log = std::unique_ptr<FILE, decltype(&fclose)>;

Log openLog(std::filesystem::path path) {
    FILE* stream = nullptr;
    path.replace_extension(L"log");
    stream = _wfsopen(path.c_str(), L"a", _SH_DENYWR);
    if (stream) setvbuf(stream, nullptr, _IONBF, 0);
    return Log(stream, fclose);
}

struct Locked {
    UINT width, height;
    uint16_t* pixels;
    UINT pitch, bits, red, green, blue, alpha;
};
static_assert(sizeof(Locked) == 36);

struct Surface final {
    virtual ~Surface() = default;
    virtual bool lock(Locked* out) noexcept {
        if (!out || !storage || locked) return false;
        *out = {size, size, storage.get(), size*2, 16, 0xf00, 0xf0, 0xf, 0xf000};
        locked = true;
        return true;
    }
    virtual void unlock() { locked = false; dirty = true; }
    virtual UINT type() { return kind; }

    std::unique_ptr<RenderDriver::Slot> slot = std::make_unique<RenderDriver::Slot>();
    UINT kind;
    std::shared_ptr<const UINT> poolLimit;
    std::unique_ptr<uint16_t[]> storage;
    UINT size;
    Texture font;
    bool locked = false, dirty = true;

    Surface(UINT type, const std::shared_ptr<const UINT>& pool, UINT extent = side)
        : kind(type), poolLimit(pool), size(extent) {
        if (kind != 1) storage = std::make_unique<uint16_t[]>(size*size);
    }
};
static_assert(offsetof(Surface, kind) == 8, "Win32 surface type offset");

struct FrameCounter {
    std::unique_ptr<void, decltype(&CloseHandle)> timer{
        CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                               TIMER_MODIFY_STATE | SYNCHRONIZE), CloseHandle};
    FrameSchedule schedule;
    Clock::time_point origin = Clock::now(), sampleStart{};
    UINT sampleFrames = 0, fps = 0;
    Texture counter;
    void paceFrame(UINT limit, UINT pulseRate);
    void draw(Renderer& renderer, UINT width, UINT height);
};
}

// MSVC Win32 emits a scalar deleting destructor in slot zero. Game.exe calls
// the other virtual methods with this in ECX and callee stack cleanup.
struct AN2GameDriver final {
    virtual ~AN2GameDriver() {
        if (log) fprintf(log.get(), "driver released frames=%u draws=%u status=%08lx\n",
                         frames, draws, static_cast<unsigned long>(status));
        if (active) {
            try { renderer.end(); } catch (...) {}
        }
    }
    virtual Surface* create(UINT width, UINT height, UINT kind) noexcept; // +04
    virtual UINT reserved08(UINT, UINT) { return 0; }
    virtual UINT accelerated() { return 1; }                            // +0c
    virtual void reserved10(UINT, UINT, UINT) { unsupported(0x10); }
    virtual void reserved14(UINT, UINT, UINT) { unsupported(0x14); }
    virtual void indexed(UINT, UINT, UINT, UINT, UINT, UINT, UINT) { unsupported(0x18); }
    virtual void draw(UINT fvf, const void* vertices, UINT count, Surface* texture) noexcept;
    virtual void reserved20(UINT, UINT, UINT) { unsupported(0x20); }
    virtual void viewport(const UINT* rect) noexcept;
    virtual void transfer(Surface* destination, Surface* source) noexcept;
    virtual UINT lockScreen(Locked* out) noexcept;
    virtual void unlockScreen() { screenLocked = false; }
    virtual void addressMode(UINT value) { set(0x34, value); }
    virtual void filter(UINT value) { set(0x38, value); }
    virtual void reserved3c(UINT) {} // 0x007605A0 returns without changing state
    // The renderer redraws the entire frame. The cursor is composited once at presentation.
    virtual void hideCursor(UINT) { cursorVisible = false; }
    virtual void showCursor(UINT) { cursorVisible = true; }
    virtual void present() noexcept;
    virtual void sourceAlpha(BYTE value) { set(0x4c, value); }
    virtual void inverseAlpha(BYTE value) { set(0x50, value); }
    virtual void color(UINT value) { set(0x54, value); }
    virtual void alpha(UINT value) { set(0x58, value); }

    // The painter also reads and writes this prefix without a virtual call.
    int cursorX = 0, cursorY = 0;
    Surface* cursorShape = nullptr;
    BYTE flags[4]{};
    UINT colorOp = 1, alphaOp = 1;
    HWND hwnd;
    std::unique_ptr<an2::WindowTarget> ownedWindow;
    std::unique_ptr<an2::Renderer> ownedRenderer;
    an2::Renderer& renderer;
    an2::RenderDriver driver{renderer};
    an2::WindowTarget* window;
    UINT width, height;
    const bool triangleStrip;
    an2::Scene scene;
    std::vector<uint16_t> screen;
    bool screenLocked = false;
    std::array<UINT, 4> area{0, 0, width, height};
    HRESULT status = S_OK;
    bool active = false;
    bool cursorVisible = false;
    bool windowClosed = false;
    UINT frames = 0, draws = 0, transfers = 0;
    Hud hud;
    UINT lastHudScale = 0;
    HudFonts fonts;
    bool loggedFont = false;
    const UINT imageBase = UINT(GetModuleHandleW(nullptr));
    DWORD started = GetTickCount(), lastReport = started;
    Log log{nullptr, fclose};
    bool reportedError = false;
    std::unique_ptr<FrameCounter> timing;
    std::unique_ptr<an2::GameWindow> controls;
    // One shared reference per live surface, plus one per pool on this driver.
    const std::shared_ptr<const UINT> cached = std::make_shared<UINT>(256);
    const std::shared_ptr<const UINT> staging = std::make_shared<UINT>(16);
    const std::shared_ptr<const UINT> cursors = std::make_shared<UINT>(2);
    an2::RenderDriver::Slot white;

    AN2GameDriver(an2::Renderer& r, UINT w, UINT h, an2::WindowTarget* output,
                  bool gold)
        : hwnd(output->handle()), renderer(r), window(output),
          width(w), height(h),
          triangleStrip(gold) {
        driver.setState(0x4c, 0);
        driver.setState(0x50, 0);
    }

    void unsupported(UINT method) {
        if (FAILED(status)) return;
        if (log) fprintf(log.get(), "unsupported method=+0x%02X frame=%u elapsedMs=%lu\n",
                         method, frames+1, GetTickCount()-started);
        status = E_NOTIMPL;
    }
    void drawCursor();
    template<class F> void run(F operation) noexcept {
        if (FAILED(status)) return;
        try { operation(); }
        catch (const std::invalid_argument& e) {
            if (log) fprintf(log.get(), "invalid argument: %s\n", e.what());
            status = E_INVALIDARG;
        }
        catch (const std::bad_alloc&) { status = E_OUTOFMEMORY; }
        catch (const std::system_error& e) {
            if (log) fprintf(log.get(), "system: %s\n", e.what());
            status = HRESULT_FROM_WIN32(e.code().value());
        }
        catch (const std::exception& e) {
            if (log) fprintf(log.get(), "%s: %s\n", an2::backendName, e.what());
            status = E_FAIL;
        }
        catch (...) { status = E_FAIL; }
    }
    void set(UINT offset, UINT value) noexcept {
        run([&] { driver.setState(offset, value); });
    }

    bool begin() {
        if (windowClosed) return false;
        if (ownedWindow && !IsWindow(hwnd)) {
            windowClosed = true;
            if (log) fprintf(log.get(), "window closed frames=%u draws=%u status=%08lx\n",
                             frames, draws, static_cast<unsigned long>(status));
            return false;
        }
        if (active) return true;
        if (controls) {
            controls->beginFrame(log.get());
            hud.begin(width, height, controls->hudScale());
        }
        auto* view = window->acquire();
        if (!view) return false;
        renderer.begin(view, an2::View::fit(width, height, window->width(), window->height()));
        active = true;
        if (area[2] != width || area[3] != height)
            renderer.clip(area[0], area[1], area[2], area[3]);
        return true;
    }
};

static_assert(alignof(AN2GameDriver) == 4, "Win32 game reads cursorX directly at offset 4");

void AN2GameDriver::viewport(const UINT* rect) noexcept {
    run([&] {
        if (!rect || rect[0] > width || rect[1] > height ||
            rect[2] > width - rect[0] || rect[3] > height - rect[1]) {
            if (log && rect) fprintf(log.get(), "viewport %u %u %u %u\n", rect[0], rect[1], rect[2], rect[3]);
            throw std::invalid_argument("Invalid game viewport");
        }
        if (!rect[2] || !rect[3]) return;
        std::copy_n(rect, area.size(), area.begin());
        if (active) renderer.clip(area[0], area[1], area[2], area[3]);
    });
}

Surface* AN2GameDriver::create(UINT w, UINT h, UINT kind) noexcept {
    Surface* result = nullptr;
    run([&] {
        if (log && (w != side || h != side || (kind != 0 && kind != 3)))
            fprintf(log.get(), "create %ux%u kind=%u\n", w, h, kind);
        if (w == cursorSide && h == cursorSide && (kind == 1 || kind == 3)) {
            if (UINT(cursors.use_count() - 1) < *cursors)
                result = new Surface(kind == 1 ? 3 : 2, cursors, cursorSide);
            return;
        }
        if (w != side || h != side || (kind != 0 && kind != 3)) {
            unsupported(0x04);
            return;
        }
        const auto& pool = kind == 0 ? cached : staging;
        // The painter requests cache slots until the first normal refusal.
        if (UINT(pool.use_count() - 1) < *pool)
            result = new Surface(kind == 0 ? 1 : 2, pool);
    });
    return result;
}

void AN2GameDriver::transfer(Surface* destination, Surface* source) noexcept {
    run([&] {
        if (destination && source && destination->poolLimit == cursors && source->poolLimit == cursors &&
            destination->kind == 3 && source->kind == 2 && !source->locked && !destination->locked) {
            std::copy_n(source->storage.get(), cursorSide*cursorSide, destination->storage.get());
            destination->dirty = true;
            return;
        }
        if (!destination || destination->poolLimit != cached || !source || source->poolLimit != staging ||
            source->locked) {
            if (log && source && destination)
                fprintf(log.get(), "transfer source=%u/%u locked=%d dest=%u/%u\n",
                        source->kind, source->size, source->locked, destination->kind, destination->size);
            throw std::invalid_argument("Invalid surface transfer");
        }
        driver.load(*destination->slot, side, side, side*2, {source->storage.get(), side*side});
        destination->font = fonts.match({source->storage.get(), side*side});
        ++transfers;
    });
}

void AN2GameDriver::draw(UINT fvf, const void* vertices, UINT count, Surface* texture) noexcept {
    const UINT caller = UINT(_ReturnAddress()) - imageBase;
    run([&] {
        if (!vertices || count != 4) {
            if (log) fprintf(log.get(), "fan fvf=%x count=%u\n", fvf, count);
            throw std::invalid_argument("Invalid fan");
        }
        an2::Quad quad{};
        const auto* slot = &white;
        if (fvf == 0x144 && texture && texture->poolLimit == cached && texture->slot->texture) {
            slot = texture->slot.get();
            std::memcpy(quad.data(), vertices, sizeof(quad));
        } else if (fvf == 0x44 && !texture) {
            constexpr size_t stride = offsetof(an2::Vertex, u);
            static_assert(stride == 20);
            for (size_t i = 0; i < quad.size(); ++i) {
                std::memcpy(&quad[i], static_cast<const BYTE*>(vertices) + i*stride, stride);
                // 0xB186F0 supplies rectangle edges. Normalize to the same convention
                // as the textured quads before applying the output scale.
                quad[i].x -= 0.5f;
                quad[i].y -= 0.5f;
            }
            if (!white.texture) {
                constexpr uint16_t pixel[] = {0xffff};
                white.texture = renderer.upload(1, 1, 2, argb4444, pixel);
            }
        } else {
            if (log) fprintf(log.get(), "fan fvf=%x count=%u textured=%d\n", fvf, count, texture != nullptr);
            unsupported(0x1c);
            return;
        }
        // Gold +0x1C uses a strip (012, 213). Keep its diagonal and winding
        // when converting to the renderer's fan (201, 213).
        if (triangleStrip) quad = {quad[2], quad[0], quad[1], quad[3]};
        if (begin()) {
            RECT clip{LONG(area[0]), LONG(area[1]), LONG(area[0]+area[2]), LONG(area[1]+area[3])};
            const auto original = clip;
            const bool scaled = hud.transform(quad, clip, caller, triangleStrip);
            const bool changed = scaled && !EqualRect(&original, &clip);
            if (changed) {
                if (IsRectEmpty(&clip)) return;
                renderer.clip(clip.left, clip.top, clip.right-clip.left, clip.bottom-clip.top);
            }
            if (scaled && texture && texture->font && controls->smoothFonts()) {
                renderer.draw(quad, texture->font, {Operation::Modulate, Operation::Modulate, true, true, true});
                if (log && !loggedFont) {
                    fprintf(log.get(), "frame=%u HUD font=Arial 2x\n", frames+1);
                    loggedFont = true;
                }
            } else driver.drawFan(0x144, quad, *slot);
            if (changed) renderer.clip(area[0], area[1], area[2], area[3]);
            ++draws;
        }
    });
}

UINT AN2GameDriver::lockScreen(Locked* out) noexcept {
    if (!out || screenLocked || FAILED(status)) return 0;
    try {
        if (active) renderer.captureScene(scene);
        if (!scene) return 0;
        const auto view = an2::View::fit(width, height, window->width(), window->height());
        screen.resize(size_t(width)*height);
        renderer.readScene565(scene, view, screen);
        *out = {width, height, screen.data(), width*2, 16, 0xf800, 0x07e0, 0x001f, 0};
        screenLocked = true;
        if (log) fprintf(log.get(), "screen lock frame=%u active=%d RGB565 %ux%u\n",
                         frames, active, width, height);
        return 1;
    } catch (...) {
        // The game can handle a failed lock. Keep rendering independently of thumbnail creation.
        if (log) fprintf(log.get(), "screen lock failed frame=%u\n", frames);
        return 0;
    }
}

void AN2GameDriver::drawCursor() {
    if (!cursorVisible || !flags[0] || !cursorShape) return;
    auto& surface = *cursorShape;
    if (surface.poolLimit != cursors || surface.locked) return;
    auto& texture = surface.slot->texture;
    if (surface.dirty) {
        // The game's 64x64 cursor uses opaque magenta as a color key.
        // Keep the original lock buffer and all other textures unchanged.
        std::array<uint16_t, cursorSide*cursorSide> pixels;
        std::replace_copy(surface.storage.get(), surface.storage.get()+pixels.size(), pixels.begin(),
                          uint16_t{0xff0f}, uint16_t{0});
        if (texture) renderer.update(texture, cursorSide*2, pixels);
        else texture = renderer.upload(cursorSide, cursorSide, cursorSide*2,
                                       argb4444, pixels);
        surface.dirty = false;
    }
    renderer.clip(0, 0, width, height);
    POINT position{cursorX, cursorY};
    if (controls) {
        const auto mapped = controls->cursor();
        if (!mapped) return;
        position = *mapped;
    }
    renderer.draw(an2::rectangle(float(position.x)-32, float(position.y)-32, cursorSide, cursorSide), texture);
}

void FrameCounter::paceFrame(UINT limit, UINT pulseRate) {
    using namespace std::chrono;
    auto now = Clock::now();
    const auto deadline = schedule.schedule(now, limit);
    if (now < deadline) {
        LARGE_INTEGER due{};
        due.QuadPart = -std::max(1LL, duration_cast<nanoseconds>(deadline-now).count()/100);
        if (timer && SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE))
            WaitForSingleObject(timer.get(), 50);
        else
            Sleep(DWORD(ceil<milliseconds>(deadline-now).count()));
        now = Clock::now();
    }
    if (pulseRate && video.phase) *video.phase = FrameSchedule::pulse(now-origin, pulseRate);
    if (sampleStart == Clock::time_point{}) {
        sampleStart = now;
        return;
    }
    ++sampleFrames;
    if (now - sampleStart >= milliseconds(500)) {
        fps = UINT(sampleFrames / duration<double>(now - sampleStart).count() + 0.5);
        sampleFrames = 0;
        sampleStart = now;
    }
}

void FrameCounter::draw(Renderer& renderer, UINT width, UINT height) {
    if (!sampleFrames && (fps || counter)) {
        // Rows of three pixels for 0-9, F, P and S.
        constexpr BYTE glyphs[][5] = {
            {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
            {7,4,7,1,7}, {7,4,7,5,7}, {7,1,2,2,2}, {7,5,7,5,7}, {7,5,7,1,7},
            {7,4,6,4,4}, {7,5,7,4,4}, {7,4,7,1,7}
        };
        std::array<uint16_t, 31*7> pixels;
        pixels.fill(0xb000);
        auto glyph = [&](UINT x, UINT index) {
            for (UINT y = 0; y < 5; ++y)
                for (UINT i = 0; i < 3; ++i)
                    if (glyphs[index][y] & (4 >> i)) pixels[(y+1)*31+x+i] = 0xfff6;
        };
        if (fps >= 1000) glyph(1, fps/1000%10);
        if (fps >= 100) glyph(5, fps/100%10);
        if (fps >= 10) glyph(9, fps/10%10);
        glyph(13, fps%10);
        glyph(19, 10);
        glyph(23, 11);
        glyph(27, 12);
        if (counter) renderer.update(counter, 62, pixels);
    else counter = renderer.upload(31, 7, 62, argb4444, pixels);
    }
    if (counter) {
        renderer.clip(0, 0, width, height);
        renderer.draw(an2::rectangle(float(width)-101, 8, 93, 21), counter);
    }
}

void AN2GameDriver::present() noexcept {
    run([&] {
        if (!begin()) return;
        renderer.captureScene(scene);
        if (timing) timing->draw(renderer, width, height);
        drawCursor();
        const UINT batches = renderer.end();
        active = false;
        const UINT limit = controls ? controls->fpsLimit() : 60;
        const UINT pulse = controls && hud.visible() && video.phase ? controls->pulseRate() : 0;
        if (log) {
            const UINT scale = hud.visible() ? controls->hudScale() : 100;
            if (scale != lastHudScale) {
                fprintf(log.get(), "frame=%u HUD=%u%%\n", frames+1, scale);
                lastHudScale = scale;
            }
            const DWORD now = GetTickCount();
            const bool sample = frames < 5 || frames == 9 || frames == 59 || frames == 119 || frames == 299;
            if (sample || now - lastReport >= 5000) {
                lastReport = now;
                fprintf(log.get(), "frame=%u batches=%u totalDraws=%u transfers=%u output=%ux%u elapsedMs=%lu fps=%u limit=%u pulse=%u\n",
                        frames+1, batches, draws, transfers, window->width(), window->height(), now-started,
                        timing->fps, limit, pulse);
            }
        }
        an2::check(window->present(limit && limit <= 60 ? 1 : 0));
        if (controls) controls->afterPresent(hud);
        if (timing) timing->paceFrame(limit, pulse);
        ++frames;
    });
    if (log && FAILED(status) && !reportedError) {
        fprintf(log.get(), "failure frame=%u status=%08lx\n", frames, static_cast<unsigned long>(status));
        reportedError = true;
    }
}

extern "C" AN2GameDriver* __fastcall AN2StartGame(HWND window, UINT* dimensions) try {
    if (!IsWindow(window) || !dimensions) return nullptr;
    if (!dimensions[0] || !dimensions[1] || dimensions[0] > 16384 || dimensions[1] > 16384) return nullptr;
    const SIZE original{LONG(dimensions[0]), LONG(dimensions[1])};
    wchar_t file[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, file, MAX_PATH);
    if (!n || n >= MAX_PATH) return nullptr;
    const std::filesystem::path path(file);
    const bool gold = _wcsicmp(path.filename().c_str(), L"AN2Gold.exe") == 0;
    if (!gold && _wcsicmp(path.filename().c_str(), L"AN2PL.exe") &&
        _wcsicmp(path.filename().c_str(), L"AN2PL1080.exe")) return nullptr;
    auto settings = path;
    settings.replace_extension(L"ini");
    UINT w = original.cx, h = original.cy;
    video.bind(dimensions, gold);
    const SIZE requested = video.switching.cx ? video.switching : an2::GameWindow::resolution(settings);
    if (requested.cx && requested.cy) {
        w = requested.cx;
        h = requested.cy;
    }
    auto log = openLog(path);
    if (log) {
        SYSTEMTIME time{};
        GetLocalTime(&time);
        fprintf(log.get(), "start pid=%lu logical=%ux%u local=%04u-%02u-%02uT%02u:%02u:%02u\n",
                GetCurrentProcessId(), w, h, time.wYear, time.wMonth, time.wDay,
                time.wHour, time.wMinute, time.wSecond);
        fprintf(log.get(), "display original=%ldx%ld selected=%ux%u\n", original.cx, original.cy, w, h);
    }
    // Both editions initially create a hidden popup. Presentation needs a nonempty client.
    if (!IsWindowVisible(window) &&
        !SetWindowPos(window, nullptr, 0, 0, w, h,
                      SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW))
        return nullptr;
    std::unique_ptr<an2::WindowTarget> output;
    try { output = std::make_unique<an2::WindowTarget>(window); }
    catch (const std::exception& e) {
        if (log) fprintf(log.get(), "%s initialization failed: %s\n", an2::backendName, e.what());
        return nullptr;
    }
    auto renderer = std::make_unique<an2::Renderer>(output->device());
    auto game = std::make_unique<AN2GameDriver>(*renderer, w, h, output.get(), gold);
    game->ownedWindow = std::move(output);
    game->timing = std::make_unique<FrameCounter>();
    game->ownedRenderer = std::move(renderer);
    const bool bound = video.dimensions == dimensions;
    game->controls = std::make_unique<an2::GameWindow>(*game->ownedWindow, w, h, settings,
        bound ? resizeGame : nullptr, bound ? Mission{currentMission, setMissionPause} : Mission{});
    try {
        an2::Archive archive(L"../DV2.ca");
        game->fonts.load(*game->ownedRenderer, archive, game->triangleStrip);
    } catch (const std::exception& e) {
        if (log) fprintf(log.get(), "HUD fonts unavailable: %s\n", e.what());
    }
    dimensions[0] = w;
    dimensions[1] = h;
    video.created = true;
    game->log = std::move(log);
    if (game->log) fprintf(game->log.get(), "%s ready primitive=%s\n", an2::backendName, game->triangleStrip ? "strip" : "fan");
    return game.release();
} catch (...) {
    OutputDebugStringA("AN2 display driver creation failed\n");
    return nullptr;
}
