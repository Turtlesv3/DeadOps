#include "overlay.hpp"
#include "offsets.hpp"
#include "menu.hpp"
#include "ui/menu.hpp"
#include "ui/aera_gui.hpp"
#include "ui/imgm_menu.hpp"
#include "utilities.hpp"
#include "fov.hpp"
#include "console.hpp"
#include "iw7_spt.h"
#include "config.hpp"
#include "embedded_assets.hpp"

// liborbisrender public API (pulls in ImGui + liborbisutil headers).
#include <liborbisrender.h>
#include <ime_dialog.h>
#include <libsysmodule.h>
#include <user_service.h>
#include <liborbisutil.h>

#include <atomic>
#include <cstdio>
#include <cmath>
#include <mutex>
#include <memory>

#define OVL_LOG(fmt, ...) DO_INFO("overlay", fmt, ##__VA_ARGS__)
#define OVL_WARN(fmt, ...) DO_WARN("overlay", fmt, ##__VA_ARGS__)
#define OVL_ERR(fmt, ...) DO_ERR("overlay", fmt, ##__VA_ARGS__)

// liborbisrender reports create()/frame stages through weak hooks. Stages are
// DEBUG events (ring-buffered in release); anything prefixed FAIL is an ERROR
// and is written to log.txt immediately.
extern "C" void deadops_rc_log(const char* msg) {
    if (!msg) return;
    if (!strncmp(msg, "FAIL:", 5)) DO_ERR("render", "%s", msg);
    else DO_DBG("render", "%s", msg);
}

extern "C" void deadops_rc_error(const char* msg) {
    if (msg) DO_ERR("render", "%s", msg);
}

namespace overlay {

static std::atomic<bool> g_active{false};
static std::atomic<bool> g_wantVisible{true};

// Defined near toggle(); forward-declared for init_thread registration.
// ---- Aera compat backends: real textures + real UI sounds -----------------
static std::unique_ptr<texture> g_aeraArrow;
static std::unique_ptr<texture> g_aeraToggle;
static std::unique_ptr<texture> g_aeraUpDown;
static liborbisutil::audio::player g_aeraAudio;
static std::atomic<bool> g_aeraAudioReady{false};
static std::shared_ptr<liborbisutil::audio::track> g_sfxSelect;
static std::shared_ptr<liborbisutil::audio::track> g_sfxBack;
static std::shared_ptr<liborbisutil::audio::track> g_sfxNav;
static std::shared_ptr<liborbisutil::audio::track> g_sfxUpDown;
static std::shared_ptr<liborbisutil::audio::track> g_sfxOpen;
static std::shared_ptr<liborbisutil::audio::track> g_sfxClose;

// Native PS4 on-screen keyboard for editable number rows.
static bool aeraNumberEdit(float& value, float min, float max) {
    static wchar_t buffer[64];
    swprintf(buffer, 64, L"%.2f", value);
    if (sceSysmoduleLoadModule(SCE_SYSMODULE_IME_DIALOG) < 0 &&
        sceSysmoduleIsLoaded(SCE_SYSMODULE_IME_DIALOG) != SCE_SYSMODULE_LOADED) {
        DO_WARN("ime", "cannot load IME dialog module");
        return false;
    }

    SceUserServiceUserId uid = SCE_USER_SERVICE_USER_ID_INVALID;
    sceUserServiceGetInitialUser(&uid);
    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.userId = uid;
    param.type = SCE_IME_TYPE_NUMBER;
    param.enterLabel = SCE_IME_ENTER_LABEL_DEFAULT;
    param.inputMethod = SCE_IME_INPUT_METHOD_DEFAULT;
    param.maxTextLength = 31;
    param.inputTextBuffer = buffer;
    param.title = L"Value";
    param.placeholder = L"Enter number";

    if (sceImeDialogInit(&param, nullptr) != 0) {
        DO_WARN("ime", "sceImeDialogInit failed");
        return false;
    }
    for (int i = 0; i < 3000 &&
         sceImeDialogGetStatus() == SCE_IME_DIALOG_STATUS_RUNNING; ++i)
        sceKernelUsleep(10000); // up to 30 s, off the render hot path
    SceImeDialogResult result{};
    if (sceImeDialogGetResult(&result) == 0 &&
        result.endstatus == SCE_IME_DIALOG_END_STATUS_OK) {
        const double parsed = wcstod(buffer, nullptr);
        value = std::clamp((float)parsed, min, max);
        sceImeDialogTerm();
        return true;
    }
    DO_WARN("ime", "dialog ended without OK (status=%d)", (int)result.endstatus);
    sceImeDialogTerm();
    return false;
}

static void aeraSound(const deadops_ui::aera::soundData& s) {
    if (!g_aeraAudioReady) return;
    std::shared_ptr<liborbisutil::audio::track> chosen;
    if (s.m_id == "OPEN") chosen = g_sfxOpen;
    else if (s.m_id == "CLOSE") chosen = g_sfxClose;
    else if (s.m_id == "BACK") chosen = g_sfxBack;
    else if (s.m_id == "NAV_UP_DOWN") chosen = g_sfxUpDown;
    else if (s.m_id == "NAV_LEFT_RIGHT") chosen = g_sfxNav;
    else chosen = g_sfxSelect;
    if (!chosen) return;
    chosen->stop();   // restart one-shots on rapid input
    chosen->play();
}

static ImTextureID aeraTexture(const deadops_ui::sprite& sp) {
    texture* tex = nullptr;
    const std::string& name = !sp.texture.empty() ? sp.texture : sp.id;
    if (name == "toggle" || name == "common_medal") tex = g_aeraToggle.get();
    else if (name == "updown" || name == "shop_arrows_upanddown") tex = g_aeraUpDown.get();
    else tex = g_aeraArrow.get();
    return tex ? (ImTextureID)(uintptr_t)tex : 0;
}

static ImVec2 aeraTextureSize(const deadops_ui::sprite& sp) {
    texture* tex = nullptr;
    const std::string& name = !sp.texture.empty() ? sp.texture : sp.id;
    if (name == "toggle" || name == "common_medal") tex = g_aeraToggle.get();
    else if (name == "updown" || name == "shop_arrows_upanddown") tex = g_aeraUpDown.get();
    else tex = g_aeraArrow.get();
    if (!tex) return ImVec2(0.0f, 0.0f);
    return ImVec2((float)tex->getWidth(), (float)tex->getHeight());
}

static void installEmbeddedSfx() {
    sceKernelMkdir("/data/DeadOps/sfx", 0777); // EEXIST is fine
    struct Asset { const char* name; const unsigned char* data; int size; };
    static const Asset kAssets[] = {
        {"back.wav",   embedded::sfx_back,   (int)sizeof(embedded::sfx_back)},
        {"close.wav",  embedded::sfx_close,  (int)sizeof(embedded::sfx_close)},
        {"nav.wav",    embedded::sfx_nav,    (int)sizeof(embedded::sfx_nav)},
        {"open.wav",   embedded::sfx_open,   (int)sizeof(embedded::sfx_open)},
        {"select.wav", embedded::sfx_select, (int)sizeof(embedded::sfx_select)},
        {"updown.wav", embedded::sfx_updown, (int)sizeof(embedded::sfx_updown)},
    };
    for (const auto& a : kAssets) {
        char path[160];
        snprintf(path, sizeof(path), "/data/DeadOps/sfx/%s", a.name);
        int fd = sceKernelOpen(path, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT |
                                    SCE_KERNEL_O_TRUNC, 0777);
        if (fd < 0) {
            DO_WARN("audio", "cannot stage sfx %s (open rc=%d)", a.name, fd);
            continue;
        }
        const unsigned char* p = a.data;
        int left = a.size;
        while (left > 0) {
            int n = sceKernelWrite(fd, p, (size_t)left);
            if (n <= 0) {
                DO_WARN("audio", "short write staging sfx %s (rc=%d)", a.name, n);
                break;
            }
            p += n; left -= n;
        }
        sceKernelClose(fd);
    }
}

static void initAeraAssets() {
    deadops_ui::sprite arrow; arrow.id = "arrow";
    deadops_ui::sprite toggle; toggle.id = "toggle";
    deadops_ui::sprite updown; updown.id = "updown";
    g_aeraArrow.reset(new texture(embedded::arrow_pixels,
        embedded::arrow_w, embedded::arrow_h, sce::Gnm::kDataFormatR8G8B8A8Unorm));
    g_aeraToggle.reset(new texture(embedded::toggle_pixels,
        embedded::toggle_w, embedded::toggle_h, sce::Gnm::kDataFormatR8G8B8A8Unorm));
    g_aeraUpDown.reset(new texture(embedded::updown_pixels,
        embedded::updown_w, embedded::updown_h, sce::Gnm::kDataFormatR8G8B8A8Unorm));
    if (!*g_aeraArrow || !*g_aeraToggle || !*g_aeraUpDown) {
        OVL_ERR("aera textures failed to load");
        g_aeraArrow.reset(); g_aeraToggle.reset(); g_aeraUpDown.reset();
    }
    deadops_ui::aera::g_textureLookup = aeraTexture;
    deadops_ui::aera::g_textureSize = aeraTextureSize;
    deadops_ui::aera::g_soundSink = aeraSound;
    deadops_ui::g_numberEditHook = aeraNumberEdit;

    g_aeraAudioReady = g_aeraAudio.initialize(liborbisutil::audio::player::main_only);
    if (!g_aeraAudioReady) { OVL_ERR("aera audio init FAILED"); return; }
    auto load = [&](const char* path) {
        auto tr = std::make_shared<liborbisutil::audio::track>();
        if (tr->load(path)) { tr->set_volume(0.25f); tr->set_loop(false); g_aeraAudio.add_track(tr); }
        else { OVL_WARN("sfx load FAILED: %s", path); tr.reset(); }
        return tr;
    };
    g_sfxSelect = load("/data/DeadOps/sfx/select.wav");
    g_sfxBack   = load("/data/DeadOps/sfx/back.wav");
    g_sfxNav    = load("/data/DeadOps/sfx/nav.wav");
    g_sfxUpDown = load("/data/DeadOps/sfx/updown.wav");
    g_sfxOpen   = load("/data/DeadOps/sfx/open.wav");
    g_sfxClose  = load("/data/DeadOps/sfx/close.wav");
    OVL_LOG("aera assets ready");
}

static void shutdownAeraAssets() {
    deadops_ui::aera::g_textureLookup = nullptr;
    deadops_ui::aera::g_textureSize = nullptr;
    deadops_ui::aera::g_soundSink = nullptr;
    deadops_ui::g_numberEditHook = nullptr;
    g_sfxSelect.reset(); g_sfxBack.reset(); g_sfxNav.reset(); g_sfxUpDown.reset();
    g_sfxOpen.reset(); g_sfxClose.reset();
    if (g_aeraAudioReady) { g_aeraAudio.shutdown(); g_aeraAudioReady = false; }
    g_aeraArrow.reset(); g_aeraToggle.reset(); g_aeraUpDown.reset();
}

static void closeFromUiUnlocked();
static std::atomic<bool> g_initialized{false};
static std::atomic<bool> g_initCancel{false};
static ScePthread g_initThread{};
static bool g_initThreadStarted = false;
static OverlayConfig g_cfg;  // active config (set in init)
// Pad-thread writers and the render thread both touch g_cfg and the UI index
// block. One mutex keeps the frame's view and config edits consistent.
static std::mutex g_uiStateLock;
static bool g_posDirty = false; // re-apply window position from config next frame
// Locked FOV target, captured once at init from deadops.ini so that adjusting
// the Config slider cannot move the lock away from the configured value.
static int g_lockFovTarget = 110;

// ---- Modern theme palette ------------------------------------------------
// Accent colors are derived from the configured hue at runtime.
static ImVec4 C_ACCENT   { 0.13f, 0.85f, 0.55f, 1.0f };
static ImVec4 C_ACCENT_D { 0.09f, 0.60f, 0.39f, 1.0f };
static int    g_liveHue = 0;   // current accent hue (syncs rainbow + marker + swatch)
static const ImVec4 C_DIM      { 0.55f, 0.60f, 0.65f, 1.0f };

// ---- Open-bind name parsing ---------------------------------------------
// Map a button name to its ORBIS pad bit. Returns 0 if unknown.
static uint32_t buttonBit(const char* name) {
    struct Btn { const char* n; uint32_t b; };
    static const Btn table[] = {
        {"L1",0x400},{"R1",0x800},{"L2",0x100},{"R2",0x200},
        {"L3",0x2},{"R3",0x4},{"OPTIONS",0x8},{"START",0x8},
        {"TRIANGLE",0x1000},{"CIRCLE",0x2000},{"CROSS",0x4000},{"SQUARE",0x8000},
        {"UP",0x10},{"DOWN",0x40},{"LEFT",0x80},{"RIGHT",0x20},
        {"TOUCHPAD",0x100000},{"TOUCHPADCLICK",0x100000},{"TP",0x100000},
    };
    for (const auto& e : table) if (!strcasecmp(name, e.n)) return e.b;
    return 0;
}

// Parse a touch token like "T1"/"T2"/"TOUCH1"/"TOUCH2". Returns touch count or 0.
static int touchCount(const char* tok) {
    if (!tok) return 0;
    if (!strcasecmp(tok, "T1") || !strcasecmp(tok, "TOUCH1")) return 1;
    if (!strcasecmp(tok, "T2") || !strcasecmp(tok, "TOUCH2")) return 2;
    // Generic: T<n> / TOUCH<n>
    if (tok[0] == 'T' || !strncasecmp(tok, "TOUCH", 5)) {
        const char* p = tok + ((tok[0] == 'T' && tok[1] != 'O') ? 1 : 5);
        if (*p >= '1' && *p <= '9') return *p - '0';
    }
    return 0;
}

// Parse "L1+TRIANGLE", "T2", "T1+L1", "T2+R1", "0x1400" etc.
static OpenBind parseOpenBind(const char* s) {
    OpenBind b; b.buttons = 0x400 | 0x1000; b.touches = 0; // default L1+TRIANGLE
    if (!s || !s[0]) return b;
    if (!strncmp(s, "0x", 2)) {
        b.buttons = (uint32_t)strtoul(s, nullptr, 16);
        b.touches = 0;
        return b;
    }
    uint32_t mask = 0; int touches = 0; bool any = false;
    char buf[64];
    strncpy(buf, s, sizeof(buf) - 1); buf[sizeof(buf) - 1] = '\0';
    char* tok = strtok(buf, "+,|- \t");
    while (tok) {
        int tc = touchCount(tok);
        if (tc > 0) { touches = tc; any = true; }
        else { uint32_t bb = buttonBit(tok); if (bb) { mask |= bb; any = true; } }
        tok = strtok(nullptr, "+,|- \t");
    }
    if (any) {
        // Use exactly what was specified — a touch-only bind (e.g. "T2") must
        // NOT inherit the default button mask.
        b.buttons = mask;
        b.touches = (uint8_t)touches;
    } // else: keep the L1+TRIANGLE default
    return b;
}

// Convert HSV (h in degrees, s/v 0-1) to RGB, then derive accent colors.
static ImVec4 hsv2rgb(float h, float s, float v) {
    h = fmodf(h, 360.0f); if (h < 0) h += 360.0f;
    float c = v * s;
    float x = c * (1.0f - fmodf(h / 60.0f, 2.0f) - 1.0f + 2.0f * fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
    // Standard HSV->RGB piecewise.
    int sector = (int)(h / 60.0f) % 6;
    float r=0, g=0, b=0;
    switch (sector) {
        case 0: r=c; g=x; b=0; break;
        case 1: r=x; g=c; b=0; break;
        case 2: r=0; g=c; b=x; break;
        case 3: r=0; g=x; b=c; break;
        case 4: r=x; g=0; b=c; break;
        default: r=c; g=0; b=x; break;
    }
    float m = v - c;
    return ImVec4(r + m, g + m, b + m, 1.0f);
}

static void applyLiveTheme();
static std::atomic<uint32_t> g_padBindButtons;
static std::atomic<uint8_t> g_padBindTouches;
static std::atomic<bool> g_padAllowAnalog{true};

static void applyAccent(int hue) {
    hue %= 360; if (hue < 0) hue += 360;
    g_liveHue = hue;
    C_ACCENT   = hsv2rgb((float)hue, 0.72f, 0.95f);
    C_ACCENT_D = hsv2rgb((float)hue, 0.78f, 0.62f);
    // Mirror into the GUI layer so accent/rainbow actually drive the menu.
    auto toColor = [](const ImVec4& v) {
        return deadops_ui::color((deadops_ui::u8)(v.x * 255.0f), (deadops_ui::u8)(v.y * 255.0f), (deadops_ui::u8)(v.z * 255.0f));
    };
    deadops_ui::g_uiAccent = toColor(C_ACCENT);
    deadops_ui::g_uiAccentD = toColor(C_ACCENT_D);
    deadops_ui::g_uiSlider = toColor(C_ACCENT);
    if (!deadops_ui::g_colorEdited[(int)deadops_ui::ColorRole::Header])
        deadops_ui::g_guiStyle.palette[(int)deadops_ui::ColorRole::Header] = packColor(toColor(C_ACCENT));
    if (!deadops_ui::g_colorEdited[(int)deadops_ui::ColorRole::SliderFill])
        deadops_ui::g_guiStyle.palette[(int)deadops_ui::ColorRole::SliderFill] = packColor(toColor(C_ACCENT));
    applyLiveTheme();
    publishPadConfig();
}

static void bindToStringImpl(const OpenBind& b, char* out, int cap); // defined below

// Draw a small filled pill/badge with centered text.
static void badge(const char* text, ImVec4 color) {
    ImVec2 sz = ImGui::CalcTextSize(text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float padX = 6.0f, padY = 3.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + sz.x + padX * 2, p.y + sz.y + padY * 2),
                      ImGui::ColorConvertFloat4ToU32(color), 6.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + padX, p.y + padY));
    ImGui::TextColored(ImVec4(0.04f, 0.05f, 0.06f, 1.0f), "%s", text);
}

// Draw a PlayStation-style button glyph as vector shapes (no font glyphs
// needed): cross=X, circle=O, square=box, triangle=^, dpad arrows.
enum PadGlyph { PAD_X, PAD_O, PAD_SQUARE, PAD_TRIANGLE, PAD_LR, PAD_UPDOWN, PAD_LEFTRIGHT, PAD_R3 };

static void drawPadGlyphAt(PadGlyph g, ImVec2 p, ImVec4 color) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float sz = ImGui::GetTextLineHeight();
    ImVec2 c(p.x + sz * 0.5f, p.y + sz * 0.5f);
    ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
    switch (g) {
        case PAD_X:
            dl->AddLine(ImVec2(c.x-4,c.y-4), ImVec2(c.x+4,c.y+4), col, 2.0f);
            dl->AddLine(ImVec2(c.x+4,c.y-4), ImVec2(c.x-4,c.y+4), col, 2.0f);
            break;
        case PAD_O:
            dl->AddCircle(c, 4.5f, col, 12, 2.0f);
            break;
        case PAD_SQUARE:
            dl->AddRect(ImVec2(c.x-4,c.y-4), ImVec2(c.x+4,c.y+4), col, 0.0f, 0, 2.0f);
            break;
        case PAD_TRIANGLE:
            dl->AddTriangle(ImVec2(c.x,c.y-5), ImVec2(c.x+5,c.y+4), ImVec2(c.x-5,c.y+4), col, 2.0f);
            break;
        case PAD_LR: {
            // Two shoulder buttons, each drawn as a small rounded box with a
            // geometric L / R inside so it never reads as a blank square.
            float bw = sz * 0.44f;
            float gap = sz * 0.10f;
            float bx = p.x;
            float by = p.y + sz * 0.12f;
            float bh = sz * 0.76f;
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), col, 4.0f);
            dl->AddRectFilled(ImVec2(bx + bw + gap, by),
                              ImVec2(bx + 2.0f * bw + gap, by + bh), col, 4.0f);
            ImU32 dark = ImGui::ColorConvertFloat4ToU32(ImVec4(0.04f, 0.05f, 0.06f, 1.0f));
            // "L": vertical + bottom foot.
            float l1 = bx + bw * 0.35f, l2 = bx + bw * 0.65f;
            float t = by + bh * 0.25f, b = by + bh * 0.75f;
            dl->AddLine(ImVec2(l1, t), ImVec2(l1, b), dark, 1.6f);
            dl->AddLine(ImVec2(l1, b), ImVec2(l2, b), dark, 1.6f);
            // "R": vertical + top + middle + diagonal leg.
            float rx = bx + bw + gap;
            float r1 = rx + bw * 0.35f, r2 = rx + bw * 0.65f;
            dl->AddLine(ImVec2(r1, t), ImVec2(r1, b), dark, 1.6f);
            dl->AddLine(ImVec2(r1, t), ImVec2(r2, t), dark, 1.6f);
            dl->AddLine(ImVec2(r1, by + bh * 0.5f), ImVec2(r2, by + bh * 0.5f), dark, 1.6f);
            dl->AddLine(ImVec2(r1, by + bh * 0.5f), ImVec2(r2, b), dark, 1.6f);
            break;
        }
        case PAD_UPDOWN:
            dl->AddTriangle(ImVec2(c.x,c.y-5), ImVec2(c.x-4,c.y-1), ImVec2(c.x+4,c.y-1), col);
            dl->AddTriangle(ImVec2(c.x,c.y+5), ImVec2(c.x-4,c.y+1), ImVec2(c.x+4,c.y+1), col);
            break;
        case PAD_LEFTRIGHT:
            dl->AddTriangle(ImVec2(c.x-5,c.y), ImVec2(c.x-1,c.y-4), ImVec2(c.x-1,c.y+4), col);
            dl->AddTriangle(ImVec2(c.x+5,c.y), ImVec2(c.x+1,c.y-4), ImVec2(c.x+1,c.y+4), col);
            break;
        case PAD_R3:
            dl->AddCircle(c, 5.0f, col, 12, 2.0f);
            dl->AddCircleFilled(c, 1.6f, col);
            break;
    }
}

struct PadHint { const char* label; PadGlyph glyph; ImVec4 color; };

// One row of button hints, identical in style to the Scripts tab. Chips wrap
// to the next line instead of running off the edge of a narrow window.
static void glyphHints(const PadHint* hints, int count) {
    const float lineH = ImGui::GetTextLineHeight();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    ImVec2 start = ImGui::GetCursorScreenPos();
    float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth()
                - ImGui::GetStyle().WindowPadding.x;

    float x = start.x, y = start.y;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < count; ++i) {
        float labelW = ImGui::CalcTextSize(hints[i].label).x;
        float chipW = lineH + 5.0f + labelW;
        if (x > start.x && x + chipW > right) {
            x = start.x;
            y += lineH + 2.0f;
        }
        drawPadGlyphAt(hints[i].glyph, ImVec2(x, y), hints[i].color);
        ImVec2 tp(x + lineH + 5.0f, y - 1.0f);
        dl->AddText(tp, ImGui::ColorConvertFloat4ToU32(C_DIM), hints[i].label);
        x += chipW + gap;
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, y + lineH));
}

// Single-line text that can never spill past the window edge. Long strings get
// a trailing "..." instead of wrapping and eating list space.
static void textClipped(const char* text, ImVec4 color) {
    if (!text) text = "";
    float avail = ImGui::GetContentRegionAvail().x;
    if (avail < 8.0f) avail = 8.0f;
    if (ImGui::CalcTextSize(text).x <= avail) {
        ImGui::TextColored(color, "%s", text);
        return;
    }
    const char dots[] = "...";
    float dotW = ImGui::CalcTextSize(dots).x;
    size_t len = strlen(text);
    while (len > 0 && ImGui::CalcTextSize(text, text + len).x + dotW > avail)
        --len;
    char buf[512];
    snprintf(buf, sizeof(buf), "%.*s...", (int)len, text);
    ImGui::TextColored(color, "%s", buf);
}

// Horizontal gradient bar made of thin rects (works with any ImGui build).
static void gradientBar(ImVec2 a, ImVec2 b, ImVec4 c0, ImVec4 c1, int steps = 24) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 col0 = ImGui::ColorConvertFloat4ToU32(c0);
    ImU32 col1 = ImGui::ColorConvertFloat4ToU32(c1);
    for (int i = 0; i < steps; ++i) {
        float t0 = (float)i / steps, t1 = (float)(i + 1) / steps;
        ImU32 col = (i == 0) ? col0 : ((i == steps - 1) ? col1 :
            ImGui::ColorConvertFloat4ToU32(ImVec4(
                c0.x + (c1.x - c0.x) * t0,
                c0.y + (c1.y - c0.y) * t0,
                c0.z + (c1.z - c0.z) * t0, 1.0f)));
        (void)col0; (void)col1;
        dl->AddRectFilled(ImVec2(a.x + (b.x - a.x) * t0, a.y),
                          ImVec2(a.x + (b.x - a.x) * t1 + 1.0f, b.y), col);
    }
}

// Section label with an accent underline Rule.
static void sectionLabel(const char* text, ImVec4 accent) {
    ImGui::TextColored(accent, "%s", text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 win = ImGui::GetWindowPos();
    float right = win.x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    gradientBar(ImVec2(p.x, p.y + 1.0f), ImVec2(right, p.y + 2.5f),
                accent, ImVec4(accent.x, accent.y, accent.z, 0.0f));
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 6.0f));
}

// Tabs + input state. The visible set and their order/labels come from the
// [tabs] section of deadops.ini; Info is no longer part of the menu.


static bool g_sizeDirty = false;

// Fonts preloaded into the atlas at init. Switching face just sets io.FontDefault
// (no atlas rebuild - the 4 MB garlic allocator can't safely reallocate it live).
static const int kMaxFonts = 12;
static ImFont* g_fonts[kMaxFonts] = {};
static char    g_fontNames[kMaxFonts][64] = {};
static int     g_fontCount = 0;

// Set the active font + live size scale, applied on change and each frame.
static void applyFontSelection() {
    ImGuiIO& io = ImGui::GetIO();
    int idx = g_cfg.fontFace;
    if (idx < 0 || idx >= g_fontCount) idx = 0;
    if (g_fonts[idx]) io.FontDefault = g_fonts[idx];
    // Fonts are loaded at 13px; scale to the configured size live.
    ImGui::GetStyle().FontScaleMain = g_cfg.fontSize / 13.0f;
    deadops_ui::g_fontScale = g_cfg.fontSize / 13.0f;
}
static bool g_fovFromConfig = false; // apply saved FOV once at init
static uint32_t g_captureMask = 0;   // accumulated button bits
static int g_captureTouches = 0;     // accumulated touch count

enum {
    CFG_FONT = 0, CFG_FONTFACE, CFG_POSX, CFG_POSY, CFG_WIDTH, CFG_HEIGHT,
    CFG_OPACITY, CFG_HUE, CFG_RAINBOW, CFG_REPEAT_DELAY, CFG_REPEAT_RATE,
    CFG_FOV, CFG_FOVLOCK, CFG_ANALOG, CFG_MODERNMENU, CFG_CBUFRVA, CFG_T7DELAY,
    CFG_OPENBIND, CFG_ENABLED, CFG_RESET,
    CFG_GUI_HEADER, CFG_GUI_OPTION, CFG_GUI_PADDING, CFG_GUI_SCROLL,
    CFG_GUI_FONTBODY, CFG_GUI_WIDTH, CFG_COUNT
};

int configOptionCount() { return CFG_COUNT; }
int configResetIndex() { return CFG_RESET; }

void configOptionName(int i, char* out, int cap) {
    static const char* names[CFG_COUNT] = {
        "Font size", "Font face", "Window X", "Window Y", "Width", "Height",
        "Opacity", "Accent hue", "Rainbow", "Repeat delay", "Repeat rate",
        "Field of view", "FOV lock", "Analog sticks", "Modern menu", "Cbuf RVA", "T7 delay (ms)", "Open bind", "Overlay enabled", "Reset to defaults",
        "GUI header", "GUI row height", "GUI padding", "GUI scroll",
        "GUI body font", "GUI width"
    };
    snprintf(out, cap, "%s", (i >= 0 && i < CFG_COUNT) ? names[i] : "?");
}

void configOptionValue(int i, char* out, int cap) {
    switch (i) {
        case CFG_FONT:    snprintf(out, cap, "%.0f", g_cfg.fontSize); break;
        case CFG_FONTFACE: snprintf(out, cap, "%s", (g_cfg.fontFace>=0 && g_cfg.fontFace<g_fontCount)?g_fontNames[g_cfg.fontFace]:"Default"); break;
        case CFG_POSX:    snprintf(out, cap, "%.0f", g_cfg.posX); break;
        case CFG_POSY:    snprintf(out, cap, "%.0f", g_cfg.posY); break;
        case CFG_WIDTH:   snprintf(out, cap, "%.0f", g_cfg.width); break;
        case CFG_HEIGHT:  snprintf(out, cap, "%.0f", g_cfg.height); break;
        case CFG_OPACITY: snprintf(out, cap, "%.2f", g_cfg.opacity); break;
        case CFG_HUE:     snprintf(out, cap, "%d", g_liveHue); break;
        case CFG_RAINBOW: snprintf(out, cap, "%s", g_cfg.rainbow ? "ON" : "OFF"); break;
        case CFG_REPEAT_DELAY: snprintf(out, cap, "%d", g_cfg.repeatDelayMs); break;
        case CFG_REPEAT_RATE:  snprintf(out, cap, "%d", g_cfg.repeatRateMs); break;
        case CFG_FOV: {
            if (isIw7()) {
                float f = 0.0f;
                bool ok = console::iw7GetFov(&f);
                int v = ok ? (int)f : g_cfg.fov;
                snprintf(out, cap, "%d%s", v, ok ? "" : " (n/a)");
            } else {
                int v = fov::available() ? (int)fov::get() : g_cfg.fov;
                snprintf(out, cap, "%d%s", v, fov::available() ? "" : " (n/a)");
            }
            break;
        }
        case CFG_FOVLOCK: snprintf(out, cap, "%s", g_cfg.fovLock ? "ON" : "OFF"); break;
        case CFG_ANALOG:  snprintf(out, cap, "%s", g_cfg.allowAnalog ? "ON" : "OFF"); break;
        case CFG_MODERNMENU: snprintf(out, cap, "%s", g_cfg.modernMenu ? "ON" : "OFF"); break;
        case CFG_CBUFRVA: snprintf(out, cap, "0x%llX", (unsigned long long)g_cfg.cbufRva); break;
        case CFG_T7DELAY: snprintf(out, cap, "%d", g_cfg.t7DelayMs); break;
        case CFG_OPENBIND: bindToString(g_cfg.openBind, out, cap); break;
        case CFG_ENABLED: snprintf(out, cap, "%s", g_cfg.enabled ? "ON" : "OFF"); break;
        case CFG_RESET:   snprintf(out, cap, "(CROSS)"); break;
        case CFG_GUI_HEADER:   snprintf(out, cap, "%.3f", deadops_ui::g_guiStyle.headerSize); break;
        case CFG_GUI_OPTION:   snprintf(out, cap, "%.3f", deadops_ui::g_guiStyle.optionSize); break;
        case CFG_GUI_PADDING:  snprintf(out, cap, "%.2f", deadops_ui::g_guiStyle.padding); break;
        case CFG_GUI_SCROLL:   snprintf(out, cap, "%.1f", deadops_ui::g_guiStyle.scrollSpeed); break;
        case CFG_GUI_FONTBODY: snprintf(out, cap, "%.2f", deadops_ui::g_guiStyle.fontBody); break;
        case CFG_GUI_WIDTH:    snprintf(out, cap, "%.3f", deadops_ui::g_guiStyle.width); break;
        default:          snprintf(out, cap, ""); break;
    }
}

static void applyLiveTheme() {
    const int a = (int)(255.0f * std::clamp(g_cfg.opacity, 0.2f, 1.0f));
    deadops_ui::g_uiPanel = deadops_ui::color(0, 0, 0, (deadops_ui::u8)a);
    deadops_ui::g_uiPanelDark = deadops_ui::color(
        0, 0, 0, (deadops_ui::u8)std::min(255, a + 40));
    deadops_ui::g_uiOpacity = std::clamp(g_cfg.opacity, 0.2f, 1.0f);
}
static void loadGuiStyle();
static void loadGuiPalette();
static void saveGuiPalette();

bool configOptionSliderUnlocked(int i, ConfigSlider* out) {
    if (!out) return false;
    ConfigSlider s{};
    switch (i) {
        case CFG_FONT:         s = { g_cfg.fontSize,    12.0f,  40.0f,   1.0f, 0 }; break;
        case CFG_POSX:         s = { g_cfg.posX,         0.0f, 1800.0f,  20.0f, 0 }; break;
        case CFG_POSY:         s = { g_cfg.posY,         0.0f,  900.0f,  20.0f, 0 }; break;
        case CFG_WIDTH:        s = { g_cfg.width,      420.0f, 1600.0f,  20.0f, 0 }; break;
        case CFG_HEIGHT:       s = { g_cfg.height,     380.0f, 1200.0f,  20.0f, 0 }; break;
        case CFG_OPACITY:      s = { g_cfg.opacity,      0.2f,   1.0f,   0.05f, 2 }; break;
        case CFG_HUE:          s = { (float)g_liveHue, 0.0f, 359.0f, 3.0f, 0 }; break;
        case CFG_REPEAT_DELAY: s = { (float)g_cfg.repeatDelayMs, 50.0f, 1000.0f, 50.0f, 0 }; break;
        case CFG_REPEAT_RATE:  s = { (float)g_cfg.repeatRateMs,  20.0f,  400.0f, 10.0f, 0 }; break;
        case CFG_FOV: {
            int v = g_cfg.fov;
            if (isIw7()) { float f = 0.0f; if (console::iw7GetFov(&f)) v = (int)f; }
            else if (fov::available()) v = (int)fov::get();
            s = { (float)v, 40.0f, 130.0f, 2.0f, 0 };
            break;
        }
        case CFG_T7DELAY:      s = { (float)g_cfg.t7DelayMs, 0.0f, 30000.0f, 1000.0f, 0 }; break;
        case CFG_GUI_HEADER:   s = { deadops_ui::g_guiStyle.headerSize,  0.01f, 0.30f, 0.005f, 3 }; break;
        case CFG_GUI_OPTION:   s = { deadops_ui::g_guiStyle.optionSize,  0.01f, 0.20f, 0.005f, 3 }; break;
        case CFG_GUI_PADDING:  s = { deadops_ui::g_guiStyle.padding,     1.0f, 10.0f,  0.1f,  1 }; break;
        case CFG_GUI_SCROLL:   s = { deadops_ui::g_guiStyle.scrollSpeed, 1.0f, 60.0f,  1.0f,  0 }; break;
        case CFG_GUI_FONTBODY: s = { deadops_ui::g_guiStyle.fontBody,   0.10f, 2.0f,   0.02f, 2 }; break;
        case CFG_GUI_WIDTH:    s = { deadops_ui::g_guiStyle.width,      0.10f, 0.90f,  0.01f, 2 }; break;
        default: return false;
    }
    s.value = std::clamp(s.value, s.min, s.max);
    *out = s;
    return true;
}

void configOptionAdjustUnlocked(int i, int d) {
    switch (i) {
        case CFG_FONT:
            g_cfg.fontSize += d * 1.0f;
            if (g_cfg.fontSize < 12) g_cfg.fontSize = 12;
            if (g_cfg.fontSize > 40) g_cfg.fontSize = 40;
            applyFontSelection(); // live
            break;
        case CFG_FONTFACE: {
            if (g_fontCount > 0) {
                g_cfg.fontFace = (g_cfg.fontFace + (d > 0 ? 1 : -1) + g_fontCount) % g_fontCount;
                applyFontSelection(); // live
            }
            break;
        }
        case CFG_POSX:
            g_cfg.posX += d * 20.0f;
            if (g_cfg.posX < 0) g_cfg.posX = 0;
            if (g_cfg.posX > 1800) g_cfg.posX = 1800;
            g_posDirty = true;
            break;
        case CFG_POSY:
            g_cfg.posY += d * 20.0f;
            if (g_cfg.posY < 0) g_cfg.posY = 0;
            if (g_cfg.posY > 900) g_cfg.posY = 900;
            g_posDirty = true;
            break;
        case CFG_WIDTH:
            g_cfg.width += d * 20.0f;
            if (g_cfg.width < 420) g_cfg.width = 420;
            if (g_cfg.width > 1600) g_cfg.width = 1600;
            g_sizeDirty = true;
            break;
        case CFG_HEIGHT:
            g_cfg.height += d * 20.0f;
            if (g_cfg.height < 380) g_cfg.height = 380; // keep content visible
            if (g_cfg.height > 1200) g_cfg.height = 1200;
            g_sizeDirty = true;
            break;
        case CFG_OPACITY:
            g_cfg.opacity += d * 0.05f;
            if (g_cfg.opacity < 0.2f) g_cfg.opacity = 0.2f;
            if (g_cfg.opacity > 1.0f) g_cfg.opacity = 1.0f;
            break;
        case CFG_HUE:
            g_cfg.rainbow = false; // manual hue selection disables rainbow
            g_cfg.accentHue += d * 3; // fine-grained: 3 degrees per step
            while (g_cfg.accentHue < 0) g_cfg.accentHue += 360;
            while (g_cfg.accentHue >= 360) g_cfg.accentHue -= 360;
            applyAccent(g_cfg.accentHue);
            break;
        case CFG_RAINBOW:
            g_cfg.rainbow = !g_cfg.rainbow;
            break;
        case CFG_REPEAT_DELAY:
            g_cfg.repeatDelayMs += d * 50;
            if (g_cfg.repeatDelayMs < 50) g_cfg.repeatDelayMs = 50;
            if (g_cfg.repeatDelayMs > 1000) g_cfg.repeatDelayMs = 1000;
            deadops_ui::g_repeatInitial = g_cfg.repeatDelayMs / 1000.0f;
            break;
        case CFG_REPEAT_RATE:
            g_cfg.repeatRateMs += d * 10;
            if (g_cfg.repeatRateMs < 20) g_cfg.repeatRateMs = 20;
            if (g_cfg.repeatRateMs > 400) g_cfg.repeatRateMs = 400;
            break;
        case CFG_FOV: {
            int v = g_cfg.fov;
            if (isIw7()) {
                float f = 0.0f;
                if (console::iw7GetFov(&f)) v = (int)f;
            } else if (fov::available()) {
                v = (int)fov::get();
            }
            v += d * 2; // step 2 degrees
            if (v < 40) v = 40;
            if (v > 130) v = 130;
            g_cfg.fov = v;
            // Keep the lock target in sync so the slider actually moves the
            // FOV even while the lock is on (otherwise the lock snaps back).
            g_lockFovTarget = v;
            if (isIw7()) console::iw7SetFov((float)v);
            else fov::configure((float)v, g_cfg.fovLock);
            break;
        }
        case CFG_FOVLOCK:
            g_cfg.fovLock = !g_cfg.fovLock;
            if (g_cfg.fovLock) {
                // Lock onto whatever FOV is currently configured (e.g. a value
                // set while the lock was off) rather than a stale init value.
                g_lockFovTarget = g_cfg.fov;
                fov::lock((float)g_cfg.fov);
            } else fov::unlock();
            break;
        case CFG_ANALOG:
            g_cfg.allowAnalog = !g_cfg.allowAnalog;
            publishPadConfig();
            break;
        case CFG_MODERNMENU:
            g_cfg.modernMenu = true; // kept for config compatibility; not switchable
            break;
        case CFG_CBUFRVA: {
            // Cycle verified Cbuf_AddText RVAs; 0 disables. Save + restart to apply.
            static const uint64_t presets[] = { 0, offsets::T6_CBUF_ADDTEXT_RVA, offsets::T6_CBUF_ALT_RVA };
            const int np = (int)(sizeof(presets) / sizeof(presets[0]));
            int idx = 0;
            for (int i = 0; i < np; ++i) if (presets[i] == g_cfg.cbufRva) { idx = i; break; }
            idx = (idx + (d > 0 ? 1 : -1) + np) % np;
            g_cfg.cbufRva = presets[idx];
            break;
        }
        case CFG_T7DELAY:
            g_cfg.t7DelayMs += d * 1000;
            if (g_cfg.t7DelayMs < 0) g_cfg.t7DelayMs = 0;
            if (g_cfg.t7DelayMs > 30000) g_cfg.t7DelayMs = 30000;
            break;
        case CFG_OPENBIND: {
            // Cycle through practical binds including touchpad gestures.
            static const OpenBind binds[] = {
                {0x400 | 0x1000, 0}, // L1 + TRIANGLE
                {0x100 | 0x40,   0}, // L2 + DOWN
                {0x800 | 0x1000, 0}, // R1 + TRIANGLE
                {0x400 | 0x2000, 0}, // L1 + CIRCLE
                {0,              2}, // T2 - two fingers on touch pad
                {0x400,          1}, // T1 + L1
                {0x100000,       0}, // TOUCHPAD click
                {0,              1}, // T1 - one finger on touch pad
            };
            const int nb = (int)(sizeof(binds) / sizeof(binds[0]));
            int idx = 0;
            for (int i = 0; i < nb; ++i) {
                if (binds[i].buttons == g_cfg.openBind.buttons &&
                    binds[i].touches == g_cfg.openBind.touches) { idx = i; break; }
            }
            idx = (idx + (d > 0 ? 1 : -1) + nb) % nb;
            g_cfg.openBind = binds[idx];
            publishPadConfig();
            break;
        }
        case CFG_ENABLED:
            g_cfg.enabled = !g_cfg.enabled;
            g_wantVisible = g_cfg.enabled;
            break;
        case CFG_RESET:
            fov::unlock();
            {
                std::memcpy(deadops_ui::g_guiStyle.palette, deadops_ui::kColorDefaults, sizeof(deadops_ui::kColorDefaults));
                std::memset(deadops_ui::g_colorEdited, 0, sizeof(deadops_ui::g_colorEdited));
            }
            g_cfg = overlayDefaultConfig();
            g_lockFovTarget = g_cfg.fov;
            g_wantVisible = g_cfg.enabled;
            g_fovFromConfig = false;
            applyAccent(g_cfg.accentHue);
            applyFontSelection();
            loadGuiStyle();
            deadops_ui::g_repeatInitial = g_cfg.repeatDelayMs / 1000.0f;
            deadops_ui::g_repeatInterval = g_cfg.repeatRateMs / 1000.0f;
            g_posDirty = g_sizeDirty = true;
            break;
        case CFG_GUI_HEADER:   deadops_ui::g_guiStyle.headerSize   += d * 0.005f; break;
        case CFG_GUI_OPTION:   deadops_ui::g_guiStyle.optionSize   += d * 0.005f; break;
        case CFG_GUI_PADDING:  deadops_ui::g_guiStyle.padding      += d * 0.1f; break;
        case CFG_GUI_SCROLL:   deadops_ui::g_guiStyle.scrollSpeed  += d * 1.0f; break;
        case CFG_GUI_FONTBODY: deadops_ui::g_guiStyle.fontBody     += d * 0.02f; break;
        case CFG_GUI_WIDTH:    deadops_ui::g_guiStyle.width        += d * 0.01f; break;
    }
    applyLiveTheme();
}

void configResetUnlocked() { configOptionAdjustUnlocked(CFG_RESET, 1); }

void configOptionSetValueUnlocked(int i, float value) {
    const float v = value; // bounds applied per case
    switch (i) {
        case CFG_FONT:         g_cfg.fontSize = std::clamp(v, 12.0f, 40.0f); applyFontSelection(); break;
        case CFG_POSX:         g_cfg.posX = std::clamp(v, 0.0f, 1800.0f); g_posDirty = true; break;
        case CFG_POSY:         g_cfg.posY = std::clamp(v, 0.0f, 900.0f); g_posDirty = true; break;
        case CFG_WIDTH:        g_cfg.width = std::clamp(v, 420.0f, 1600.0f); g_sizeDirty = true; break;
        case CFG_HEIGHT:       g_cfg.height = std::clamp(v, 380.0f, 1200.0f); g_sizeDirty = true; break;
        case CFG_OPACITY:      g_cfg.opacity = std::clamp(v, 0.2f, 1.0f); applyLiveTheme(); break;
        case CFG_HUE:          g_cfg.accentHue = std::clamp((int)v, 0, 359); applyAccent(g_cfg.accentHue); break;
        case CFG_REPEAT_DELAY: g_cfg.repeatDelayMs = std::clamp((int)v, 50, 1000); deadops_ui::g_repeatInitial = g_cfg.repeatDelayMs / 1000.0f; break;
        case CFG_REPEAT_RATE:  g_cfg.repeatRateMs = std::clamp((int)v, 20, 400); deadops_ui::g_repeatInterval = g_cfg.repeatRateMs / 1000.0f; break;
        case CFG_FOV:          g_cfg.fov = std::clamp((int)v, 40, 130); g_lockFovTarget = g_cfg.fov; fov::configure((float)g_cfg.fov, g_cfg.fovLock); break;
        case CFG_T7DELAY:      g_cfg.t7DelayMs = std::clamp((int)v, 0, 30000); break;
        case CFG_GUI_HEADER:   deadops_ui::g_guiStyle.headerSize = std::clamp(v, 0.01f, 0.30f); break;
        case CFG_GUI_OPTION:   deadops_ui::g_guiStyle.optionSize = std::clamp(v, 0.01f, 0.20f); break;
        case CFG_GUI_PADDING:  deadops_ui::g_guiStyle.padding = std::clamp(v, 1.0f, 10.0f); break;
        case CFG_GUI_SCROLL:   deadops_ui::g_guiStyle.scrollSpeed = std::clamp(v, 1.0f, 60.0f); break;
        case CFG_GUI_FONTBODY: deadops_ui::g_guiStyle.fontBody = std::clamp(v, 0.10f, 2.0f); break;
        case CFG_GUI_WIDTH:    deadops_ui::g_guiStyle.width = std::clamp(v, 0.10f, 0.90f); break;
        default: break;
    }
}

// Convert a button mask back to a readable "A+B" string.
static void bindToStringImpl(const OpenBind& b, char* out, int cap) {
    struct Btn { const char* n; uint32_t b; };
    static const Btn table[] = {
        {"L1",0x400},{"R1",0x800},{"L2",0x100},{"R2",0x200},
        {"L3",0x2},{"R3",0x4},{"OPTIONS",0x8},
        {"TRIANGLE",0x1000},{"CIRCLE",0x2000},{"CROSS",0x4000},{"SQUARE",0x8000},
        {"UP",0x10},{"DOWN",0x40},{"LEFT",0x80},{"RIGHT",0x20},
        {"TOUCHPAD",0x100000},
    };
    out[0] = '\0';
    if (b.touches > 0) {
        snprintf(out, cap, "T%d", b.touches);
    }
    for (const auto& e : table) {
        if (b.buttons & e.b) {
            if (out[0]) strncat(out, "+", cap - strlen(out) - 1);
            strncat(out, e.n, cap - strlen(out) - 1);
        }
    }
    if (!out[0]) snprintf(out, cap, "L1+TRIANGLE");
}

// Public wrapper.
void bindToString(const OpenBind& b, char* out, int cap) {
    bindToStringImpl(b, out, cap);
}

void configOptionAdjust(int i, int d) {
    std::lock_guard<std::mutex> lock(g_uiStateLock);
    configOptionAdjustUnlocked(i, d);
}

bool saveConfig() {
    // The in-game Config tab writes the single authoritative file. Legacy
    // files are regenerated from it, so probe keys can no longer be lost.
    char bindStr[64];
    bindToString(g_cfg.openBind, bindStr, sizeof(bindStr));
    char v[64];

#define SETOV(key, fmt, val) do { \
        snprintf(v, sizeof(v), fmt, val); config::set("overlay", key, v); \
    } while (0)

    SETOV("enabled", "%d", g_cfg.enabled ? 1 : 0);
    SETOV("pos_x", "%.0f", g_cfg.posX);
    SETOV("pos_y", "%.0f", g_cfg.posY);
    SETOV("width", "%.0f", g_cfg.width);
    SETOV("height", "%.0f", g_cfg.height);
    SETOV("font_size", "%.0f", g_cfg.fontSize);
    SETOV("font_face", "%d", g_cfg.fontFace);
    SETOV("opacity", "%.2f", g_cfg.opacity);
    SETOV("accent_hue", "%d", g_cfg.accentHue);
    SETOV("rainbow", "%d", g_cfg.rainbow ? 1 : 0);
    SETOV("repeat_delay_ms", "%d", g_cfg.repeatDelayMs);
    SETOV("repeat_rate_ms", "%d", g_cfg.repeatRateMs);
    SETOV("fov", "%d", g_cfg.fov);
    SETOV("fov_lock", "%d", g_cfg.fovLock ? 1 : 0);
    SETOV("t7_delay_ms", "%d", g_cfg.t7DelayMs);
    SETOV("t9_delay_ms", "%d", g_cfg.t9DelayMs);
    SETOV("t9_render", "%d", g_cfg.t9Render ? 1 : 0);
    SETOV("allow_analog", "%d", g_cfg.allowAnalog ? 1 : 0);
    SETOV("modern_menu", "%d", g_cfg.modernMenu ? 1 : 0);
    snprintf(v, sizeof(v), "0x%llX", (unsigned long long)g_cfg.cbufRva);
    config::set("overlay", "cbuf_rva", v);
    config::set("overlay", "open_bind", bindStr);
    const auto& s = deadops_ui::g_guiStyle;
    snprintf(v, sizeof(v), "%.3f", s.posX); config::set("gui", "pos_x", v);
    snprintf(v, sizeof(v), "%.3f", s.posY); config::set("gui", "pos_y", v);
    snprintf(v, sizeof(v), "%.3f", s.width); config::set("gui", "width", v);
    snprintf(v, sizeof(v), "%.3f", s.headerSize); config::set("gui", "header_size", v);
    snprintf(v, sizeof(v), "%.3f", s.subtitleSize); config::set("gui", "subtitle_size", v);
    snprintf(v, sizeof(v), "%.3f", s.optionSize); config::set("gui", "option_size", v);
    snprintf(v, sizeof(v), "%.3f", s.footerSize); config::set("gui", "footer_size", v);
    snprintf(v, sizeof(v), "%.3f", s.descriptionSize); config::set("gui", "description_size", v);
    snprintf(v, sizeof(v), "%.3f", s.descriptionHeight); config::set("gui", "description_height", v);
    snprintf(v, sizeof(v), "%.2f", s.padding); config::set("gui", "padding", v);
    snprintf(v, sizeof(v), "%.1f", s.cornerRadius); config::set("gui", "corner_radius", v);
    snprintf(v, sizeof(v), "%.1f", s.scrollSpeed); config::set("gui", "scroll_speed", v);
    snprintf(v, sizeof(v), "%.2f", s.fontBody); config::set("gui", "font_body", v);
    snprintf(v, sizeof(v), "%.2f", s.fontTitle); config::set("gui", "font_title", v);
    snprintf(v, sizeof(v), "%.2f", s.fontBreak); config::set("gui", "font_break", v);
    snprintf(v, sizeof(v), "%.2f", s.fontDescription); config::set("gui", "font_description", v);
    snprintf(v, sizeof(v), "%d", (int)s.faceBody); config::set("gui", "face_body", v);
    snprintf(v, sizeof(v), "%d", (int)s.faceTitle); config::set("gui", "face_title", v);
    snprintf(v, sizeof(v), "%d", (int)s.faceBreak); config::set("gui", "face_break", v);
    snprintf(v, sizeof(v), "%d", (int)s.faceDescription); config::set("gui", "face_description", v);
    config::set("gui", "arrow", s.arrow);
    config::set("gui", "toggle", s.toggle);
    config::set("gui", "updown", s.updown);
    saveGuiPalette();
    config::set("general", "dump_gsc", g_dumpGsc ? "1" : "0");
    // probe flags live in their own section and are preserved verbatim.

#undef SETOV

    bool ok = config::save();
    if (!ok) OVL_ERR("config::save() failed for /data/DeadOps/deadops.ini");
    return ok;
}

// Handle pad input while the overlay is visible (raw buttons, no L1 needed).
void handlePadInput(uint32_t buttons, uint32_t prev, int touchNum) {
    auto pressed = [](uint32_t p, uint32_t c, uint32_t mask) {
        return (c & mask) == mask && (p & mask) != mask;
    };
    // Button bits
    const uint32_t UP = 0x00000010, DOWN = 0x00000040;
    const uint32_t LEFT = 0x00000080, RIGHT = 0x00000020;
    const uint32_t CROSS = 0x00004000, CIRCLE = 0x00002000;

    {
        const bool upEdge    = pressed(prev, buttons, UP);
        const bool downEdge  = pressed(prev, buttons, DOWN);
        const bool leftEdge  = pressed(prev, buttons, LEFT);
        const bool rightEdge = pressed(prev, buttons, RIGHT);
        const bool crossEdge = pressed(prev, buttons, CROSS);
        const bool circleEdge= pressed(prev, buttons, CIRCLE);
        using namespace deadops_ui::aera;
        static soundData sSelect{true, "SELECT"};
        static soundData sBack{true, "BACK"};
        if (crossEdge) drawing::sounds::queue(sSelect);
        if (circleEdge) drawing::sounds::queue(sBack);
        if (leftEdge) drawing::sounds::queue(deadops_ui::aera::g_left);
        else if (rightEdge) drawing::sounds::queue(deadops_ui::aera::g_right);
        else if (upEdge) drawing::sounds::queue(deadops_ui::aera::g_up);
        else if (downEdge) drawing::sounds::queue(deadops_ui::aera::g_down);
        deadops_ui::queueInput(
            upEdge, downEdge, leftEdge, rightEdge, crossEdge, circleEdge,
            (buttons & UP) != 0, (buttons & DOWN) != 0,
            (buttons & LEFT) != 0, (buttons & RIGHT) != 0);
        return;
    }

}

OverlayConfig overlayDefaultConfig() {
    OverlayConfig c;
    c.enabled = true;
    c.posX = 20.0f;  c.posY = 140.0f;
    c.width = 710.0f; c.height = 580.0f;
    c.fontSize = 20.0f;
    c.fontFace = 0;
    c.opacity = 0.96f;
    c.accentHue = 155;         // mint green
    c.rainbow = false;
    c.repeatDelayMs = 250;
    c.repeatRateMs = 50;
    c.fov = 110;
    c.fovLock = true;   // keep our FOV by default
    c.t7DelayMs = 8000;
    c.t9DelayMs = 10000;   // let Cold War finish loading before hooking
    c.t9Render = false;    // off by default; opt in with t9_render=1 (verified working)
    c.allowAnalog = true;  // pass analog sticks through to the game while the menu is open
    c.modernMenu = false;
    // Cbuf RVA is T6-only; off on other games (console::init is T6-gated anyway).
    c.cbufRva = (g_game && g_game->id == T6_ZM) ? offsets::T6_CBUF_ADDTEXT_RVA : 0;
    c.openBind.buttons = 0x400 | 0x1000; c.openBind.touches = 0; // L1 + TRIANGLE
    return c;
}

static void loadGuiPalette() {
    auto& p = deadops_ui::g_guiStyle.palette;
    uint32_t edited = (uint32_t)config::hex("gui", "color_edited", 0);
    if (!config::str("gui", "color_schema", nullptr)) {
        // Legacy 23-slot mask: slot 6 (row_selected) was retired, later slots
        // move down one position.
        const uint32_t legacy = edited & 0x3Fu; // drop retired slot 6
        edited = legacy | ((edited >> 7) << 6);
    }
    for (int i = 0; i < deadops_ui::kColorCount; ++i) {
        char key[64];
        snprintf(key, sizeof(key), "color_%s", deadops_ui::kColorNames[i]);
        if (config::str("gui", key, nullptr)) {
            p[i] = (uint32_t)config::hex("gui", key, 0);
            if (p[i] != deadops_ui::kColorDefaults[i])
                deadops_ui::g_colorEdited[i] = true;
        }
        if (edited & (1u << i)) deadops_ui::g_colorEdited[i] = true;
    }
}

static void saveGuiPalette() {
    auto& p = deadops_ui::g_guiStyle.palette;
    char v[32], key[64];
    for (int i = 0; i < deadops_ui::kColorCount; ++i) {
        snprintf(key, sizeof(key), "color_%s", deadops_ui::kColorNames[i]);
        snprintf(v, sizeof(v), "0x%08X", p[i]);
        config::set("gui", key, v);
    }
    uint32_t edited = 0;
    for (int i = 0; i < deadops_ui::kColorCount; ++i)
        if (deadops_ui::g_colorEdited[i]) edited |= 1u << i;
    snprintf(v, sizeof(v), "0x%08X", edited);
    config::set("gui", "color_edited", v);
    config::set("gui", "color_schema", "2");
}

static void loadGuiStyle() {
    auto& s = deadops_ui::g_guiStyle;
    s.headerSize         = std::clamp(config::real ("gui", "header_size",         s.headerSize),         0.01f, 0.30f);
    s.subtitleSize       = std::clamp(config::real ("gui", "subtitle_size",       s.subtitleSize),       0.01f, 0.30f);
    s.optionSize         = std::clamp(config::real ("gui", "option_size",         s.optionSize),         0.01f, 0.05f);
    s.footerSize         = std::clamp(config::real ("gui", "footer_size",         s.footerSize),         0.01f, 0.30f);
    s.descriptionSize    = std::clamp(config::real ("gui", "description_size",    s.descriptionSize),    0.01f, 0.30f);
    s.descriptionHeight  = std::clamp(config::real ("gui", "description_height",  s.descriptionHeight),  0.0f,  0.10f);
    s.posX               = std::clamp(config::real ("gui", "pos_x",               s.posX),               0.0f,  1.0f);
    s.posY               = std::clamp(config::real ("gui", "pos_y",               s.posY),               0.0f,  0.95f);
    s.width              = std::clamp(config::real ("gui", "width",               s.width),              0.10f, 0.90f);
    s.padding            = std::clamp(config::real ("gui", "padding",             s.padding),            1.0f,  10.0f);
    s.cornerRadius       = std::clamp(config::real ("gui", "corner_radius",       s.cornerRadius),      0.0f,  16.0f);
    s.scrollSpeed        = std::clamp(config::real ("gui", "scroll_speed",        s.scrollSpeed),        1.0f,  60.0f);
    s.fontBody           = std::clamp(config::real ("gui", "font_body",           s.fontBody),           0.10f, 2.0f);
    s.fontTitle          = std::clamp(config::real ("gui", "font_title",          s.fontTitle),          0.10f, 3.0f);
    s.fontBreak          = std::clamp(config::real ("gui", "font_break",          s.fontBreak),          0.10f, 2.0f);
    s.fontDescription    = std::clamp(config::real ("gui", "font_description",    s.fontDescription),    0.10f, 2.0f);
    s.faceBody           = std::clamp((int)config::integer("gui", "face_body",        (int)s.faceBody),           0, 11);
    s.faceTitle          = std::clamp((int)config::integer("gui", "face_title",       (int)s.faceTitle),          0, 11);
    s.faceBreak          = std::clamp((int)config::integer("gui", "face_break",       (int)s.faceBreak),          0, 11);
    s.faceDescription    = std::clamp((int)config::integer("gui", "face_description", (int)s.faceDescription),    0, 11);
    snprintf(s.arrow,  sizeof(s.arrow),  "%s", config::str("gui", "arrow",  s.arrow));
    snprintf(s.toggle, sizeof(s.toggle), "%s", config::str("gui", "toggle", s.toggle));
    snprintf(s.updown, sizeof(s.updown), "%s", config::str("gui", "updown", s.updown));
    applyLiveTheme();
}

OverlayConfig overlayLoadConfig() {
    OverlayConfig c = overlayDefaultConfig();

    // All settings now come from the single deadops.ini [overlay] section.
    // Clamp every numeric field so a hand-edited file cannot wedge ImGui.
    auto cf = [](float x, float lo, float hi) -> float {
        if (!std::isfinite(x)) return lo;
        return x < lo ? lo : (x > hi ? hi : x);
    };
    auto ci = [](int x, int lo, int hi) -> int {
        return x < lo ? lo : (x > hi ? hi : x);
    };

    c.enabled      = config::boolean("overlay", "enabled", c.enabled);
    c.posX         = cf((float)config::real("overlay", "pos_x", c.posX), 0.0f, 1800.0f);
    c.posY         = cf((float)config::real("overlay", "pos_y", c.posY), 0.0f, 900.0f);
    c.width        = cf((float)config::real("overlay", "width", c.width), 420.0f, 1600.0f);
    c.height       = cf((float)config::real("overlay", "height", c.height), 380.0f, 1200.0f);
    c.fontSize     = cf((float)config::real("overlay", "font_size", c.fontSize), 12.0f, 40.0f);
    c.fontFace     = ci(config::integer("overlay", "font_face", c.fontFace), 0, kMaxFonts - 1);
    c.opacity      = cf((float)config::real("overlay", "opacity", c.opacity), 0.2f, 1.0f);
    c.accentHue    = ci(config::integer("overlay", "accent_hue", c.accentHue), 0, 359);
    c.rainbow      = config::boolean("overlay", "rainbow", c.rainbow);
    c.repeatDelayMs = ci(config::integer("overlay", "repeat_delay_ms", c.repeatDelayMs), 50, 1000);
    c.repeatRateMs  = ci(config::integer("overlay", "repeat_rate_ms", c.repeatRateMs), 20, 400);

    const int fovSetting = config::integer("overlay", "fov", -1);
    if (fovSetting >= 0) {
        c.fov = ci(fovSetting, 40, 130);
        g_fovFromConfig = true; // restore saved FOV at init
    }
    c.fovLock     = config::boolean("overlay", "fov_lock", c.fovLock);
    c.t7DelayMs   = ci(config::integer("overlay", "t7_delay_ms", c.t7DelayMs), 0, 30000);
    c.t9DelayMs   = ci(config::integer("overlay", "t9_delay_ms", c.t9DelayMs), 0, 60000);
    c.t9Render    = config::boolean("overlay", "t9_render", c.t9Render);
    c.allowAnalog = config::boolean("overlay", "allow_analog", c.allowAnalog);
    c.modernMenu = true; // single GUI: the Aera modern layout is the only menu

    const uint64_t cbufSetting = config::hex("overlay", "cbuf_rva", 0);
    if (config::str("overlay", "cbuf_rva", nullptr)) {
        c.cbufRva = cbufSetting;
    } else if (g_game) {
        // Only T6 ZM is verified; other titles stay disabled until configured.
        c.cbufRva = (g_game->id == T6_ZM) ? offsets::T6_CBUF_ADDTEXT_RVA : 0;
    }

    const char* bind = config::str("overlay", "open_bind", nullptr);
    if (bind) c.openBind = parseOpenBind(bind);

    applyAccent(c.accentHue);
    loadGuiStyle();
    loadGuiPalette();
    return c;
}

// One ImGui frame per game flip. Works in both T6 MP and ZM because the
// overlay hooks the flip pipeline, not any game-specific render function.
static void renderCallback(int flipIndex) {
    // Dedup: if multiple flip hooks fire for the same buffer in one frame, only
    // draw once. The flip index cycles 0..N so identical consecutive indexes
    // mean the same physical frame -> skip the duplicate.
    // Compare-and-swap: several flip hooks can fire for the same buffer on
    // different threads. A plain load-then-store lets both draw the frame.
    // The three flip hooks pass different indices for the same physical
    // frame, so dedup on a short time window instead of the buffer index.
    static std::atomic<uint64_t> s_lastDrawUs{0};
    const uint64_t us = sceKernelGetProcessTime();
    uint64_t prev = s_lastDrawUs.load(std::memory_order_acquire);
    if (us - prev < 8000ULL) return;
    while (!s_lastDrawUs.compare_exchange_weak(prev, us,
            std::memory_order_acq_rel, std::memory_order_acquire)) {
        if (us - prev < 8000ULL) return;
    }

    std::lock_guard<std::mutex> uiLock(g_uiStateLock);

    // While the menu is hidden there is nothing to draw. Skip the whole frame
    // (no begin/submit) so the overlay does no GPU work until it is opened.
    if (!render_context::begin_frame(flipIndex))
        return;

    // Rainbow: derive the accent hue from the process time so the whole UI
    // cycles color smoothly. applyAccent updates the shared C_ACCENT/C_ACCENT_D.
    if (g_cfg.rainbow) {
        uint64_t ms = sceKernelGetProcessTime() / 1000ULL;
        applyAccent((int)((ms / 20ULL) % 360ULL)); // full cycle ~7.2s
    }

    // One-time confirmation that the flip hook is actually driving frames.
    static bool s_loggedFirstFrame = false;
    if (!s_loggedFirstFrame) {
        s_loggedFirstFrame = true;
        if (isDebugLogEnabled()) dbgPrint("[overlay] first frame rendered (flipIndex=%d)", flipIndex);
    }

    render_context::update_frame();

    // Keep trying to resolve cg_fov (registered late by the game).
    static uint64_t s_fovRetryAt = 0;
    uint64_t nowUs = sceKernelGetProcessTime();
    if (!fov::available() && nowUs >= s_fovRetryAt) {
        fov::retry();
        s_fovRetryAt = nowUs + 1000000; // once per second
    }
    // IW7 FOV lock: continuously re-apply the target once cg_fov exists. No
    // in-game detection needed. Throttled to 10x/sec so we don't flood Cbuf;
    // a redundant `set cg_fov 110` is a harmless no-op, but it guarantees the
    // view snaps back to 110 after the game resets it to 65.
    if (isIw7() && g_cfg.fovLock) {
        static uint64_t s_fovEnforceAt = 0;
        if (nowUs >= s_fovEnforceAt) {
            s_fovEnforceAt = nowUs + 100000; // 10x/sec
            console::iw7EnforceFov((float)g_lockFovTarget);
        }
    }
    // The fov::enforce() below is T6-only and a no-op on IW7.
    fov::enforce();
    // Force-start maintenance runs from the pad hook (single call site), so
    // the overlay render thread does not race it.

    // Re-apply every live setting when deadops.ini changed on disk. menu::refresh()
    // detects the edit; this block makes the overlay actually pick it up.
    config::reloadIfChanged();
    static uint64_t s_lastCfgRev = 0;
    uint64_t cfgRev = config::revision();
    if (cfgRev != s_lastCfgRev) {
        s_lastCfgRev = cfgRev;
        g_cfg = overlayLoadConfig();
        if (g_cfg.enabled != g_wantVisible.load()) {
            g_wantVisible = g_cfg.enabled;
            deadops_ui::setOpen(g_cfg.enabled);
        }
        applyFontSelection();
        deadops_ui::g_repeatInitial = g_cfg.repeatDelayMs / 1000.0f;
        deadops_ui::g_repeatInterval = g_cfg.repeatRateMs / 1000.0f;
        publishPadConfig();
        g_posDirty = g_sizeDirty = true;
    }

    // State is consumed even while hidden: close requests post req=2 and
    // reset the menu stack. The single window also animates toasts.
    deadops_ui::imgm::draw();

    render_context::end_frame();
}

// Background init: create() may wait up to 20s for the game to create the
// video-out handle. Running it detached keeps module_start non-blocking.
static void* init_thread(void*) {
    // T9 / Cold War uses the same proven GNM flip detours as the other games.
    // The overlay is opt-in via t9_render=1 (off by default so a cold boot is
    // never affected). See LEARNINGS.md for the allocator/HDR fixes that made
    // this work.
    if (isT9()) {
        if (!g_cfg.t9Render) {
            OVL_LOG("overlay renderer skipped (set t9_render=1 in deadops.ini)");
            g_active = false;
            return nullptr;
        }
        if (g_cfg.t9DelayMs > 0) {
            OVL_LOG("T9: waiting %d ms before renderer init", g_cfg.t9DelayMs);
            sceKernelUsleep((uint64_t)g_cfg.t9DelayMs * 1000);
            if (g_initCancel.load(std::memory_order_acquire)) return nullptr;
        }
        OVL_LOG("T9: renderer opt-in - attempting init");
    }

    // On T7/BO3, installing the flip hooks too early (within the first ~5s)
    // leaves the game stuck on the loading screen. Wait for the game to finish
    // loading before touching the render pipeline.
    if (isT7() && g_cfg.t7DelayMs > 0) {
        sceKernelUsleep((uint64_t)g_cfg.t7DelayMs * 1000);
    }
    if (g_initCancel.load(std::memory_order_acquire)) return nullptr;

    OVL_LOG("overlay: calling MH_Initialize");
    int mh = MH_Initialize();
    OVL_LOG("overlay: MH_Initialize returned %d", (int)mh);
    if (mh != MH_OK) {
        OVL_ERR("MH_Initialize FAILED: %d", (int)mh);
        g_active = false;
        return nullptr;
    }
    if (g_initCancel.load(std::memory_order_acquire)) return nullptr;
    // BO2 may flip through the plain GNM path, the Workload path, or directly
    // through sceVideoOutSubmitFlip depending on SDK/runtime. Enable all three
    // so our callback fires regardless; a per-frame dedup guard below prevents
    // double-drawing if more than one path is taken in a single frame.
    // T9 / Cold War: composite our overlay by injecting its DCB into the game's
    // own submit batch (InjectDCB) via the proven flip detours. A separate
    // games use the same proven detour path.
    const uint32_t flags = HookFlip | HookFlipForWorkload | HookFlipVideoOut
                         | FunctionImGui | InjectDCB;

    bool ok = false;
    if (g_initCancel.load(std::memory_order_acquire)) return nullptr;
    OVL_LOG("overlay: calling render_context::create");
    try {
        ok = render_context::create(
            flags,
            renderCallback,
            [](ImGuiIO& io) {
                // Preload every available font into the atlas ONCE. Switching
                // face later is just an io.FontDefault pointer change (no atlas
                // rebuild - the 4 MB garlic allocator can't reallocate it live).
                g_fontCount = 0;
                ImFont* def = io.Fonts->AddFontDefault(); // ~13px base
                if (def && g_fontCount < kMaxFonts) {
                    g_fonts[g_fontCount] = def;
                    snprintf(g_fontNames[g_fontCount], sizeof(g_fontNames[0]), "Default");
                    ++g_fontCount;
                }
                // Embedded Metrophobic face: deterministic index 1, no file needed.
                if (g_fontCount < kMaxFonts) {
                    void* copy = malloc(sizeof(embedded::metrophobic_ttf));
                    if (copy) {
                        memcpy(copy, embedded::metrophobic_ttf,
                               sizeof(embedded::metrophobic_ttf));
                        ImFont* f = io.Fonts->AddFontFromMemoryTTF(
                            copy, (int)sizeof(embedded::metrophobic_ttf), 13.0f);
                        if (f) {
                            g_fonts[g_fontCount] = f;
                            snprintf(g_fontNames[g_fontCount],
                                     sizeof(g_fontNames[0]), "Metrophobic");
                            ++g_fontCount;
                        } else { OVL_ERR("embedded font load FAILED: %s", "Metrophobic"); free(copy); }
                    } else OVL_ERR("cannot copy embedded font: %s", "Metrophobic");
                }
                // Load any .ttf/.otf from the fonts folder at the same base size.
                // The folder may not exist - that's fine, Default is always there.
                const char* fontDirs[] = { "/data/ImGui Fonts/", "/data/DeadOps/fonts/" };
                for (const char* dir : fontDirs) {
                    for (const std::string& file : liborbisutil::directory_iterator(dir)) {
                        if (g_fontCount >= kMaxFonts) break;
                        const std::string& n = file;
                        bool ttf  = n.size()>=4 && strcasecmp(n.c_str()+n.size()-4, ".ttf")==0;
                        bool otf  = n.size()>=4 && strcasecmp(n.c_str()+n.size()-4, ".otf")==0;
                        if (!ttf && !otf) continue;
                        // directory_iterator may already yield an absolute
                        // path; never concatenate the directory twice.
                        std::string full = (!n.empty() && n[0] == '/') ? n : std::string(dir) + n;
                        ImFont* f = io.Fonts->AddFontFromFileTTF(full.c_str(), 13.0f);
                        if (f) {
                            g_fonts[g_fontCount] = f;
                            const char* base = strrchr(n.c_str(), '/');
                            base = base ? base+1 : n.c_str();
                            snprintf(g_fontNames[g_fontCount], sizeof(g_fontNames[0]), "%s", base);
                            ++g_fontCount;
                        } else OVL_WARN("font load FAILED: %s", full.c_str());
                    }
                }
                deadops_ui::imgm::initialize();
                if (g_cfg.fontFace < 0 || g_cfg.fontFace >= g_fontCount) g_cfg.fontFace = 0;
                applyFontSelection();
                deadops_ui::setCloseCallback(closeFromUiUnlocked);
                // Match the configured visibility: enabled=0 starts hidden,
                // otherwise the menu renders while pad input stays gated.
                deadops_ui::setOpen(g_wantVisible.load());
            });
    } catch (const std::exception& e) {
        OVL_ERR("create() THREW std::exception: %s", e.what());
        ok = false;
    } catch (...) {
        OVL_ERR("create() THREW unknown exception");
        ok = false;
    }

    if (!ok) {
        OVL_ERR("create() returned FALSE - overlay NOT active (sigscan/hook failed?)");
        // Leave g_active false so the pad TRIANGLE falls back to log refresh.
        return nullptr;
    }

    initAeraAssets();
    g_initialized = true;
    g_active = true;
    return nullptr;
}

void init(const OverlayConfig& cfg) {
    installEmbeddedSfx();
    { std::lock_guard<std::mutex> lock(g_uiStateLock);
      g_cfg = cfg; }
    deadops_ui::g_repeatInitial = cfg.repeatDelayMs / 1000.0f;
    deadops_ui::g_repeatInterval = cfg.repeatRateMs / 1000.0f;
    publishPadConfig();
    // Capture the lock target from deadops.ini (e.g. 110) once at startup.
    g_lockFovTarget = cfg.fov;
    // Restore a saved FOV once at startup (only if the ini actually had fov=).
    if (g_fovFromConfig && g_cfg.fov >= 40 && g_cfg.fov <= 130) {
        // Store the desired FOV now; it is applied as soon as cg_fov resolves
        // (the game registers dvars after our plugin starts).
        fov::configure((float)g_cfg.fov, g_cfg.fovLock);
    }
    // "enabled=0" now means "start hidden" — the renderer still initializes so
    // the configurable open bind can bring the menu up during gameplay.
    g_wantVisible = g_cfg.enabled;
    g_initCancel.store(false, std::memory_order_release);
    int rc = scePthreadCreate(&g_initThread, nullptr, init_thread, nullptr,
                              "DeadOps Overlay");
    if (rc < 0) {
        OVL_ERR("init thread FAILED (rc=%d)", rc);
        return;
    }
    g_initThreadStarted = true;
}

void shutdown() {
    // The init thread can still be inside an 8-10 s delay, or inside
    // render_context::create(). Signal it, then join before touching either
    // MinHook or the render context. A detached thread made this racy.
    g_initCancel.store(true, std::memory_order_release);
    if (g_initThreadStarted) {
        scePthreadJoin(g_initThread, nullptr);
        g_initThreadStarted = false;
    }
    if (g_initialized.exchange(false)) {
        shutdownAeraAssets();
        render_context::release();
        MH_Uninitialize();
    }
    g_active = false;
}

// CIRCLE at the root menu calls this through the deadops_ui close callback.
// It mirrors the closing half of toggle(): drop visibility so the pad hook
// stops blocking game input, and persist so a restart stays closed.
// Invoked from deadops_ui::consumeInput(), which runs inside renderCallback
// while g_uiStateLock is already held. Locking again here deadlocks the render
// thread, so the callback uses the unlocked variant directly.
static void closeFromUiUnlocked() {
    g_wantVisible = false;
    g_cfg.enabled = false;
    config::set("overlay", "enabled", "0");
    config::save();
}

void toggle() {
    if (!g_active.load()) return;
    const bool want = !g_wantVisible.load();
    deadops_ui::setOpen(want);
    deadops_ui::aera::drawing::sounds::queue(want ? deadops_ui::aera::g_openSound
                                                 : deadops_ui::aera::g_close);
    g_wantVisible = want;
    {
        std::lock_guard<std::mutex> lock(g_uiStateLock);
        g_cfg.enabled = want;
    }
    // Persist the choice: otherwise a restart reads the old enabled=1 and the
    // overlay comes back on even though the user closed it with the open bind.
    config::set("overlay", "enabled", want ? "1" : "0");
    config::save();
}

bool isActive() { return g_active.load(); }
int currentFontFace() { return g_cfg.fontFace; }

ImFont* fontAt(int index) {
    ImGuiIO& io = ImGui::GetIO();
    if (index < 0) return io.FontDefault;
    if (index >= g_fontCount) return g_fonts[0] ? g_fonts[0] : io.FontDefault;
    return g_fonts[index];
}

bool isVisible() { return g_active.load() && g_wantVisible.load(); }
bool allowAnalogInput() { return g_padAllowAnalog.load(std::memory_order_acquire); }

void publishPadConfig() {
    g_padBindButtons.store(g_cfg.openBind.buttons, std::memory_order_release);
    g_padBindTouches.store(g_cfg.openBind.touches, std::memory_order_release);
    g_padAllowAnalog.store(g_cfg.allowAnalog, std::memory_order_release);
}

OpenBind getOpenBind() {
    OpenBind b;
    b.buttons = g_padBindButtons.load(std::memory_order_acquire);
    b.touches = g_padBindTouches.load(std::memory_order_acquire);
    if (!b.buttons && !b.touches) { b.buttons = 0x400; b.touches = 0; }
    return b;
}

// True if the current pad state satisfies the configured open bind:
// all required digital buttons pressed AND (if touches>0) enough touch points.
bool isOpenBindPressed(uint32_t buttons, int touchNum) {
    OpenBind b = getOpenBind();
    if (b.buttons && (buttons & b.buttons) != b.buttons) return false;
    if (b.touches && touchNum < b.touches) return false;
    // Require at least one component to be active to avoid an empty bind firing.
    if (!b.buttons && !b.touches) return false;
    if (!b.buttons && !touchNum) return false;
    return true;
}

} // namespace overlay
