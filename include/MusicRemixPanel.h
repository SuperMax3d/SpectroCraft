#pragma once
// SpectroCraft - the settings of Effects > Time Stretch > Smart Music Remix
// (issue #317), shown under the duration in the dialog: how the passages are
// chosen, and a live line telling what the music allows for that duration.
#include "Application.h"

#include <atomic>
#include <memory>
#include <thread>

class MusicRemixPanel : public juce::Component,
                        private juce::Timer
{
public:
    /** What the user chose, kept for the next time by MainWindow. */
    struct Choices
    {
        sc::remix::Settings settings;
        bool exact = false, sections = false;
    };

    /** `seconds` gives the duration typed in the dialog (<= 0: invalid). */
    MusicRemixPanel (double refSeconds, const Choices& start, std::function<double()> seconds)
        : seconds_ (std::move (seconds)), ref_ (refSeconds), choices_ (start)
    {
        setSize (400, 184);
        const auto& s = start.settings;
        addField (match_, "Match Length (beats):", "remixMatch", s.matchBeats, 0, 0,
                  "How much music is compared around a join, half before it and half after. Longer: joins only between "
                  "places that go on alike for longer, but fewer of them.");
        addField (shortest_, "Shortest Passage (bars):", "remixShortest", s.minSectionBars, 204, 0,
                  "The least music between two joins, and the shortest passage played again. Longer: fewer cuts in the "
                  "music; shorter: more choice, so better matches.");
        addField (repeats_, "Max Repeats:", "remixRepeats", s.maxRepeats, 0, 28,
                  "How many more times the same passage may be played when the music gets longer.");
        addToggle (bars_, "Keep whole bars", "remixBars", s.keepBars, 0, 56, 196,
                   "Leave out or repeat whole bars only, so that the count of the beats goes on. Off: any number of beats.");
        addToggle (ends_, "Keep the start and the end", "remixEnds", s.keepEnds, 204, 56, 196,
                   "The first and the last two bars stay as they are: the piece starts and ends as it did.");
        addToggle (exact_, "Exact duration (slight tempo change for the rest)", "remixExact", start.exact, 0, 84, 400,
                   "Whole passages rarely give the duration to the second. On: the whole range is then played a little "
                   "faster or slower (8 % at most), the pitch kept.");
        addToggle (sections_, "Mark as collapsible sections instead of deleting", "remixSections", start.sections, 0, 112, 400,
                   "Keep the audio: each passage that would be left out becomes a collapsed section on the time ruler. "
                   "The tracks and playback skip it; its icon opens it again. A longer duration leaves nothing out.");
        status_.setText ("Listening to the music ...", juce::dontSendNotification);
        status_.setJustificationType (juce::Justification::topLeft);
        status_.setMinimumHorizontalScale (1.0f);
        status_.setBounds (0, 142, 400, 40);
        addAndMakeVisible (status_);
        refresh();
    }

    ~MusicRemixPanel() override
    {
        // As in CatTimeScalePanel: a delivery already queued is skipped, and
        // the worker, which reads the document, ends before the dialog does.
        alive_->store (false);
        if (worker_.joinable()) worker_.join();
    }

    /** Runs `analyse` once off the message thread, then shows what it allows. */
    void start (std::function<bool (sc::remix::Analysis&, std::string&)> analyse)
    {
        if (worker_.joinable()) return;
        worker_ = std::thread ([this, analyse, alive = alive_]
        {
            auto a = std::make_shared<sc::remix::Analysis>();
            std::string e;
            const bool ok = analyse (*a, e);
            if (! alive->load()) return;
            juce::MessageManager::callAsync ([this, alive, a, ok, e] { if (alive->load()) setAnalysis (ok ? a : nullptr, e); });
        });
    }

    void setAnalysis (std::shared_ptr<const sc::remix::Analysis> a, const std::string& error)
    {
        analysis_ = std::move (a);
        if (analysis_ == nullptr) status_.setText (error, juce::dontSendNotification);
        else showPlan();
    }

    /** The duration in the dialog, or a setting here, changed. */
    void refresh()
    {
        const double wanted = seconds_();
        sections_.setEnabled (wanted > 0.0 && wanted < ref_);
        exact_.setEnabled (! markSections());   // the audio stays: no tempo to change
        repeats_.label.setEnabled (! sections_.isEnabled());
        repeats_.editor.setEnabled (! sections_.isEnabled());
        startTimer (120);
    }

    bool markSections() const { return sections_.isEnabled() && sections_.getToggleState(); }

    Choices choices() const
    {
        auto c = choices_;
        c.settings.matchBeats = match_.value (2, 64, c.settings.matchBeats);
        c.settings.minSectionBars = shortest_.value (1, 256, c.settings.minSectionBars);
        c.settings.maxRepeats = repeats_.value (1, 32, c.settings.maxRepeats);
        c.settings.keepBars = bars_.getToggleState();
        c.settings.keepEnds = ends_.getToggleState();
        c.exact = exact_.getToggleState();
        c.sections = sections_.getToggleState();
        return c;
    }

    Application::RemixOptions options() const
    {
        const auto c = choices();
        return { seconds_(), c.settings, c.exact && ! markSections() };
    }

    /** Null until the music has been analysed. The edit uses it again. */
    std::shared_ptr<const sc::remix::Analysis> analysis() const { return analysis_; }
    juce::String statusText() const { return status_.getText(); }   // unit tests

    static juce::String describe (const sc::remix::Analysis& a, const Application::RemixPreview& p, double wanted, bool exact)
    {
        juce::String s = a.pulse > 0.1 ? juce::String (a.bpm, 1) + " BPM, " + juce::String (a.barBeats) + " beats a bar. "
                                       : juce::String ("No clear beat. ");
        if (! (wanted > 0.0)) return s + "Type a duration.";
        if (std::abs (wanted - (double) a.span / a.rate) < 0.5e-3) return s + "Type another duration to remix the music to.";
        const int joins = (int) p.plan.edits.size();
        if (! p.possible)
            return s + (joins == 0 ? "No passage can be left out or repeated for that duration."
                                   : "The nearest duration is " + time (((double) a.span + (double) p.plan.delta) / a.rate)
                                         + ", too far for a slight tempo change.");
        s << (p.plan.reached || exact ? "Result: " : "The nearest duration is ") << time (p.seconds);
        if (joins > 0)
        {
            const bool longer = p.plan.edits[0].duplicate;
            s << ", " << joins << (longer ? " passage" : " cut") << (joins == 1 ? "" : "s") << (longer ? " repeated" : "")
              << ", " << (joins > 1 ? "lowest match " : "match ") << juce::roundToInt (p.plan.worstMatch()) << " %";
            if (p.plan.worstMatch() < 50.0) s << " (may be heard)";
        }
        if (exact && std::abs (p.tempoPercent) >= 0.05)
            s << ", " << juce::String (std::abs (p.tempoPercent), 1) << (p.tempoPercent > 0.0 ? " % faster" : " % slower");
        return s + ".";
    }

private:
    struct Field
    {
        juce::Label label;
        juce::TextEditor editor;
        int value (int lo, int hi, int otherwise) const
        {
            const int v = editor.getText().trim().getIntValue();
            return v > 0 ? juce::jlimit (lo, hi, v) : otherwise;
        }
    };

    static juce::String time (double seconds)
    {
        const auto s = juce::String (seconds, 2) + " s";
        const int minutes = (int) (seconds / 60.0);
        return minutes < 1 ? s : s + " (" + juce::String (minutes) + ":"
                                     + juce::String ((int) (seconds - 60.0 * minutes)).paddedLeft ('0', 2) + ")";
    }

    void addField (Field& f, const juce::String& text, const char* name, int value, int x, int y, const juce::String& tip)
    {
        f.label.setText (text, juce::dontSendNotification);
        f.label.setTooltip (tip);
        f.label.setBounds (x, y, 146, 24);
        f.label.setMinimumHorizontalScale (0.8f);
        f.editor.setName (name);
        f.editor.setTooltip (tip);
        f.editor.setInputRestrictions (3, "0123456789");
        f.editor.setEscapeAndReturnKeysConsumed (false);   // the dialog's OK and Cancel
        f.editor.setText (juce::String (value), false);
        f.editor.setBounds (x + 148, y, 44, 24);
        f.editor.onTextChange = [this] { refresh(); };
        addAndMakeVisible (f.label);
        addAndMakeVisible (f.editor);
    }

    void addToggle (juce::ToggleButton& b, const juce::String& text, const char* name, bool on, int x, int y, int w, const juce::String& tip)
    {
        b.setButtonText (text);
        b.setName (name);
        b.setComponentID (name);
        b.setTooltip (tip);
        b.setToggleState (on, juce::dontSendNotification);
        b.setBounds (x, y, w, 24);
        b.onClick = [this] { refresh(); };
        addAndMakeVisible (b);
    }

    void timerCallback() override { showPlan(); }   // once typing pauses

    void showPlan()
    {
        stopTimer();
        if (analysis_ == nullptr) return;   // still listening, or the error
        const auto o = options();
        status_.setText (describe (*analysis_, Application::previewRemix (*analysis_, o), o.seconds, o.exact), juce::dontSendNotification);
    }

    std::function<double()> seconds_;
    double ref_;
    Choices choices_;
    Field match_, shortest_, repeats_;
    juce::ToggleButton bars_, ends_, exact_, sections_;
    juce::Label status_;
    std::shared_ptr<const sc::remix::Analysis> analysis_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);
    std::thread worker_;
};
