// MetalFX spatial upscaler — see metalfx_upscaler.h for why this exists and the
// synchronisation contract. Objective-C++ because MetalFX has no C API; compiled with ARC
// off (this target never enables it), so every object we keep is retained by hand.
#include "metalfx_upscaler.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>

#include <cstdio>

namespace metalfx
{
namespace
{
id<MTLCommandQueue> g_queue = nil;
id<MTLFXSpatialScaler> g_scaler = nil;
// What g_scaler was built for. A scaler's sizes and formats are fixed at creation, so any
// change rebuilds it — which happens on a window resize or a resolution change, never per
// frame in steady state.
uint32_t g_inW = 0, g_inH = 0, g_outW = 0, g_outH = 0;
MTLPixelFormat g_inFmt = MTLPixelFormatInvalid, g_outFmt = MTLPixelFormatInvalid;
uint64_t g_encodes = 0;
bool g_failedOnce = false;

void FailOnce(const char* why)
{
    if (g_failedOnce)
        return;
    g_failedOnce = true;
    fprintf(stderr, "[metalfx] upscale NOT done: %s — presenting with the bilinear blit\n",
            why);
}

bool BuildScaler(id<MTLDevice> dev, id<MTLTexture> in, id<MTLTexture> out)
{
    if (g_scaler && g_inW == in.width && g_inH == in.height && g_outW == out.width &&
        g_outH == out.height && g_inFmt == in.pixelFormat && g_outFmt == out.pixelFormat)
        return true;
    if (g_scaler)
    {
        [g_scaler release];
        g_scaler = nil;
    }
    MTLFXSpatialScalerDescriptor* d = [[MTLFXSpatialScalerDescriptor alloc] init];
    d.inputWidth = in.width;
    d.inputHeight = in.height;
    d.outputWidth = out.width;
    d.outputHeight = out.height;
    d.colorTextureFormat = in.pixelFormat;
    d.outputTextureFormat = out.pixelFormat;
    // The frame is display-referred 8-bit (gamma-encoded, 0..1), which is what PERCEPTUAL
    // means; LINEAR would be right only for a linear-light HDR buffer.
    d.colorProcessingMode = MTLFXSpatialScalerColorProcessingModePerceptual;
    g_scaler = [d newSpatialScalerWithDevice:dev];
    [d release];
    if (!g_scaler)
    {
        FailOnce("newSpatialScalerWithDevice returned nil");
        return false;
    }
    // The scaler states the usages it needs; a texture missing one is a silent wrong
    // result at best, so check rather than trust the Vulkan-side usage mapping.
    if ((in.usage & g_scaler.colorTextureUsage) != g_scaler.colorTextureUsage ||
        (out.usage & g_scaler.outputTextureUsage) != g_scaler.outputTextureUsage)
    {
        fprintf(stderr,
                "[metalfx] texture usage mismatch: input has 0x%lx needs 0x%lx, output has "
                "0x%lx needs 0x%lx\n",
                (unsigned long)in.usage, (unsigned long)g_scaler.colorTextureUsage,
                (unsigned long)out.usage, (unsigned long)g_scaler.outputTextureUsage);
        [g_scaler release];
        g_scaler = nil;
        FailOnce("a texture lacks a usage the scaler requires");
        return false;
    }
    g_inW = uint32_t(in.width);
    g_inH = uint32_t(in.height);
    g_outW = uint32_t(out.width);
    g_outH = uint32_t(out.height);
    g_inFmt = in.pixelFormat;
    g_outFmt = out.pixelFormat;
    fprintf(stderr, "[metalfx] spatial scaler built: %ux%u -> %ux%u (%.2fx)\n", g_inW, g_inH,
            g_outW, g_outH, double(g_outW) / double(g_inW));
    return true;
}
} // namespace

bool Supported(void* mtlDevice)
{
    // A pool of its own: this runs once on the renderer's init thread, a std::thread with
    // no pool, and dev.name below is autoreleased.
    @autoreleasepool
    {
    id<MTLDevice> dev = (__bridge id<MTLDevice>)mtlDevice;
    bool ok = false;
    const char* why = "no Metal device";
    if (dev)
    {
        if (@available(macOS 13.0, *))
        {
            ok = [MTLFXSpatialScalerDescriptor supportsDevice:dev];
            why = ok ? "supported" : "this GPU does not support spatial scaling";
        }
        else
            why = "needs macOS 13 or later";
    }
    fprintf(stderr, "[metalfx] spatial scaler on %s: %s\n",
            dev ? dev.name.UTF8String : "(none)", why);
    return ok;
    }
}

bool Encode(void* mtlDevice, void* inTex, uint32_t inW, uint32_t inH, void* outTex,
            uint32_t outW, uint32_t outH, void* sharedEvent, uint64_t waitValue,
            uint64_t signalValue)
{
    @autoreleasepool
    {
        id<MTLDevice> dev = (__bridge id<MTLDevice>)mtlDevice;
        id<MTLTexture> in = (__bridge id<MTLTexture>)inTex;
        id<MTLTexture> out = (__bridge id<MTLTexture>)outTex;
        id<MTLSharedEvent> ev = (__bridge id<MTLSharedEvent>)sharedEvent;
        if (!dev || !in || !out || !ev)
        {
            FailOnce("a Metal object could not be exported from Vulkan");
            return false;
        }
        if (!g_queue)
        {
            g_queue = [dev newCommandQueue];
            g_queue.label = @"cz MetalFX";
        }
        if (!g_queue || !BuildScaler(dev, in, out))
            return false;
        id<MTLCommandBuffer> cb = [g_queue commandBuffer];
        cb.label = @"cz MetalFX spatial upscale";
        [cb encodeWaitForEvent:ev value:waitValue];
        g_scaler.colorTexture = in;
        g_scaler.outputTexture = out;
        g_scaler.inputContentWidth = inW;
        g_scaler.inputContentHeight = inH;
        [g_scaler encodeToCommandBuffer:cb];
        [cb encodeSignalEvent:ev value:signalValue];
        [cb commit];
        (void)outW;
        (void)outH;
        ++g_encodes;
        return true;
    }
}

void Release()
{
    if (!g_scaler)
        return;
    [g_scaler release];
    g_scaler = nil;
    g_inW = g_inH = g_outW = g_outH = 0;
    g_inFmt = g_outFmt = MTLPixelFormatInvalid;
}

uint64_t EncodeCount()
{
    return g_encodes;
}
} // namespace metalfx
