#pragma once
// How the engine's own windows look, the editor's and the launcher's: Keep's colors, its font (Inter) and its
// logo, the tower and the name.

namespace KeepStyle {
// Colors and shapes of the current ImGui context, before any scaling
void apply();

// Adds Inter to the (empty) atlas, as the default font, `size` pixels high; ImGui's own when a file is missing
void addFonts(float size);

// The tower, `height` high, as an item of the current window. Needs the OpenGL context the window is drawn with.
void mark(float height);
// The same for the whole logo, the tower and the name. Returns how far below its top the letters stand, for text beside
// it.
float logo(float height);
} // namespace KeepStyle
