/*
 * NoteSynth.cpp - plays the Music Sheet's notes with a small synthesizer
 * (Max's comment on PR #227). See include/NoteSynth.h.
 */
#include "NoteSynth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace sc::music::synth
{
Voice voiceFor (int program)
{
    const int p = std::clamp (program, 0, 127);
    switch (p / 8)   // the General MIDI families
    {
        case 0:  return Voice::piano;      // pianos
        case 1:  return Voice::mallets;    // chromatic percussion
        case 2:  return Voice::organ;      // organs
        case 3:  return Voice::guitar;     // guitars
        case 4:  return Voice::bass;       // basses
        case 5:  return Voice::strings;    // strings
        case 6:  return Voice::strings;    // ensembles
        case 7:  return Voice::brass;      // brass
        case 8:  return Voice::reed;       // reeds
        case 9:  return Voice::flute;      // pipes
        case 10: return Voice::lead;       // synth leads
        case 11: return Voice::pad;        // synth pads
        case 12: return Voice::pad;        // synth effects
        case 13: return Voice::guitar;     // ethnic (plucked mostly)
        case 14: return Voice::mallets;    // percussive
        default: return Voice::pad;        // sound effects
    }
}

const char* voiceName (Voice v)
{
    switch (v)
    {
        case Voice::piano:   return "piano";
        case Voice::mallets: return "mallets";
        case Voice::organ:   return "organ";
        case Voice::guitar:  return "guitar";
        case Voice::bass:    return "bass";
        case Voice::strings: return "strings";
        case Voice::brass:   return "brass";
        case Voice::reed:    return "reed";
        case Voice::flute:   return "flute";
        case Voice::lead:    return "lead";
        case Voice::pad:     return "pad";
    }
    return "piano";
}

namespace
{
constexpr int kHarmonics = 16;
constexpr int kTable = 2048;

/** A voice's sound: harmonic amplitudes at the attack (bright) and later
    (dark), how fast bright turns into dark, and the envelope. */
struct Recipe
{
    std::array<float, kHarmonics> bright {}, dark {};
    double brightFade = 0.3;            // s: bright -> dark
    double attack = 0.005, decay = 1.0; // s
    double sustain = 0.0;               // level held while the note lasts (0: decays away)
    double release = 0.15;              // s, after the note ends
    bool decayByPitch = false;          // higher notes die sooner (piano, guitar, mallets)
};

Recipe recipeFor (Voice v)
{
    Recipe r;
    auto fill = [] (std::array<float, kHarmonics>& a, double tilt, double odd = 1.0)
    {
        for (int h = 0; h < kHarmonics; ++h)
            a[(size_t) h] = (float) (std::pow ((double) (h + 1), -tilt) * ((h % 2 == 0) ? 1.0 : odd));
    };
    switch (v)
    {
        case Voice::piano:
            fill (r.bright, 1.1); fill (r.dark, 2.2);
            r.brightFade = 0.25; r.attack = 0.003; r.decay = 2.5; r.sustain = 0.0; r.release = 0.25; r.decayByPitch = true;
            break;
        case Voice::mallets:
            fill (r.bright, 2.0); r.bright[3] = 0.25f; r.bright[9] = 0.1f; fill (r.dark, 3.0);
            r.brightFade = 0.08; r.attack = 0.002; r.decay = 0.9; r.release = 0.3; r.decayByPitch = true;
            break;
        case Voice::organ:
            r.bright.fill (0.0f);
            for (int h : { 0, 1, 2, 3, 5, 7 }) r.bright[(size_t) h] = 1.0f / (float) (1 + h / 2);
            r.dark = r.bright;
            r.attack = 0.02; r.decay = 0.1; r.sustain = 1.0; r.release = 0.08;
            break;
        case Voice::guitar:
            fill (r.bright, 1.0); fill (r.dark, 2.4);
            r.brightFade = 0.15; r.attack = 0.002; r.decay = 1.6; r.release = 0.12; r.decayByPitch = true;
            break;
        case Voice::bass:
            fill (r.bright, 1.6); fill (r.dark, 2.6);
            r.brightFade = 0.2; r.attack = 0.004; r.decay = 1.2; r.sustain = 0.35; r.release = 0.1;
            break;
        case Voice::strings:
            fill (r.bright, 1.0); r.dark = r.bright;
            r.attack = 0.08; r.decay = 0.3; r.sustain = 0.85; r.release = 0.25;
            break;
        case Voice::brass:
            fill (r.bright, 0.7); fill (r.dark, 1.3);
            r.brightFade = 0.4; r.attack = 0.04; r.decay = 0.3; r.sustain = 0.8; r.release = 0.12;
            break;
        case Voice::reed:
            fill (r.bright, 1.0, 0.35); r.dark = r.bright;
            r.attack = 0.03; r.decay = 0.2; r.sustain = 0.9; r.release = 0.1;
            break;
        case Voice::flute:
            r.bright.fill (0.0f);
            r.bright[0] = 1.0f; r.bright[1] = 0.25f; r.bright[2] = 0.1f; r.bright[3] = 0.03f;
            r.dark = r.bright;
            r.attack = 0.05; r.decay = 0.2; r.sustain = 0.9; r.release = 0.12;
            break;
        case Voice::lead:
            fill (r.bright, 1.0); r.dark = r.bright;
            r.attack = 0.01; r.decay = 0.2; r.sustain = 0.8; r.release = 0.1;
            break;
        case Voice::pad:
            fill (r.bright, 1.5); r.dark = r.bright;
            r.attack = 0.25; r.decay = 0.5; r.sustain = 0.8; r.release = 0.6;
            break;
    }
    // equal loudness between voices: the harmonics' power summed to 1
    for (auto* a : { &r.bright, &r.dark })
    {
        double pw = 0.0;
        for (float x : *a) pw += (double) x * x;
        if (pw > 0.0)
            for (float& x : *a) x = (float) (x / std::sqrt (pw));
    }
    return r;
}

/** One period of the harmonics up to `maxH`. */
std::vector<float> makeTable (const std::array<float, kHarmonics>& amp, int maxH)
{
    std::vector<float> t ((size_t) kTable + 1, 0.0f);
    for (int h = 0; h < std::min (maxH, kHarmonics); ++h)
    {
        const float a = amp[(size_t) h];
        if (a == 0.0f) continue;
        for (int i = 0; i < kTable; ++i)
            t[(size_t) i] += a * (float) std::sin (2.0 * juce::MathConstants<double>::pi * (double) (h + 1) * i / kTable);
    }
    t[(size_t) kTable] = t[0];
    return t;
}
} // namespace

double releaseOf (Voice v) { return recipeFor (v).release; }

std::vector<PlayedNote> playedNotes (const Sheet& sheet)
{
    std::vector<PlayedNote> out;
    const BarMap map (sheet.tempo);
    const double g = std::min (gridQuarters (sheet.analysis.roundTo), map.quartersPerBar());
    for (const auto& n : sheet.notes)
    {
        PlayedNote p;
        const double a = std::round (map.quarterAt (n.start) / g) * g;
        const double b = std::max (a + g, std::round (map.quarterAt (n.end) / g) * g);
        p.start = std::max (0.0, map.timeOfQuarter (a));
        p.end = std::max (p.start + 0.01, map.timeOfQuarter (b));
        p.hz = midiToHz (std::clamp (n.midi + sheet.display.transpose, 0, 127));
        p.noteId = n.id;
        const int part = std::clamp (n.part, 0, std::max (0, (int) sheet.parts.size() - 1));
        p.voice = voiceFor (sheet.parts.empty() ? 0 : sheet.parts[(size_t) part].program);
        out.push_back (p);
    }
    std::sort (out.begin(), out.end(), [] (const PlayedNote& x, const PlayedNote& y) { return x.start < y.start; });
    return out;
}

void render (const Sheet& sheet, double t0, double t1, double rate, std::vector<float>& out)
{
    out.clear();
    if (! (rate > 0.0) || ! (t1 > t0)) return;
    const int64_t len = (int64_t) std::ceil ((t1 - t0) * rate);
    if (len <= 0 || len > (int64_t) 1 << 31) return;
    out.assign ((size_t) len, 0.0f);
    std::map<std::pair<int, int>, std::vector<float>> tables;   // (voice*2 + dark, harmonics) -> table
    auto tableFor = [&] (Voice v, const Recipe& r, bool dark, int maxH) -> const std::vector<float>&
    {
        const auto key = std::make_pair ((int) v * 2 + (dark ? 1 : 0), maxH);
        auto it = tables.find (key);
        if (it == tables.end()) it = tables.emplace (key, makeTable (dark ? r.dark : r.bright, maxH)).first;
        return it->second;
    };
    const float gain = 0.22f;
    for (const auto& n : playedNotes (sheet))
    {
        const auto r = recipeFor (n.voice);
        const double stop = n.end + r.release;
        if (stop <= t0 || n.start >= t1) continue;
        const int maxH = std::max (1, std::min (kHarmonics, (int) std::floor (0.45 * rate / n.hz)));
        const auto& tb = tableFor (n.voice, r, false, maxH);
        const auto& td = tableFor (n.voice, r, true, maxH);
        // higher notes of a struck or plucked voice die sooner
        const double decay = r.decayByPitch ? r.decay * std::clamp (std::pow (261.63 / n.hz, 0.6), 0.25, 3.0) : r.decay;
        const double inc = n.hz / rate * kTable;
        const int64_t i0 = std::max<int64_t> (0, (int64_t) std::floor ((n.start - t0) * rate));
        const int64_t i1 = std::min<int64_t> (len, (int64_t) std::ceil ((stop - t0) * rate));
        double phase = std::fmod (std::max (0.0, (t0 + (double) i0 / rate - n.start)) * n.hz, 1.0) * kTable;
        const double held = n.end - n.start;
        // the level when the note ends, where the release starts from
        auto levelAt = [&] (double t)
        {
            if (t < r.attack) return t / r.attack;
            const double d = t - r.attack;
            return r.sustain + (1.0 - r.sustain) * std::exp (-d / std::max (1e-3, decay));
        };
        const double atRelease = levelAt (held);
        for (int64_t i = i0; i < i1; ++i)
        {
            const double t = t0 + (double) i / rate - n.start;   // since the note's start
            if (t < 0.0) continue;
            // the release: an exponential fall tapered to silence at its end (no click)
            const double env = t < held ? levelAt (t)
                                        : atRelease * std::exp (-(t - held) / std::max (1e-3, r.release / 3.0))
                                              * std::max (0.0, 1.0 - (t - held) / std::max (1e-3, r.release));
            const double mix = std::exp (-t / std::max (1e-3, r.brightFade));   // bright -> dark
            const int k = (int) phase;
            const float fr = (float) (phase - k);
            const float b = tb[(size_t) k] + (tb[(size_t) k + 1] - tb[(size_t) k]) * fr;
            const float dk = td[(size_t) k] + (td[(size_t) k + 1] - td[(size_t) k]) * fr;
            out[(size_t) i] += gain * (float) env * (float) (mix * b + (1.0 - mix) * dk);
            phase += inc;
            if (phase >= kTable) phase -= kTable;
        }
    }
    float peak = 0.0f;
    for (float v : out) peak = std::max (peak, std::abs (v));
    if (peak > 0.9f)
        for (float& v : out) v *= 0.9f / peak;
}
} // namespace sc::music::synth
