#pragma once

// Font atlas loading and face selection for the ImGui overlay.
#include <liborbisrender.h>

namespace overlay {

constexpr int kMaxFonts = 12;
extern ImFont* g_fonts[kMaxFonts];
extern char g_fontNames[kMaxFonts][64];
extern int g_fontCount;

void fontsLoad(ImGuiIO& io);
void applyFontSelection();
ImFont* fontAt(int index);
int currentFontFace();

} // namespace overlay
