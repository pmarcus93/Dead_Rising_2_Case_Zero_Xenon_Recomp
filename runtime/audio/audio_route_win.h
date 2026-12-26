#pragma once

#include <string>

// Keep the game's sound out of a controller's speaker on Windows (audio_route_win.cpp says how).
//
// The output to open, as SDL names it (UTF-8), or empty to follow the Windows default.
// Always called from one thread at a time.
std::string AudioRoute_Pick();
