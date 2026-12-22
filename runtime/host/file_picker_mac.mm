// See file_picker.h.
#include "file_picker.h"

#import <AppKit/AppKit.h>

namespace FilePicker
{
Answer Open(void*, const std::function<void()>&, std::filesystem::path& out)
{
    @autoreleasepool
    {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = YES;
        panel.allowsMultipleSelection = NO;
        if ([panel runModal] != NSModalResponseOK || !panel.URL.fileSystemRepresentation)
            return Answer::Cancelled;
        out = panel.URL.fileSystemRepresentation;
        return Answer::Picked;
    }
}
} // namespace FilePicker
