#pragma once

// Bridge between DeadOps' input/config/palette state and our menu's
// popup renderer. Actions and navigation are pumped from DeadOps' atomic
// pad edges in pumpMenuInput().

#include "menu.hpp"
#include "options.hpp"
#include "imgm/Include.hpp"

#include <source/renderer/imgui/imgui_internal.h>

#include "../render/overlay.hpp"
#include "../app/definitions.hpp"
#include "../app/menu.hpp"
#include "../log/log.hpp"

#include <algorithm>
#include <functional>
#include <string>

namespace deadops_ui {
namespace imgm {

inline C_ImMMenu g_menu;

inline void initialize() {
    // The base loads its own compressed faces at native 16/16/32px. Scaling a
    // 13px face up was what made the menu text look soft.
    static bool initialized = false;
    if (!initialized) {
        initialized = true;
        g_menu.Initialize();
    }
    g_menu.Input.m_EnableNative = false; // gamepad comes from the pad hook
    // Square is ImGui's NavGamepadMenu. Holding it opens ImGui's built-in
    // windowing overlay (focus/move/resize hints) - not a DeadOps menu.
    if (ImGuiContext* ctx = ImGui::GetCurrentContext())
        ctx->ConfigNavWindowingWithGamepad = false;
}

inline ImFont* primaryFont() { return g_menu.Font.Primary; }
inline void drawText(ImDrawList* dl, const char* text, ImVec2 pos, float size, ImU32 color) {
    C_ImMMenuTextMultiColor label(text);
    label.Draw(dl, g_menu.Font.Primary, size, pos, nullptr, color);
}

inline void drawToastsSafe() {
    // menu.hpp's toast helpers draw into the current window's draw list.
    // The render callback has no ImGui window open, so provide one.
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::SetNextWindowPos(ImVec2(0.f, 0.f));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("deadops_toasts", nullptr, flags);
    deadops_ui::drawToasts();
    ImGui::End();
}

inline void applyLayout() {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const auto& s = g_guiStyle;
    const float width = std::clamp(s.width, 0.10f, 0.90f);

    // Native menu raster sizes; config multipliers keep their defaults at
    // 16px body / 32px header, so text stays crisp instead of being upscaled.
    const float bodyPx = 16.f * (s.fontBody / 0.34f) * deadops_ui::g_fontScale;
    const float titlePx = 32.f * (s.fontTitle / 0.68f) * deadops_ui::g_fontScale;
    if (!g_menu.Font.AllLoaded()) {
        // A compressed-face load failure must not make the menu unusable.
        // Fall back to whatever font ImGui already has; icon glyphs may render
        // as boxes, but rows, text and input still work.
        ImGuiIO& io = ImGui::GetIO();
        ImFont* fallback = io.FontDefault;
        if (!fallback && io.Fonts && io.Fonts->Fonts.Size > 0)
            fallback = io.Fonts->Fonts[0];
        if (!fallback) return;
        g_menu.Font.Icons = fallback;
        g_menu.Font.Primary = fallback;
        g_menu.Font.Header = fallback;
    }
    g_menu.Font.IconsSize = bodyPx;
    g_menu.Font.PrimarySize = bodyPx;
    g_menu.Font.HeaderSize = titlePx;
    g_menu.BreakSize = 16.f * (s.fontBreak / 0.35f) * deadops_ui::g_fontScale;
    g_menu.DescriptionSize = 16.f * (s.fontDescription / 0.30f) * deadops_ui::g_fontScale;
    g_menu.Padding = 10.f * s.padding / 2.1f;
    // Config 12 reproduces the base default of 100.
    g_menu.ScrollSpeed = s.scrollSpeed * (IMMENU_ITEM_NAME_SCROLL_SPEED / 12.f);
    g_activeFont = g_menu.Font.Primary;

    g_menu.TitleHeight = disp.y * s.subtitleSize;
    g_menu.RowHeight = disp.y * s.optionSize;
    g_menu.FooterHeight = std::max(disp.y * s.footerSize, bodyPx * 2.8f);
    g_menu.DescriptionHeight = std::max(disp.y * s.descriptionHeight, g_menu.DescriptionSize * 1.6f);

    const float panelPx = disp.x * width;
    const float headerH = disp.y * s.headerSize;
    const float totalH = headerH + g_menu.TitleHeight + g_menu.RowHeight *
        (float)std::clamp<int>((int)currentMenu().visibleRows(), 1, 13) +
        g_menu.FooterHeight + g_menu.DescriptionHeight + 6.f;
    g_menu.m_Pos.x = std::clamp(s.posX - width * 0.5f, 0.f, std::max(0.f, 1.f - width));
    g_menu.m_Pos.y = std::clamp(s.posY, 0.f, std::max(0.f, 1.f - totalH / disp.y));
    g_menu.m_FrameWidth = panelPx;
    g_menu.Header.m_Height = headerH;
    g_menu.Item.m_NumToShow = std::clamp<int>((int)currentMenu().visibleRows(), 1, 13);
}

inline void applyPalette() {
    using deadops_ui::ColorRole;
    const auto pc = [](ColorRole r) { return deadops_ui::paletteColor(r); };
    const auto bg = [&](ColorRole r) {
        deadops_ui::color c = pc(r);
        c.a = (deadops_ui::u8)((float)c.a * deadops_ui::g_uiOpacity);
        return c;
    };
    auto& c = g_menu.Color;
    c.Header = bg(ColorRole::Header).pack();
    c.Header_Text = pc(ColorRole::HeaderText).pack();
    c.Title = bg(ColorRole::Subtitle).pack();
    c.Title_Text = pc(ColorRole::SubtitleText).pack();
    c.Footer = bg(ColorRole::FooterBg).pack();
    c.Footer_Text = pc(ColorRole::FooterText).pack();
    c.Item = bg(ColorRole::RowBg).pack();
    c.ItemSelected = bg(ColorRole::Scroller).pack();
    c.ItemSelected_Text = pc(ColorRole::RowTextSelected).pack();
    c.Break_Text = pc(ColorRole::BreakText).pack();
    c.Counter = pc(ColorRole::Counter).pack();
    c.Separator = pc(ColorRole::Chevron).pack();
    c.Primary = bg(ColorRole::SliderFill).pack();
    c.SliderTrack = bg(ColorRole::SliderTrack).pack();
    c.Description = bg(ColorRole::DescriptionBg).pack();
    c.Description_Text = pc(ColorRole::DescriptionText).pack();
    c.Primary_Text = pc(ColorRole::RowText).pack();
    c.ToggleOn = pc(ColorRole::ToggleOn).pack();
    c.ToggleOff = pc(ColorRole::ToggleOff).pack();
}

class ImmmActionValue : public C_ImMMenuItemValue {
public:
    std::function<void()> onEnter;
    std::function<void(int)> onSide;
    ImmmActionValue(const char* name, const char* value, ImU32 swatch,
                    std::function<void()> enter, std::function<void(int)> side)
        : C_ImMMenuItemValue(name, value, swatch), onEnter(std::move(enter)), onSide(std::move(side)) {}
    void Interaction() override { if (onEnter) onEnter(); }
    bool SideInteraction(int dir) override { if (onSide) onSide(dir); return true; }
};

class ImmmActionCheckbox : public C_ImMMenuItemCheckbox {
public:
    std::function<void()> onEnter;
    ImmmActionCheckbox(const char* name, bool* value, std::function<void()> enter)
        : C_ImMMenuItemCheckbox(name, value), onEnter(std::move(enter)) {}
    void Interaction() override { if (onEnter) onEnter(); }
};

// Native menu item types, driven by our option callbacks. The proxy values
// are only what the menu renderer formats; every change goes back through the
// owning option, so config/actions stay single-sourced.
class ImmmActionFloat : public C_ImMMenuItemFloat {
public:
    inline static float s_dummy = 0.f;
    float proxy;
    NumberOption<float>* opt;
    ImmmActionFloat(NumberOption<float>* o, const char* name, const char* fmt)
        : C_ImMMenuItemFloat(name, &s_dummy, o->minValue(), o->maxValue(),
                             o->stepValue(), true, fmt),
          proxy(o->value()), opt(o) { m_Value = &proxy; }
    void Interaction() override { opt->action(eActionType::Enter); proxy = opt->value(); }
    bool SideInteraction(int dir) override {
        opt->action(dir < 0 ? eActionType::Left : eActionType::Right);
        proxy = opt->value(); return true;
    }
};

class ImmmActionInteger : public C_ImMMenuItemInteger {
public:
    inline static int s_dummy = 0;
    int proxy;
    NumberOption<int>* opt;
    ImmmActionInteger(NumberOption<int>* o, const char* name)
        : C_ImMMenuItemInteger(name, &s_dummy, o->minValue(), o->maxValue(), 1, true),
          proxy(o->value()), opt(o) { m_Value = &proxy; }
    void Interaction() override { opt->action(eActionType::Enter); proxy = opt->value(); }
    bool SideInteraction(int dir) override {
        opt->action(dir < 0 ? eActionType::Left : eActionType::Right);
        proxy = opt->value(); return true;
    }
};

class ImmmActionCombo : public C_ImMMenuItemCombo {
public:
    inline static int s_dummy = 0;
    inline static const char* s_dummyItems[1] = { "" };
    int proxy = 0;
    abstractOption* opt;
    ImmmActionCombo(const char* name, abstractOption* o)
        : C_ImMMenuItemCombo(name, &s_dummy, s_dummyItems, 1, false), opt(o) {
        m_Value = &proxy;
        m_NumItems = 2;
        m_Clamp = false;
        refresh();
    }
    void refresh() { m_Preview = opt->valueText(); }
    void Interaction() override { opt->action(eActionType::Enter); refresh(); }
    bool SideInteraction(int dir) override {
        opt->action(dir < 0 ? eActionType::Left : eActionType::Right);
        refresh(); return true;
    }
};

class ImmmActionSection : public C_ImMMenuItem {
public:
    std::function<void()> onEnter;
    explicit ImmmActionSection(const char* name, std::function<void()> enter)
        : C_ImMMenuItem(eImMMenuItemType_Section, name), onEnter(std::move(enter)) {}
    void Interaction() override { if (onEnter) onEnter(); }
};

// Feed the already-queued pad edges into the menu's own Input_t. Native key
// polling stays off; the pad hook is still the only source of gamepad input.
inline void pumpMenuInput() {
    auto& in = g_menu.Input;
    int dy = 0, dx = 0;
    if (g_pending[0].exchange(false)) --dy;
    if (g_pending[1].exchange(false)) ++dy;
    if (g_pending[2].exchange(false)) --dx;
    if (g_pending[3].exchange(false)) ++dx;
    const bool select = g_pending[4].exchange(false);
    const bool back = g_pending[5].exchange(false);

    if (dy < 0) in.SelectUp();
    else if (dy > 0) in.SelectDown();
    if (dx) in.m_SelectLeftRight = (char)dx;
    if (select) in.m_SelectInteraction = true;

    static float waitV = 0.f, waitH = 0.f;
    const float dt = ImGui::GetIO().DeltaTime;
    const int hv = (g_held[1].load() ? 1 : 0) - (g_held[0].load() ? 1 : 0);
    const int hh = (g_held[3].load() ? 1 : 0) - (g_held[2].load() ? 1 : 0);
    if (!dy && hv) { waitV -= dt; if (waitV <= 0.f) { in.m_SelectUpDown = (char)hv; waitV = g_repeatInterval; } }
    else waitV = g_repeatInitial;
    if (!dx && hh) { waitH -= dt; if (waitH <= 0.f) { in.m_SelectLeftRight = (char)hh; waitH = g_repeatInterval; } }
    else waitH = g_repeatInitial;

    if (back) popMenu(); // CIRCLE stays DeadOps-owned
}

// After End() has moved the menu selection, mirror it into the DeadOps menu
// so config/option actions keep working next frame.
inline void syncSelectionFromBase() {
    if (g_menu.Item.m_Selected < 0) return;
    const auto& opts = currentMenu().options();
    int selectable = 0;
    for (std::size_t i = 0; i < opts.size(); ++i) {
        if (!opts[i] || opts[i]->type() == eOptionTypes::Break) continue;
        if (selectable == g_menu.Item.m_Selected) {
            currentMenu().setCurrent(i);
            return;
        }
        ++selectable;
    }
}

inline void addRows() {
    currentMenu().once(); // lazily-built submenus must exist before we read options
    auto& items = g_menu.Item;
    const auto& options = currentMenu().options();
    for (const auto& opt : options) {
        if (!opt) continue;
        const std::string name = opt->name();
        switch (opt->type()) {
            case eOptionTypes::Break:
                items.AddSeparator(name.c_str());
                break;
            case eOptionTypes::Submenu:
                items.AddNewItem(new ImmmActionSection(
                    name.c_str(), [opt] { opt->action(eActionType::Enter); }));
                break;
            case eOptionTypes::Number: {
                auto* number = dynamic_cast<NumberOption<float>*>(opt.get());
                auto* integer = dynamic_cast<NumberOption<int>*>(opt.get());
                if (number) {
                    items.AddNewItem(new ImmmActionFloat(number, name.c_str(), "%g"));
                } else if (integer) {
                    items.AddNewItem(new ImmmActionInteger(integer, name.c_str()));
                } else {
                    const std::string value = opt->valueText();
                    items.AddNewItem(new ImmmActionValue(
                        name.c_str(), value.c_str(), 0,
                        [opt] { opt->action(eActionType::Enter); },
                        [opt](int dir) {
                            opt->action(dir < 0 ? eActionType::Left : eActionType::Right);
                        }));
                }
                break;
            }
            case eOptionTypes::Vector:
                items.AddNewItem(new ImmmActionCombo(name.c_str(), opt.get()));
                break;
            case eOptionTypes::Toggle: {
                bool* value = opt->toggleValuePtr();
                if (value) {
                    items.AddNewItem(new ImmmActionCheckbox(
                        name.c_str(), value, [opt] { opt->action(eActionType::Enter); }));
                } else {
                    items.AddNewItem(new ImmmActionValue(
                        name.c_str(), "", 0, [opt] { opt->action(eActionType::Enter); }, nullptr));
                }
                break;
            }
            default: {
                const std::string value = opt->valueText();
                const ImU32 swatch = name == "Save colors"
                    ? deadops_ui::paletteColor((deadops_ui::ColorRole)deadops_ui::g_colorSlot).pack()
                    : 0;
                items.AddNewItem(new ImmmActionValue(
                    name.c_str(), value.c_str(), swatch,
                    [opt] { opt->action(eActionType::Enter); },
                    [opt](int dir) {
                        opt->action(dir < 0 ? eActionType::Left : eActionType::Right);
                    }));
                break;
            }
        }
        items.SetDescription(opt->description());
    }
    items.m_Selected = std::clamp<int>((int)currentMenu().selectableIndex() - 1, 0,
                                       std::max(0, items.GetSelectableCount() - 1));
    items.m_Index = std::clamp<int>((int)currentMenu().scrollPosition(), 0,
                                    std::max(0, items.GetCount() - 1));

    static int lastSelected = -1;
    static std::string lastMenu;
    if (lastSelected != items.m_Selected || lastMenu != currentMenu().name()) {
        g_menu.ItemNameScroll.Reset(g_menu.m_CurrentTime, IMMENU_ITEM_NAME_SCROLL_WAIT_TIME);
        lastSelected = items.m_Selected;
        lastMenu = currentMenu().name();
    }
}

inline void publishMenuBounds(float topPx) {
    g_menuVisible = g_open && stackValid();
    if (!g_menuVisible) {
        g_menuLeftPx = g_menuRightPx = g_menuTopPx = g_menuBottomPx = 0.f;
        return;
    }
    g_menuLeftPx = g_menu.m_DrawPos.x;
    g_menuRightPx = g_menu.m_DrawPos.x + g_menu.m_FrameWidth;
    g_menuTopPx = topPx;
    g_menuBottomPx = g_menu.m_DrawPos.y;
}

inline const char* runtimeLabel() {
    if (!g_game) return "DEADOPS";
    switch (g_game->id) {
        case T5_CP: return "Black Ops";
        case T5_MP: return "Black Ops MP";
        case T6_SP: return "BO2 Campaign";
        case T6_ZM: return "BO2 Zombies";
        case T6_MP: return "BO2 Multiplayer";
        case T7: return "Black Ops III";
        case T8: return "Black Ops 4";
        case T9: return "Cold War";
        case IW7_ZM: return "Infinite Warfare";
        case IW6_SP: case IW6_MP: return "Ghosts";
        case S1_SP: case S1_MP: return "Advanced Warfare";
        case H1_SP: case H1_MP: return "MWR";
        case H2: return "MW2 Remastered";
        case S2_SP: case S2_MP: return "WWII";
        case IW8: return "Modern Warfare";
        case IW9_MP: return "MWII";
        case JUP_MP: return "MWIII";
        case T10_MP: return "BO6";
        default: return g_game->label;
    }
}

inline void draw() {
    deadops_ui::tickUIState(); // the menu owns navigation now
    // Apply a completed number-edit result on the render thread while the
    // option objects captured by the callback are still alive.
    double editedValue = 0.0;
    deadops_ui::numeditPoll(editedValue);
    // Re-scan the script folders while the menu is open so new/edited .gsc
    // files show up without a plugin reload.
    if (g_open) {
        static uint64_t s_nextRefreshUs = 0;
        const uint64_t now = sceKernelGetProcessTime();
        if (now >= s_nextRefreshUs) {
            static int lastCount = -1;
            menu::refresh();
            const int count = menu::overlayCount();
            if (count != lastCount) {
                lastCount = count;
                g_rebuildPending = true; // make buildScripts() re-read the folder
            }
            s_nextRefreshUs = now + 1000000ULL;
        }
    }
    // The stack is preserved across close now, so visibility must check the
    // open flag as well - otherwise the menu keeps rendering while hidden.
    if (!g_open || !stackValid()) {
        g_menuVisible = false;
        drawToastsSafe();
        return;
    }
    // applyLayout() resolves the fonts; checking before it would always see
    // null on the first frame and permanently skip the renderer.
    applyLayout();
    if (!g_menu.Font.AllLoaded()) {
        static bool s_fontLogged = false;
        if (!s_fontLogged) {
            s_fontLogged = true;
            ImGuiIO& io = ImGui::GetIO();
            DO_WARN("imgm", "fonts not ready: icons=%p primary=%p header=%p ioDefault=%p atlas=%d open=%d",
                    (void*)g_menu.Font.Icons, (void*)g_menu.Font.Primary, (void*)g_menu.Font.Header,
                    (void*)io.FontDefault, (int)io.Fonts->Fonts.Size, (int)g_open);
        }
        g_menuVisible = false;
        drawToastsSafe();
        return; // never fall back to a second renderer
    }

    applyPalette();

    auto& menu = currentMenu();
    g_menu.SetHeaderText(BRAND);
    g_menu.SetTitleText(menu.name());
    g_menu.SetFooterText(runtimeLabel());
    pumpMenuInput();
    // CIRCLE at root can close the menu inside pumpMenuInput(), after the
    // visibility guard above. Do not draw one stale frame for a closed menu.
    if (!g_open || !stackValid()) {
        g_menuVisible = false;
        drawToastsSafe();
        return;
    }

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const ImVec2 lo(g_menu.m_Pos.x * disp.x, g_menu.m_Pos.y * disp.y);
    const ImVec2 hi(lo.x + g_menu.m_FrameWidth, disp.y);
    ImDrawList* menuDl = ImGui::GetBackgroundDrawList();
    menuDl->PushClipRect(lo, hi, true);

    g_menu.Begin();
    addRows();
    {
        static bool s_openLogged = false;
        if (g_open && !s_openLogged) {
            s_openLogged = true;
            DO_DBG("imgm", "draw open=%d stack=%d rows=%d selectable=%d selected=%d pos=%.3f,%.3f width=%.3f fonts=%p/%p/%p",
                    (int)g_open, (int)stackValid(), g_menu.Item.GetCount(),
                    g_menu.Item.GetSelectableCount(), g_menu.Item.m_Selected,
                    g_menu.m_Pos.x, g_menu.m_Pos.y, g_menu.m_FrameWidth,
                    (void*)g_menu.Font.Icons, (void*)g_menu.Font.Primary, (void*)g_menu.Font.Header);
        }
    }
    g_menu.End();
    syncSelectionFromBase();

    menuDl->PopClipRect();
    publishMenuBounds(lo.y);
    drawToastsSafe();
}

} // namespace imgm
} // namespace deadops_ui
