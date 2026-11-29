#pragma once

// Font atlas loading and face selection for the ImGui overlay.
#include <liborbisrender.h>

namespace overlay {

void fontsLoad(ImGuiIO& io);
ImFont* primaryFont();
void applyFontSelection();
ImFont* fontAt(int index);
int currentFontFace();

} // namespace overlay
