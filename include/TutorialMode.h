#pragma once

#include <JuceHeader.h>
#include <functional>
#include <string>
#include <vector>

class Application;

// Tutorial Mode (Help > Tutorial Mode): while it is on, a "?" badge appears
// next to a dock panel's title whenever the mouse comes near the panel;
// clicking the badge opens a card with the panel's overview. "Start demo"
// closes the card and continues as large subtitle-style text near the
// bottom of the window, walking through the panel's features step by
// step; when useful a step generates a demo file (Generate Tone / Noise)
// and plays it while the subtitles explain it.

namespace sc::tutorial
{
    // One subtitle step: the (large) text and an optional action that shows
    // the feature for real (a selection, playback, a generated file, ...).
    struct Step
    {
        juce::String text;
        std::function<void()> action;   // may be empty
    };

    // A panel's tutorial: the card (title + overview) and the narrated
    // sequence of subtitle steps.
    struct Script
    {
        juce::String title;
        juce::String overview;
        std::vector<Step> steps;
    };

    // The panels that have a tutorial, and their script. buildScript wires
    // each step's demo action to the given Application; the text is pure
    // data (the tests check it).
    bool hasScript (const std::string& panelId);
    std::vector<std::string> scriptIds ();
    Script buildScript (Application& app, const std::string& panelId);

    // Makes demo material for a step: a fresh 2-channel 48 kHz file when
    // nothing is open (an open document is never touched), filled with pink
    // noise (useNoise) or a 440 Hz tone, fully selected, playhead at 0.
    // Returns false with err set on failure.
    bool ensureDemoFile (Application& app, bool useNoise, juce::String& err);

    // A badge: where the "?" icon sits (overlay coordinates) and the region
    // of the panel it belongs to - the icon shows while the mouse is within
    // kShowMargin pixels of that region.
    struct Badge
    {
        std::string panelId;
        juce::Point<int> pos;         // centre of the "?" circle
        juce::Rectangle<int> region;  // the panel's area (window coordinates)
    };

    constexpr int kBadgeRadius = 11;   // drawn radius of the "?" circle
    constexpr int kShowMargin = 70;    // mouse distance that reveals the badge
    constexpr int kHitRadius  = 16;    // click tolerance around the circle

    // Index of the badge whose region the point is near (or -1). The first
    // match wins; an empty region never matches.
    int badgeNear (const std::vector<Badge>& badges, juce::Point<int> p, int margin);

    // Index of the badge whose "?" circle the point hits (or -1).
    int badgeHit (const std::vector<Badge>& badges, juce::Point<int> p);

    // Transparent layer over the whole window. While tutorial mode is on it
    // shows the badge of the panel the mouse is near and reports clicks on
    // it; everywhere else hit testing passes straight through to the views
    // underneath, so the app stays fully usable.
    class Overlay : public juce::Component, private juce::Timer
    {
    public:
        Overlay ();

        void setTutorialOn (bool on);
        bool tutorialOn () const { return on_; }
        // While a tutorial card is open or the subtitles run the badges stand
        // down (no ring, no hover, no clicks) until it closes.
        void setPaused (bool p);
        void setBadges (std::vector<Badge> b);
        void setOnPanel (std::function<void (const std::string&)> fn) { onPanel_ = std::move (fn); }

        // Which badge (index) the overlay would act on for a point in its own
        // coordinates: the one to draw (-1 = none). Public so the tests can
        // check the hover logic without a real mouse.
        int badgeAtPoint (juce::Point<int> p) const;
        // Whether a click at the point belongs to a badge (the overlay's
        // hitTest predicate: everywhere else it passes the click through).
        bool takesClick (juce::Point<int> p) const;
        // The press/release logic behind mouseDown/mouseUp, public so the
        // tests can drive it without a MouseInputSource.
        void pressAt (juce::Point<int> p);
        void releaseAt (juce::Point<int> p);
        int badgeCount () const { return (int) badges_.size (); }   // unit tests

        void paint (juce::Graphics&) override;
        void resized () override;
        bool hitTest (int x, int y) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        void timerCallback () override;

        std::vector<Badge> badges_;
        bool on_ = false;
        bool paused_ = false;   // a card is open or the subtitles run
        int hover_ = -1;     // badge index being drawn, -1 = none
        int pressed_ = -1;   // badge index the last mouseDown landed on
        std::function<void (const std::string&)> onPanel_;
    };

    // The card shown when a badge is clicked: the panel's name and overview
    // in large text over a dimmed window, with a "Start demo" button and a
    // "Close" button. Escape closes it. The demo runs through the callback
    // given by setDemoRunner, which returns a status line ("" = success) for
    // the card to show; the runner itself decides what happens next (the
    // window closes the card and starts the subtitles).
    class Panel : public juce::Component
    {
    public:
        Panel ();

        using DemoRunner = std::function<juce::String (const std::string& panelId)>;
        void setDemoRunner (DemoRunner fn) { demoRunner_ = std::move (fn); }

        void showScript (const std::string& panelId, const juce::String& title,
                         const juce::String& overview);
        void hidePanel ();
        bool isOpen () const { return open_; }
        const juce::String& demoStatus () const { return status_; }   // unit tests
        // Called whenever the card closes (Close button, Escape), so the
        // window can let the badges come back.
        void setOnClosed (std::function<void()> fn) { onClosed_ = std::move (fn); }

        // Runs the demo through the runner; public so the tests can check
        // what the button does without synthesising a click.
        void playDemo ();

        void paint (juce::Graphics&) override;
        void resized () override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        std::string panelId_;
        juce::String title_;
        juce::String overview_;
        bool open_ = false;
        std::function<void()> onClosed_;   // the window un-pauses the overlay
        juce::String status_;         // last demo result line, "" = none
        DemoRunner demoRunner_;
        juce::TextButton demoButton_ { "Start demo" };
        juce::TextButton closeButton_ { "Close" };
    };

    // The narrated demo: large subtitle-style text near the bottom of the
    // window, one step at a time, each step shown long enough to read and
    // then advancing on its own (Back / Next step through manually, Stop -
    // or Escape - ends the demo).
    class Subtitles : public juce::Component, private juce::Timer
    {
    public:
        Subtitles ();
        ~Subtitles () override;

        void setOnStopped (std::function<void()> fn) { onStopped_ = std::move (fn); }

        // Shows step 0 (running its action) and advances automatically.
        void start (const juce::String& panelName, std::vector<Step> steps);
        void stopSubtitles ();
        bool running () const { return running_; }
        int stepIndex () const { return index_; }
        int stepCount () const { return (int) steps_.size (); }
        const juce::String& stepText () const { return text_; }

        // How long a step stays on screen, in seconds: longer text, longer
        // to read. Public so the tests can check the pacing.
        static int stepSeconds (const juce::String& text);

        // Shows step i and runs its action; public so the tests can drive
        // the sequence without a timer.
        void showStep (int i);
        void nextStep ();      // advances; ends the demo after the last step
        void previousStep ();  // shows the previous text (no action)

        void paint (juce::Graphics&) override;
        void resized () override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        juce::Rectangle<int> stripRect () const;   // the dark subtitle band
        void showStepAt (int i, bool runAction);
        void timerCallback () override;
        void finish ();

        juce::String panelName_;
        std::vector<Step> steps_;
        juce::String text_;
        int index_ = 0;
        bool running_ = false;
        double stepStartMs_ = 0.0;
        std::function<void()> onStopped_;
        juce::TextButton backBtn_ { "Back" };
        juce::TextButton nextBtn_ { "Next" };
        juce::TextButton stopBtn_ { "Stop" };
    };
}