#pragma once

// ImGui menu framework for the PS4 Orbis renderer.
// Rendering uses ImGui 1.92 primitives,
// liborbisrender textures and the host font array.

#include "../overlay.hpp"
#include <liborbisrender.h>

#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <stack>
#include <string>
#include <vector>

namespace deadops_ui {

using i8 = int8_t;
using u8 = uint8_t;
using i32 = int32_t;
using u32 = uint32_t;
using i64 = int64_t;
using u64 = uint64_t;

inline constexpr const char* BRAND = "DEADOPS";
inline bool g_rebuildPending = false;

void initialize();
void rebuild();
void setOpen(bool open);
bool isOpen();
// Invoked when CIRCLE closes the root menu, so the host can drop overlay
// visibility (and stop swallowing game input) without a second button press.
void setCloseCallback(void (*cb)());
inline void (*g_closeCallback)() = nullptr;


enum class eJustify : unsigned { Left = 0, Right = 1, Center = 2 };
enum class eOptionTypes : unsigned {
    Abstract = 0, Break = 1, Regular = 2, Submenu = 3, Player = 4,
    Toggle = 5, Number = 6, Vector = 7,
    Base = Abstract // legacy DeadOps alias
};
enum class eActionType : unsigned { Enter = 0, Up = 1, Down = 2, Left = 3, Right = 4, Back = 5 };

struct color {
    u8 r{}, g{}, b{}, a{255};
    constexpr color(u8 rr, u8 gg, u8 bb, u8 aa = 255) : r(rr), g(gg), b(bb), a(aa) {}
    constexpr color(ImU32 packed)
        : r((u8)(packed & 0xFF)), g((u8)((packed >> 8) & 0xFF)),
          b((u8)((packed >> 16) & 0xFF)), a((u8)((packed >> 24) & 0xFF)) {}
    ImU32 pack() const { return IM_COL32(r, g, b, a); }
    // Aera parity; returned by value (Aera's pointer-to-local was a bug).
    ImVec4 float4() const {
        return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
    }
};

struct sprite {
    std::string id;          // legacy alias used by the native path
    std::string dictionary;  // Aera: m_dictionary
    std::string texture;     // Aera: m_texture
    float rotation{};        // Aera: m_rotation
};

struct lerping_float {
    float current{};
    float target{};
    float speed{1.0f};
    lerping_float() = default;
    explicit lerping_float(float value, float s = 1.0f) : current(value), target(value), speed(s) {}
    lerping_float& set_target(float value) { target = value; return *this; }
    lerping_float& update(float delta) {
        current += (target - current) * std::clamp(speed * delta, 0.0f, 1.0f);
        return *this;
    }
    float get_current() const { return current; }
};

struct RichSegment {
    std::string text;
    color col{255,255,255};
    bool hasColor = false;
};

// Inline colours in labels: "Score {FF0000}red{FFFFFF} back".
// Malformed tokens are emitted literally so ordinary text is untouched.
inline std::vector<RichSegment> parseRich(const std::string& value) {
    std::vector<RichSegment> out;
    std::string pending;
    color current{255,255,255};
    bool colored = false;
    std::size_t pos = 0;
    while (pos < value.size()) {
        const std::size_t open = value.find('{', pos);
        if (open == std::string::npos) { pending += value.substr(pos); break; }
        pending += value.substr(pos, open - pos);
        const std::size_t close = value.find('}', open + 1);
        const std::size_t len = close == std::string::npos ? 0 : close - open - 1;
        bool valid = (len == 6 || len == 8);
        unsigned int v = 0;
        if (valid) {
            for (std::size_t i = open + 1; i < close; ++i) {
                const char ch = value[i];
                if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) {
                    valid = false; break;
                }
            }
            if (valid) v = (unsigned int)strtoul(value.substr(open + 1, len).c_str(), nullptr, 16);
        }
        if (!valid) {
            pending += value.substr(open, close == std::string::npos ? 1 : close - open + 1);
            pos = close == std::string::npos ? open + 1 : close + 1;
            continue;
        }
        if (!pending.empty()) { out.push_back({pending, current, colored}); pending.clear(); }
        if (len == 6) current = color((u8)(v >> 16), (u8)(v >> 8), (u8)v);
        else current = color((u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v);
        colored = true;
        pos = close + 1;
    }
    if (!pending.empty()) out.push_back({pending, current, colored});
    if (out.empty()) out.push_back({"", current, colored});
    return out;
}

inline std::string plainRich(const std::string& value) {
    std::string out;
    for (const auto& s : parseRich(value)) out += s.text;
    return out;
}

inline float ease_smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t*t*(3.0f-2.0f*t); }
inline bool are_floats_equal(float a, float b) { return std::fabs(a - b) < 0.0001f; }

inline std::string string_to_upper(std::string s) {
    for (char& c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    return s;
}

enum class ColorRole : int {
    Header, HeaderText, Subtitle, SubtitleText, Counter,
    RowBg, RowText, RowTextSelected, BreakText,
    FooterBg, FooterText, DescriptionBg, DescriptionText,
    SliderTrack, SliderFill, ToggleOn, ToggleOff, ToastBg, ToastText,
    Scroller, Chevron, Tooltip,
    COUNT
};
inline constexpr int kColorCount = (int)ColorRole::COUNT;
inline const char* const kColorNames[kColorCount] = {
    "header", "header_text", "subtitle", "subtitle_text", "counter",
    "row", "row_text", "row_text_selected", "break_text",
    "footer", "footer_text", "description", "description_text",
    "slider_track", "slider_fill", "toggle_on", "toggle_off", "toast", "toast_text",
    "scroller", "chevron", "tooltip"
};
// Human-readable labels for the in-game slot picker. The ini keys above stay
// stable so existing deadops.ini files keep working.
inline const char* const kColorLabels[kColorCount] = {
    "header bar", "header text", "subtitle bar", "subtitle text", "counter",
    "row background", "row text", "selected row text", "break text",
    "footer background", "footer text", "description background", "description text",
    "slider track", "slider fill", "toggle on", "toggle off", "toast background", "toast text",
    "selection highlight", "chevrons", "tooltip"
};
inline color unpackColor(uint32_t v) {
    return color((u8)(v & 0xFF), (u8)((v >> 8) & 0xFF),
                 (u8)((v >> 16) & 0xFF), (u8)((v >> 24) & 0xFF));
}
inline uint32_t packColor(const color& c) {
    return (uint32_t)c.a << 24 | (uint32_t)c.b << 16 | (uint32_t)c.g << 8 | (uint32_t)c.r;
}

// Factory palette. Anything loaded from deadops.ini that differs from this
// table is treated as a user-owned colour, so the accent ramp cannot clobber it.
inline const uint32_t kColorDefaults[kColorCount] = {
    IM_COL32(0,186,255,255), IM_COL32(255,255,255,255),
    IM_COL32(0,0,0,220),    IM_COL32(255,255,255,255), IM_COL32(255,255,255,255),
    IM_COL32(0,0,0,180),    IM_COL32(255,255,255,255), IM_COL32(10,10,10,255),
    IM_COL32(255,255,255,255),
    IM_COL32(0,0,0,220),    IM_COL32(255,255,255,255),
    IM_COL32(0,0,0,220),    IM_COL32(255,255,255,255),
    IM_COL32(4,32,57,255),  IM_COL32(57,116,200,255),
    IM_COL32(130,214,157,255), IM_COL32(200,25,80,255),
    IM_COL32(10,13,18,255), IM_COL32(236,240,248,255),
    IM_COL32(255,255,255,255), IM_COL32(0,186,255,255), IM_COL32(236,240,248,255)
};

// Single source of truth for GUI styling. Populated from deadops.ini [gui]
// by overlay.cpp; no GUI element may keep its own hard-coded values.
struct GuiStyle {
    float headerSize{0.045f}, subtitleSize{0.040f}, optionSize{0.035f};
    float footerSize{0.040f}, descriptionSize{0.033f}, descriptionHeight{0.015f};
    float posX{0.14f}, posY{0.02f}, width{0.24f};
    float padding{2.1f}, scrollSpeed{12.0f}, cornerRadius{6.0f};
    float fontBody{0.34f}, fontTitle{0.50f}, fontBreak{0.35f}, fontDescription{0.30f};
    float faceBody{0}, faceTitle{0}, faceBreak{0}, faceDescription{0};
    // Packed IM_COL32 (AABBGGRR) values, one per ColorRole.
    uint32_t palette[kColorCount];
    GuiStyle() { std::memcpy(palette, kColorDefaults, sizeof(palette)); }
    char arrow[64]{"arrow"};
    char toggle[64]{"toggle"};
    char updown[64]{"updown"};
};
inline GuiStyle g_guiStyle;
inline bool g_colorEdited[kColorCount] = {}; // user-owned slots survive accent ramps
inline int64_t g_colorSlot = 0; // active palette slot in the COLORS editor
inline color paletteColor(ColorRole r) {
    return unpackColor(g_guiStyle.palette[(int)r]);
}
inline void setPaletteColor(ColorRole r, const color& c) {
    g_guiStyle.palette[(int)r] = packColor(c);
    g_colorEdited[(int)r] = true;
}
inline color clampEditColor(int r, int g, int b, int a) {
    auto q = [](int v) -> u8 { return (u8)std::clamp(v, 0, 255); };
    return color(q(r), q(g), q(b), q(a));
}


// Live theme colors, mirrored from overlay.cpp so the GUI layer has no
// colour constants of its own.
inline color g_uiAccent{0, 186, 255};
inline color g_uiAccentD{0, 140, 200};
inline color g_uiPanel{0, 0, 0, 180};
inline color g_uiPanelDark{0, 0, 0, 220};
inline color g_uiText{255, 255, 255};
inline color g_uiTextSelected{10, 10, 10};
inline color g_uiToggleOn{130, 214, 157};
inline color g_uiToggleOff{200, 25, 80};
inline color g_uiSlider{57, 116, 200};
inline color g_uiSliderBg{4, 32, 57};
// Set from overlay::applyFontSelection(); multiplied into every explicit
// AddText size because ImGui's FontScaleMain does not affect sized AddText.
inline float g_fontScale = 1.0f;
inline float g_uiOpacity = 1.0f;
inline float g_repeatInitial = 0.25f;
inline float g_repeatInterval = 0.05f;
inline std::function<bool(float&, float, float)> g_numberEditHook;
inline float g_base = 0.0f;

// ---- Drawing primitives --------------------------------------------------
inline ImFont* fontAt(int id) {
    if (id <= 0) return overlay::fontAt(0);
    if (id == 1) return overlay::fontAt(1);
    return overlay::fontAt(id - 1);
}

inline float textWidth(ImFont* font, float size, const char* text) {
    if (!text) return 0.0f;
    if (font) return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
    return std::strlen(text) * size * 0.55f;
}

inline void rectangle(const ImVec2& pos, const ImVec2& size, color c, float rounding = 0.0f) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!dl) return;
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), c.pack(), rounding);
}

inline void text(ImFont* font, float size, const std::string& value, ImVec2 pos,
                 color c, eJustify justify = eJustify::Left, float wrap = -1.0f) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!dl || value.empty()) return;
    size *= g_fontScale;
    const bool rich = value.find('{') != std::string::npos;
    const std::string plain = rich ? plainRich(value) : value;
    const float w = textWidth(font, size, plain.c_str());
    if (justify == eJustify::Center) pos.x -= w * 0.5f;
    else if (justify == eJustify::Right) pos.x -= w;
    const auto drawSegments = [&](const ImVec2& start) {
        ImVec2 at = start;
        for (const auto& seg : parseRich(value)) {
            if (seg.text.empty()) continue;
            dl->AddText(font, size, at, seg.hasColor ? seg.col.pack() : c.pack(), seg.text.c_str(), nullptr);
            at.x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, seg.text.c_str()).x;
        }
    };
    if (wrap > 0.0f) {
        if (rich) drawSegments(pos);
        else dl->AddText(font, size, pos, c.pack(), value.c_str(), nullptr, wrap);
    } else {
        dl->PushClipRect(ImVec2(0.0f, 0.0f), ImGui::GetIO().DisplaySize, true);
        if (rich) drawSegments(pos);
        else dl->AddText(font, size, pos, c.pack(), value.c_str(), nullptr);
        dl->PopClipRect();
    }
}

// ---- Option model --------------------------------------------------------
class abstractOption {
public:
    abstractOption(std::string name, std::string description)
        : m_name(std::move(name)), m_description(std::move(description)) {}
    virtual ~abstractOption() = default;
    virtual void draw(bool selected) { (void)selected; }
    virtual void action(eActionType type) { (void)type; }
    virtual std::string valueText() const { return {}; }
    virtual bool* toggleValuePtr() { return nullptr; }
    virtual eOptionTypes type() const { return eOptionTypes::Base; }
    const std::string& name() const { return m_name; }
    const std::string& description() const { return m_description; }

protected:
    std::string m_name;
    std::string m_description;
};

class baseOption : public abstractOption {
public:
    baseOption(std::string name, std::string description, std::function<void()> action = {})
        : abstractOption(std::move(name), std::move(description)), m_action(std::move(action)) {}

    void action(eActionType type) override {
        if (type == eActionType::Enter && m_action) m_action();
    }

    void invoke() const { if (m_action) m_action(); }

protected:
    std::function<void()> m_action;
};

class submenu;

class submenu {
public:
    static constexpr std::size_t maxVisibleOptions = 13;
    std::size_t visibleRows() const {
        const ImVec2 d = ImGui::GetIO().DisplaySize;
        const auto& s = g_guiStyle;
        const float row = d.y * s.optionSize;
        if (row <= 0.0f) return maxVisibleOptions;
        const float used = d.y * (s.posY + s.headerSize + s.subtitleSize +
                                 s.footerSize + s.descriptionHeight + 0.02f);
        return std::clamp<std::size_t>(
            static_cast<std::size_t>((d.y - used) / row), 1u, maxVisibleOptions);
    }

    explicit submenu(std::string name, std::function<void(submenu&)> builder = {})
        : m_name(std::move(name)), m_builder(std::move(builder)) {}

    template <class T, class... Args>
    void add(Args&&... args) {
        m_options.push_back(std::make_shared<T>(std::forward<Args>(args)...));
    }

    void once() {
        if (!m_built && m_builder) {
            m_builder(*this);
            m_built = true;
            skipBreak();
        }
    }

    // Section breaks are not selectable; never leave the cursor parked on one.
    void skipBreak() {
        if (m_options.empty()) return;
        if (m_options[m_current]->type() != eOptionTypes::Break) return;
        for (std::size_t i = 1; i < m_options.size(); ++i) {
            const std::size_t k = (m_current + i) % m_options.size();
            if (m_options[k]->type() != eOptionTypes::Break) { m_current = k; return; }
        }
        m_current = 0;
    }

    void handle(const std::string& noOptions) {
        once();
        if (m_options.empty()) {
            const ImVec2 display = ImGui::GetIO().DisplaySize;
            const float scale = std::clamp(display.y / 1080.0f, 0.65f, 2.0f);
            text(fontAt(0), 16.0f * scale, noOptions,
                 ImVec2(display.x * g_guiStyle.posX, g_base), paletteColor(ColorRole::RowText));
            g_base += display.y * g_guiStyle.optionSize;
            return;
        }
        adjustScrollPosition();
        const std::size_t end = std::min(m_options.size(), m_scrollPosition + visibleRows());
        for (std::size_t i = m_scrollPosition; i < end; ++i) {
            m_options[i]->draw(i == m_current);
        }
        m_current = std::clamp(m_current, static_cast<std::size_t>(0), m_options.size() - 1);
        skipBreak();
    }

    void action(eActionType type) {
        once();
        if (m_options.empty()) return;
        if (type == eActionType::Up || type == eActionType::Down) {
            std::size_t offset = 1;
            if (type == eActionType::Up) {
                while (offset < m_options.size() &&
                       m_options[(m_current - offset + m_options.size()) % m_options.size()]->type()
                           == eOptionTypes::Break) ++offset;
                m_current = (m_current - offset + m_options.size()) % m_options.size();
            } else {
                while (offset < m_options.size() &&
                       m_options[(m_current + offset) % m_options.size()]->type()
                           == eOptionTypes::Break) ++offset;
                m_current = (m_current + offset) % m_options.size();
            }
        }
        adjustScrollPosition();
        auto opt = m_options[m_current];
        opt->action(type);
    }

    void reset() {
        m_options.clear();
        m_current = 0;
        m_scrollPosition = 0;
        m_built = false;
    }
    const std::string& name() const { return m_name; }
    void setName(const std::string& name) { m_name = name; }
    std::size_t current() const { return m_current; }
    std::size_t scrollPosition() const { return m_scrollPosition; }
    const std::vector<std::shared_ptr<abstractOption>>& options() const { return m_options; }
    void setCurrent(std::size_t index) {
        if (m_options.empty()) { m_current = 0; return; }
        m_current = std::clamp(index, static_cast<std::size_t>(0), m_options.size() - 1);
        skipBreak();
        adjustScrollPosition();
    }
    std::size_t count() const { return m_options.size(); }
    std::size_t selectableCount() const {
        std::size_t n = 0;
        for (const auto& o : m_options) if (o->type() != eOptionTypes::Break) ++n;
        return n;
    }
    std::size_t selectableIndex() const {
        if (m_current >= m_options.size()) return 0;
        std::size_t n = 1;
        for (std::size_t i = 0; i < m_current; ++i)
            if (m_options[i]->type() != eOptionTypes::Break) ++n;
        return n;
    }
    abstractOption* currentOption() {
        if (m_options.empty()) return nullptr;
        return m_options[std::clamp(m_current, static_cast<std::size_t>(0), m_options.size() - 1)].get();
    }

private:
    void adjustScrollPosition() {
        if (m_options.size() <= visibleRows()) { m_scrollPosition = 0; return; }
        if (m_current < m_scrollPosition + 2) {
            m_scrollPosition = (m_current > 1) ? m_current - 2 : 0;
        } else if (m_current >= m_scrollPosition + visibleRows() - 3) {
            m_scrollPosition = std::min(m_current + 3 - visibleRows(),
                                        m_options.size() - visibleRows());
        }
    }

    std::string m_name;
    std::function<void(submenu&)> m_builder;
    std::vector<std::shared_ptr<abstractOption>> m_options;
    std::size_t m_current = 0;
    std::size_t m_scrollPosition = 0;
    bool m_built = false;
};

// ---- Framework state -----------------------------------------------------
// All of the state below is owned by the render thread. The pad and init
// threads never touch it directly; they post an open/close request here and
// draw() applies it under g_uiStateLock.
// 0 = none, 1 = open, 2 = close.
inline std::atomic<int> g_openRequest{0};
inline std::once_flag g_initOnce;
inline void ensureInitialized() { std::call_once(g_initOnce, [] { initialize(); }); }

inline bool g_open = false;
inline bool g_preserveStack = false; // keep submenu position across a close/reopen
inline bool g_pushMenu = false;
inline submenu g_menu{"Home"};
inline std::stack<submenu> g_menus;

inline submenu& currentMenu() { return g_menus.top(); }
inline bool stackValid() { return !g_menus.empty(); }

inline void pushMenu(submenu* menu) {
    if (!menu) return;
    g_menu = *menu;
    g_pushMenu = true;
}

inline void popMenu() {
    if (!stackValid()) return;
    // Aera refuses to pop the Home menu; closing is a separate action.
    if (g_menus.size() <= 1 || currentMenu().name() == "Home") {
        g_open = false;
        g_openRequest.store(2, std::memory_order_release);
        if (g_closeCallback) g_closeCallback();
        return;
    }
    g_menus.pop();
}

inline void resetState() {
    while (!g_menus.empty()) g_menus.pop();
    g_menu = submenu{"Home"};
    g_pushMenu = true;
    g_open = false;
    g_base = 0.0f;
}

inline void consumeInput();
inline std::atomic<bool> g_pending[6];
inline std::atomic<bool> g_held[4];

// Shared per-frame state/input tick for both the native and Aera layouts.
inline void tickUIState(bool processInput = true) {
    // Apply open/close requests here, on the render thread. Doing this in
    // setOpen() from the pad hook raced push/pop on g_menus and g_open.
    const int req = g_openRequest.exchange(0, std::memory_order_acq_rel);
    if (req != 0) ensureInitialized();
    if (req == 1) {
        if (!g_open) {
            // Reopening after a keybind close returns to the same submenu and
            // cursor instead of rebuilding from the root.
            if (!(g_preserveStack && stackValid())) rebuild();
            g_preserveStack = false;
            g_open = true;
        }
    } else if (req == 2) {
        g_open = false;
        g_preserveStack = stackValid();
        g_pushMenu = false;
        for (auto& p : g_pending) p.store(false);
        // Keep the stack intact; reopen restores where the user left off.
    }
    if (!g_open || !stackValid()) return;
    if (g_pushMenu) { g_menus.push(g_menu); g_pushMenu = false; }
    if (g_rebuildPending) { g_rebuildPending = false; rebuild(); }
    if (!g_open || !stackValid()) return;
    if (processInput) consumeInput();
    if (g_rebuildPending) { g_rebuildPending = false; rebuild(); }
}

// ---- Toasts ---------------------------------------------------------------
// Short-lived corner notifications. Producers (pad hook, config writers,
// render thread) push into a mutex-guarded queue; the render thread drains and
// draws them in drawToasts(). GTA-style: colour bar, slide-in, hold, fade-out.
struct toastItem {
    std::string text;
    color bar;
    float born;
    float duration;
};

inline std::mutex g_toastMutex;
inline std::vector<toastItem> g_toasts;
// Live menu panel bounds in pixels, published by the Aera renderer so toasts
// can pick a corner that does not sit under the menu.
inline ImFont* g_activeFont = nullptr;
inline bool g_menuVisible = false;
inline float g_menuLeftPx = 0.0f, g_menuRightPx = 0.0f;
inline float g_menuTopPx = 0.0f, g_menuBottomPx = 0.0f;

inline color withAlpha(color c, float a) {
    return color(c.r, c.g, c.b, (u8)(std::clamp(a, 0.0f, 1.0f) * (float)c.a));
}

// Legacy aliases kept for compatibility with any external callers.
inline constexpr color kToastInfo{64, 180, 255};
inline constexpr color kToastGood{96, 224, 148};
inline constexpr color kToastBad{255, 96, 96};

inline color toastInfo() { return unpackColor(g_guiStyle.palette[(int)ColorRole::Header]); }
inline color toastGood() { return unpackColor(g_guiStyle.palette[(int)ColorRole::ToggleOn]); }
inline color toastBad() { return unpackColor(g_guiStyle.palette[(int)ColorRole::ToggleOff]); }

inline void toast(std::string text, color bar = toastInfo(), float duration = 2.8f) {
    if (text.empty()) return;
    std::lock_guard<std::mutex> lock(g_toastMutex);
    if (g_toasts.size() >= 5) g_toasts.erase(g_toasts.begin());
    g_toasts.push_back({std::move(text), bar, (float)ImGui::GetTime(), duration});
}

// Called once per frame from the overlay render callback, outside the menu
// window so notifications survive closing the menu.
inline void drawToasts() {
    std::lock_guard<std::mutex> lock(g_toastMutex);
    if (g_toasts.empty()) return;
    const float now = (float)ImGui::GetTime();
    for (auto it = g_toasts.begin(); it != g_toasts.end(); ) {
        if (now - it->born >= it->duration) it = g_toasts.erase(it);
        else ++it;
    }
    if (g_toasts.empty()) return;

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float scale = std::clamp(disp.y / 1080.0f, 0.65f, 2.0f);
    const float row = disp.y * 0.050f;
    const float margin = 16.0f * scale;
    const float font = 18.0f * scale;
    ImFont* toastFont = g_activeFont ? g_activeFont : fontAt(0);
    const float gap = 8.0f * scale;
    const float barW = 4.0f * scale;

    // Pick a corner clear of the menu panel. Order: top-right, top-left,
    // bottom-right, bottom-left. Each toast stack is measured first.
    const float stackH = (float)g_toasts.size() * (row + gap);
    struct Corner { bool right, bottom; };
    static const Corner kCorners[] = {
        {true,false}, {false,false}, {true,true}, {false,true}
    };
    auto overlaps = [&](float x, float y, float w, float h) {
        if (!g_menuVisible) return false;
        const float pad = 6.0f * scale;
        return !(x + w + pad < g_menuLeftPx || x - pad > g_menuRightPx ||
                 y + h + pad < g_menuTopPx || y - pad > g_menuBottomPx);
    };
    bool anchorRight = true;
    float baseY = disp.y * 0.055f;
    for (const Corner& c : kCorners) {
        const float cx = c.right ? disp.x - margin - 160.0f * scale : margin;
        const float cy = c.bottom ? disp.y - margin - stackH : disp.y * 0.055f;
        if (!overlaps(cx, cy, 160.0f * scale, stackH)) {
            anchorRight = c.right; baseY = cy; break;
        }
    }
    float y = baseY;
    for (const auto& item : g_toasts) {
        const float age = now - item.born;
        const float inT = std::clamp(age / 0.18f, 0.0f, 1.0f);
        const float outT = std::clamp((item.duration - age) / 0.35f, 0.0f, 1.0f);
        const float ease = ease_smooth(inT);
        const float w = textWidth(toastFont, font * g_fontScale, item.text.c_str()) + 34.0f * scale;
        const float offscreen = anchorRight ? disp.x + 24.0f * scale
                                            : -w - 24.0f * scale;
        const float restingX = anchorRight ? disp.x - margin - w : margin;
        const float x = offscreen + (restingX - offscreen) * ease;
        const float ty = y + (1.0f - ease) * 12.0f * scale;

        rectangle(ImVec2(x, ty), ImVec2(w, row), withAlpha(unpackColor(g_guiStyle.palette[(int)ColorRole::ToastBg]), 0.92f * outT), 6.0f * scale);
        rectangle(ImVec2(x, ty), ImVec2(barW, row), withAlpha(item.bar, outT), 3.0f * scale);
        text(toastFont, font, item.text,
             ImVec2(x + 14.0f * scale, ty + (row - font) * 0.5f),
             withAlpha(unpackColor(g_guiStyle.palette[(int)ColorRole::ToastText]), outT));
        y += row + gap;
    }
}

// ---- Input ---------------------------------------------------------------

inline void queueInput(bool up, bool down, bool left, bool right,
                       bool select, bool back,
                       bool heldUp, bool heldDown, bool heldLeft, bool heldRight) {
    if (up) g_pending[0].store(true);
    if (down) g_pending[1].store(true);
    if (left) g_pending[2].store(true);
    if (right) g_pending[3].store(true);
    if (select) g_pending[4].store(true);
    if (back) g_pending[5].store(true);
    g_held[0].store(heldUp);
    g_held[1].store(heldDown);
    g_held[2].store(heldLeft);
    g_held[3].store(heldRight);
}

inline void consumeInput() {
    if (!g_open || !stackValid()) return;
    bool up = g_pending[0].exchange(false);
    bool down = g_pending[1].exchange(false);
    bool left = g_pending[2].exchange(false);
    bool right = g_pending[3].exchange(false);
    bool select = g_pending[4].exchange(false);
    bool back = g_pending[5].exchange(false);

    auto emitNav = [&](eActionType type) { currentMenu().action(type); };

    // Vertical navigation: one step per frame, UP wins if both arrive.
    if (up) emitNav(eActionType::Up);
    else if (down) emitNav(eActionType::Down);

    // Horizontal adjust is its OWN branch. A single vertical edge must never
    // be able to swallow LEFT/RIGHT -- the GTA bases dispatch these separately.
    if (left) emitNav(eActionType::Left);
    else if (right) emitNav(eActionType::Right);

    if (select) emitNav(eActionType::Enter);
    else if (back) popMenu();

    // Per-direction held repeat, one timer per axis, so holding LEFT keeps
    // adjusting LEFT even while an unrelated direction is still latched.
    static float repeatWait[4] = { g_repeatInitial, g_repeatInitial, g_repeatInitial, g_repeatInitial };
    const float dt = ImGui::GetIO().DeltaTime;
    for (int dir = 0; dir < 4; ++dir) {
        if (!g_held[dir].load()) { repeatWait[dir] = g_repeatInitial; continue; }
        repeatWait[dir] -= dt;
        if (repeatWait[dir] > 0.0f) continue;
        repeatWait[dir] = g_repeatInterval;
        emitNav(static_cast<eActionType>(static_cast<int>(eActionType::Up) + dir));
    }
}

} // namespace deadops_ui
