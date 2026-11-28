#include "menu.hpp"
#include "aera_gui.hpp"

#include "../menu.hpp"
#include "../overlay.hpp"
#include "../../games/t6/console.hpp"
#include "../utilities.hpp"
#include "../log.hpp"
#include "../definitions.hpp"
#include "../forcehost.hpp"

#include <array>
#include <cstdio>

namespace deadops_ui {

void rebuild();
namespace {

// The save row carries a live swatch of the slot currently being edited.
class SaveColorsOption : public aera::aeraOption {
public:
    SaveColorsOption(std::function<void()> action)
        : aera::aeraOption("SAVE COLORS", "Write deadops.ini.", std::move(action)) {}
    std::string valueText() const override { return {}; } // swatch only
};

submenu g_root{BRAND};
submenu g_scripts{"SCRIPTS"};
submenu g_config{"CONFIG"};
submenu g_tools{"TOOLS"};
submenu g_players{"PLAYERS"};
submenu g_session{"SESSION"};
submenu g_cycleMap{"CYCLE MAP"};
submenu g_style{"CUSTOMIZE"};
submenu g_colors{"COLORS"};


void buildRoot(submenu& menu) {
    menu.add<aera::aeraSubmenuOption>("SCRIPTS", &g_scripts);
    menu.add<aera::aeraSubmenuOption>("SESSION", &g_session);
    menu.add<aera::aeraSubmenuOption>("PLAYERS", &g_players);
    menu.add<aera::aeraSubmenuOption>("TOOLS", &g_tools);
    menu.add<aera::aeraSubmenuOption>("CONFIG", &g_config);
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
        {-1, "GAME"},       {9,nullptr},{10,nullptr},{14,nullptr},
        {-1, "INPUT"},      {15,nullptr},
    };
    for (const Row& r : kRows) {
        if (r.cfg < 0) { menu.add<aera::aeraBreakOption>(r.header); continue; }
        if (r.cfg >= overlay::configOptionCount()) continue;
        char name[128] = {};
        overlay::configOptionName(r.cfg, name, sizeof(name));
        menu.add<aera::aeraConfigOption>(name, r.cfg);
    }
    menu.add<aera::aeraBreakOption>("STYLE");
    menu.add<aera::aeraSubmenuOption>("CUSTOMIZE", &g_style);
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
    menu.add<aera::aeraBreakOption>("GENERAL");
    for (int cfg : {0, 1, 6}) {
        char name[128] = {};
        overlay::configOptionName(cfg, name, sizeof(name));
        menu.add<aera::aeraConfigOption>(name, cfg);
    }
    menu.add<aera::aeraBreakOption>("LAYOUT");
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
    menu.add<SaveColorsOption>([] {
        bool ok = overlay::saveConfig();
        toast(ok ? "Colours saved" : "Colour save failed", ok ? toastGood() : toastBad(), 2.0f);
    });
}

void buildTools(submenu& menu) {
    if (!console::available()) {
        menu.add<aera::aeraBreakOption>("TOOLS UNAVAILABLE");
        return;
    }
    static const char* const allowed[] = {
        "Dump all GSC (memory scan)", "Run custom cmd.txt"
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


// Map codenames verified in RE_GAMES/T6/dumps/bo2 1.11/decompiledcod*.c.
// The engine registers a real "map" handler (sub_3A12F0); map_rotate is a
// nullsub stub, so clicking a row loads the codename directly.
class CycleMapOption : public baseOption {
public:
    struct Entry { const char* code; const char* label; };
    // Codenames extracted from the live module dumps in C:\Users\HP\Desktop\OFFSETS
    // (map_000_400000.bin for MP and ZM), filtered to real map assets.
    static constexpr Entry kZM[] = {
        {"zm_transit", "Tranzit"}, {"zm_transit_dr", "Tranzit DR"},
        {"zm_transit_tm", "Tranzit TM"}, {"zm_highrise", "Kino / Highrise"},
        {"zm_prison", "Five / Prison"}, {"zm_nuked", "Nuketown Zombies"},
        {"zm_buried", "Buried"}, {"zm_tomb", "Origins / Tomb"},
    };
    static constexpr Entry kMP[] = {
        {"mp_raid", "Raid"}, {"mp_carrier", "Carrier"}, {"mp_dig", "Dig"},
        {"mp_downhill", "Downhill"}, {"mp_express", "Express"},
        {"mp_frostbite", "Frostbite"}, {"mp_hijacked", "Hijacked"},
        {"mp_hydro", "Hydro"}, {"mp_magma", "Magma"},
        {"mp_meltdown", "Meltdown"}, {"mp_mirage", "Mirage"},
        {"mp_nightclub", "Nightclub"}, {"mp_nuketown_2020", "Nuketown 2025"},
        {"mp_oic", "Operation Intercept"}, {"mp_overflow", "Overflow"},
        {"mp_paintball", "Paintball"}, {"mp_pod", "Pod"},
        {"mp_bridge", "Bridge"}, {"mp_castaway", "Castaway"},
        {"mp_concert", "Concert Hall"}, {"mp_shrp", "Shareholder"},
        {"mp_slums", "Slums"}, {"mp_socotra", "Socotra"},
        {"mp_studio", "Studio"}, {"mp_takeoff", "Takeoff"},
        {"mp_turbine", "Turbine"}, {"mp_uplink", "Uplink"},
        {"mp_vertigo", "Vertigo"}, {"mp_village", "Village"},
    };
    CycleMapOption() : baseOption("MAP", "LEFT/RIGHT select, CROSS load.") {
        if (g_game && g_game->id == T6_ZM) { m_maps = kZM; m_count = (int)(sizeof(kZM) / sizeof(kZM[0])); m_gametype = "zclassic"; }
        else if (g_game && g_game->id == T6_MP) { m_maps = kMP; m_count = (int)(sizeof(kMP) / sizeof(kMP[0])); m_gametype = "tdm"; }
        else { m_maps = nullptr; m_count = 0; m_gametype = nullptr; }
    }
    std::string valueText() const override {
        if (!m_count) return "NO MAPS FOR MODE";
        return m_maps[std::clamp(m_index, 0, m_count - 1)].label;
    }
    eOptionTypes type() const override { return eOptionTypes::Vector; }
    void action(eActionType type) override {
        if (!m_count) return;
        if (type == eActionType::Left) m_index = (m_index - 1 + m_count) % m_count;
        else if (type == eActionType::Right) m_index = (m_index + 1) % m_count;
        else if (type == eActionType::Enter) {
            // The decompiled engine formats map loads as
            // "g_gametype %s; map %s" (decompiledcodzm.c:645208).
            char cmd[160];
            snprintf(cmd, sizeof(cmd), "g_gametype %s; map %s\n",
                     m_gametype, m_maps[m_index].code);
            console::exec(cmd);
        }
    }
private:
    const Entry* m_maps = nullptr;
    int m_count = 0;
    const char* m_gametype = nullptr;
    static int m_index;
};
int CycleMapOption::m_index = 0;


class ForceHostOption : public aera::aeraOption {
public:
    ForceHostOption()
        : aera::aeraOption("FORCE HOST", "Toggle BO2 host patches.") {}
    std::string valueText() const override { return forcehost::status(); }
    eOptionTypes type() const override { return eOptionTypes::Base; }
    void action(eActionType type) override {
        if (type == eActionType::Enter) {
            forcehost::requestToggle();
            toast("Force host request sent", toastInfo(), 2.0f);
        }
    }
};

void buildSession(submenu& menu) {
    if (!console::available()) {
        menu.add<aera::aeraBreakOption>("SESSION UNAVAILABLE");
        return;
    }
    static const char* const sessionOnly[] = {
        "EXIT: disconnect", "Restart round (fast)",
        "Restart map", "Start private party",
        "DISCONNECT (leave game)", "Fast restart round"
    };
    const int count = console::featureCount();
    for (int i = 0; i < count; ++i) {
        const char* name = console::featureName(i);
        if (!name) continue;
        bool keep = false;
        for (const char* s : sessionOnly) if (std::strcmp(name, s) == 0) { keep = true; break; }
        if (!keep) continue;
        menu.add<aera::aeraOption>(name, "Run session command.", [i] {
            console::runFeature(i);
            g_rebuildPending = true;
        });
    }
    if (forcehost::supported()) {
        menu.add<aera::aeraBreakOption>("HOST");
        menu.add<ForceHostOption>();
    }
    menu.add<aera::aeraBreakOption>("MAP");
    menu.add<aera::aeraSubmenuOption>("CYCLE MAP", &g_cycleMap);
}

void buildCycleMap(submenu& menu) {
    menu.add<CycleMapOption>();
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
    if (name == g_session.name()) return &g_session;
    if (name == g_cycleMap.name()) return &g_cycleMap;
    return nullptr;
}

} // namespace

void initialize() {
    g_root = submenu{BRAND, buildRoot};
    g_scripts = submenu{"SCRIPTS", buildScripts};
    g_config = submenu{"CONFIG", buildConfig};
    g_tools = submenu{"TOOLS", buildTools};
    g_players = submenu{"PLAYERS", buildPlayers};
    g_session = submenu{"SESSION", buildSession};
    g_cycleMap = submenu{"CYCLE MAP", buildCycleMap};
    g_style = submenu{"CUSTOMIZE", buildGuiStyle};
    g_colors = submenu{"COLORS", buildColors};
    rebuild();
}

void rebuild() {
    const bool wasOpen = g_open;
    std::string currentName;
    std::size_t currentIndex = 0;
    std::vector<std::string> chain;
    if (stackValid()) {
        currentName = currentMenu().name();
        currentIndex = currentMenu().current();
        auto copy = g_menus;
        while (!copy.empty()) { chain.push_back(copy.top().name()); copy.pop(); }
        std::reverse(chain.begin(), chain.end());
    }

    resetState();
    g_root.reset();
    g_scripts.reset();
    g_config.reset();
    g_tools.reset();
    g_players.reset();
    g_session.reset();
    g_cycleMap.reset();
    g_style.reset();
    g_colors.reset();
    g_menus.push(g_root);
    g_pushMenu = false;
    g_open = wasOpen;

    if (!currentName.empty()) {
        // Restore every level, not just the leaf, so CIRCLE walks back through
        // the same parent chain after a config/colour change rebuild.
        for (const auto& name : chain) {
            submenu* target = findSubmenu(name);
            if (!target || target == &g_root) continue;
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
