#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "ui/UiDraw.h"

struct GameContext;
struct InputState;

// A modal (or overlay) screen: inventory, map, quest log, collections, shop, dialogue, crafting, pause...
// While one is open the mouse cursor is free, the player can't move/look, and world use actions stop.
class Screen
{
public:
    virtual ~Screen() = default;
    virtual const char* Name() const = 0;
    virtual void OnOpen(GameContext& ctx) { (void)ctx; }
    virtual void OnClose(GameContext& ctx) { (void)ctx; }
    // input.mouseX/Y are client pixels. Call ctx.ui->Close() (or return false) to close.
    // Return false to close the screen.
    virtual bool Update(GameContext& ctx, const InputState& input, float dt) = 0;
    virtual void Draw(const GameContext& ctx, UiDrawList& ui, int width, int height) = 0;
    // True = in-game time stops while open (pause menu); default keeps the world running (cozy menus).
    virtual bool PausesGame() const { return false; }
    // Esc closes the screen (handled by UiManager) unless this returns false.
    virtual bool CloseOnEscape() const { return true; }
};

// Owns the open screen stack and toasts. Screens are opened directly (Open) or by name through factories
// registered by the UI / systems ("inventory", "map", "quests", "collections", "pause", "crafting" ...).
class UiManager
{
public:
    using Factory = std::function<std::unique_ptr<Screen>()>;

    void RegisterScreen(const std::string& name, Factory f) { m_factories[name] = std::move(f); }
    bool HasScreen(const std::string& name) const { return m_factories.count(name) != 0; }
    // Opens a registered screen by name (closes the current one first). False if none registered.
    bool OpenByName(const std::string& name, GameContext& ctx);
    // Pushes a screen on top of the current one (dialogue over the map...).
    void Open(std::unique_ptr<Screen> s, GameContext& ctx);
    // Closes the top screen (at the end of this frame's update).
    void Close() { m_closeRequested = true; }
    void CloseAll(GameContext& ctx);
    bool IsOpen() const { return !m_stack.empty(); }
    Screen* Top() const { return m_stack.empty() ? nullptr : m_stack.back().get(); }
    bool PausesGame() const;

    // Short message bottom-centre for a few seconds ("+3 Apple", "Inventory full", "New quest!").
    void Toast(const std::string& text, uint32_t color = 0xFFFFFFFFu, float seconds = 3.0f);

    // Runs the top screen (Esc closes it). Returns true if a screen consumed the input this frame.
    bool Update(GameContext& ctx, const InputState& input, float dt);
    // Draws the screen stack (bottom to top), then toasts.
    void Draw(const GameContext& ctx, UiDrawList& ui, int width, int height);

    struct ToastMsg
    {
        std::string text;
        uint32_t color = 0xFFFFFFFFu;
        float time = 0.0f, duration = 3.0f;
    };
    const std::vector<ToastMsg>& Toasts() const { return m_toasts; }
    // When a UI system draws toasts itself it sets this to false.
    bool drawToasts = true;

private:
    std::vector<std::unique_ptr<Screen>> m_stack;
    std::unordered_map<std::string, Factory> m_factories;
    std::vector<ToastMsg> m_toasts;
    bool m_closeRequested = false;
};
