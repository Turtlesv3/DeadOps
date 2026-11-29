#include "gui_fonts.hpp"
#include "gui_config.hpp"
#include "overlay.hpp"
#include "menu.hpp"
#include "ui/menu.hpp"
#include "ui/imgm_menu.hpp"
#include "config.hpp"
#include "log.hpp"
#include "utilities.hpp"

#include <liborbisrender.h>

#include <cstdio>

#define OVL_LOG(fmt, ...) DO_INFO("overlay", fmt, ##__VA_ARGS__)
#define OVL_WARN(fmt, ...) DO_WARN("overlay", fmt, ##__VA_ARGS__)
#define OVL_ERR(fmt, ...) DO_ERR("overlay", fmt, ##__VA_ARGS__)

namespace overlay {

// Fonts preloaded into the atlas at init. Switching face just sets io.FontDefault
// (no atlas rebuild - the 4 MB garlic allocator can't safely reallocate it live).
// Set the active font + live size scale, applied on change and each frame.
void fontsLoad(ImGuiIO& io) {
    // The ImGuiMMenu base loads its own compressed faces in Initialize();
    // no external or separately embedded font file is needed.
    (void)io;
}

void applyFontSelection() {
    ImGuiIO& io = ImGui::GetIO();
    ImFont* base = deadops_ui::imgm::primaryFont();
    if (base) io.FontDefault = base;
    const float scale = g_cfg.fontSize / 20.0f;
    ImGui::GetStyle().FontScaleMain = scale;
    deadops_ui::g_fontScale = scale;
}

ImFont* primaryFont() { return deadops_ui::imgm::primaryFont(); }

int currentFontFace() { return 0; }

ImFont* fontAt(int index) { (void)index; return primaryFont(); }

} // namespace overlay
