#pragma once

// Bridge between DeadOps' input/config/palette state and the ImGuiMMenu
// popup renderer. Actions and navigation are pumped from DeadOps' atomic
// pad edges in pumpMenuInput().

#include "menu.hpp"
#include "imgm/Include.hpp"

#include <source/renderer/imgui/imgui_internal.h>

#include "../overlay.hpp"
#include "../definitions.hpp"
#include "../menu.hpp"
#include "../log.hpp"

#include <algorithm>
#include <functional>
#include <string>

namespace deadops_ui {
namespace imgm {

static C_ImMMenu g_menu;

inline void initialize() {
    // Reuse DeadOps' embedded faces instead of baking more into the 4 MB atlas.
    g_menu.Input.m_EnableNative = false; // gamepad comes from the pad hook
    // Square is ImGui's NavGamepadMenu. Holding it opens ImGui's built-in
    // windowing overlay (focus/move/resize hints) - not a DeadOps menu.
    if (ImGuiContext* ctx = ImGui::GetCurrentContext())
        ctx->ConfigNavWindowingWithGamepad = false;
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

    const float bodyPx = 13.f * s.fontBody * 3.60f * g_fontScale;
    const float titlePx = 13.f * s.fontTitle * 3.60f * g_fontScale;
    // The DeadOps fontAt() bridge returned null on console even though the
    // atlas has three faces. Use the live ImGui default face directly.
    ImFont* fallback = ImGui::GetIO().FontDefault;
    const auto face = [&](int id) {
        ImFont* f = overlay::fontAt(id);
        return f ? f : fallback;
    };
    g_menu.Font.Icons = face((int)s.faceBody);
    g_menu.Font.Primary = face((int)s.faceBody);
    g_menu.Font.Header = face((int)s.faceTitle);
    if (!g_menu.Font.AllLoaded()) return;
    g_menu.Font.IconsSize = bodyPx;
    g_menu.Font.PrimarySize = bodyPx;
    g_menu.Font.HeaderSize = titlePx;
    g_menu.BreakSize = 13.f * s.fontBreak * 3.60f * g_fontScale;
    g_menu.DescriptionSize = 13.f * s.fontDescription * 3.60f * g_fontScale;
    g_menu.Padding = 10.f * s.padding / 2.1f;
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

class ImmmActionSection : public C_ImMMenuItem {
public:
    std::function<void()> onEnter;
    explicit ImmmActionSection(const char* name, std::function<void()> enter)
        : C_ImMMenuItem(eImMMenuItemType_Section, name), onEnter(std::move(enter)) {}
    void Interaction() override { if (onEnter) onEnter(); }
};

// Feed the already-queued pad edges into ImGuiMMenu's own Input_t. Native key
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

// After End() has moved the base selection, mirror it into the DeadOps menu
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
                const ImU32 swatch = name == "SAVE COLORS"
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
    deadops_ui::tickUIState(); // ImMMenu owns navigation now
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
        return; // never fall back to the legacy Aera design
    }

    applyPalette();

    auto& menu = currentMenu();
    g_menu.SetHeaderText(BRAND);
    g_menu.SetTitleText(menu.name());
    g_menu.SetFooterText(runtimeLabel());
    pumpMenuInput();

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
            DO_INFO("imgm", "draw open=%d stack=%d rows=%d selectable=%d selected=%d pos=%.3f,%.3f width=%.3f fonts=%p/%p/%p",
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
