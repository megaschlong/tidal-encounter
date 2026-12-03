// SPDX-License-Identifier: Apache-2.0
// From the Afterglow wallpaper, adapted for Tidal Encounter.
#pragma once

#include <memory>

namespace galaxy {

// Listens to whatever the computer is playing, by capturing the monitor of
// the default PipeWire output. One capture stream is shared by every
// wallpaper instance in the process.
//
// The stream is passive: it never keeps the sound card awake on its own, so
// when nothing is playing no audio arrives and read() returns silence.
class AudioCapture
{
public:
    // Starts capturing on first use; capture stops when the last user lets go.
    static std::shared_ptr<AudioCapture> instance();

    ~AudioCapture();
    AudioCapture(const AudioCapture &) = delete;
    AudioCapture &operator=(const AudioCapture &) = delete;

    // Fills 'out' with the 'count' most recent mono samples, ending
    // 'delaySeconds' before now. Returns the sample rate.
    //
    // Audio arrives from PipeWire in blocks. Instead of jumping a whole
    // block at a time, the read position trails one block behind and
    // advances with the clock, so consecutive calls see smoothly moving
    // audio. (That lag also roughly matches what the output device adds
    // before the sound is heard.)
    double read(float *out, int count, double delaySeconds = 0.0);

    // Pauses or resumes the stream, so nothing is copied while nobody looks.
    void setListening(bool on);

    // True if audio data arrived recently.
    bool active() const;

private:
    AudioCapture();
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace galaxy
