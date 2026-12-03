// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "SimEngine.h"

namespace galaxy {

class AudioCapture;

// Turns the sound the computer is playing into a gentle wave across each galaxy.
//
// Every galaxy listens to its own range of frequencies (see range) and shows it
// the way a spectrum analyser would, laid out along its radius: the low end of
// the range sits at the nucleus and the high end at the tips of the arms. Where
// a frequency is sounding, the stars at that radius respond.
//
// The golden primary takes the range of a singing voice and the white companion
// that of a speaking voice. Those ranges overlap almost entirely, so the two are
// also weighted by whether the sound is more like music or more like speech
// (see the "music" estimate in the .cpp).
//
// Levels are measured against each range's own recent peak, so the wave is the
// same size whatever the volume.
class AudioPulse {
public:
    static constexpr int   kSpectrum = 24;    // samples across a galaxy's frequency range
    static constexpr int   kProfile  = 40;    // samples in a galaxy's radial profile
    static constexpr float kReach    = 1.8f;  // the wave has died out this many disc radii from the nucleus
    static constexpr float kEdge     = 1.0f;  // the top of the range sits this many disc radii out

    AudioPulse();
    ~AudioPulse();

    // The one that listens to the speakers, shared by every screen.
    static AudioPulse& live();

    // Live only. 'enabled' is whether anything reacts to sound at all; 'awake'
    // is whether frames are being drawn right now. Capture starts the first time
    // both are true, pauses while asleep, and is dropped when disabled.
    void configure(bool enabled, bool awake);
    // Live only: analyse the sound since the last call. Once per frame.
    void update(float dt);

    // Replace what is heard with a made-up, slowly moving spectrum as it would
    // stand at time t, for repeatable test renders. 'bpm' sets how fast it moves.
    void synthesize(double t, double bpm);

    // True while nothing is sounding.
    bool idle() const { return m_idle; }
    // Changes whenever the levels do.
    uint64_t serial() const { return m_serial; }
    // Smoothed overall loudness, 0..1 relative to the recent peak.
    float level() const { return m_level; }
    // How much the sound resembles music (1) rather than speech (0).
    float music() const { return m_music; }

    // One galaxy's wave right now, as kProfile values evenly spaced from the
    // nucleus out to kReach disc radii. 'level' is how strongly each radius is
    // sounding (0..1); 'wave' is the same with the galaxy's average taken out, so
    // it swings both ways and moves nothing overall. Returns that average.
    float profile(int galaxy, float* level, float* wave) const;

    // The frequencies a galaxy listens to, in Hz.
    static void range(int galaxy, float& lo, float& hi);

    // One line on what is being heard, for the wallpaper's self-check.
    std::string describe() const;

private:
    static constexpr int kFft   = 2048;
    static constexpr int kBands = 56; // sixth-octave bands from 25 Hz to 16 kHz

    void analyse(float dt, float* band, float& overall, float& bass);
    void transform(const float* wave);
    void settle();

    std::shared_ptr<AudioCapture> m_capture;

    std::vector<float> m_window, m_cos, m_sin, m_re, m_im, m_wave, m_power;
    std::vector<int> m_bitrev;

    float m_bandAvg[kBands] = {};        // each band's average over the last second or two
    float m_peak[kGalaxies] = {};        // loudest each galaxy's range has been lately
    float m_env[kGalaxies][kSpectrum] = {}; // what each galaxy shows now, low end first
    float m_top[kGalaxies] = {};         // highest each galaxy's level has been in the last couple of seconds

    float m_overallPeak = 0.f;
    float m_overallAvg  = 0.f;
    float m_loudness    = 0.f;
    float m_level       = 0.f;

    // Music or speech
    float m_lowShare  = 0.2f;  // how often the sound drops well below its own average
    float m_bassShare = 0.f;   // how much of the energy is deep bass
    float m_music     = 0.5f;
    float m_silence   = 1.f;   // seconds of silence so far (starts as if it has been quiet a while)

    bool  m_idle  = true;
    bool  m_awake = false;
    uint64_t m_serial = 0;
};

} // namespace galaxy
