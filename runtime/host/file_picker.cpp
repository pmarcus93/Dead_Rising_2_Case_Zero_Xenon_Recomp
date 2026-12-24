// See file_picker.h. macOS's half is file_picker_mac.mm.
#include "file_picker.h"
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#if defined(_WIN32)

#include <windows.h>

// The COM headers still spell pointers `FAR *` and `NEAR *`; windows.h makes those `far`
// and `near`, and win_compat.h has taken both away.
#undef FAR
#undef NEAR
#define FAR
#define NEAR
#include <objbase.h>
#include <shobjidl.h>

namespace FilePicker
{
Answer Open(void* owner, const std::function<void()>&, std::filesystem::path& out)
{
    // S_FALSE when SDL has already done it on this thread; either way it must be undone.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    Answer answer = Answer::NoPicker;
    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&dialog))))
    {
        // No file type filter: the package's name is a hash with no extension.
        DWORD options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR);
        dialog->SetTitle(L"Dead Rising 2: Case Zero");
        const HRESULT shown = dialog->Show(static_cast<HWND>(owner));
        if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED))
            answer = Answer::Cancelled;
        IShellItem* item = nullptr;
        PWSTR path = nullptr;
        if (SUCCEEDED(shown) && SUCCEEDED(dialog->GetResult(&item)))
        {
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            {
                out = path;
                answer = Answer::Picked;
                CoTaskMemFree(path);
            }
            item->Release();
        }
        dialog->Release();
    }
    if (SUCCEEDED(com))
        CoUninitialize();
    return answer;
}
} // namespace FilePicker

#elif defined(__APPLE__) && TARGET_OS_IPHONE

// The iPad app has no launcher: the game's data is copied into its Documents folder.
namespace FilePicker
{
Answer Open(void*, const std::function<void()>&, std::filesystem::path&)
{
    return Answer::NoPicker;
}
} // namespace FilePicker

#elif !defined(__APPLE__)

#include <sys/wait.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

namespace FilePicker
{
Answer Open(void*, const std::function<void()>& keepAlive, std::filesystem::path& out)
{
    // The desktop's own tool first. An AppImage points LD_LIBRARY_PATH at the libraries
    // it carries, which a system program must not load. 127 = neither is installed.
    static const char kAsk[] =
        "unset LD_LIBRARY_PATH LD_PRELOAD\n"
        "case \"$XDG_CURRENT_DESKTOP\" in\n"
        "  *KDE*) set -- kdialog zenity ;;\n"
        "  *) set -- zenity kdialog ;;\n"
        "esac\n"
        "for tool in \"$@\"; do\n"
        "  command -v $tool >/dev/null 2>&1 || continue\n"
        "  case $tool in\n"
        "    zenity) exec zenity --file-selection --title='Dead Rising 2: Case Zero' ;;\n"
        "    kdialog) exec kdialog --title 'Dead Rising 2: Case Zero' --getopenfilename \"$HOME\" ;;\n"
        "  esac\n"
        "done\n"
        "exit 127\n";
    std::string answer;
    int status = -1;
    std::atomic<bool> done{ false };
    // On its own thread because the wait is the player's: a window that stops answering
    // for as long as somebody looks for a file gets offered to be killed.
    std::thread wait([&] {
        if (FILE* p = popen(kAsk, "r"))
        {
            char part[512];
            while (fgets(part, sizeof part, p))
                answer += part;
            status = pclose(p);
        }
        done = true;
    });
    while (!done)
    {
        keepAlive();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    wait.join();
    while (!answer.empty() && answer.back() == '\n')
        answer.pop_back();
    const int code = status != -1 && WIFEXITED(status) ? WEXITSTATUS(status) : 127;
    if (code == 0 && !answer.empty())
    {
        out = answer;
        return Answer::Picked;
    }
    return code == 0 || code == 1 ? Answer::Cancelled : Answer::NoPicker;
}
} // namespace FilePicker

#endif
