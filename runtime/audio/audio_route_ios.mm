// Where the iPad plays the game's sound, and the one place it must not: a game controller.
//
// WHY. A DualSense on a USB cable is also a sound card. iPadOS plays through whatever sound
// device was connected last, so plugging the pad in moved the game's sound to it.
//
// HOW. An app cannot choose its output on iPadOS; it can only ask for the built-in speaker,
// and only in the category for apps that play AND record (nothing here records, and no
// permission is asked for). So the category is changed only while a pad has the sound, and
// put back when a device goes away. Headphones, AirPlay and other USB sound are left alone.
//
// CZ_PAD_SPEAKER=1 lets the pad have the sound: the control arm. Every route is logged.
#import <AVFAudio/AVFAudio.h>
#import <Foundation/Foundation.h>

#include <cstdio>
#include <cstdlib>

#include "audio_route_ios.h"

namespace {

int (*g_queuedFrames)() = nullptr;
bool g_onSpeaker = false;      // we asked for the speaker; route queue only
dispatch_queue_t g_queue;      // the session calls can block, so never on the window thread

bool IsPad(AVAudioSessionPortDescription* p)
{
    if (![p.portType isEqualToString:AVAudioSessionPortUSBAudio])
        return false;
    for (NSString* name in @[ @"DualSense", @"DualShock", @"Wireless Controller" ])
        if ([p.portName localizedCaseInsensitiveContainsString:name])
            return true;
    return false;
}

void LogRoute(const char* why)
{
    AVAudioSession* s = AVAudioSession.sharedInstance;
    NSMutableString* out = [NSMutableString string];
    for (AVAudioSessionPortDescription* p in s.currentRoute.outputs)
        [out appendFormat:@" %@ '%@'", p.portType, p.portName];
    fprintf(stderr, "[audio] route (%s):%s; %s, %.0f Hz, volume %.2f, %d frames queued\n", why,
            out.length ? out.UTF8String : " none", s.category.UTF8String, s.sampleRate,
            s.outputVolume, g_queuedFrames());
}

void Apply(bool deviceGone)
{
    static const bool allowPad = getenv("CZ_PAD_SPEAKER") != nullptr;
    if (allowPad)
        return;
    AVAudioSession* s = AVAudioSession.sharedInstance;
    NSError* err = nil;
    bool pad = false;
    for (AVAudioSessionPortDescription* p in s.currentRoute.outputs)
        pad |= IsPad(p);
    if (pad)
    {
        const AVAudioSessionCategoryOptions options =
            AVAudioSessionCategoryOptionMixWithOthers |
            AVAudioSessionCategoryOptionDefaultToSpeaker |
            AVAudioSessionCategoryOptionAllowBluetoothA2DP |
            AVAudioSessionCategoryOptionAllowAirPlay;
        const bool ok = [s setCategory:AVAudioSessionCategoryPlayAndRecord
                                  mode:AVAudioSessionModeDefault options:options error:&err] &&
                        [s overrideOutputAudioPort:AVAudioSessionPortOverrideSpeaker error:&err];
        g_onSpeaker = true;
        fprintf(stderr, "[audio] the controller had the sound; asked for the iPad's speaker: %s\n",
                ok ? "ok" : err.localizedDescription.UTF8String);
    }
    else if (g_onSpeaker && deviceGone)
    {
        // As SDL set it. If the pad is still there the sound goes to it, and that change
        // brings us back to the branch above.
        g_onSpeaker = false;
        if (![s setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault
                    options:AVAudioSessionCategoryOptionMixWithOthers |
                            AVAudioSessionCategoryOptionDuckOthers
                      error:&err])
            fprintf(stderr, "[audio] could not restore the audio session: %s\n",
                    err.localizedDescription.UTF8String);
    }
}

} // namespace

void AudioRoute_Watch(int (*queuedFrames)())
{
    g_queuedFrames = queuedFrames;
    g_queue = dispatch_queue_create("cz.audio-route", DISPATCH_QUEUE_SERIAL);
    [NSNotificationCenter.defaultCenter
        addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:nil
                usingBlock:^(NSNotification* note) {
        const NSUInteger reason =
            [note.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue];
        dispatch_async(g_queue, ^{
            char why[32];
            snprintf(why, sizeof why, "change, reason %u", unsigned(reason));
            LogRoute(why);
            Apply(reason == AVAudioSessionRouteChangeReasonOldDeviceUnavailable);
        });
        // A queue that stays full means the player stopped, not that it plays elsewhere.
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), g_queue, ^{
            LogRoute("2 s later");
        });
    }];
    dispatch_async(g_queue, ^{
        LogRoute("start");
        Apply(false);
    });
}
