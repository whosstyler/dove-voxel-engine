// Voxel engine entry point: Win32 window, input, and the main loop wiring Game (simulation) to the Renderer.
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "core/Log.h"
#include "game/Game.h"
#include "game/Particles.h"
#include "game/Player.h"
#include "game/Weather.h"
#include "render/Renderer.h"
#include "world/World.h"

namespace
{
struct Options
{
    uint32_t seed = 1337;
    int renderDistance = 12;
    int maxFrames = -1;      // exit after N frames once the world is loaded (-1 = run forever)
    std::wstring screenshot; // saved on the last frame when maxFrames is set
    bool cameraOverride = false;
    Vec3 camPos;
    float camYaw = 0.0f, camPitch = 0.0f;
    float timeOfDay = 0.30f;
    bool freezeTime = false;
    int width = 1600, height = 900;
    bool vsync = true;
    int weather = -1; // -1 = automatic start (clear), else WeatherKind set instantly
    bool noHud = false;
    bool mute = false;
    std::string loadSlot;
    int dimension = 0;
    int season = 0;
};

struct WindowState
{
    HWND hwnd = nullptr;
    int width = 0, height = 0;
    bool resized = false;
    bool quit = false;
    bool captured = false;
    bool uiMode = false; // a game menu is open: clicks go to the UI instead of capturing the mouse
    float mouseX = 0.0f, mouseY = 0.0f;
    std::string typed;
    bool keyDown[256] = {};
    bool keyPressed[256] = {};
    bool mouseDown[3] = {};
    bool mousePressed[3] = {};
    float mouseDX = 0.0f, mouseDY = 0.0f;
    int wheel = 0;
};
WindowState g;

void ClipToClient()
{
    RECT rc;
    GetClientRect(g.hwnd, &rc);
    MapWindowPoints(g.hwnd, nullptr, reinterpret_cast<POINT*>(&rc), 2);
    ClipCursor(&rc);
}

void SetMouseCaptured(bool on)
{
    if (g.captured == on) return;
    g.captured = on;
    if (on)
    {
        ClipToClient();
        while (ShowCursor(FALSE) >= 0) {}
    }
    else
    {
        ClipCursor(nullptr);
        while (ShowCursor(TRUE) < 0) {}
    }
}

void ClearInput()
{
    std::memset(g.keyDown, 0, sizeof(g.keyDown));
    std::memset(g.mouseDown, 0, sizeof(g.mouseDown));
}

int MouseButtonIndex(UINT msg)
{
    switch (msg)
    {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP: return 0;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP: return 1;
    default: return 2;
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CLOSE: g.quit = true; return 0;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
        {
            int w = LOWORD(lp), h = HIWORD(lp);
            if (w > 0 && h > 0 && (w != g.width || h != g.height))
            {
                g.width = w;
                g.height = h;
                g.resized = true;
            }
            if (g.captured) ClipToClient();
        }
        return 0;
    case WM_KILLFOCUS:
        SetMouseCaptured(false);
        ClearInput();
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    {
        UINT vk = static_cast<UINT>(wp) & 0xFF;
        if (!(lp & (1 << 30))) g.keyPressed[vk] = true;
        g.keyDown[vk] = true;
        if (vk == VK_ESCAPE) SetMouseCaptured(false);
        if (msg == WM_SYSKEYDOWN && vk == VK_F4) break; // Alt+F4 -> DefWindowProc -> WM_CLOSE
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP: g.keyDown[wp & 0xFF] = false; return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    {
        int b = MouseButtonIndex(msg);
        g.mouseX = static_cast<float>(static_cast<short>(LOWORD(lp)));
        g.mouseY = static_cast<float>(static_cast<short>(HIWORD(lp)));
        if (!g.captured && !g.uiMode)
        {
            if (b == 0) SetMouseCaptured(true); // first click only grabs the mouse
        }
        else
        {
            g.mouseDown[b] = true;
            g.mousePressed[b] = true;
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        g.mouseX = static_cast<float>(static_cast<short>(LOWORD(lp)));
        g.mouseY = static_cast<float>(static_cast<short>(HIWORD(lp)));
        return 0;
    case WM_CHAR:
        if (wp >= 32 && wp < 127) g.typed += static_cast<char>(wp);
        else if (wp == 8) g.typed += '\b';
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP: g.mouseDown[MouseButtonIndex(msg)] = false; return 0;
    case WM_MOUSEWHEEL: g.wheel += GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA; return 0;
    case WM_INPUT:
    {
        RAWINPUT raw;
        UINT size = sizeof(raw);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) !=
                static_cast<UINT>(-1) &&
            raw.header.dwType == RIM_TYPEMOUSE && g.captured && !(raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
        {
            g.mouseDX += static_cast<float>(raw.data.mouse.lLastX);
            g.mouseDY += static_cast<float>(raw.data.mouse.lLastY);
        }
        break; // DefWindowProc must see WM_INPUT
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool CreateMainWindow(const Options& opt)
{
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"VoxelEngineWindow";
    if (!RegisterClassExW(&wc)) return false;

    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT rc{0, 0, opt.width, opt.height};
    AdjustWindowRect(&rc, style, FALSE);
    g.hwnd = CreateWindowExW(0, wc.lpszClassName, L"Voxel Engine", style, CW_USEDEFAULT, CW_USEDEFAULT,
                             rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, inst, nullptr);
    if (!g.hwnd) return false;

    RECT client;
    GetClientRect(g.hwnd, &client);
    g.width = client.right - client.left;
    g.height = client.bottom - client.top;

    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01; // generic desktop
    rid.usUsage = 0x02;     // mouse
    rid.hwndTarget = g.hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    ShowWindow(g.hwnd, SW_SHOW);
    return true;
}

void PumpMessages()
{
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        if (msg.message == WM_QUIT) g.quit = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void PrintUsage()
{
    LogInfo("Usage: VoxelEngine [--seed N] [--rd chunks] [--time 0..1] [--freeze-time] [--size W H] [--novsync]\n"
            "                   [--cam X Y Z yawDeg pitchDeg] [--frames N] [--screenshot out.png]\n"
            "                   [--weather clear|cloudy|rain|storm|snow|fog|sand] [--nohud] [--mute] [--load slot]\n"
            "                   [--dim 0..5] [--season 0..3]");
}

bool ParseArgs(int argc, char** argv, Options& o)
{
    for (int i = 1; i < argc; ++i)
    {
        std::string a = argv[i];
        auto need = [&](int n) { return i + n < argc; };
        if (a == "--seed" && need(1)) o.seed = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (a == "--rd" && need(1)) o.renderDistance = std::atoi(argv[++i]);
        else if (a == "--frames" && need(1)) o.maxFrames = std::atoi(argv[++i]);
        else if (a == "--time" && need(1)) o.timeOfDay = static_cast<float>(std::atof(argv[++i]));
        else if (a == "--freeze-time") o.freezeTime = true;
        else if (a == "--novsync") o.vsync = false;
        else if (a == "--nohud") o.noHud = true;
        else if (a == "--mute") o.mute = true;
        else if (a == "--load" && need(1)) o.loadSlot = argv[++i];
        else if (a == "--dim" && need(1)) o.dimension = std::atoi(argv[++i]);
        else if (a == "--season" && need(1)) o.season = std::atoi(argv[++i]);
        else if (a == "--weather" && need(1))
        {
            std::string w = argv[++i];
            if (w == "clear") o.weather = static_cast<int>(WeatherKind::Clear);
            else if (w == "rain") o.weather = static_cast<int>(WeatherKind::Rain);
            else if (w == "storm") o.weather = static_cast<int>(WeatherKind::Storm);
            else if (w == "cloudy") o.weather = static_cast<int>(WeatherKind::Cloudy);
            else if (w == "snow") o.weather = static_cast<int>(WeatherKind::Snow);
            else if (w == "fog") o.weather = static_cast<int>(WeatherKind::Fog);
            else if (w == "sand" || w == "sandstorm") o.weather = static_cast<int>(WeatherKind::Sandstorm);
            else
            {
                PrintUsage();
                return false;
            }
        }
        else if (a == "--size" && need(2))
        {
            o.width = std::atoi(argv[++i]);
            o.height = std::atoi(argv[++i]);
        }
        else if (a == "--screenshot" && need(1))
        {
            std::string s = argv[++i];
            o.screenshot.assign(s.begin(), s.end());
        }
        else if (a == "--cam" && need(5))
        {
            o.cameraOverride = true;
            o.camPos.x = static_cast<float>(std::atof(argv[++i]));
            o.camPos.y = static_cast<float>(std::atof(argv[++i]));
            o.camPos.z = static_cast<float>(std::atof(argv[++i]));
            o.camYaw = static_cast<float>(std::atof(argv[++i])) * PI / 180.0f;
            o.camPitch = static_cast<float>(std::atof(argv[++i])) * PI / 180.0f;
        }
        else
        {
            PrintUsage();
            return false;
        }
    }
    if (o.renderDistance < 2) o.renderDistance = 2;
    return true;
}

double Now()
{
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / static_cast<double>(freq.QuadPart);
}
} // namespace

int main(int argc, char** argv)
{
    Options opt;
    if (!ParseArgs(argc, argv, opt)) return 2;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (!CreateMainWindow(opt))
    {
        LogError("Failed to create the window");
        return 1;
    }

    Renderer renderer;
    if (!renderer.Init(g.hwnd, g.width, g.height))
    {
        MessageBoxW(g.hwnd, L"Failed to initialise Direct3D 11. See the console for details.", L"Voxel Engine",
                    MB_ICONERROR);
        return 1;
    }
    renderer.SetVSync(opt.vsync);

    LogInfo("Seed %u, render distance %d chunks", opt.seed, opt.renderDistance);
    GameOptions go;
    go.seed = opt.seed;
    go.renderDistance = opt.renderDistance;
    go.timeOfDay = opt.timeOfDay;
    go.freezeTime = opt.freezeTime;
    go.weather = opt.weather;
    go.cameraOverride = opt.cameraOverride;
    go.camPos = opt.camPos;
    go.camYaw = opt.camYaw;
    go.camPitch = opt.camPitch;
    go.noHud = opt.noHud;
    go.mute = opt.mute;
    go.loadSlot = opt.loadSlot;
    go.dimension = opt.dimension;
    go.season = opt.season;
    auto game = std::make_unique<Game>();
    if (!game->Init(renderer, go)) return 1;

    // ---- Generate the spawn area before handing control to the player ----
    LogInfo("Generating spawn area...");
    double loadStart = Now();
    while (!game->SpawnAreaReady())
    {
        PumpMessages();
        if (g.quit) return 0;
        game->PumpLoading();
        Sleep(5);
    }
    LogInfo("Spawn area ready in %.2f s", Now() - loadStart);
    game->Start();

    float fpsSmoothed = 60.0f, frameMsSmoothed = 16.7f;
    double last = Now();
    double start = last;
    double titleTimer = 0.0;
    int fpsFrames = 0;
    int framesAfterLoad = 0;
    bool screenshotRequested = false;
    double loadedWaitStart = Now();
    bool wasUi = false;

    while (!g.quit && !game->QuitRequested())
    {
        PumpMessages();
        if (g.quit) break;

        double now = Now();
        float dt = static_cast<float>(now - last);
        last = now;
        if (dt > 0.1f) dt = 0.1f;

        if (g.resized)
        {
            g.resized = false;
            renderer.Resize(g.width, g.height);
        }

        // ---- Build this frame's input snapshot ----
        InputState input;
        bool active = GetForegroundWindow() == g.hwnd;
        if (active)
        {
            std::memcpy(input.keyDown, g.keyDown, sizeof(g.keyDown));
            std::memcpy(input.keyPressed, g.keyPressed, sizeof(g.keyPressed));
            std::memcpy(input.mouseDown, g.mouseDown, sizeof(g.mouseDown));
            std::memcpy(input.mousePressed, g.mousePressed, sizeof(g.mousePressed));
            input.mouseDX = g.mouseDX;
            input.mouseDY = g.mouseDY;
            input.wheelSteps = g.wheel;
            input.captured = g.captured;
            input.typed = g.typed;
        }
        input.mouseX = g.mouseX;
        input.mouseY = g.mouseY;
        std::memset(g.keyPressed, 0, sizeof(g.keyPressed));
        std::memset(g.mousePressed, 0, sizeof(g.mousePressed));
        g.mouseDX = g.mouseDY = 0.0f;
        g.wheel = 0;
        g.typed.clear();

        // ---- Window-level hotkeys (shaders, screenshots) ----
        if (input.keyPressed[VK_F5])
        {
            LogInfo("Reloading shaders...");
            renderer.ReloadShaders();
        }
        if (input.keyPressed[VK_F2])
        {
            SYSTEMTIME st;
            GetLocalTime(&st);
            wchar_t name[128];
            swprintf(name, 128, L"screenshot_%04d%02d%02d_%02d%02d%02d.png", st.wYear, st.wMonth, st.wDay, st.wHour,
                     st.wMinute, st.wSecond);
            renderer.RequestScreenshot(name);
            LogInfo("Screenshot: %ls", name);
        }

        // ---- Simulation ----
        game->Update(input, dt, g.width, g.height);

        // Menus free the cursor; closing the last one grabs it again.
        const bool ui = game->WantsCursor();
        g.uiMode = ui;
        if (ui && g.captured) SetMouseCaptured(false);
        if (!ui && wasUi && active) SetMouseCaptured(true);
        if (ui != wasUi) ClearInput();
        wasUi = ui;

        if (dt > 0.0f)
        {
            const float k = std::min(1.0f, dt * 2.0f);
            frameMsSmoothed += (dt * 1000.0f - frameMsSmoothed) * k;
            fpsSmoothed = 1000.0f / std::max(frameMsSmoothed, 0.01f);
        }

        // ---- Render ----
        FrameParams fp;
        game->BuildFrame(fp, static_cast<float>(now - start), fpsSmoothed, frameMsSmoothed);

        // Automated runs (--frames): count frames only once the visible world finished loading.
        if (opt.maxFrames >= 0)
        {
            bool loaded = game->PendingWork() == 0 || (Now() - loadedWaitStart) > 90.0;
            if (loaded) ++framesAfterLoad;
            if (framesAfterLoad >= opt.maxFrames && !opt.screenshot.empty() && !screenshotRequested)
            {
                renderer.RequestScreenshot(opt.screenshot.c_str());
                screenshotRequested = true;
            }
        }

        renderer.RenderFrame(fp, game->Particles());

        if (opt.maxFrames >= 0 && framesAfterLoad > opt.maxFrames)
        {
            // Automated save/load round trips: VOXEL_SAVE_AT_END=<slot> saves before exiting.
            if (const char* slot = std::getenv("VOXEL_SAVE_AT_END"); slot && *slot)
                std::printf("Save '%s' at end: %s\n", slot, game->Save(slot) ? "ok" : "FAILED");
            break;
        }

        // ---- Window title stats ----
        ++fpsFrames;
        titleTimer += dt;
        if (titleTimer >= 0.5)
        {
            Vec3 p = game->GetPlayer().Position();
            int hours = static_cast<int>(fp.timeOfDay * 24.0f);
            int minutes = static_cast<int>((fp.timeOfDay * 24.0f - hours) * 60.0f);
            wchar_t title[256];
            swprintf(title, 256, L"Voxel Engine | %.0f FPS | pos %.1f %.1f %.1f | %02d:%02d | %hs | pending %d",
                     fpsFrames / titleTimer, p.x, p.y, p.z, hours, minutes, DimensionName(game->GetWorld().GetDimension()),
                     game->PendingWork());
            SetWindowTextW(g.hwnd, title);
            fpsFrames = 0;
            titleTimer = 0.0;
        }
    }

    SetMouseCaptured(false);
    game->Shutdown();
    game.reset();
    renderer.Shutdown();
    return 0;
}
