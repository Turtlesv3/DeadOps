#include "menu.hpp"
#include "options.hpp"

#include "../app/menu.hpp"
#include "../render/overlay.hpp"
#include "../../games/t6/console.hpp"
#include "../app/utilities.hpp"
#include "../log/log.hpp"
#include "../app/definitions.hpp"
#include "../config/config.hpp"
#include "../config/gui_config.hpp"
#include "../../games/t6/fov.hpp"
#include "../session/forcehost.hpp"
#include "../../games/t7/t7_control.hpp"
#include "../session/weapon.hpp"
#include "../session/lobby.hpp"
#include "../../platform/goldhen.h"

#include <array>
#include <cstdio>

namespace deadops_ui {

void rebuild();
namespace {

// The save row carries a live swatch of the slot currently being edited.
class SaveColorsOption : public Option {
public:
    SaveColorsOption(std::function<void()> action)
        : Option("Save colors", "Write deadops.ini.", std::move(action)) {}
    std::string valueText() const override { return {}; } // swatch only
};

submenu g_root{BRAND};
submenu g_scripts{"Scripts"};
submenu g_config{"Config"};
submenu g_tools{"Tools"};
submenu g_session{"Session"};
submenu g_cycleMap{"Cycle map"};
submenu g_rme{"Remote exec"};
static bool g_cyclePrivate = false;
static int g_cycleType = 0;
submenu g_style{"Customize"};
submenu g_colors{"Colors"};


void buildRoot(submenu& menu) {
    menu.add<SubmenuOption>("Scripts", &g_scripts);
    menu.add<SubmenuOption>("Session", &g_session);
    menu.add<SubmenuOption>("Tools", &g_tools);
    menu.add<SubmenuOption>("Config", &g_config);
}

void buildScripts(submenu& menu) {
    static std::array<bool, 64> active{};
    const int count = std::min(menu::overlayCount(), 64);
    for (int i = 0; i < count; ++i) {
        menu::OverlayItem item{};
        menu::overlayItem(i, item);
        active[i] = item.active;
        const std::string name = item.display ? item.display : (item.path ? item.path : "?");
        menu.add<ToggleOption>(name, active[i], [i] {
            const int cur = menu::overlaySelected();
            if (cur != i) menu::overlayMove(i - cur);
            menu::overlayToggleActive();
        });
    }
    if (count == 0) menu.add<BreakOption>("NO SCRIPTS CONFIGURED");
}

static std::string cfgToggleName(int i) {
    char buf[96] = {};
    overlay::configOptionName(i, buf, sizeof(buf));
    return buf;
}

// Boolean config rows use the native checkbox item, not a 1/0 value row.
class ConfigToggleOption : public Option {
public:
    ConfigToggleOption(int index, const char* desc)
        : Option(cfgToggleName(index), desc), m_index(index) {}
    bool* toggleValuePtr() override { return overlay::configOptionTogglePtr(m_index); }
    eOptionTypes type() const override { return eOptionTypes::Toggle; }
    void action(eActionType t) override {
        if (t != eActionType::Enter) return;
        bool* v = overlay::configOptionTogglePtr(m_index);
        if (!v) return;
        *v = !*v;
        if (m_index == overlay::CFG_FOVLOCK) {
            overlay::g_lockFovTarget = overlay::g_cfg.fov;
            if (*v) fov::lock((float)overlay::g_cfg.fov);
            else fov::unlock();
        } else if (m_index == overlay::CFG_ENABLED) {
            overlay::g_wantVisible = *v;
            deadops_ui::setOpen(*v);
        }
        overlay::configOptionToggleSet(m_index, *v);
        overlay::saveConfig();
    }
private:
    int m_index;
};

class DefaultModeOption : public NumberOption<int> {
public:
    static int& value() {
        static int v = config::integer("overlay", "default_mode", 0);
        return v;
    }
    DefaultModeOption()
        : NumberOption<int>("Default mode", "Auto-load mode at boot (SP/ZM/MP).",
                            value(), 0, 2, 1) {}
    std::string valueText() const override {
        static const char* const k[] = { "SP menu", "Zombies", "Multiplayer" };
        const int v = value();
        return k[(v < 0 || v > 2) ? 0 : v];
    }
    // Number rows are drawn from the raw value; Vector rows use valueText().
    eOptionTypes type() const override { return eOptionTypes::Vector; }
    void action(eActionType t) override {
        NumberOption<int>::action(t);
        char buf[16];
        snprintf(buf, sizeof(buf), "%d", value());
        config::set("overlay", "default_mode", buf);
    }
};

void buildConfig(submenu& menu) {
    struct Row { int cfg; const char* header; };
    static const Row kRows[] = {
        {-1, "GAME"},       {9,nullptr},{10,nullptr},{14,nullptr},
        {-1, "INPUT"},      {15,nullptr},
        {-1, "OVERLAY"},    {16,nullptr},{17,nullptr},
    };
    for (const Row& r : kRows) {
        if (r.cfg < 0) { menu.add<BreakOption>(r.header); continue; }
        if (r.cfg >= overlay::configOptionCount()) continue;
        if (r.cfg == 10 || r.cfg == 16 || r.cfg == 17) {
            menu.add<ConfigToggleOption>(r.cfg, "Toggle on or off.");
            continue;
        }
        char name[128] = {};
        overlay::configOptionName(r.cfg, name, sizeof(name));
        menu.add<ConfigOption>(name, r.cfg);
    }
    if (isT6()) {
        menu.add<BreakOption>("BOOT");
        menu.add<DefaultModeOption>();
    }
    menu.add<BreakOption>("STYLE");
    menu.add<SubmenuOption>("Customize", &g_style);
    menu.add<SubmenuOption>("Colors", &g_colors);
    menu.add<BreakOption>("FILE");
    menu.add<Option>("Save config", "Write deadops.ini.", [] {
        bool ok = overlay::saveConfig();
        toast(ok ? "Config saved" : "Config save failed", ok ? 1 : 2, 2.0f);
    });
    menu.add<Option>("Write bug report", "Write /data/DeadOps/bugreport.txt.", [] {
        bool ok = deadops::log::writeBugReport();
        toast(ok ? "Bug report written" : "Bug report failed", ok ? 1 : 2, 2.0f);
    });
    menu.add<Option>("Reset to defaults", "Restore defaults.", [] {
        overlay::configResetUnlocked();
        overlay::saveConfig();
        g_rebuildPending = true;
        toast("Defaults restored", 0, 2.0f);
    });
}

void buildGuiStyle(submenu& menu) {
    auto& s = g_guiStyle;
    menu.add<BreakOption>("GENERAL");
    for (int cfg : {0, 6}) {
        char name[128] = {};
        overlay::configOptionName(cfg, name, sizeof(name));
        menu.add<ConfigOption>(name, cfg);
    }
    menu.add<BreakOption>("LAYOUT");
    menu.add<NumberOption<float>>("Header size", s.headerSize, 0.01f, 0.30f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Subtitle size", s.subtitleSize, 0.01f, 0.30f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Row height", s.optionSize, 0.01f, 0.20f, 0.002f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Footer size", s.footerSize, 0.01f, 0.30f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Description size", s.descriptionSize, 0.01f, 0.30f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Description height", s.descriptionHeight, 0.0f, 0.10f, 0.005f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<BreakOption>("LAYOUT");
    menu.add<NumberOption<float>>("Panel X", s.posX, 0.0f, 1.0f, 0.01f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Panel Y", s.posY, 0.0f, 0.95f, 0.01f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Panel width", s.width, 0.10f, 0.80f, 0.01f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Padding", s.padding, 1.0f, 10.0f, 0.1f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Scroll speed", s.scrollSpeed, 1.0f, 60.0f, 1.0f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<BreakOption>("FONTS");
    menu.add<NumberOption<float>>("Title font", s.fontTitle, 0.10f, 3.0f, 0.05f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Body font", s.fontBody, 0.10f, 2.0f, 0.02f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Break font", s.fontBreak, 0.10f, 2.0f, 0.02f, true, false,
        [] { g_rebuildPending = true; });
    menu.add<NumberOption<float>>("Description font", s.fontDescription, 0.10f, 2.0f, 0.02f, true, false,
        [] { g_rebuildPending = true; });
}

void buildColors(submenu& menu) {
    menu.add<ColorSlotOption>();
    menu.add<ColorChannelOption>("Red",   [] { return (int)deadops_ui::g_colorSlot; }, 0);
    menu.add<ColorChannelOption>("Green", [] { return (int)deadops_ui::g_colorSlot; }, 1);
    menu.add<ColorChannelOption>("Blue",  [] { return (int)deadops_ui::g_colorSlot; }, 2);
    menu.add<ColorChannelOption>("Alpha", [] { return (int)deadops_ui::g_colorSlot; }, 3);
    menu.add<SaveColorsOption>([] {
        bool ok = overlay::saveConfig();
        toast(ok ? "Colours saved" : "Colour save failed", ok ? 1 : 2, 2.0f);
    });
}

// RME — in-process remote execution driven from ImGui. The SPRX already runs
// inside the game, so a resolved address is callable directly with SysV args.
struct RmeState {
    uint32_t addr = 0;
    uint32_t addend = 0;
    uint32_t arg[6] = {};
    uint64_t result = 0;
    uint64_t peek = 0;
    uint64_t target() const { return (uint64_t)addr + addend; }
};
static RmeState g_rmeState;

// A data pointer passes a numeric range check but faults when called.
static bool executableAddress(uint64_t addr) {
    if (!addr) return false;
    SceKernelVirtualQueryInfo info;
    void* cursor = nullptr;
    while (sceKernelVirtualQuery(cursor, SCE_KERNEL_VQ_FIND_NEXT,
                                 &info, sizeof(info)) >= 0) {
        uintptr_t s = (uintptr_t)info.start, e = (uintptr_t)info.end;
        if (e <= s) break;
        if (addr >= s && addr < e) return (info.protection & 4) != 0;
        cursor = (void*)e;
    }
    return false;
}

class RmeValueOption : public Option {
public:
    RmeValueOption(const char* name, uint64_t* value, const char* desc)
        : Option(name, desc), m_value(value) {}
    std::string valueText() const override {
        char buf[24];
        snprintf(buf, sizeof(buf), "%016llX", (unsigned long long)*m_value);
        return buf;
    }
    eOptionTypes type() const override { return eOptionTypes::Base; }
private:
    uint64_t* m_value;
};

void buildRme(submenu& menu) {
    menu.add<BreakOption>("TARGET ADDRESS");
    menu.add<NumberOption<uint32_t>>("Address", g_rmeState.addr,
        0u, 0xFFFFFFFFu, 0x100u);
    menu.add<NumberOption<uint32_t>>("Offset", g_rmeState.addend,
        0u, 0xFFFFFFFFu, 1u);
    menu.add<BreakOption>("SYSV ARGUMENTS");
    for (int i = 0; i < 6; ++i) {
        char label[16];
        snprintf(label, sizeof(label), "Arg %d", i + 1);
        menu.add<NumberOption<uint32_t>>(label, g_rmeState.arg[i],
            0u, 0xFFFFFFFFu, 1u);
    }
    menu.add<BreakOption>("EXECUTE");
    // Calling a wrong-signature target faults the process; verify the page is
    // executable and use a throwaway title before trying an unknown address.
    menu.add<Option>("Call", "Call target with six SysV arguments.", [] {
        const uint64_t target = g_rmeState.target();
        if (!hasValidOffset(target) || !executableAddress(target)) return;
        using Fn = uint64_t (*)(uint64_t, uint64_t, uint64_t,
                                uint64_t, uint64_t, uint64_t);
        auto fn = reinterpret_cast<Fn>(static_cast<uintptr_t>(target));
        g_rmeState.result = fn(g_rmeState.arg[0], g_rmeState.arg[1],
            g_rmeState.arg[2], g_rmeState.arg[3], g_rmeState.arg[4], g_rmeState.arg[5]);
    });
    menu.add<Option>("Read u32", "Read four bytes at target.", [] {
        uint32_t v = 0;
        if (gh_read(&v, g_rmeState.target(), 4) == 0) g_rmeState.peek = v;
    });
    menu.add<Option>("Write u32", "Write the low word of Peek to target.", [] {
        const uint64_t target = g_rmeState.target();
        if (target) {
            uint32_t v = (uint32_t)g_rmeState.peek;
            gh_write(&v, target, 4);
        }
    });
    menu.add<RmeValueOption>("Peek", &g_rmeState.peek, "Last value read at target.");
    menu.add<RmeValueOption>("Result", &g_rmeState.result, "Full 64-bit return of Call.");
}

void buildTools(submenu& menu) {
    menu.add<SubmenuOption>("Remote exec", &g_rme);
    if (!console::available()) {
        menu.add<BreakOption>("TOOLS UNAVAILABLE");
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
        menu.add<Option>(name, "Run command.", [i] {
            console::runFeature(i);
            g_rebuildPending = true;
        });
    }
}


// Map codenames match the game's own map assets.
// The engine registers a real "map" handler; map_rotate is a no-op,
// so clicking a row loads the codename directly.
class CycleMapOption : public baseOption {
public:
    struct Entry { const char* code; const char* label; };
    // Codenames taken from the loaded module's MP and ZM map assets,
    // filtered to real maps.
    static constexpr Entry kZM[] = {
        {"zm_transit", "TranZit"}, {"zm_transit_dr", "Diner"},
        {"zm_transit_tm", "Town"}, {"zm_highrise", "Die Rise"},
        {"zm_prison", "Mob of the Dead"}, {"zm_nuked", "Nuketown Zombies"},
        {"zm_buried", "Buried"}, {"zm_tomb", "Origins"},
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
    static constexpr Entry kIW7[] = {
        {"mp_afghan", "Afghan"}, {"mp_overflow", "Overflow"},
        {"mp_frontier", "Frontier"}, {"mp_desert", "Desert"},
    };
    static const char* gametype() {
        if (g_game && g_game->id == T6_ZM)
            return (g_cycleType & 1) ? "zgrief" : "zclassic";
        if (g_game && g_game->id == T6_MP) {
            static const char* const kTypes[] = {"tdm", "dm", "dom", "ctf", "koth", "snd"};
            return kTypes[static_cast<size_t>(g_cycleType) % 6];
        }
        return nullptr;
    }
    CycleMapOption() : baseOption("Map", "Left/Right to select, Cross to load.") {
        if (g_game && g_game->id == T6_ZM) { m_maps = kZM; m_count = (int)(sizeof(kZM) / sizeof(kZM[0])); }
        else if (g_game && g_game->id == T6_MP) { m_maps = kMP; m_count = (int)(sizeof(kMP) / sizeof(kMP[0])); }
        else if (g_game && g_game->id == IW7_ZM) { m_maps = kIW7; m_count = (int)(sizeof(kIW7) / sizeof(kIW7[0])); }
        else { m_maps = nullptr; m_count = 0; }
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
            // The engine expects the gametype and map as two commands.
            // Cbuf_AddText queues one command per call. Sending the gametype
            // and map in a single `;` line is parsed inconsistently, so issue
            // them as two commands in the required order.
            char cmd[160];
            if (g_cyclePrivate) {
                // Public matches are matchmaking-controlled: `map` there only
                // changes the local client. A private party is the host-owned
                // session where map changes actually propagate.
                console::exec("set xblive_privatematch 1\n");
                console::exec("xstartprivateparty\n");
            }
            // The engine's party map-change path formats "map %s 1 %i\n"
            // and lets the server own the gametype and session fields.
            // The bare "map <name>" form leaves those fields stale and the
            // console reports EXE_CLIENT_FIELD_MISMATCH.
            if (g_game && g_game->id == IW7_ZM)
                snprintf(cmd, sizeof(cmd), "map %s\n", m_maps[m_index].code);
            else
                snprintf(cmd, sizeof(cmd), "map %s 1 1\n", m_maps[m_index].code);
            console::exec(cmd);
        }
    }
private:
    const Entry* m_maps = nullptr;
    int m_count = 0;
    static int m_index;
};
int CycleMapOption::m_index = 0;


class ForceHostOption : public Option {
public:
    ForceHostOption()
        : Option("Force host", "Toggle BO2 host patches.") {}
private:
    bool m_cached = false;
public:
    std::string valueText() const override { return forcehost::status(); }
    bool* toggleValuePtr() override { m_cached = forcehost::active(); return &m_cached; }
    eOptionTypes type() const override { return eOptionTypes::Toggle; }
    void action(eActionType type) override {
        if (type == eActionType::Enter) {
            forcehost::requestToggle();
            toast("Force host request sent", 0, 2.0f);
        }
    }
};

class NoAimOption : public Option {
public:
    NoAimOption() : Option("No recoil / spread", "Zero view kick and weapon spread.") {}
private:
    bool m_cached = false;
public:
    std::string valueText() const override { return weapon::status(); }
    bool* toggleValuePtr() override { m_cached = weapon::active(); return &m_cached; }
    eOptionTypes type() const override { return eOptionTypes::Toggle; }
    void action(eActionType t) override {
        if (t == eActionType::Enter) weapon::requestToggle();
    }
};

class LobbySizeOption : public NumberOption<int> {
public:
    static int& pending() {
        static int value = lobby::target();
        return value;
    }
    LobbySizeOption()
        : NumberOption<int>("Lobby size", "Left/Right to select, Cross to apply.",
                                pending(), 1, 18, 1) {}
    void action(eActionType t) override {
        if (t == eActionType::Enter) { lobby::setSize(pending()); return; }
        NumberOption<int>::action(t);
    }
};

class T7ForceHostOption : public Option {
public:
    T7ForceHostOption() : Option("Force host", "Toggle BO3 host-mode dvars.") {}
    std::string valueText() const override { return t7_control::hostActive() ? "ON" : "OFF"; }
    void action(eActionType t) override {
        if (t != eActionType::Enter) return;
        const bool ok = t7_control::forceHost();
        toast(ok ? (t7_control::hostActive() ? "Host mode ON" : "Host mode OFF")
                  : "Host mode failed",
              ok ? 1 : 2, 2.0f);
    }
};

class T7ForceStartOption : public Option {
public:
    T7ForceStartOption() : Option("Force start", "Queue lobbyLaunchGame in BO3.") {}
    void action(eActionType t) override {
        if (t != eActionType::Enter) return;
        const bool ok = t7_control::forceStart();
        toast(ok ? "Start queued" : "Start failed",
              ok ? 1 : 2, 2.0f);
    }
};

void buildSession(submenu& menu) {
    if (!console::available() && !t7_control::available()) {
        menu.add<BreakOption>("SESSION UNAVAILABLE");
        return;
    }
    static const char* const sessionOnly[] = {
        "EXIT: disconnect", "Restart round (fast)",
        "Restart map", "Force start",
        "Load multiplayer", "Load zombies",
        "Start private party",
        "DISCONNECT (leave game)", "Fast restart round"
    };
    const int count = console::featureCount();
    for (int i = 0; i < count; ++i) {
        const char* name = console::featureName(i);
        if (!name) continue;
        bool keep = false;
        for (const char* s : sessionOnly) if (std::strcmp(name, s) == 0) { keep = true; break; }
        if (!keep) continue;
        // A disconnect/match exit tears down the session the patches act on.
        // Restore force-host first so no write lands during teardown.
        const bool isExit = std::strstr(name, "EXIT") != nullptr ||
                            std::strstr(name, "DISCONNECT") != nullptr;
        menu.add<Option>(name, "Run session command.", [i, isExit] {
            if (isExit && forcehost::active() && !forcehost::working())
                forcehost::requestToggle();
            console::runFeature(i);
            g_rebuildPending = true;
        });
    }
    if (t7_control::available()) {
        menu.add<BreakOption>("BO3");
        menu.add<T7ForceHostOption>();
        menu.add<T7ForceStartOption>();
    }
    if (forcehost::supported()) {
        menu.add<BreakOption>("HOST");
        menu.add<ForceHostOption>();
        if (lobby::available()) menu.add<LobbySizeOption>();
    }
    if (weapon::available()) {
        menu.add<BreakOption>("AIM");
        menu.add<NoAimOption>();
    }
    if (console::available()) {
        menu.add<BreakOption>("MAP");
        menu.add<SubmenuOption>("Cycle map", &g_cycleMap);
    }
}

class CycleTypeOption : public baseOption {
public:
    CycleTypeOption() : baseOption("Game type", "Left/Right to change game/mode type.") {}
    std::string valueText() const override {
        const char* t = CycleMapOption::gametype();
        return t ? t : "NONE";
    }
    eOptionTypes type() const override { return eOptionTypes::Vector; }
    void action(eActionType a) override {
        if (a == eActionType::Left)  g_cycleType = (g_cycleType + 5) % 6;
        if (a == eActionType::Right) g_cycleType = (g_cycleType + 1) % 6;
    }
};

void buildCycleMap(submenu& menu) {
    menu.add<ToggleOption>("Private party", g_cyclePrivate, [] {});
    menu.add<CycleTypeOption>();
    menu.add<CycleMapOption>();
}

submenu* findSubmenu(const std::string& name) {
    if (name == g_style.name()) return &g_style;
    if (name == g_colors.name()) return &g_colors;
    if (name == g_scripts.name()) return &g_scripts;
    if (name == g_config.name()) return &g_config;
    if (name == g_tools.name()) return &g_tools;
    if (name == g_session.name()) return &g_session;
    if (name == g_cycleMap.name()) return &g_cycleMap;
    if (name == g_rme.name()) return &g_rme;
    return nullptr;
}

} // namespace

void initialize() {
    g_root = submenu{BRAND, buildRoot};
    g_scripts = submenu{"Scripts", buildScripts};
    g_config = submenu{"Config", buildConfig};
    g_tools = submenu{"Tools", buildTools};
    g_session = submenu{"Session", buildSession};
    g_cycleMap = submenu{"Cycle map", buildCycleMap};
    g_rme = submenu{"Remote exec", buildRme};
    g_style = submenu{"Customize", buildGuiStyle};
    g_colors = submenu{"Colors", buildColors};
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
    g_session.reset();
    g_cycleMap.reset();
    g_rme.reset();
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
