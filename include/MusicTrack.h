/*
 * MusicTrack.h - the Music Sheet's dedicated track (issue #225): a strip above
 * the data tracks (like the Tables panel's dedicated track) that shows the
 * active file's notes as one continuous line of music, each bar between its
 * times, so the notes line up with what the waveform and the spectrogram show.
 * Zoomed far out, a bar too crowded is drawn wider than its time and the bars
 * under it are left out behind a "..." (Max's fourth round on PR #227,
 * sc::music::draw::trackLayout).
 * Shown when the Music Sheet panel's View > Dedicated Track is on (the
 * user's choice for every file, Application::musicView), in the dark or the
 * light theme chosen there; with Multi Track, one staff per track.
 *
 * A click on a note picks it (the playhead goes to it; Shift+click picks more,
 * Del removes them), a click in a bar picks
 * the bar; a bar line dragged sideways moves (remaps) that bar; the wheel and
 * a pinch zoom and pan the time like the other tracks. The little play button at
 * the top left plays the notes (Max's third round on PR #227; on the left even
 * with the vertical axis on the right, issue #233). MainWindow hides the track
 * while the file has no notes (issue #233).
 */
#pragma once

#include <JuceHeader.h>
#include "Application.h"
#include "MusicNotation.h"

class MusicTrackView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit MusicTrackView (Application& appIn);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;
    /** Del / Backspace removes the picked notes, Esc forgets the pick. */
    bool keyPressed (const juce::KeyPress&) override;

    /** Rebuilds the score from the active file's sheet (call when it changed). */
    void refresh();
    /** Shared time window, playhead and selection (kept in step by MainWindow). */
    void setTimeRange (double t0, double t1);
    void setPlayhead (double t);
    void setSelection (const juce::Range<double>& s);

    /** Height the track asks for: one staff, or a grand staff. */
    int preferredHeight() const;
    juce::Rectangle<int> plotRect() const;
    double timeAtX (float x) const;
    float xOfTime (double t) const;
    /** The bar line (0 = start of bar 1) within a few pixels of x, INT_MIN when
        none (or when that line is not drawn there: a bar left out, or the end
        of a bar drawn wider than its time). */
    int barLineNear (float x) const;
    /** The first track's score (the only one without Multi Track). */
    const sc::music::Score& score() const { return parts_.front(); }
    const std::vector<sc::music::Score>& parts() const { return parts_; }
    /** Where the notes and bars were drawn last (filled by paint, or by layoutHits()). */
    const sc::music::draw::Hits& hits() const { return hits_; }
    /** Computes the hits without drawing (headless tests). */
    void layoutHits();
    /** The play button, always at the top left (issue #233): the axis strip's
        top, or the plot's when the vertical axis is on the right. */
    juce::Rectangle<float> playButtonBox() const;

    std::function<void (double t0, double t1)> onTimeWindow;

private:
    void drawInto (juce::Graphics& g);
    Application& app;
    std::vector<sc::music::Score> parts_ { sc::music::Score() };
    sc::music::draw::Hits hits_;
    double t0 = 0.0, t1 = 1.0, playheadT = 0.0;
    juce::Range<double> sel_;
    int dragBar_ = INT_MIN;
    bool barMoved_ = false;

    JUCE_DECLARE_NON_COPYABLE (MusicTrackView)
};
