// SPDX-License-Identifier: MIT
#include "AudioPulse.h"
#include "AudioCapture.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace galaxy {

namespace {
constexpr float kPi = 3.14159265358979323846f;

// The frequencies each galaxy listens to, in Hz, low end at the nucleus.
//
// The golden primary has the range of a singing voice: the notes themselves
// (roughly 150 Hz to 1 kHz) and the overtones that carry a voice over a band,
// up to 5 kHz. The white companion has the range of speech: a speaking pitch
// starts lower (about 90 Hz) and what makes words intelligible ends at about
// 3.5 kHz. The satellites share out the whole audible range between them, each
// about two octaves wide, the larger galaxies lower.
struct Range { float lo, hi; };
constexpr Range kRange[kGalaxies] = {
    { 150.f,  5000.f}, // Golden primary: singing
    {  90.f,  3500.f}, // White companion: speech
    {  26.f,    95.f}, // Milky Way
    {  59.f,   215.f}, // Whirlpool
    { 134.f,   485.f}, // Sombrero
    { 202.f,   730.f}, // Giant elliptical
    { 304.f,  1096.f}, // Ring galaxy
    {2329.f,  8408.f}, // Starburst
    {1549.f,  5594.f}, // Magellanic irregular
    { 686.f,  2476.f}, // Red spiral
    {5262.f, 16000.f}, // Green pea
    { 456.f,  1647.f}, // Lavender spiral
    {  40.f,   143.f}, // Needle
    {1031.f,  3722.f}, // Polar ring
    {3500.f, 12637.f}, // Rose dwarf
    {  89.f,   323.f}, // Turquoise barred spiral
    {  33.f,   120.f}, // Fornax A
    {1900.f,  6860.f}, // Ringed companion
};

// Sixth-octave bands. Summing power over bands that widen with frequency also
// evens out the natural slope of music, which is much quieter per hertz at the
// top than at the bottom.
constexpr float kBandBase   = 25.f;
constexpr float kBandsPerOctave = 6.f;

// Quieter than this is treated as silence rather than turned up.
constexpr float kBandFloor    = 0.0002f;
constexpr float kOverallFloor = 0.001f;  // about -60 dB

// A galaxy only responds fully if its range holds at least this share of the
// overall loudness. Without it each range is measured against its own peak
// alone, and the faint spill of a bass drum into the treble would count as a
// full treble note.
constexpr float kRangeShare = 0.03f;

constexpr float kPeakDecay = 3.5f;   // seconds for a remembered peak to fall to 1/e
constexpr float kAvgTime   = 1.5f;   // averaging time for "how loud it has been lately"
constexpr float kLift      = 0.35f;  // how much of that average is taken off, so held notes settle and new ones stand out
constexpr float kAttack    = 0.035f; // rise
constexpr float kRelease   = 0.22f;  // fall
constexpr float kLevelAttack  = 0.12f;
constexpr float kLevelRelease = 0.6f;

// Music or speech. Speech keeps stopping: between words and syllables the level
// falls well below its own average a large part of the time, and there is next
// to nothing below 90 Hz. Music with a bass line or drums has deep bass, and
// music without (a lone singer, a guitar) is sustained. So the sound counts as
// speech when it both keeps stopping and has no deep bass, and as music otherwise.
constexpr float kFeatureTime  = 1.5f;  // seconds the two measures are averaged over
constexpr float kMusicTime    = 0.6f;  // how quickly the verdict moves
constexpr float kVoiceFloor   = 0.25f; // the "wrong" one of the main pair still responds this much

inline float clamp01(float v) { return std::max(0.f, std::min(1.f, v)); }
inline float smooth01(float e0, float e1, float x) {
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.f - 2.f * t);
}
inline float follow(float dt, float seconds) { return 1.f - std::exp(-dt / seconds); }
inline int clampGalaxy(int g) { return std::max(0, std::min(kGalaxies - 1, g)); }

// Where a frequency falls among the band centres (band i is centred on i).
inline float bandPosition(float hz) {
    return kBandsPerOctave * std::log2(hz / kBandBase) - 0.5f;
}
inline float sampleBands(const float* v, int count, float pos) {
    pos = std::max(0.f, std::min(float(count - 1), pos));
    const int i = std::min(int(pos), count - 2);
    return v[i] + (v[i + 1] - v[i]) * (pos - float(i));
}
} // namespace

AudioPulse::AudioPulse()
    : m_window(kFft), m_cos(kFft / 2), m_sin(kFft / 2), m_re(kFft), m_im(kFft), m_wave(kFft), m_power(kFft / 2), m_bitrev(kFft) {
    int bits = 0;
    while ((1 << bits) < kFft) ++bits;
    for (int i = 0; i < kFft; ++i) {
        m_window[i] = 0.5f - 0.5f * std::cos(2.f * kPi * float(i) / float(kFft));
        int r = 0;
        for (int b = 0; b < bits; ++b) r |= ((i >> b) & 1) << (bits - 1 - b);
        m_bitrev[i] = r;
    }
    for (int i = 0; i < kFft / 2; ++i) {
        m_cos[i] = std::cos(2.f * kPi * float(i) / float(kFft));
        m_sin[i] = -std::sin(2.f * kPi * float(i) / float(kFft));
    }
}

AudioPulse::~AudioPulse() = default;

AudioPulse& AudioPulse::live() {
    static AudioPulse p;
    return p;
}

void AudioPulse::range(int galaxy, float& lo, float& hi) {
    const Range& r = kRange[clampGalaxy(galaxy)];
    lo = r.lo;
    hi = r.hi;
}

void AudioPulse::settle() {
    std::memset(m_env, 0, sizeof(m_env));
    m_level = 0.f;
    m_idle = true;
    ++m_serial;
}

void AudioPulse::configure(bool enabled, bool awake) {
    // When frames stop, drop what was showing, or it would still be there
    // whenever the galaxies are next drawn.
    if (m_awake && !awake) settle();
    m_awake = awake;
    if (!enabled) {
        m_capture.reset();
        return;
    }
    if (!m_capture && awake) m_capture = AudioCapture::instance();
    if (m_capture) m_capture->setListening(awake);
}

// In-place FFT of the windowed wave into m_re / m_im.
void AudioPulse::transform(const float* wave) {
    for (int i = 0; i < kFft; ++i) {
        m_re[m_bitrev[i]] = wave[i] * m_window[i];
        m_im[m_bitrev[i]] = 0.f;
    }
    for (int size = 2; size <= kFft; size <<= 1) {
        const int half = size >> 1;
        const int stride = kFft / size;
        for (int start = 0; start < kFft; start += size) {
            for (int k = 0; k < half; ++k) {
                const float c = m_cos[k * stride], s = m_sin[k * stride];
                const int a = start + k, b = a + half;
                const float tr = m_re[b] * c - m_im[b] * s;
                const float ti = m_re[b] * s + m_im[b] * c;
                m_re[b] = m_re[a] - tr;
                m_im[b] = m_im[a] - ti;
                m_re[a] += tr;
                m_im[a] += ti;
            }
        }
    }
}

// How loud each sixth-octave band is right now, scaled so a full-scale sine
// reads about 1 in a band wide enough to hold it; also everything together, and
// the deep bass alone.
void AudioPulse::analyse(float dt, float* band, float& overall, float& bass) {
    std::fill(band, band + kBands, 0.f);
    overall = bass = 0.f;
    if (!m_capture || !m_capture->active()) return;

    static const auto edges = [] {
        std::vector<float> e(kBands + 1);
        for (int b = 0; b <= kBands; ++b)
            e[b] = kBandBase * std::pow(2.f, float(b) / kBandsPerOctave);
        return e;
    }();

    // A click that lands near the edge of the analysis window is almost windowed
    // away. At low frame rates the windows barely overlap, so look at more than
    // one per frame and keep the louder reading.
    const double hopSamples = double(dt) * 48000.0;
    const int looks = std::max(1, std::min(3, int(std::ceil(hopSamples / 900.0))));
    // A sine of amplitude 1 puts this much into its band after the Hann window.
    const float norm = 1.f / (float(kFft) * 0.25f * std::sqrt(1.5f));
    const int half = kFft / 2;

    for (int look = 0; look < looks; ++look) {
        const double rate = m_capture->read(m_wave.data(), kFft, double(dt) * double(look) / double(looks));
        transform(m_wave.data());
        m_power[0] = 0.f;
        for (int k = 1; k < half; ++k) m_power[k] = m_re[k] * m_re[k] + m_im[k] * m_im[k];

        // Power between two frequencies, treating each FFT bin as a slab half a
        // bin either side of its centre, so bands narrower than a bin still get
        // their fair share.
        const float binsPerHz = float(kFft) / float(rate);
        auto power = [&](float loHz, float hiHz) {
            const float b0 = std::max(0.5f, loHz * binsPerHz), b1 = std::min(float(half) - 0.5f, hiHz * binsPerHz);
            float sum = 0.f;
            for (int k = int(b0 + 0.5f); k <= int(b1 + 0.5f) && k < half; ++k) {
                const float cover = std::min(b1, float(k) + 0.5f) - std::max(b0, float(k) - 0.5f);
                if (cover > 0.f) sum += m_power[k] * cover;
            }
            return sum;
        };

        for (int b = 0; b < kBands; ++b) {
            band[b] = std::max(band[b], std::sqrt(power(edges[b], edges[b + 1])) * norm);
        }
        overall = std::max(overall, std::sqrt(power(30.f, 14000.f)) * norm);
        bass = std::max(bass, std::sqrt(power(30.f, 90.f)) * norm);
    }
}

void AudioPulse::update(float dt) {
    if (dt <= 0.f) return;
    const bool wasIdle = m_idle;

    float band[kBands], lifted[kBands], overall, bass;
    analyse(dt, band, overall, bass);
    for (int b = 0; b < kBands; ++b) {
        m_bandAvg[b] += (band[b] - m_bandAvg[b]) * follow(dt, kAvgTime);
        lifted[b] = std::max(0.f, band[b] - kLift * m_bandAvg[b]);
    }
    m_overallPeak = std::max(overall, m_overallPeak * std::exp(-dt / kPeakDecay));
    m_loudness = overall;

    // Music or speech?
    m_silence = overall < kOverallFloor ? m_silence + dt : 0.f;
    if (m_silence < 0.6f) { // a long silence says nothing either way
        const float f = follow(dt, kFeatureTime);
        m_lowShare += ((overall < 0.5f * m_overallAvg ? 1.f : 0.f) - m_lowShare) * f;
        if (overall >= kOverallFloor) m_bassShare += (bass * bass / (overall * overall) - m_bassShare) * f;
        m_overallAvg += (overall - m_overallAvg) * f;
        const float speech = smooth01(0.14f, 0.30f, m_lowShare) * (1.f - smooth01(0.02f, 0.10f, m_bassShare));
        m_music += ((1.f - speech) - m_music) * follow(dt, kMusicTime);
    }

    bool silent = true;
    for (int g = 0; g < kGalaxies; ++g) {
        const Range& r = kRange[g];
        const float p0 = bandPosition(r.lo), p1 = bandPosition(r.hi);
        float raw[kSpectrum], rangeMax = 0.f;
        for (int j = 0; j < kSpectrum; ++j) {
            const float pos = p0 + (p1 - p0) * float(j) / float(kSpectrum - 1);
            raw[j] = sampleBands(lifted, kBands, pos);
            rangeMax = std::max(rangeMax, sampleBands(band, kBands, pos));
        }
        m_peak[g] = std::max(rangeMax, m_peak[g] * std::exp(-dt / kPeakDecay));

        // The top of the spectrum is naturally fainter, so ask less of it.
        const float centre = std::sqrt(r.lo * r.hi);
        const float share = kRangeShare * std::max(0.25f, std::min(1.f, std::pow(2000.f / centre, 0.8f)));
        const float scale = std::max({m_peak[g], kBandFloor, m_overallPeak * share});
        const float gain = g == 0 ? kVoiceFloor + (1.f - kVoiceFloor) * m_music
                         : g == 1 ? kVoiceFloor + (1.f - kVoiceFloor) * (1.f - m_music)
                         : 1.f;

        float top = 0.f;
        for (int j = 0; j < kSpectrum; ++j) {
            const float target = clamp01((clamp01(raw[j] / scale) - 0.06f) / 0.94f) * gain;
            float& e = m_env[g][j];
            e += (target - e) * (target > e ? follow(dt, kAttack) : follow(dt, kRelease));
            if (e < 1e-3f && target <= 0.f) e = 0.f;
            if (e > 0.f) silent = false;
            top = std::max(top, e);
        }
        m_top[g] = std::max(top, m_top[g] * std::exp(-dt / 2.f));
    }

    const float target = clamp01(overall / std::max(m_overallPeak, kOverallFloor));
    m_level += (target - m_level) * (target > m_level ? follow(dt, kLevelAttack) : follow(dt, kLevelRelease));
    if (m_level < 1e-3f && target <= 0.f) m_level = 0.f;

    m_idle = silent && m_level <= 0.f;
    if (!m_idle || !wasIdle) ++m_serial;
}

std::string AudioPulse::describe() const {
    char buf[512];
    int n = std::snprintf(buf, sizeof(buf),
                          "capture %s, level %.2f, loudness %.4f, music %.2f (pauses %.2f, deep bass %.2f), recent peaks: gold %.2f, grey %.2f, satellites",
                          !m_capture ? "off" : (m_capture->active() ? "receiving" : "silent"),
                          m_level, m_loudness, m_music, m_lowShare, m_bassShare, m_top[0], m_top[1]);
    for (int g = kMainGalaxies; g < kGalaxies && n < int(sizeof(buf)); ++g)
        n += std::snprintf(buf + n, sizeof(buf) - size_t(n), " %.2f", m_top[g]);
    return buf;
}

void AudioPulse::synthesize(double t, double bpm) {
    const double speed = std::max(20.0, bpm) / 120.0;
    for (int g = 0; g < kGalaxies; ++g) {
        const float swell = t < 0.0 ? 0.f : 0.55f + 0.45f * float(std::sin(1.1 * speed * t + 0.9 * g));
        for (int j = 0; j < kSpectrum; ++j) {
            const double x = double(j) / double(kSpectrum - 1);
            const float a = float(std::sin(2.0 * double(kPi) * (1.4 * x - 0.45 * speed * t) + 1.7 * g));
            m_env[g][j] = a > 0.f ? a * a * swell : 0.f;
        }
    }
    m_level = t < 0.0 ? 0.f : 0.6f;
    m_idle = false;
    ++m_serial;
}

float AudioPulse::profile(int galaxy, float* level, float* wave) const {
    const float* env = m_env[clampGalaxy(galaxy)];
    float mean = 0.f;
    for (int j = 0; j < kSpectrum; ++j) mean += env[j];
    mean /= float(kSpectrum);
    for (int k = 0; k < kProfile; ++k) {
        const float rn = kReach * float(k) / float(kProfile - 1);
        const float e = sampleBands(env, kSpectrum, std::min(1.f, rn / kEdge) * float(kSpectrum - 1));
        // Stars torn clear of their galaxy sit it out, and the nucleus stays put.
        const float fade = 1.f - smooth01(kEdge * 1.05f, kReach, rn);
        level[k] = e * fade;
        wave[k] = (e - mean) * fade * smooth01(0.02f, 0.15f, rn);
    }
    return mean;
}

} // namespace galaxy
