#include "gui_fonts.hpp"
#include "gui_config.hpp"
#include "overlay.hpp"
#include "embedded_assets.hpp"
#include "menu.hpp"
#include "ui/menu.hpp"
#include "ui/imgm_menu.hpp"
#include "config.hpp"
#include "log.hpp"
#include "utilities.hpp"

#include <liborbisrender.h>
#include <liborbisutil.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#define OVL_LOG(fmt, ...) DO_INFO("overlay", fmt, ##__VA_ARGS__)
#define OVL_WARN(fmt, ...) DO_WARN("overlay", fmt, ##__VA_ARGS__)
#define OVL_ERR(fmt, ...) DO_ERR("overlay", fmt, ##__VA_ARGS__)

namespace overlay {

ImFont* g_fonts[kMaxFonts] = {};
char    g_fontNames[kMaxFonts][64] = {};
int     g_fontCount = 0;

// Fonts preloaded into the atlas at init. Switching face just sets io.FontDefault
// (no atlas rebuild - the 4 MB garlic allocator can't safely reallocate it live).
// Set the active font + live size scale, applied on change and each frame.
void applyFontSelection() {
    ImGuiIO& io = ImGui::GetIO();
    int idx = g_cfg.fontFace;
    if (idx < 0 || idx >= g_fontCount) idx = 0;
    if (g_fonts[idx]) io.FontDefault = g_fonts[idx];
    // Fonts are loaded at 13px; scale to the configured size live.
    ImGui::GetStyle().FontScaleMain = g_cfg.fontSize / 13.0f;
    deadops_ui::g_fontScale = g_cfg.fontSize / 13.0f;
}
void fontsLoad(ImGuiIO& io) {
                // Preload faces once; switching later is a pointer change only.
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
                        const char* base = strrchr(n.c_str(), '/');
                        base = base ? base+1 : n.c_str();
                        // Compare stems: the embedded face is "Metrophobic"
                        // while a file is "Metrophobic.ttf".
                        std::string stem = base;
                        if (stem.size() > 4) stem.erase(stem.size() - 4);
                        bool duplicate = false;
                        for (int i = 0; i < g_fontCount; ++i) {
                            if (!strcasecmp(g_fontNames[i], stem.c_str())) { duplicate = true; break; }
                        }
                        if (duplicate) continue; // embedded face wins; no double Metrophobic
                        ImFont* f = io.Fonts->AddFontFromFileTTF(full.c_str(), 13.0f);
                        if (f) {
                            g_fonts[g_fontCount] = f;
                            snprintf(g_fontNames[g_fontCount], sizeof(g_fontNames[0]), "%s", base);
                            ++g_fontCount;
                        } else OVL_WARN("font load FAILED: %s", full.c_str());
                    }
                }
}

int currentFontFace() { return g_cfg.fontFace; }

ImFont* fontAt(int index) {
    ImGuiIO& io = ImGui::GetIO();
    if (index < 0) return io.FontDefault;
    if (index >= g_fontCount) return g_fonts[0] ? g_fonts[0] : io.FontDefault;
    return g_fonts[index];
}

} // namespace overlay
