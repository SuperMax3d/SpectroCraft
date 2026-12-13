/*
 * NoteSynth.h - plays the Music Sheet's notes (Max's comment on PR #227: "a
 * basic playback of the notes on the sheet ... piano is fine, unless it is
 * easy to add MIDI instruments"). No sound bank ships with the app, so each
 * General MIDI instrument is played by a small synthesizer voice of its family
 * (piano, organ, guitar, strings, brass...): a wavetable of a few harmonics,
 * band-limited for its pitch, a brighter table fading into a darker one as
 * the note goes on, and the family's envelope.
 *
 * The notes are played as the sheet writes them: their written pitch (the
 * Transpose applied, as Save as MIDI does) and their starts and lengths
 * rounded to the Round to value. No UI and no Application here.
 */
#pragma once

#include "MusicSheet.h"

#include <vector>

namespace sc::music::synth
{
/** The voice a General MIDI program (0..127) is played with. */
enum class Voice { piano, mallets, organ, guitar, bass, strings, brass, reed, flute, lead, pad };
Voice voiceFor (int program);
/** The voice's name (the tests, the tooltips). */
const char* voiceName (Voice v);

/** A note as it is played: its written pitch, its rounded times, its voice. */
struct PlayedNote
{
    double start = 0.0, end = 0.0;   // seconds
    double hz = 440.0;
    int noteId = 0;
    Voice voice = Voice::piano;
};
/** The sheet's notes as they are played (sorted by start). */
std::vector<PlayedNote> playedNotes (const Sheet& sheet);

/** How long a voice's sound goes on after its note ends (s). */
double releaseOf (Voice v);

/** The sound of the notes heard between t0 and t1 (seconds): `out` holds
    (t1 - t0) * rate samples, mono, t0 at index 0. Loud passages are scaled
    down so nothing clips (peak 0.9). */
void render (const Sheet& sheet, double t0, double t1, double rate, std::vector<float>& out);
} // namespace sc::music::synth
