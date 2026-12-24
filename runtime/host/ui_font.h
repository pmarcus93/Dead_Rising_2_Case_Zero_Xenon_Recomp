#pragma once
// The 5x7 bitmap font every host-drawn screen uses: the launcher, the settings panel, the
// debug menu, the first-run progress window and the F6 graph. It is its own file so that
// host/settings_menu.cpp can lay a menu out, and tools/settings_menu_test.cpp can check
// that layout, without SDL or a window.

// 35 characters of '0'/'1', five columns by seven rows, top row first. nullptr for a
// character the font does not have (a space included), which draws as a gap. Lower case
// draws as upper case.
const char* UiGlyph(char c);

// PlayStation's face buttons, as strings of one character each.
inline constexpr char kUiCross[] = "\x01", kUiCircle[] = "\x02", kUiTriangle[] = "\x03";
