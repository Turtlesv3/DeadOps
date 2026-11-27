#pragma once

// 1:1 compatibility layer for Aera's ImGui GUI framework.
//
// Aera works in NDC (0..1) with centre-based rectangles and game-owned
// sprites/sounds. DeadOps works in pixels with top-left rectangles. The
// drawing:: shim below converts Aera coordinates into the DeadOps pixel space
// and routes textures/audio through replaceable hooks, so the ported classes
// keep Aera's behaviour without depending on GTA V natives.
//
// This is the only GUI draw path; the old native window was removed.

#include "menu.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <limits>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace deadops_ui {
namespace aera {

namespace math {
template <typename T>
inline bool are_numbers_equal(T a, T b) {
    return std::abs(a - b) <= std::numeric_limits<T>::epsilon();
}
inline bool are_floats_equal(float a, float b) {
    return std::fabs(a - b) <= std::numeric_limits<float>::epsilon();
}
inline std::string to_fixed(double n, int amount) {
    const double p = std::pow(10.0, amount);
    const double v = std::round(n * p) / p;
    std::ostringstream os;
    os << std::fixed << std::setprecision(amount) << v;
    return os.str();
}
inline std::string remove_zeros(std::string s) {
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}
} // namespace math

// ---- data.h

// Aera's lerping_float, verbatim algorithm: a constant-step lerp (no frame
// delta), with a double speed division preserved from the original source.
class lerping_float {
public:
    float m_target{}, m_current{}, m_speed{1.0f};
    lerping_float() = default;
    lerping_float(float startCurrent, float speed)
        : m_current(startCurrent), m_target(startCurrent), m_speed(speed / 10.0f) {}
    lerping_float& set_target(float v) { m_target = v; return *this; }
    lerping_float& set_current(float v) { m_current = v; return *this; }
    lerping_float& update(float speed = 0.0f) {
        if (speed != 0.0f) {
            m_speed = speed;
            if (!deadops_ui::are_floats_equal(m_speed, speed / 10.0f)) m_speed /= 10.0f;
        }
        if (std::abs(m_current - m_target) > 0.0005f)
            m_current = m_current * (1.0f - m_speed) + m_target * m_speed;
        else m_current = m_target;
        return *this;
    }
    float get_current() const { return m_current; }
};

struct soundData {
    bool m_active{};
    std::string m_id;
    std::string m_set{"HUD_FRONTEND_DEFAULT_SOUNDSET"};
};

// Aera's eight named UI sounds (interface.h:168-175).
inline soundData g_openSound{true, "SELECT"};
inline soundData g_close{true, "BACK"};
inline soundData g_left{true, "NAV_LEFT_RIGHT"};
inline soundData g_right{true, "NAV_LEFT_RIGHT"};
inline soundData g_up{true, "NAV_UP_DOWN"};
inline soundData g_down{true, "NAV_UP_DOWN"};

// Replaceable audio sink. Default is a no-op until an ORBIS backend is bound.
inline void (*g_soundSink)(const soundData&) = nullptr;

// --------------------------------------------------------------- drawing

using Font = ImFont*;
using ShaderResource = ImTextureID;

// Texture lookup hook: sprite -> ImTextureID. Null means "no texture".
inline ShaderResource (*g_textureLookup)(const sprite&) = nullptr;
// Returns the native size of a sprite, or (0,0) when unavailable.
inline ImVec2 (*g_textureSize)(const sprite&) = nullptr;

namespace drawing {

// ImGui 1.92 removed ImFont::FontSize; fonts are preloaded at 13px.
inline constexpr float kFontBase = 13.0f;
// Aera's 0.34f body size assumes a ~40px font metric; our faces are 13px.
inline constexpr float kFontNorm = 3.60f;

// Aera works entirely in NDC (0..1); ImGui works in pixels. convert() maps
// between them. is_dc=true means "already pixels" -> NDC.
inline ImVec2 display() { return ImGui::GetIO().DisplaySize; }

inline ImVec2 convert_coord_types(const ImVec2& pos, bool is_dc = false) {
    const ImVec2 r = display();
    if (is_dc) return ImVec2(pos.x / r.x, pos.y / r.y);
    return ImVec2(pos.x * r.x, pos.y * r.y);
}

inline ImVec2 get_text_size(Font font, float size, const std::string& text, float wrap = -1.0f) {
    if (!font) font = ImGui::GetIO().FontDefault;
    const float px = kFontBase * size * kFontNorm * deadops_ui::g_fontScale;
    const float scaled_wrap = wrap * display().x;
    ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, scaled_wrap, text.c_str());
    ts.x = std::floor(ts.x + 0.99999999999f);
    return convert_coord_types(ts, true); // NDC
}

inline float get_text_height(Font font, float size, float wrap);
inline int get_line_count(const std::string& text, Font font, float size, float wrap) {
    if (text.empty()) return 0;
    return std::max(1, (int)(get_text_size(font, size, text, wrap).y /
                             get_text_height(font, size, wrap)));
}

inline float get_text_height(Font font, float size, float wrap = -1.0f) {
    return get_text_size(font, size, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", wrap).y;
}

inline Font get_font(int id) {
    if (id <= 0) return ImGui::GetIO().FontDefault;
    return deadops_ui::fontAt(id);
}

inline ImVec2 get_sprite_scale(float size) {
    const ImVec2 r = display();
    return ImVec2((r.y / r.x) * size, size);
}

inline void rectangle(const ImVec2& centreNdc, const ImVec2& sizeNdc, color c,
                      bool background = false, float rounding = -1.0f,
                      ImDrawFlags flags = 0) {
    ImDrawList* dl = background ? ImGui::GetBackgroundDrawList()
                                : ImGui::GetForegroundDrawList();
    if (!dl) return;
    const ImVec2 p = convert_coord_types(centreNdc);
    const ImVec2 s = convert_coord_types(sizeNdc);
    const ImVec2 f(p.x - s.x * 0.5f, p.y - s.y * 0.5f);
    const float radius = rounding < 0.0f ? deadops_ui::g_guiStyle.cornerRadius : rounding;
    dl->AddRectFilled(f, ImVec2(f.x + s.x, f.y + s.y), c.pack(), radius, flags);
}

inline void text(Font font, const std::string& value, ImVec2 pos, float size,
                 color c, eJustify justify, float padding = 2.1f, float wrap = -1.0f) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (!dl || value.empty()) return;
    if (!font) font = ImGui::GetIO().FontDefault;
    const bool rich = value.find('{') != std::string::npos;
    const std::string plain = rich ? deadops_ui::plainRich(value) : value;
    switch (justify) {
        case eJustify::Left:
            pos.x = pos.x - wrap / padding;
            break;
        case eJustify::Right: {
            const ImVec2 ts = get_text_size(font, size, plain, wrap);
            pos.x = (pos.x + wrap / padding) - ts.x;
            break;
        }
        case eJustify::Center: {
            const ImVec2 ts = get_text_size(font, size, plain, wrap);
            pos.x -= ts.x * 0.5f;
            break;
        }
    }
    const float px = kFontBase * size * kFontNorm * deadops_ui::g_fontScale;
    ImVec2 p = convert_coord_types(pos);
    if (!rich) {
        dl->AddText(font, px, p, c.pack(), value.c_str(), nullptr, wrap * display().x);
        return;
    }
    for (const auto& seg : deadops_ui::parseRich(value)) {
        if (seg.text.empty()) continue;
        std::string line;
        for (char ch : seg.text) {
            if (ch == '\n') {
                dl->AddText(font, px, p, seg.hasColor ? seg.col.pack() : c.pack(),
                            line.c_str(), nullptr, wrap * display().x);
                p.x = convert_coord_types(pos).x;
                p.y += px / display().y;
                line.clear();
            } else line.push_back(ch);
        }
        if (!line.empty()) {
            dl->AddText(font, px, p, seg.hasColor ? seg.col.pack() : c.pack(),
                        line.c_str(), nullptr, wrap * display().x);
            p.x += font->CalcTextSizeA(px, FLT_MAX, 0.0f, line.c_str()).x / display().x;
        }
    }
}

namespace helpers {
inline void rotate_start(ImDrawList* dl);
inline void rotate_end(ImDrawList* dl, float radians);
} // namespace helpers

inline void rotated_image(ShaderResource resource, const ImVec2& p0, const ImVec2& p1,
                          color c, float angle) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (!dl || resource == 0) return;
    if (angle) helpers::rotate_start(dl);
    dl->AddImage(resource, p0, p1, ImVec2(0, 0), ImVec2(1, 1), c.pack());
    if (angle) helpers::rotate_end(dl, angle * (3.14159265358979323846f / 180.0f));
}

inline void image(ShaderResource resource, const ImVec2& centreNdc,
                  const ImVec2& sizeNdc, const color& c, float rotation = 0.0f) {
    const ImVec2 p = convert_coord_types(centreNdc);
    const ImVec2 s = convert_coord_types(sizeNdc);
    const ImVec2 f(p.x - s.x * 0.5f, p.y - s.y * 0.5f);
    rotated_image(resource, f, ImVec2(f.x + s.x, f.y + s.y), c, rotation);
}

inline void image(const sprite& sp, const ImVec2& pos, const ImVec2& size, const color& c) {
    if (!g_textureLookup) return;
    ImVec2 scaled = size;
    if (g_textureSize) {
        const ImVec2 native = g_textureSize(sp);
        if (native.x > 0.0f && native.y > 0.0f) {
            const ImVec2 ndc = convert_coord_types(native, true);
            scaled = ImVec2(ndc.x * size.x, ndc.y * size.y);
        }
    }
    image(g_textureLookup(sp), pos, scaled, c, sp.rotation);
}

namespace helpers {
inline int g_index{};
inline void rotate_start(ImDrawList* dl) { g_index = dl ? dl->VtxBuffer.Size : 0; }
inline ImVec2 rotation_center(ImDrawList* dl) {
    if (!dl || g_index >= dl->VtxBuffer.Size) return ImVec2(0.0f, 0.0f);
    ImVec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
    for (int i = g_index; i < dl->VtxBuffer.Size; ++i) {
        const ImVec2& p = dl->VtxBuffer[i].pos;
        lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
        hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
    }
    return ImVec2((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
}
inline void rotate_end(ImDrawList* dl, float radians) {
    if (!dl || g_index >= dl->VtxBuffer.Size) return;
    const ImVec2 c = rotation_center(dl);
    const float sn = std::sin(radians), cs = std::cos(radians);
    for (int i = g_index; i < dl->VtxBuffer.Size; ++i) {
        ImVec2& p = dl->VtxBuffer[i].pos;
        const ImVec2 d(p.x - c.x, p.y - c.y);
        p = ImVec2(c.x + d.x * cs - d.y * sn, c.y + d.x * sn + d.y * cs);
    }
}
} // namespace helpers

namespace sounds {
inline void queue(const soundData& sound) {
    if (sound.m_active && g_soundSink) g_soundSink(sound);
}
} // namespace sounds

} // namespace drawing

// -------------------------------------------------------- element classes
inline float g_width = 0.24f;
inline ImVec2 g_pos{0.14f, 0.02f};

class tooltip {
public:
    tooltip(std::string text, Font font, float size, color col, eJustify justify, bool enabled = true)
        : m_text(std::move(text)), m_font(font), m_size(size), m_color(col),
          m_justify(justify), m_enabled(enabled) {}
    void draw() const {
        if (!m_enabled) return;
        drawing::text(m_font, m_text, ImVec2(0.5f, 0.09f), m_size, m_color, m_justify, 2.1f, -1.0f);
        drawing::text(m_font, "L1 + TRIANGLE to open", ImVec2(0.5f, 0.12f),
                      m_size, m_color, m_justify, 2.1f, -1.0f);
    }
    std::string m_text; Font m_font; float m_size; color m_color; eJustify m_justify; bool m_enabled;
};

class header {
public:
    header(std::string text, float size, color col, Font font, float textSize,
           color textColor, eJustify justify, bool enabled = true)
        : m_text(std::move(text)), m_size(size), m_color(col), m_font(font),
          m_textSize(textSize), m_textColor(textColor), m_justify(justify), m_enabled(enabled) {}
    void draw() {
        if (!m_enabled) return;
        drawing::rectangle(ImVec2(g_pos.x, g_base + m_size * 0.5f),
                           ImVec2(g_width, m_size), m_color);
        const float ty = g_base + m_size * 0.5f - drawing::get_text_height(m_font, m_textSize) * 0.5f;
        drawing::text(m_font, m_text, ImVec2(g_pos.x, ty), m_textSize,
                      m_textColor, m_justify, 2.1f, g_width);
        g_base += m_size;
    }
    std::string m_text; float m_size; color m_color; Font m_font; float m_textSize;
    color m_textColor; eJustify m_justify; bool m_enabled;
};

class subtitle {
public:
    subtitle(std::string text, float size, float padding, color col, Font font, float textSize,
             color textColor, eJustify justify, Font optionFont, float optionTextSize,
             color optionTextColor, eJustify optionJustify, bool enabled = true)
        : m_text(std::move(text)), m_size(size), m_padding(padding), m_color(col),
          m_font(font), m_textSize(textSize), m_textColor(textColor), m_justify(justify),
          m_optionFont(optionFont), m_optionTextSize(optionTextSize),
          m_optionTextColor(optionTextColor), m_optionJustify(optionJustify), m_enabled(enabled) {}
    void draw() {
        if (!m_enabled) return;
        const submenu& m = currentMenu();
        int selected = (int)m.selectableIndex();
        int total = (int)m.selectableCount();
        char count[64];
        snprintf(count, sizeof(count), "%d / %d", selected, total);
        drawing::rectangle(ImVec2(g_pos.x, g_base + m_size * 0.5f),
                           ImVec2(g_width, m_size), m_color);
        drawing::text(m_font, deadops_ui::string_to_upper(m.name()),
                      ImVec2(g_pos.x, g_base + m_size * 0.5f -
                             drawing::get_text_height(m_font, m_textSize) * 0.5f),
                      m_textSize, m_textColor,
                      m_justify, m_padding, g_width);
        drawing::text(m_optionFont, count,
                      ImVec2(g_pos.x, g_base + m_size * 0.5f -
                             drawing::get_text_height(m_optionFont, m_optionTextSize) * 0.5f),
                      m_optionTextSize, m_optionTextColor, m_optionJustify,
                      m_padding, g_width);
        g_base += m_size;
    }
    std::string m_text; float m_size, m_padding; color m_color; Font m_font; float m_textSize;
    color m_textColor; eJustify m_justify; Font m_optionFont; float m_optionTextSize;
    color m_optionTextColor; eJustify m_optionJustify; bool m_enabled;
};

struct options {
    float m_size{}, m_padding{};
    color m_color, m_selectedColor;
    Font m_font{}; float m_textSize{}; color m_textColor, m_textSelected; eJustify m_justify{};
    float m_scrollSpeed{};
    Font m_breakFont{}; float m_breakTextSize{}; color m_breakTextColor; eJustify m_breakJustify{};
    sprite m_arrow; color m_arrowColor, m_arrowSelected; ImVec2 m_arrowSize{};
    sprite m_toggle; color m_toggleColor, m_toggleSelected; ImVec2 m_toggleSize{};
    color rect(bool s) const { return s ? m_selectedColor : m_color; }
    color text(bool s) const { return s ? m_textSelected : m_textColor; }
    color arrow(bool s) const { return s ? m_arrowSelected : m_arrowColor; }
    color toggle(bool s) const { return s ? m_toggleSelected : m_toggleColor; }
};

class footer {
public:
    footer(float size, color col, sprite sp, float spriteSize, color spriteColor, bool enabled = true)
        : m_size(size), m_color(col), m_sprite(std::move(sp)), m_spriteSize(spriteSize),
          m_spriteColor(spriteColor), m_enabled(enabled) {}
    void draw() {
        if (!m_enabled) return;
        drawing::rectangle(ImVec2(g_pos.x, g_base + m_size * 0.5f),
                           ImVec2(g_width, m_size), m_color);
        drawing::rectangle(ImVec2(g_pos.x, g_base + m_size - 0.003f),
                           ImVec2(g_width, 0.002f), m_spriteColor, false, 2.0f);
        const float fy = g_base + m_size * 0.5f -
                         drawing::get_text_height(deadops_ui::fontAt(0),
                                                  deadops_ui::g_guiStyle.fontBody) * 0.5f;
        drawing::text(deadops_ui::fontAt(0), "SELECT / BACK", ImVec2(g_pos.x, fy),
                      deadops_ui::g_guiStyle.fontBody, m_spriteColor, eJustify::Left,
                      deadops_ui::g_guiStyle.padding, g_width);
        g_base += m_size;
    }
    float m_size; color m_color; sprite m_sprite; float m_spriteSize; color m_spriteColor; bool m_enabled;
};

class description {
public:
    description(std::string text, float size, float height, float padding, color col,
                Font font, float textSize, color textColor, eJustify justify, bool enabled = true)
        : m_text(std::move(text)), m_size(size), m_height(height), m_padding(padding),
          m_color(col), m_font(font), m_textSize(textSize), m_textColor(textColor),
          m_justify(justify), m_enabled(enabled) {}
    void draw() {
        if (!m_enabled) return;
        if (abstractOption* opt = currentMenu().currentOption()) m_text = opt->description();
        if (m_text.empty()) return;
        g_base += m_height;
        const float wrap = g_width - 0.015f;
        const int lines = drawing::get_line_count(m_text, m_font, m_textSize, wrap);
        const float h = (drawing::get_text_height(m_font, m_textSize, wrap) + 0.005f) * lines +
                        (lines <= 1 ? 0.01f : 0.005f);
        drawing::rectangle(ImVec2(g_pos.x, g_base + h * 0.5f), ImVec2(g_width, h), m_color);
        const float ty = g_base + m_size * 0.5f -
                         drawing::get_text_height(m_font, m_textSize, wrap) * 0.5f;
        drawing::text(m_font, m_text, ImVec2(g_pos.x, ty), m_textSize,
                      m_textColor, m_justify, m_padding, wrap);
        g_base += h;
    }
    std::string m_text; float m_size, m_height, m_padding; color m_color; Font m_font;
    float m_textSize; color m_textColor; eJustify m_justify; bool m_enabled;
};

// Aera gui.h exact initializers (NDC sizes and fonts).
inline tooltip g_tooltip{"DEADOPS", nullptr, 0.4f,
                         color(0, 186, 255), eJustify::Center};
inline header g_header{"DEADOPS", 0.045f, color(0, 186, 255), nullptr, 1.0f,
                       color(255, 255, 255), eJustify::Center};
inline subtitle g_subtitle{"", 0.040f, 2.1f, color(0, 0, 0, 220), nullptr, 0.34f,
                           color(255, 255, 255), eJustify::Left, nullptr, 0.34f,
                           color(255, 255, 255), eJustify::Right};
inline options g_options{0.035f, 2.1f, color(0, 0, 0, 180), color(255, 255, 255),
                         nullptr, 0.34f, color(255, 255, 255), color(10, 10, 10),
                         eJustify::Left, 12.0f, nullptr, 0.35f, color(255, 255, 255),
                         eJustify::Center, sprite{}, color(255, 255, 255), color(10, 10, 10),
                         ImVec2(0.9f, 0.9f), sprite{}, color(200, 25, 80),
                         color(130, 214, 157), ImVec2(1.3f, 1.3f)};
inline footer g_footer{0.040f, color(0, 0, 0, 220), sprite{}, 1.0f, color(255, 255, 255)};
inline description g_description{"", 0.033f, 0.015f, 2.0f, color(0, 0, 0, 220),
                                 nullptr, 0.30f, color(255, 255, 255), eJustify::Left};

// Pull every GUI value from the single config-driven style. Called once per
// frame at the top of draw(); no element keeps hard-coded sizes or colours.
inline void syncStyle() {
    auto& s = deadops_ui::g_guiStyle;
    s.headerSize   = std::clamp(s.headerSize,   0.01f, 0.30f);
    s.optionSize   = std::clamp(s.optionSize,   0.01f, 0.05f);
    s.posY         = std::clamp(s.posY,         0.0f,  0.95f);
    s.posX         = std::clamp(s.posX, s.width * 0.5f, 1.0f - s.width * 0.5f);
    s.padding      = std::clamp(s.padding,      1.0f, 10.0f);
    s.scrollSpeed  = std::clamp(s.scrollSpeed,  1.0f, 60.0f);
    s.fontBody     = std::clamp(s.fontBody,     0.10f, 2.0f);
    s.width        = std::clamp(s.width,        0.10f, 0.90f);
    g_width = s.width;
    g_pos = ImVec2(s.posX, s.posY);
    auto bg = [](ColorRole role) {
        deadops_ui::color c = deadops_ui::paletteColor(role);
        c.a = (deadops_ui::u8)((float)c.a * deadops_ui::g_uiOpacity);
        return c;
    };

    g_tooltip.m_size = s.fontBody;
    g_tooltip.m_color = unpackColor(s.palette[(int)ColorRole::Tooltip]);
    g_header.m_size = s.headerSize; g_header.m_color = unpackColor(s.palette[(int)ColorRole::Header]);
    g_header.m_textSize = s.fontTitle; g_header.m_textColor = unpackColor(s.palette[(int)ColorRole::HeaderText]);
    g_subtitle.m_size = s.subtitleSize; g_subtitle.m_color = bg(ColorRole::Subtitle);
    g_subtitle.m_textSize = s.fontBody; g_subtitle.m_optionTextSize = s.fontBody;
    g_subtitle.m_padding = s.padding; g_subtitle.m_textColor = unpackColor(s.palette[(int)ColorRole::SubtitleText]);
    g_subtitle.m_optionTextColor = unpackColor(s.palette[(int)ColorRole::Counter]);

    g_options.m_size = s.optionSize; g_options.m_padding = s.padding;
    g_options.m_color = bg(ColorRole::RowBg);
    g_options.m_selectedColor = unpackColor(s.palette[(int)ColorRole::Scroller]);
    const int face = overlay::currentFontFace();
    g_options.m_font = overlay::fontAt(face);
    deadops_ui::g_activeFont = g_options.m_font;
    g_tooltip.m_font = g_options.m_font;
    g_header.m_font = g_options.m_font;
    g_subtitle.m_font = g_options.m_font;
    g_subtitle.m_optionFont = g_options.m_font;
    g_options.m_textSize = s.fontBody;
    g_options.m_textColor = unpackColor(s.palette[(int)ColorRole::RowText]);
    g_options.m_textSelected = unpackColor(s.palette[(int)ColorRole::RowTextSelected]);
    g_options.m_scrollSpeed = s.scrollSpeed;
    g_options.m_breakFont = g_options.m_font;
    g_options.m_breakTextSize = s.fontBreak;
    g_options.m_breakTextColor = unpackColor(s.palette[(int)ColorRole::BreakText]);
    g_options.m_arrowColor = unpackColor(s.palette[(int)ColorRole::RowText]);
    g_options.m_arrowSelected = unpackColor(s.palette[(int)ColorRole::RowTextSelected]);
    g_footer.m_spriteColor = unpackColor(s.palette[(int)ColorRole::FooterText]);
    g_options.m_arrow.texture = s.arrow;
    g_options.m_toggle.texture = s.toggle;

    g_footer.m_size = s.footerSize; g_footer.m_color = bg(ColorRole::FooterBg);
    g_footer.m_sprite.texture = s.updown;
    g_description.m_size = s.descriptionSize; g_description.m_height = s.descriptionHeight;
    g_description.m_padding = s.padding; g_description.m_color = bg(ColorRole::DescriptionBg);
    g_description.m_textSize = s.fontDescription; g_description.m_font = g_options.m_font; g_description.m_textColor = unpackColor(s.palette[(int)ColorRole::DescriptionText]);
}


// ---- options ---------------------------------------------------------------
inline void chevron(bool left, ImVec2 centreNdc, float sizeNdc, color c) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (!dl) return;
    const ImVec2 p = drawing::convert_coord_types(centreNdc);
    const float s = sizeNdc * drawing::display().y * 0.35f;
    const ImVec2 tip(left ? p.x - s : p.x + s, p.y);
    dl->AddLine(ImVec2(left ? p.x + s : p.x - s, p.y - s), tip, c.pack(), 1.6f);
    dl->AddLine(ImVec2(left ? p.x + s : p.x - s, p.y + s), tip, c.pack(), 1.6f);
}

inline std::vector<deadops_ui::lerping_float> g_sliderAnims;

inline void drawOptionRow(bool selected, const std::string& name) {
    drawing::rectangle(ImVec2(g_pos.x, g_base + g_options.m_size * 0.5f),
                       ImVec2(g_width, g_options.m_size), g_options.rect(selected));
    const float ty = g_base + g_options.m_size * 0.5f -
                     drawing::get_text_height(g_options.m_font, g_options.m_textSize) * 0.5f;
    drawing::text(g_options.m_font, name, ImVec2(g_pos.x, ty), g_options.m_textSize,
                  g_options.text(selected), eJustify::Left,
                  g_options.m_padding, g_width);
    g_base += g_options.m_size;
}

class aeraOption : public baseOption {
public:
    aeraOption(const std::string& name, const std::string& desc, std::function<void()> action = {})
        : baseOption(name, desc, std::move(action)) {}
    aeraOption(const std::string& name, std::function<void()> action = {})
        : aeraOption(name, {}, std::move(action)) {}
    void draw(bool selected) override { drawOptionRow(selected, m_name); }
    eOptionTypes type() const override { return eOptionTypes::Regular; }
};

class aeraBreakOption : public baseOption {
public:
    explicit aeraBreakOption(const std::string& name) : baseOption(name, {}, {}) {}
    void draw(bool selected) override {
        (void)selected;
        drawing::rectangle(ImVec2(g_pos.x, g_base + g_options.m_size * 0.5f),
                           ImVec2(g_width, g_options.m_size), g_options.m_color);
        drawing::text(g_options.m_breakFont, m_name, ImVec2(g_pos.x, g_base),
                      g_options.m_breakTextSize, g_options.m_breakTextColor,
                      g_options.m_breakJustify, g_options.m_padding, g_width);
        g_base += g_options.m_size;
    }
    eOptionTypes type() const override { return eOptionTypes::Break; }
};

inline deadops_ui::lerping_float g_toggleKnob(0.0f, 12.0f);

inline void drawToggleRow(bool selected, const std::string& name, bool value) {
    const float before = g_base;
    drawOptionRow(selected, name);
    g_base = before;
    const float side = g_options.m_size * 0.62f;
    const float cx = g_pos.x + g_width * 0.5f - g_width * 0.06f - side * 0.5f;
    const float cy = g_base + g_options.m_size * 0.5f;
    g_toggleKnob.set_target(value ? 1.0f : 0.0f)
                .update(ImGui::GetIO().DeltaTime);
    drawing::rectangle(ImVec2(cx, cy), ImVec2(side, side * 0.46f),
                       value ? unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::ToggleOn]) : unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::ToggleOff]), false, side * 0.12f);
    const float kx = cx + (g_toggleKnob.get_current() - 0.5f) * side * 0.46f;
    drawing::rectangle(ImVec2(kx, cy), ImVec2(side * 0.30f, side * 0.34f),
                       unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::RowTextSelected]), false, side * 0.08f);
    g_base = before + g_options.m_size;
}

class aeraToggleOption : public baseOption {
public:
    aeraToggleOption(const std::string& name, bool& value, std::function<void()> action = {})
        : baseOption(name, {}, std::move(action)), m_value(value) {}
    std::string valueText() const override { return m_value ? "ON" : "OFF"; }
    bool* toggleValuePtr() override { return &m_value; }
    void draw(bool selected) override {
        drawToggleRow(selected, m_name, m_value);
    }
    void action(eActionType type) override {
        if (type == eActionType::Enter) m_value = !m_value;
        baseOption::action(type);
    }
    eOptionTypes type() const override { return eOptionTypes::Toggle; }
private:
    bool& m_value;
};

template <typename T>
class aeraNumberOption : public baseOption {
public:
    std::string valueText() const override {
        return math::remove_zeros(math::to_fixed((double)m_value, 2));
    }
    aeraNumberOption(const std::string& name, const std::string& description,
                     T& value, T min, T max, T step = T(1), bool enableEdit = false,
                     bool onChange = false, std::function<void()> action = {})
        : baseOption(name, description, std::move(action)), m_value(value), m_min(min),
          m_max(max), m_step(step), m_enableEdit(enableEdit), m_onChange(onChange) {}
    aeraNumberOption(std::string name, T& value, T min, T max, T step = T(1),
                     bool enableEdit = false, bool onChange = false,
                     std::function<void()> action = {})
        : aeraNumberOption(name, {}, value, min, max, step, enableEdit, onChange,
                           std::move(action)) {}
    void draw(bool selected) override {
        const float before = g_base;
        drawOptionRow(selected, m_name);
        g_base = before;
        const std::string value = math::remove_zeros(math::to_fixed((double)m_value, 2));
        std::ostringstream str;
        str << (selected ? "< " : "") << value << (selected ? " >" : "");
        drawing::text(g_options.m_font, str.str(),
                      ImVec2(g_pos.x, g_base +
                             (g_options.m_size - drawing::get_text_height(g_options.m_font,
                                                                           g_options.m_textSize)) * 0.5f),
                      g_options.m_textSize, g_options.text(selected),
                      eJustify::Right, g_options.m_padding, g_width);
        g_base = before + g_options.m_size;
    }
    void action(eActionType type) override {
        bool run = false;
        if (type == eActionType::Left) run = decrement();
        else if (type == eActionType::Right) run = increment();
        else if (type == eActionType::Enter && m_enableEdit && deadops_ui::g_numberEditHook) {
            float v = (float)m_value;
            if (!deadops_ui::g_numberEditHook(v, (float)m_min, (float)m_max))
                v = (float)m_value + (float)m_step;
            if (!math::are_numbers_equal((T)v, m_value)) { m_value = (T)v; run = true; }
        }
        if (run && m_onChange) invoke();
        baseOption::action(type);
    }
    eOptionTypes type() const override { return eOptionTypes::Number; }
private:
    bool decrement() {
        if (math::are_numbers_equal(m_value, m_min)) { m_value = m_max; return false; }
        T next = m_value - m_step;
        if (next < m_min) next = m_min;
        m_value = next; return true;
    }
    bool increment() {
        if (math::are_numbers_equal(m_value, m_max)) { m_value = m_min; return false; }
        T next = m_value + m_step;
        if (next > m_max) next = m_max;
        m_value = next; return true;
    }
    T& m_value; T m_min, m_max, m_step; bool m_enableEdit, m_onChange;
};

template <typename T>
class aeraVectorOption : public baseOption {
public:
    std::string valueText() const override {
        if (m_value.empty()) return "(empty)";
        const std::size_t p = (std::size_t)std::clamp<int64_t>(m_pos, 0, (int64_t)m_value.size() - 1);
        return m_value[p];
    }
    aeraVectorOption(const std::string& name, const std::string& description,
                     std::vector<T> value, int64_t& pos, bool onChange = false,
                     std::function<void()> action = {})
        : baseOption(name, description, std::move(action)), m_value(std::move(value)),
          m_pos(pos), m_onChange(onChange) {}
    aeraVectorOption(std::string name, std::vector<T> value, int64_t& pos,
                     bool onChange = false, std::function<void()> action = {})
        : aeraVectorOption(name, {}, std::move(value), pos, onChange, std::move(action)) {}
    void draw(bool selected) override {
        const float before = g_base;
        drawOptionRow(selected, m_name);
        g_base = before;
        std::ostringstream str;
        if (m_value.empty()) str << "(empty)";
        else {
            const int64_t p = std::clamp<int64_t>(m_pos, 0, (int64_t)m_value.size() - 1);
            str << m_value[p] << " [ " << (p + 1) << " / " << m_value.size() << " ]";
        }
        drawing::text(g_options.m_font, str.str(),
                      ImVec2(g_pos.x + g_width, g_base +
                             (g_options.m_size - drawing::get_text_height(g_options.m_font,
                                                                           g_options.m_textSize)) * 0.5f),
                      g_options.m_textSize, g_options.text(selected),
                      eJustify::Right, g_options.m_padding, g_width);
        g_base = before + g_options.m_size;
    }
    void action(eActionType type) override {
        bool run = false;
        if (!m_value.empty()) {
            if (type == eActionType::Left) {
                run = true;
                m_pos = m_pos <= 0 ? (int64_t)m_value.size() - 1 : m_pos - 1;
            } else if (type == eActionType::Right) {
                run = true;
                m_pos = (m_pos + 1) % (int64_t)m_value.size();
            }
        }
        if (run && m_onChange) invoke();
        baseOption::action(type);
    }
    eOptionTypes type() const override { return eOptionTypes::Vector; }
private:
    std::vector<T> m_value; int64_t& m_pos; bool m_onChange;
};

// DeadOps config row implemented with the Aera drawing API, so config and
// base-style options share one coordinate space (NDC).
class aeraConfigOption : public baseOption {
public:
    std::string valueText() const override {
        char v[96] = {};
        overlay::configOptionValue(m_index, v, sizeof(v));
        return v;
    }
    aeraConfigOption(const std::string& label, int index)
        : baseOption(label, "SELECT / LEFT / RIGHT to change."), m_index(index) {}
    void draw(bool selected) override {
        const float before = g_base;
        drawing::rectangle(ImVec2(g_pos.x, g_base + g_options.m_size * 0.5f),
                           ImVec2(g_width, g_options.m_size), g_options.rect(selected));
        char value[96] = {};
        overlay::configOptionValue(m_index, value, sizeof(value));
        const float ty = g_base + g_options.m_size * 0.5f -
                         drawing::get_text_height(g_options.m_font, g_options.m_textSize) * 0.5f;
        drawing::text(g_options.m_font, m_name, ImVec2(g_pos.x, ty),
                      g_options.m_textSize, g_options.text(selected),
                      eJustify::Left, g_options.m_padding, g_width);
        const float barW = g_width * 0.30f;
        const float barX = g_pos.x + g_width * 0.5f - g_width * 0.08f - barW;
        drawing::text(g_options.m_font, value,
                      ImVec2(barX - g_width * 0.03f - g_width / g_options.m_padding, ty),
                      g_options.m_textSize, g_options.text(selected),
                      eJustify::Right, g_options.m_padding, g_width);
        overlay::ConfigSlider s{};
        if (overlay::configOptionSliderUnlocked(m_index, &s)) {
            const float barH = g_options.m_size * 0.18f;
            const float barY = g_base + (g_options.m_size - barH) * 0.5f;
            const std::size_t n = (std::size_t)overlay::configOptionCount();
            if (g_sliderAnims.size() < n)
                g_sliderAnims.assign(n, deadops_ui::lerping_float(0.0f, 11.0f));
            auto& anim = g_sliderAnims[(std::size_t)m_index];
            const float frac = anim.set_target(std::clamp((s.value - s.min) /
                (s.max - s.min), 0.0f, 1.0f)).update(ImGui::GetIO().DeltaTime).get_current();
            drawing::rectangle(ImVec2(barX + barW * 0.5f, barY + barH * 0.5f),
                               ImVec2(barW, barH), unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::SliderTrack]), 0.0f);
            if (frac > 0.001f)
                drawing::rectangle(ImVec2(barX + barW * frac * 0.5f, barY + barH * 0.5f),
                                   ImVec2(barW * frac, barH), unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::SliderFill]), 0.0f);
            if (selected) {
                const color chev = unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::Chevron]);
                chevron(true,  ImVec2(barX - g_width * 0.02f, barY + barH * 0.5f),
                        g_options.m_size * 0.5f, chev);
                chevron(false, ImVec2(barX + barW + g_width * 0.02f, barY + barH * 0.5f),
                        g_options.m_size * 0.5f, chev);
            }
        }
        g_base = before + g_options.m_size;
    }
    void action(eActionType type) override {
        if (type == eActionType::Left) overlay::configOptionAdjustUnlocked(m_index, -1);
        else if (type == eActionType::Right) overlay::configOptionAdjustUnlocked(m_index, 1);
        else if (type == eActionType::Enter && deadops_ui::g_numberEditHook) {
            overlay::ConfigSlider s{};
            if (overlay::configOptionSliderUnlocked(m_index, &s)) {
                float v = s.value;
                if (!deadops_ui::g_numberEditHook(v, s.min, s.max))
                    v = s.value + (s.max > s.min ? (s.max - s.min) / 100.0f : 1.0f);
                overlay::configOptionSetValueUnlocked(m_index, v);
            } else return;
        } else return;
        deadops_ui::g_rebuildPending = true;
    }
    eOptionTypes type() const override { return eOptionTypes::Number; }
    int index() const { return m_index; }
private:
    int m_index;
};

// Palette slot selector. Names are read live from the role table so the row
// is always populated, even after a menu rebuild.
class aeraColorSlotOption : public baseOption {
public:
    aeraColorSlotOption()
        : baseOption("COLOR SLOT", "LEFT / RIGHT to select a colour slot.") {}
    std::string valueText() const override {
        const int n = deadops_ui::kColorCount;
        const int slot = std::clamp<int>((int)deadops_ui::g_colorSlot, 0, n - 1);
        return deadops_ui::kColorLabels[slot];
    }
    void draw(bool selected) override {
        const float before = g_base;
        drawOptionRow(selected, m_name);
        g_base = before;
        const int n = deadops_ui::kColorCount;
        const int slot = std::clamp<int>((int)deadops_ui::g_colorSlot, 0, n - 1);
        char label[128];
        snprintf(label, sizeof(label), "%s [ %d / %d ]",
                 deadops_ui::kColorLabels[slot], slot + 1, n);
        const float ty = g_base + g_options.m_size * 0.5f -
                         drawing::get_text_height(g_options.m_font, g_options.m_textSize) * 0.5f;
        const float sw = g_options.m_size * 0.44f;
        const float sx = g_pos.x + g_width * 0.5f - g_width * 0.03f - sw;
        drawing::rectangle(ImVec2(sx, g_base + g_options.m_size * 0.5f),
                           ImVec2(sw, sw),
                           deadops_ui::paletteColor((deadops_ui::ColorRole)slot));
        // Right justification adds wrap/padding to the anchor; subtract it so
        // the label lands inside the panel instead of past the swatch.
        drawing::text(g_options.m_font, label,
                      ImVec2(sx - sw * 0.5f - g_width * 0.01f - g_width / g_options.m_padding, ty),
                      g_options.m_textSize, g_options.text(selected),
                      eJustify::Right, g_options.m_padding, g_width);
        g_base = before + g_options.m_size;
    }
    void action(eActionType type) override {
        const int n = deadops_ui::kColorCount;
        if (type == eActionType::Left)
            deadops_ui::g_colorSlot = deadops_ui::g_colorSlot <= 0 ? n - 1 : deadops_ui::g_colorSlot - 1;
        else if (type == eActionType::Right)
            deadops_ui::g_colorSlot = (deadops_ui::g_colorSlot + 1) % n;
    }
    eOptionTypes type() const override { return eOptionTypes::Vector; }
};

// Edits one channel of the selected palette slot in place.
class aeraColorChannelOption : public baseOption {
public:
    aeraColorChannelOption(const std::string& name, std::function<int()> role, int channel)
        : baseOption(name, "LEFT / RIGHT to adjust (8-step)."),
          m_role(std::move(role)), m_channel(channel) {}
    std::string valueText() const override {
        char v[24];
        snprintf(v, sizeof(v), "%d", channelValue());
        return v;
    }
    void draw(bool selected) override {
        const float before = g_base;
        drawOptionRow(selected, m_name);
        g_base = before;
        const int slot = m_role();
        const int current = channelValue();
        char value[24];
        snprintf(value, sizeof(value), "%d", current);
        const float ty = g_base + g_options.m_size * 0.5f -
                         drawing::get_text_height(g_options.m_font, g_options.m_textSize) * 0.5f;

        // Same slider language as the config rows, so a colour channel reads
        // as adjustable at a glance.
        const float barW = g_width * 0.26f;
        const float barX = g_pos.x + g_width * 0.5f - g_width * 0.08f - barW;
        const float barH = g_options.m_size * 0.18f;
        const float barY = g_base + (g_options.m_size - barH) * 0.5f;
        const float frac = std::clamp((float)current / 255.0f, 0.0f, 1.0f);
        static std::vector<deadops_ui::lerping_float> anims;
        const std::size_t ai = (std::size_t)slot * 4 + (std::size_t)m_channel;
        if (anims.size() < deadops_ui::kColorCount * 4u)
            anims.assign(deadops_ui::kColorCount * 4u,
                         deadops_ui::lerping_float(0.0f, 11.0f));
        auto& anim = anims[ai];
        const float fill = anim.set_target(frac).update(ImGui::GetIO().DeltaTime).get_current();
        drawing::rectangle(ImVec2(barX + barW * 0.5f, barY + barH * 0.5f),
                           ImVec2(barW, barH),
                           unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::SliderTrack]));
        if (fill > 0.001f)
            drawing::rectangle(ImVec2(barX + barW * fill * 0.5f, barY + barH * 0.5f),
                               ImVec2(barW * fill, barH),
                               unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::SliderFill]));
        if (selected) {
            const color chev = unpackColor(deadops_ui::g_guiStyle.palette[(int)ColorRole::Chevron]);
            chevron(true,  ImVec2(barX - g_width * 0.02f, barY + barH * 0.5f),
                    g_options.m_size * 0.5f, chev);
            chevron(false, ImVec2(barX + barW + g_width * 0.02f, barY + barH * 0.5f),
                    g_options.m_size * 0.5f, chev);
        }

        drawing::text(g_options.m_font, value,
                      ImVec2(barX - g_width * 0.02f, ty), g_options.m_textSize,
                      g_options.text(selected), eJustify::Right,
                      g_options.m_padding, g_width);
        const float sw = g_options.m_size * 0.44f;
        const float sx = g_pos.x + g_width * 0.5f - g_width * 0.03f - sw;
        drawing::rectangle(ImVec2(sx, g_base + g_options.m_size * 0.5f),
                           ImVec2(sw, sw),
                           deadops_ui::paletteColor((deadops_ui::ColorRole)slot));
        g_base = before + g_options.m_size;
    }
    void action(eActionType type) override {
        int next = channelValue();
        if (type == eActionType::Left) next -= 8;
        else if (type == eActionType::Right) next += 8;
        else if (type == eActionType::Enter && deadops_ui::g_numberEditHook) {
            float v = (float)next;
            if (!deadops_ui::g_numberEditHook(v, 0.0f, 255.0f)) v = (float)next + 8.0f;
            next = (int)v;
        } else return;
        next = std::clamp(next, 0, 255);
        const int slot = m_role();
        uint32_t packed = deadops_ui::g_guiStyle.palette[slot];
        const uint32_t mask = 0xFFu << (m_channel * 8);
        packed = (packed & ~mask) | ((uint32_t)next << (m_channel * 8));
        deadops_ui::setPaletteColor((deadops_ui::ColorRole)slot,
                                    deadops_ui::unpackColor(packed));
    }
    eOptionTypes type() const override { return eOptionTypes::Number; }
private:
    int channelValue() const {
        return (deadops_ui::g_guiStyle.palette[m_role()] >> (m_channel * 8)) & 0xFF;
    }
    std::function<int()> m_role; int m_channel;
};

class aeraSubmenuOption : public baseOption {
public:
    aeraSubmenuOption(const std::string& name, const std::string& description,
                      submenu* target, std::function<void()> action = {})
        : baseOption(name, description, std::move(action)), m_target(target) {}
    aeraSubmenuOption(const std::string& description, submenu* target,
                      std::function<void()> action = {})
        : baseOption(target ? target->name() : "", description, std::move(action)), m_target(target) {}
    explicit aeraSubmenuOption(submenu* target, std::function<void()> action = {})
        : aeraSubmenuOption(target ? target->name() : "", {}, target, std::move(action)) {}
    void draw(bool selected) override {
        drawOptionRow(selected, m_name);
    }
    void action(eActionType type) override {
        if (type == eActionType::Enter && m_target) pushMenu(m_target);
        baseOption::action(type);
    }
    eOptionTypes type() const override { return eOptionTypes::Submenu; }
private:
    submenu* m_target;
};

// ------------------------------------------------------------ composition

inline void draw() {
    syncStyle();
    deadops_ui::tickUIState();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(drawing::display());
    ImGui::SetNextWindowBgAlpha(0.0f);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (!ImGui::Begin("deadops_aera", nullptr, flags)) { ImGui::End(); return; }
    if (!stackValid()) {
        deadops_ui::drawToasts();
        ImGui::End();
        return;
    }
    deadops_ui::g_menuVisible = deadops_ui::g_open;
    if (deadops_ui::g_open) {
        const ImVec2 dispPx = drawing::display();
        deadops_ui::g_menuLeftPx  = dispPx.x * (g_pos.x - g_width * 0.5f);
        deadops_ui::g_menuRightPx = dispPx.x * (g_pos.x + g_width * 0.5f);
        deadops_ui::g_menuTopPx   = dispPx.y * g_pos.y;
        // Odyssey-style scissor: nothing in the menu may draw outside its panel.
        const ImVec2 d = drawing::display();
        const ImVec2 lo(d.x * (g_pos.x - g_width * 0.5f), d.y * g_pos.y);
        const ImVec2 hi(d.x * (g_pos.x + g_width * 0.5f), d.y);
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        ImDrawList* win = ImGui::GetWindowDrawList();
        fg->PushClipRect(lo, hi, true);
        win->PushClipRect(lo, hi, true);
        g_base = g_pos.y;
        g_header.draw();
        g_subtitle.draw();
        currentMenu().handle("No options.");
        g_footer.draw();
        g_description.draw();
        deadops_ui::g_menuBottomPx = drawing::display().y * g_base;
        win->PopClipRect();
        fg->PopClipRect();
    } else if (overlay::isVisible()) {
        g_tooltip.draw();
    }
    deadops_ui::drawToasts();
    ImGui::End();
}

} // namespace aera
} // namespace deadops_ui
