// The console's "select storage device" prompts stay hidden. See storage_device_button.cpp.
#pragma once

#include <cstdint>

struct PPCContext;

// Called by the sub_824D6600 hook (pc_options.cpp) after the Options screen has set itself
// up. `screen` is the screen object that function was given.
void StorageDeviceButton_HideInOptions(PPCContext& ctx, uint8_t* base, uint32_t screen);
