// SpectroCraft - the graduations of a frequency axis in 1/3 octaves or musical
// notes (issue #328: units of the Scale form, "Hz (1/3 Octave)" and "Musical
// Notes"), and how the tracks draw a grid line. The marks are found from the
// screen positions alone, so they suit any frequency scale (linear, log, ...).
#pragma once
#include <JuceHeader.h>
#include <functional>
#include <vector>

namespace sc::axes
{

/** True for the units graduated by frequencyMarks; the others tick at nice
    values of the displayed number. */
bool hasMarks (int freqUnits);

struct FreqMark
{
    double hz = 0.0;              // where it sits on the axis
    bool line = true;             // a grid line there
    bool minor = false;           // drawn darker
    float strength = 1.0f;        // 0..1: a line fades out as its neighbours get close
    juce::String label;           // empty: none
    double loHz = 0.0, hiHz = 0.0;   // a 1/3 octave label: its band, which it is centred in
};

/** The marks of an axis showing loHz..hiHz, in no particular order.
    `scale`: displayed = scale * Hz. `pos`: a frequency's place on screen, in
    pixels along the axis. `labelGap`: the room a label takes along it.

    1/3 octaves: a line at each border of the IEC 61260-1 bands and a label at
    each nominal centre; the octaves' own (..., 500, 1k, 2k, ...) alone where
    the bands are too close. Notes: a line and a label at each note of the equal
    temperament (A4 = 440 Hz), C first, then G, E, D and A, and all of them where
    there is room; closer in, the cents between them. */
std::vector<FreqMark> frequencyMarks (int freqUnits, double scale, double loHz, double hiHz,
                                      const std::function<float (double)>& pos, float labelGap);

/** The nominal centre frequency of the 1/3 octave band n (0: 1 Hz, 30: 1 kHz)
    and its upper border. */
double thirdOctaveCentre (int n);
double thirdOctaveBorder (int n);

/** A horizontal grid line of a track: a dark gray one, or light gray dashes
    (Window > Configuration > View, one choice for each grid). */
void drawGridLine (juce::Graphics& g, float x0, float x1, float y, bool dashed,
                   bool minor = false, float strength = 1.0f);

} // namespace sc::axes
