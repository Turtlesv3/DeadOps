#include "gui_fonts.hpp"
#include "../config/gui_config.hpp"
#include "overlay.hpp"
#include "../app/menu.hpp"
#include "../ui/menu.hpp"
#include "../ui/imgm_menu.hpp"
#include "../config/config.hpp"
#include "../log/log.hpp"
#include "../app/utilities.hpp"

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



} // namespace overlay
