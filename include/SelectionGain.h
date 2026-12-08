#pragma once
// SpectroCraft - the small volume slider on a selection (issue #162).
//
// The waveform shows it at the top-right corner of the time selection, the
// spectrogram at the top-right corner of the spectral selection (or of the
// time selection when there is none). Pressing it opens a larger slider with
// the 0 dB origin and the value being dragged; releasing applies that gain
// with soft edges (Application::applySoftSelectionGain).
#include <JuceHeader.h>

namespace sc::selgain
{
    constexpr int kHandleW = 10, kHandleH = 26;   // the small slider
    constexpr int kSliderW = 30, kSliderH = 200;  // the large one while dragging
    constexpr int kTextH = 16;                    // the value under it
    constexpr double kMinDb = -40.0, kMaxDb = 20.0;

    /** Where the small slider goes for a selection whose box on screen is
        `sel`, in a plot `plot`: inside its top-right corner when the whole box
        is visible; otherwise the top-left corner of its visible part. Empty
        when too little of it is visible. */
    juce::Rectangle<int> handleRect (juce::Rectangle<float> sel, juce::Rectangle<int> plot);

    /** One drag of the slider. */
    struct Drag
    {
        bool active = false;
        int pressY = 0;
        double db = 0.0;
        juce::Rectangle<int> track;   // the large slider (without the text under it)
        int zeroY = 0;                // its 0 dB mark
        double pxPerDb = 1.0;
    };
    /** Starts a drag pressed at `press`: the large slider stands beside it,
        its 0 dB mark at the press height when the view `area` has room. */
    Drag begin (juce::Point<int> press, juce::Rectangle<int> area);
    /** The mouse at height y: up raises, down lowers, from 0 dB at the press;
        clamped to [kMinDb, kMaxDb], snapped to 0 within half a dB. */
    void update (Drag& d, int y);
    /** "+3.5 dB", "-12.0 dB", "0 dB". */
    juce::String dbText (double db);

    void drawHandle (juce::Graphics& g, juce::Rectangle<int> r, bool hover);
    void drawSlider (juce::Graphics& g, const Drag& d);
}
