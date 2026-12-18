// See mac_app_icon.h for why this exists.

#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>

#include "mac_app_icon.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace
{
// Apple's macOS 11+ app icon grid, in pixels of the 1024 master: the rounded-square body
// is 824 wide, centred (a 100 px margin each side, which the drop shadow falls into),
// with a corner radius of ~185.4. CGPath's rounded rect uses circular corners rather than
// Apple's continuous ones; at icon sizes the difference is a pixel or two at the corner.
constexpr CGFloat kCanvas = 1024.0;
constexpr CGFloat kBody = 824.0;
constexpr CGFloat kRadius = 185.4;

CGImageRef LoadPng(const std::filesystem::path& file)
{
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.c_str()]];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (!src)
        return nullptr;
    CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
    CFRelease(src);
    return img;
}

// The centred square of the art, drawn into the icon body with a soft shadow beneath.
// Returns a +1 CGImage, or null.
CGImageRef BuildIcon(CGImageRef art)
{
    const size_t w = CGImageGetWidth(art), h = CGImageGetHeight(art);
    const size_t side = std::min(w, h);
    if (side == 0)
        return nullptr;
    const CGRect crop = CGRectMake(CGFloat((w - side) / 2), CGFloat((h - side) / 2),
                                   CGFloat(side), CGFloat(side));
    CGImageRef square = CGImageCreateWithImageInRect(art, crop);
    if (!square)
        return nullptr;

    CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(nullptr, size_t(kCanvas), size_t(kCanvas), 8, 0,
                                             srgb, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(srgb);
    if (!ctx)
    {
        CGImageRelease(square);
        return nullptr;
    }
    CGContextClearRect(ctx, CGRectMake(0, 0, kCanvas, kCanvas));
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);

    const CGFloat m = (kCanvas - kBody) / 2.0;
    const CGRect body = CGRectMake(m, m, kBody, kBody);
    CGPathRef shape = CGPathCreateWithRoundedRect(body, kRadius, kRadius, nullptr);

    // The shadow: the body's shape filled once with a shadow attached (CG's y axis points
    // up, so a negative offset puts it below), then the art drawn over it, clipped.
    CGContextSaveGState(ctx);
    CGColorRef shadow = CGColorCreateSRGB(0, 0, 0, 0.30);
    CGContextSetShadowWithColor(ctx, CGSizeMake(0, -10), 28, shadow);
    CGColorRelease(shadow);
    CGContextAddPath(ctx, shape);
    CGContextSetRGBFillColor(ctx, 0, 0, 0, 1);
    CGContextFillPath(ctx);
    CGContextRestoreGState(ctx);

    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, shape);
    CGContextClip(ctx);
    CGContextDrawImage(ctx, body, square);
    CGContextRestoreGState(ctx);

    CGPathRelease(shape);
    CGImageRelease(square);
    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}
}

namespace MacAppIcon
{
bool BundleHasCustomIcon()
{
    @autoreleasepool
    {
        NSString* bundle = [[NSBundle mainBundle] bundlePath];
        return [[bundle pathExtension] isEqualToString:@"app"] &&
               [[NSFileManager defaultManager]
                   fileExistsAtPath:[bundle stringByAppendingPathComponent:@"Icon\r"]];
    }
}

void EnsureFromGameData(const std::filesystem::path& gameDir)
{
    @autoreleasepool
    {
        const char* off = getenv("CZ_NO_APP_ICON");
        if (off && *off && *off != '0')
        {
            fprintf(stderr, "[appicon] off (CZ_NO_APP_ICON)\n");
            return;
        }
        NSString* bundle = [[NSBundle mainBundle] bundlePath];
        if (![[bundle pathExtension] isEqualToString:@"app"])
            return;  // a dev build: there is no bundle to give an icon to
        NSFileManager* fm = [NSFileManager defaultManager];
        if ([fm fileExistsAtPath:[bundle stringByAppendingPathComponent:@"Icon\r"]])
            return;  // already has a custom icon: ours from an earlier run, or the player's
        if (![fm isWritableFileAtPath:bundle])
        {
            fprintf(stderr, "[appicon] %s is not writable (a disk image?) — keeping the "
                            "generic icon\n", [bundle UTF8String]);
            return;
        }
        const std::filesystem::path artFile = gameDir / "X_IMAGEID_GAME_BOXART.PNG";
        CGImageRef art = LoadPng(artFile);
        if (!art)
        {
            fprintf(stderr, "[appicon] cannot read %s — keeping the generic icon\n",
                    artFile.c_str());
            return;
        }
        const size_t aw = CGImageGetWidth(art), ah = CGImageGetHeight(art);
        CGImageRef icon = BuildIcon(art);
        CGImageRelease(art);
        if (!icon)
        {
            fprintf(stderr, "[appicon] could not compose the icon — keeping the generic "
                            "icon\n");
            return;
        }
        // 1024 px at 512 pt: the @2x master, from which Finder derives every size.
        NSImage* img = [[NSImage alloc] initWithCGImage:icon size:NSMakeSize(512, 512)];
        CGImageRelease(icon);
        const BOOL ok = [[NSWorkspace sharedWorkspace] setIcon:img forFile:bundle options:0];
        // The launcher window opened before the icon existed, so on this first run the
        // Dock already holds window.cpp's 64x64 tile. Hand it the new icon itself: nil
        // would restore the icon AppKit read from the bundle at launch, which on a first
        // run is the generic one (measured: the Dock kept the old icon until a relaunch).
        if (ok)
            [NSApp setApplicationIconImage:img];
        if (ok)
            fprintf(stderr, "[appicon] set the app icon from the centred %zux%zu square of "
                            "%s (CZ_NO_APP_ICON=1 is the off switch)\n",
                    std::min(aw, ah), std::min(aw, ah), artFile.filename().c_str());
        else
            fprintf(stderr, "[appicon] NSWorkspace refused to set the icon on %s — keeping "
                            "the generic icon\n", [bundle UTF8String]);
    }
}
}
