#include "menu.hpp"
#include "aera_gui.hpp"

#include "../menu.hpp"
#include "../overlay.hpp"
#include "../../games/t6/console.hpp"
#include "../utilities.hpp"
#include "../log.hpp"
#include "../definitions.hpp"

#include <array>
#include <cstdio>

namespace deadops_ui {

void rebuild();
namespace {

submenu g_root{BRAND};
submenu g_scripts{"SCRIPTS"};
submenu g_config{"CONFIG"};
submenu g_tools{"TOOLS"};
submenu g_players{"PLAYERS"};
submenu g_style{"GUI STYLE"};
submenu g_colors{"COLORS"};


void buildRoot(submenu& menu) {
    menu.add<aera::aeraSubmenuOption>("SCRIPTS", &g_scripts);
    menu.add<aera::aeraSubmenuOption>("CONFIG", &g_config);
    menu.add<aera::aeraSubmenuOption>("TOOLS", &g_tools);
    menu.add<aera::aeraSubmenuOption>("PLAYERS", &g_players);
    menu.add<aera::aeraBreakOption>("SESSION");
}

void buildScripts(submenu& menu) {
    static std::array<bool, 64> active{};
    const int count = std::min(menu::overlayCount(), 64);
    for (int i = 0; i < count; ++i) {
        menu::OverlayItem item{};
        menu::overlayItem(i, item);
        active[i] = item.active;
        const std::string name = item.display ? item.display : (item.path ? item.path : "?");
        menu.add<aera::aeraToggleOption>(name, active[i], [i] {
            const int cur = menu::overlaySelected();
            if (cur != i) menu::overlayMove(i - cur);
            menu::overlayToggleActive();
        });
    }
    if (count == 0) menu.add<aera::aeraBreakOption>("NO SCRIPTS CONFIGURED");
}

void buildConfig(submenu& menu) {
    struct Row { int cfg; const char* header; };
    static const Row kRows[] = {
        {-1, "APPEARANCE"}, {0,nullptr},{1,nullptr},{6,nullptr},{7,nullptr},{8,nullptr},
        {-1, "INPUT"},      {9,nullptr},{10,nullptr},{13,nullptr},{17,nullptr},
        {-1, "GAME"},       {11,nullptr},{12,nullptr},{15,nullptr},{16,nullptr},
        {-1, "OVERLAY"},    {18,nullptr},
    };
    for (const Row& r : kRows) {
        if (r.cfg < 0) { menu.add<aera::aeraBreakOption>(r.header); continue; }
        if (r.cfg >= overlay::configOptionCount()) continue;
        char name[128] = {};
        overlay::configOptionName(r.cfg, name, sizeof(name));
        menu.add<aera::aeraConfigOption>(name, r.cfg);
    }
    menu.add<aera::aeraBreakOption>("STYLE");
    menu.add<aera::aeraSubmenuOption>("GUI STYLE", &g_style);
    menu.add<aera::aeraSubmenuOption>("COLORS", &g_colors);
    menu.add<aera::aeraBreakOption>("FILE");
    menu.add<aera::aeraOption>("SAVE CONFIG", "Write deadops.ini.", [] {
        bool ok = overlay::saveConfig();
        toast(ok ? "Config saved" : "Config save failed", ok ? toastGood() : toastBad(), 2.0f);
    });
    menu.add<aera::aeraOption>("WRITE BUG REPORT", "Write /data/DeadOps/bugreport.txt.", [] {
        bool ok = deadops::log::writeBugReport();
        toast(ok ? "Bug report written" : "Bug report failed", ok ? toastGood() : toastBad(), 2.0f);
    });
    menu.add<aera::aeraOption>("RESET TO DEFAULTS", "Restore defaults.", [] {
        overlay::configResetUnlocked();
        overlay::saveConfig();
        g_rebuildPending = true;
        toast("Defaults restored", toastInfo(), 2.0f);
    });
}

void buildGuiStyle(submenu& menu) {
    auto& s = g_guiStyle;
    menu.add<aera::aeraNumberOption<float>>("Header size", s.headerSize, 0.01f, 0.30f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Subtitle size", s.subtitleSize, 0.01f, 0.30f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Row height", s.optionSize, 0.01f, 0.05f, 0.002f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Footer size", s.footerSize, 0.01f, 0.30f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Description size", s.descriptionSize, 0.01f, 0.30f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Description height", s.descriptionHeight, 0.0f, 0.10f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraBreakOption>("LAYOUT");
    menu.add<aera::aeraNumberOption<float>>("Panel X", s.posX, 0.0f, 1.0f, 0.01f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Panel Y", s.posY, 0.0f, 0.95f, 0.01f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Panel width", s.width, 0.10f, 0.80f, 0.01f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Padding", s.padding, 1.0f, 10.0f, 0.1f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Scroll speed", s.scrollSpeed, 1.0f, 60.0f, 1.0f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraBreakOption>("FONTS");
    menu.add<aera::aeraNumberOption<float>>("Title font", s.fontTitle, 0.10f, 3.0f, 0.05f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Body font", s.fontBody, 0.10f, 2.0f, 0.02f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Break font", s.fontBreak, 0.10f, 2.0f, 0.02f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<aera::aeraNumberOption<float>>("Description font", s.fontDescription, 0.10f, 2.0f, 0.02f, true, false,
        [] { g_rebuildPending = true; });
}

void buildColors(submenu& menu) {
    menu.add<aera::aeraColorSlotOption>();
    menu.add<aera::aeraColorChannelOption>("RED",   [] { return (int)deadops_ui::g_colorSlot; }, 0);
    menu.add<aera::aeraColorChannelOption>("GREEN", [] { return (int)deadops_ui::g_colorSlot; }, 1);
    menu.add<aera::aeraColorChannelOption>("BLUE",  [] { return (int)deadops_ui::g_colorSlot; }, 2);
    menu.add<aera::aeraColorChannelOption>("ALPHA", [] { return (int)deadops_ui::g_colorSlot; }, 3);
    menu.add<aera::aeraOption>("SAVE COLORS", "Write deadops.ini.", [] {
        overlay::saveConfig();
        toast("Colors saved", toastGood(), 2.0f);
    });
}

void buildTools(submenu& menu) {
    if (!console::available()) {
        menu.add<aera::aeraBreakOption>("TOOLS UNAVAILABLE");
        return;
    }
    static const char* const allowed[] = {
        "EXIT: disconnect", "Restart map", "Restart round (fast)", "Dump all GSC (memory scan)"
    };
    const int count = console::featureCount();
    for (int i = 0; i < count; ++i) {
        const char* name = console::featureName(i);
        if (!name) continue;
        bool keep = false;
        for (const char* a : allowed) if (std::strcmp(name, a) == 0) { keep = true; break; }
        if (!keep) continue;
        menu.add<aera::aeraOption>(name, "Run command.", [i] {
            console::runFeature(i);
            g_rebuildPending = true;
        });
    }
}

void buildPlayers(submenu& menu) {
    if (!console::available()) {
        menu.add<aera::aeraBreakOption>("PLAYERS UNAVAILABLE");
        return;
    }
    const int count = console::refreshPlayers();
    for (int i = 0; i < count; ++i) {
        console::PlayerInfo info{};
        if (!console::playerCopy(i, info) || !info.active) continue;
        menu.add<aera::aeraOption>(std::string(info.name) + " | PERKS", "Give all perks.", [i] {
            console::playerGiveAllPerks(i);
        });
        menu.add<aera::aeraOption>(std::string(info.name) + " | KICK", "Kick the player.", [i] {
            console::playerKick(i);
        });
    }
    if (count == 0) menu.add<aera::aeraBreakOption>("NO PLAYERS IN MATCH");
}

submenu* findSubmenu(const std::string& name) {
    if (name == g_style.name()) return &g_style;
    if (name == g_colors.name()) return &g_colors;
    if (name == g_scripts.name()) return &g_scripts;
    if (name == g_config.name()) return &g_config;
    if (name == g_tools.name()) return &g_tools;
    if (name == g_players.name()) return &g_players;
    return nullptr;
}

} // namespace

void initialize() {
    g_root = submenu{BRAND, buildRoot};
    g_scripts = submenu{"SCRIPTS", buildScripts};
    g_config = submenu{"CONFIG", buildConfig};
    g_tools = submenu{"TOOLS", buildTools};
    g_players = submenu{"PLAYERS", buildPlayers};
    g_style = submenu{"GUI STYLE", buildGuiStyle};
    g_colors = submenu{"COLORS", buildColors};
    rebuild();
}

void rebuild() {
    const bool wasOpen = g_open;
    std::string currentName;
    std::size_t currentIndex = 0;
    if (stackValid()) {
        currentName = currentMenu().name();
        currentIndex = currentMenu().current();
    }

    resetState();
    g_root.reset();
    g_scripts.reset();
    g_config.reset();
    g_tools.reset();
    g_players.reset();
    g_style.reset();
    g_colors.reset();
    g_menus.push(g_root);
    g_pushMenu = false;
    g_open = wasOpen;

    if (!currentName.empty()) {
        submenu* target = findSubmenu(currentName);
        if (target && target != &g_root) {
            g_menu = *target;
            g_pushMenu = true;
            g_menus.push(g_menu);
            g_pushMenu = false;
        }
        if (stackValid()) {
            auto& menu = currentMenu();
            menu.once();
            // Down presses skip section breaks, so replaying them moved the
            // cursor further down on every config change. Restore directly.
            menu.setCurrent(currentIndex);
        }
    }
}

void setOpen(bool open) {
    // Only enqueue. The render thread applies this in draw() while holding
    // g_uiStateLock, so the menu stack is never touched off-thread.
    g_openRequest.store(open ? 1 : 2, std::memory_order_release);
}

void setCloseCallback(void (*cb)()) { g_closeCallback = cb; }

bool isOpen() { return g_open; }

} // namespace deadops_ui
