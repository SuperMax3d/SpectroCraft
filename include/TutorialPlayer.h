#pragma once
// SpectroCraft - the timing of a Help tutorial (issue #238): play, pause,
// stop and the steps one after the other. Each step:
//   1. its subtitle shows (and is spoken when narration is on);
//   2. when it has a target, the pointer glides there (kMoveSeconds) and
//      "clicks" (a ring, kClickSeconds);
//   3. its action is performed (at the click, or at once without a target);
//   4. the subtitle stays at least the step's seconds, and as long as its
//      speech lasts;
//   5. when the next step's speech is still being made (Read Subtitles Aloud
//      prepares the voice while the tutorial plays), the step waits for it.
// No component and no timer of its own: the panel calls advance() from its
// timer, the tests call it directly. What a step does on screen goes through
// Host (MainWindow + the subtitle overlay).
#include "HelpContent.h"

namespace sc::help
{

class TutorialPlayer
{
public:
    struct Host
    {
        virtual ~Host() = default;
        /** Where a target is, in the overlay's coordinates; nullopt-like
            (-1, -1) when it cannot be found (the pointer then stays). */
        virtual juce::Point<float> targetPoint (const juce::String& target) = 0;
        virtual void perform (const Step& step) = 0;
        virtual void showSubtitle (const juce::String& text) = 0;
        /** The pointer at p; click = the ring's phase 0..1 (negative: no ring);
            visible = false hides it. */
        virtual void showPointer (juce::Point<float> p, float click, bool visible) = 0;
        /** Narration: how long the step's speech lasts (0 = none), start it,
            pause / resume it, stop it. */
        virtual double speechSeconds (const juce::String&) { return 0.0; }
        virtual void speak (const juce::String&) {}
        virtual void pauseSpeech (bool) {}
        virtual void stopSpeech() {}
        /** False while the speech of this subtitle is still being made: the
            player waits before the step that says it. */
        virtual bool speechReady (const juce::String&) { return true; }
        /** The tutorial ended: completed = it reached its last step's end. */
        virtual void finished (const juce::String& tutorialId, bool completed) = 0;
    };

    static constexpr double kMoveSeconds = 0.7, kClickSeconds = 0.35;

    enum class State { stopped, playing, paused };

    explicit TutorialPlayer (Host& h) : host (h) {}

    void start (const Tutorial& t);
    void pause();
    void resume();
    /** Ends it at once (finished (id, false)). */
    void stop();
    /** Moves the time on by dt seconds (ignored unless playing). */
    void advance (double dt);

    State state() const noexcept { return state_; }
    bool active() const noexcept { return state_ != State::stopped; }
    /** Playing, but held before the next step until its speech is ready. */
    bool waitingForSpeech() const noexcept { return state_ == State::playing && waiting_; }
    const juce::String& tutorialId() const noexcept { return tut_.id; }
    const juce::String& tutorialTitle() const noexcept { return tut_.title; }
    int stepIndex() const noexcept { return step_; }
    int numSteps() const noexcept { return (int) tut_.steps.size(); }
    /** 0..1: the steps done plus the part of this one. */
    double progress() const;
    /** How long the current step lasts (seconds). */
    double stepDuration() const;

private:
    Host& host;
    Tutorial tut_;
    State state_ = State::stopped;
    int step_ = -1;
    double t_ = 0.0;              // time in the current step
    bool performed_ = false;
    bool waiting_ = false;        // the next step's speech is not ready yet
    juce::Point<float> from_ { -1.0f, -1.0f }, to_ { -1.0f, -1.0f };
    void enterStep (int i);
    /** Enters step i, or waits (waiting_) while its speech is not ready. */
    bool tryEnterStep (int i);
    void finish (bool completed);
};

} // namespace sc::help
