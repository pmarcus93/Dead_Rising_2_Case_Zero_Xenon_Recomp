#pragma once

// Keep the iPad's sound out of a controller's speaker (audio_route_ios.mm says how).
// Call once, after the output device is open: SDL sets the audio session up as it opens.
// `queuedFrames` is what is still waiting to be played, for the log.
void AudioRoute_Watch(int (*queuedFrames)());
