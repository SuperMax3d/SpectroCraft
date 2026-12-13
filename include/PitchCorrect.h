/*
 * PitchCorrect.h - the Music Sheet's Autotune (the #227 review): the pitch a
 * note is really sung or played at (a curve, drawn yellow on the spectrogram)
 * and its correction (drawn green: by default the note's own pitch, a flat
 * line), then the audio shifted so the first curve becomes the second.
 *
 *  - measure(): the pitch near a reference frequency, frame by frame, by the
 *    normalised difference of the signal with itself one period later (as in
 *    YIN), searched only a few semitones around the reference (no octave
 *    errors); 0 where nothing is periodic enough.
 *  - correct(): shifts the audio where the target differs from the measured
 *    pitch, and only there (Max's comment on PR #227: the rest of the sound
 *    is left exactly as it was, each corrected stretch crossfaded in where
 *    it matches the original best). Two engines:
 *      - SoundTouch (the default): the time-stretching engine of Audacity's
 *        Change Pitch (vendored in extern/soundtouch). The stretch is first
 *        resampled by the ratio, sample by sample (windowed sinc, so a varying
 *        ratio lands exactly where it is asked), then SoundTouch's WSOLA
 *        (TDStretch) brings it back to its length.
 *      - PSOLA: time-domain pitch-synchronous overlap-add: grains two periods
 *        long, cut one measured period apart, are laid down one target period
 *        apart, nearest in time, so the length and the timing stay; the voice's
 *        formants stay too. Where the ratio is 1 the grains sit where they
 *        were cut (the original comes out unchanged).
 *    The same processing serves every channel of a region. Made for one voice
 *    at a time.
 *
 * No UI and no Application here (the actions are src/ApplicationMusic.cpp).
 */
#pragma once

#include "MusicSheet.h"   // sc::music::Source

#include <vector>

namespace sc::pitchfix
{
/** A pitch curve: one value every `step` seconds from t0; 0 = no pitch there. */
struct Curve
{
    double t0 = 0.0;
    double step = 0.005;
    std::vector<float> hz;

    bool empty() const { return hz.empty(); }
    double timeOf (size_t i) const { return t0 + step * (double) i; }
    double endTime() const { return hz.empty() ? t0 : timeOf (hz.size() - 1); }
    /** Linear between neighbours; 0 when a neighbour has no pitch or t is outside. */
    double at (double t) const;
    bool operator== (const Curve& o) const { return t0 == o.t0 && step == o.step && hz == o.hz; }
};

/** The pitch of [t0, t1] within `maxSemitones` of refHz (see above). */
Curve measure (const sc::music::Source& src, double t0, double t1, double refHz, double step = 0.005,
               double maxSemitones = 3.0);

/** The median of the curve's pitched points (0 when it has none). */
double median (const Curve& c);

/** A correction for a measured curve: the flat line at targetHz (vibrato 0),
    the measured curve moved so its median sits on targetHz (vibrato 1), or in
    between (Max's comment on PR #227: the vibrato's strength, 0..1, scales the
    measured wobble around targetHz). Points without a pitch stay 0. */
Curve flatTarget (const Curve& measured, double targetHz, double vibrato);

/** How far Apply follows the green line (the Autotune's settings, Max's
    comment on PR #227): `strength` 0..1 of the way from the measured pitch to
    the target; `toleranceCents`: deviations up to this are left alone (only
    what is beyond it is corrected, so nothing jumps at its edge); `speedMs`:
    the time the correction takes to get there (a one-pole glide from no
    correction at the curve's start; 0 = at once; slower keeps more of the
    slides and the vibrato). */
struct Shaping
{
    double strength = 1.0;
    double speedMs = 0.0;
    double toleranceCents = 0.0;
    /** Apply gives the green line itself. */
    bool identity() const { return strength >= 1.0 && speedMs <= 0.0 && toleranceCents <= 0.0; }
    bool operator== (const Shaping& o) const
    {
        return strength == o.strength && speedMs == o.speedMs && toleranceCents == o.toleranceCents;
    }
};

/** The pitch Apply will give, on the measured curve's grid: the target as
    `shaping` lets it through (the target itself when shaping.identity()).
    Points without a measured or a target pitch stay 0. */
Curve shapeTarget (const Curve& measured, const Curve& target, const Shaping& shaping);

/** The engine correct() shifts the pitch with (see above). */
enum class Method { soundTouch = 0, psola = 1 };

/** Shifts `channels` (the same region of each channel, starting at
    regionStart seconds, at sampleRate) so the pitch follows `target` where
    `measured` has one; elsewhere the sound is left exactly as it was. The
    ratio eases to 1 over `fade` seconds at a corrected stretch's ends, and the
    stretch is crossfaded (over `fade`) into the original where the two match
    best, within the 0.1 s around it. */
void correct (std::vector<std::vector<float>>& channels, double sampleRate, double regionStart,
              const Curve& measured, const Curve& target, double fade = 0.015, Method method = Method::soundTouch);

/** The stretches correct() changes, as sample ranges of the region (the
    tests: everything outside them is left as it was). */
std::vector<std::pair<int64_t, int64_t>> correctedStretches (int64_t regionSamples, double sampleRate, double regionStart,
                                                             const Curve& measured, const Curve& target,
                                                             double fade = 0.015);
} // namespace sc::pitchfix
