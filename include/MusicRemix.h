#pragma once
// SpectroCraft - Smart Music Remix: another duration for a piece of music by
// leaving out or playing again whole passages of it (issue #317).
//
// The music is cut at its beats. For every beat and every distance, the sound
// around the beat is correlated with the sound that far away in the same piece
// (chords, tone colour and level, beat by beat over a few beats before and
// after): where the two are alike, the player can go from one place to the
// other without the listener noticing. A passage between two such places can
// be left out, or played again. One pass of dynamic programming then takes the
// passages, never overlapping, whose joins are heard the least in all and
// whose lengths add up to the duration asked for. The joins are lined up on the
// waveform and crossfaded by the content-aware time scaling engine.
//
// The parts are long published: onset strength and beats by dynamic
// programming (D. Ellis, "Beat Tracking by Dynamic Programming", 2007), the
// self-similarity of a piece (J. Foote, 1999), and loops of least-noticed jumps
// put together to an exact length (A. Schoedl et al., "Video Textures", 2000).
//
// No UI and no Application here.

#include "ContentAwareTimeScale.h"

#include <cstdint>
#include <vector>

namespace sc { namespace remix {

constexpr int kBands = 20;                      // log-spaced levels, for each half of a beat
constexpr int kDims = 2 * kBands + 12;          // and one chroma vector per beat

struct Analysis
{
    double rate = 0.0;
    int64_t span = 0;                 // samples in the range
    double bpm = 0.0;
    double pulse = 0.0;               // how clear the beat is, 0 (none found: an even grid) to 1
    int barBeats = 4;                 // the metre: beats after which the music resembles itself the most
    std::vector<int64_t> beats;       // the units' limits: unit u is [beats[u], beats[u+1])
    std::vector<float> features;      // kDims per unit, scaled so that a distance of 1 is clearly another sound

    int units() const { return beats.size() > 1 ? (int) beats.size() - 1 : 0; }
    const float* unit (int u) const { return features.data() + (size_t) u * kDims; }
};

struct Settings
{
    int matchBeats = 8;        // how much music is compared around a jump (half before, half after)
    int minSectionBars = 2;    // the least music between two jumps, and the shortest passage repeated
    int maxRepeats = 3;        // a passage is played again at most this often
    bool keepBars = true;      // jumps go by whole bars only
    bool keepEnds = true;      // the first and last bars stay as they are
};

struct Plan
{
    std::vector<cat::Edit> edits;    // passages removed or repeated, at the beats
    std::vector<double> matches;     // of each one's join: 100 (the same music) down to 0
    int64_t delta = 0;               // samples added (negative: removed)
    bool reached = false;            // within 5 % (or a part of a bar) of the duration asked for

    double worstMatch() const;
    double meanMatch() const;
};

/** The longest range that can be analysed, in seconds. */
constexpr double kMaxSeconds = 20.0 * 60.0;

/** Beats, metre and what every beat sounds like. False when the range is too
    short (under 8 beats) or longer than kMaxSeconds. */
bool analyze (const std::vector<std::vector<float>>& chans, int nchans, double rate, Analysis& out);

/** The passages to leave out (deltaSamples < 0) or to play again (> 0). The
    same input always gives the same plan. */
Plan plan (const Analysis& a, int64_t deltaSamples, const Settings& settings);

/** The plan's edits lined up on the waveform, for cat::applyEdits: both sides
    of every join on the same attack, the crossfade just before it. The total
    moves by a few milliseconds. */
std::vector<cat::Edit> joins (const std::vector<std::vector<float>>& chans, int nchans, double rate, const Plan& plan);

}}  // namespace sc::remix
