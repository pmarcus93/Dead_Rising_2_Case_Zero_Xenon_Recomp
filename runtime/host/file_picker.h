#pragma once
// The system's own "open file" window, for the launcher's INSTALL THE GAME button.
//
// Dragging a file onto a window is the one gesture a pad, a Steam Deck and some Wayland
// desktops cannot make, and until this existed it was the launcher's only way in. SDL2 has
// no file dialog, so this is one call per system:
//   Windows  IFileOpenDialog
//   macOS    NSOpenPanel (file_picker_mac.mm), which takes a folder as well as a file
//   Linux    zenity or kdialog, whichever the desktop has
#include <filesystem>
#include <functional>

namespace FilePicker
{
enum class Answer
{
    Picked,
    Cancelled,
    NoPicker,   // nothing on this system can show one
};

// Call on the main thread; returns when the player has answered. `owner` is the HWND on
// Windows and unused elsewhere. `keepAlive` is called while waiting where the wait is ours
// to do (Linux), so the launcher keeps answering its desktop.
Answer Open(void* owner, const std::function<void()>& keepAlive, std::filesystem::path& out);
} // namespace FilePicker
