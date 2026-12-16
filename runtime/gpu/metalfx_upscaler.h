#pragma once
// MetalFX SPATIAL UPSCALING for the macOS present path (the settings panel's METALFX
// UPSCALING row; CZ_VK_METALFX=0/1 overrides it).
//
// WHY THIS EXISTS. On Apple silicon the crowd frame is GPU-bound once VSync is off, so the
// way to buy frame time is to render fewer pixels. The renderer could already render below
// the window's size, but it stretched the result with one bilinear vkCmdBlitImage, which
// looks soft. MetalFX's spatial scaler is Apple's edge-aware upscaler; it needs no motion
// vectors (this title produces none), so it is the variant that fits.
//
// WHY IT IS A SEPARATE TRANSLATION UNIT. MetalFX is an Objective-C API and the renderer is
// plain C++ over Vulkan. MoltenVK's VK_EXT_metal_objects hands us the Metal objects behind
// Vulkan ones (the MTLDevice, the MTLTexture behind a VkImage, the MTLSharedEvent behind a
// timeline VkSemaphore) as opaque pointers, and this interface takes exactly those, so the
// renderer never includes an Objective-C header.
//
// THE SYNCHRONISATION CONTRACT. The encode waits on `sharedEvent` reaching `waitValue`
// (signalled by the Vulkan submit that produced the input), runs the scaler, then signals
// `signalValue` (waited on by the Vulkan submit that presents the output). It runs on its
// OWN MTLCommandQueue: MoltenVK commits Vulkan work to its queue asynchronously, so a
// command buffer of ours on that same queue could be committed ahead of the work it waits
// for and stall the queue behind an event that can never be signalled.
//
// Compiled only on macOS (CMakeLists.txt); every caller sits under `#if defined(__APPLE__)`.

#include <cstdint>

namespace metalfx
{
// macOS 13+ and +[MTLFXSpatialScalerDescriptor supportsDevice:] for this MTLDevice. Also
// prints the one line that says which way it went, once.
bool Supported(void* mtlDevice);

// Encode one upscale of `inTex` (content inW x inH) into all of `outTex`. Returns
// false, having committed NOTHING (so `signalValue` will never be signalled), if the scaler
// cannot be built or a texture lacks a usage the scaler requires; the reason is printed
// once. The caller must then not wait on `signalValue`.
bool Encode(void* mtlDevice, void* inTex, uint32_t inW, uint32_t inH, void* outTex,
            void* sharedEvent, uint64_t waitValue, uint64_t signalValue);

// Drop the scaler (and the two textures it holds from its last encode) while MetalFX is
// not in use. Safe at any time: a committed command buffer retains what it encoded. The
// next Encode rebuilds the scaler, which costs a few milliseconds once.
void Release();

// How many upscales were committed, for the stats line.
uint64_t EncodeCount();

// True when the last scaler build FAILED for textures of these sizes (formats are part of
// the internal key; the renderer's are fixed). The renderer checks this before splitting
// a frame, so a scaler that cannot be built costs nothing after its first failure; a size
// change retries. Release() does not clear it.
bool FailedFor(uint32_t inW, uint32_t inH, uint32_t outW, uint32_t outH);
} // namespace metalfx
