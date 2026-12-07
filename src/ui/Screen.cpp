#include "ui/Screen.h"

#include <algorithm>

#include "audio/SoundCue.h"
#include "game/GameSystem.h"
#include "game/Player.h"
#include "ui/Widgets.h"

bool UiManager::OpenByName(const std::string& name, GameContext& ctx)
{
    auto it = m_factories.find(name);
    if (it == m_factories.end()) return false;
    CloseAll(ctx);
    Open(it->second(), ctx);
    return true;
}

void UiManager::Open(std::unique_ptr<Screen> s, GameContext& ctx)
{
    if (!s) return;
    m_stack.push_back(std::move(s));
    m_stack.back()->OnOpen(ctx);
    PostUiSound("ui.open", 0.6f);
}

void UiManager::CloseAll(GameContext& ctx)
{
    while (!m_stack.empty())
    {
        m_stack.back()->OnClose(ctx);
        m_stack.pop_back();
    }
    m_closeRequested = false;
}

bool UiManager::PausesGame() const
{
    for (const auto& s : m_stack)
        if (s->PausesGame()) return true;
    return false;
}

void UiManager::Toast(const std::string& text, uint32_t color, float seconds)
{
    // Merge repeated messages ("+1 Stone" spam) by refreshing the newest identical one.
    for (auto& t : m_toasts)
        if (t.text == text)
        {
            t.time = 0.0f;
            return;
        }
    m_toasts.push_back(ToastMsg{text, color, 0.0f, seconds});
    if (m_toasts.size() > 5) m_toasts.erase(m_toasts.begin());
}

bool UiManager::Update(GameContext& ctx, const InputState& input, float dt)
{
    for (auto& t : m_toasts) t.time += dt;
    m_toasts.erase(std::remove_if(m_toasts.begin(), m_toasts.end(),
                                  [](const ToastMsg& t) { return t.time >= t.duration; }),
                   m_toasts.end());
    if (m_stack.empty()) return false;

    Screen* top = m_stack.back().get();
    bool keep = true;
    if (input.keyPressed[0x1B] && top->CloseOnEscape()) keep = false; // VK_ESCAPE
    else keep = top->Update(ctx, input, dt);
    if (!keep || m_closeRequested)
    {
        m_closeRequested = false;
        if (!m_stack.empty())
        {
            m_stack.back()->OnClose(ctx);
            m_stack.pop_back();
            PostUiSound("ui.close", 0.5f);
        }
    }
    return true;
}

void UiManager::Draw(const GameContext& ctx, UiDrawList& ui, int width, int height)
{
    for (auto& s : m_stack) s->Draw(ctx, ui, width, height);
    if (!drawToasts || m_toasts.empty()) return;
    // Cozy toast pills, drawn after the screens so they stay visible above every menu.
    UiPainter p;
    p.Begin(&ui, width, height);
    UiDrawToasts(p, m_toasts);
}
