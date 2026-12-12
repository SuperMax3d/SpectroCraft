#pragma once
// SpectroCraft - the settings dialog of Select Harmonics... / Store Harmonics
// as Group... (issue #219; Max's answers on PR #221). The spectrogram's and
// the Selection panel's right-click items open it on the selected partial:
// highest harmonic, which harmonics (all, above or below the selected one),
// peak threshold, presence, band height and other-pattern lines. Every change
// runs the search again (sc::harmonics::find through
// Application::findHarmonics, throttled by a short timer) and shows the
// result as the live spectral selection; Cancel puts the selection back, OK
// keeps it (Select) or stores one selection per harmonic in a group, the
// initial selection included (Store, Application::storeHarmonics). OK
// remembers the settings (Application::harmonicOptions, settings key
// "harmonic_options"); Reset brings the defaults back. The window is modal:
// the document cannot change under the preview.
#include <JuceHeader.h>
#include "HarmonicSelect.h"
#include "SpectralSelection.h"
#include <functional>
#include <vector>

class Application;

/** The dialog's content, on its own so the tests can drive it. */
class HarmonicsView : public juce::Component, private juce::Timer
{
public:
    struct Request
    {
        bool store = false;              // Store Harmonics as Group (else Select Harmonics)
        SpectralSelection from;          // the selected partial
        juce::String baseName;           // the new group is "Harmonics of <baseName>"
        std::vector<int> originals;      // stored selections that are the initial selection
        int intoGroup = 0;               // a group the harmonics join instead of a new one
        bool reveal = false;             // bring the selection's time into view (Selection panel)
    };

    HarmonicsView (Application& app, Request request);
    ~HarmonicsView() override;

    /** The settings as the controls show them (the fields the dialog does
        not show come from Application::harmonicOptions). */
    sc::harmonics::Options options() const;
    /** Shows these settings; a search follows (throttled). */
    void setOptions (const sc::harmonics::Options& o);
    /** Runs the pending search at once and shows it (tests; OK). */
    void searchNow();
    bool isSearchPending() const noexcept { return pending_; }
    const sc::harmonics::Result& result() const noexcept { return result_; }
    juce::String statusText() const { return status_.getText(); }
    /** The search's duration, ms. */
    double lastSearchMs() const noexcept { return lastMs_; }

    /** Reset: the default settings, searched again. */
    void reset();
    /** OK: remembers the settings, keeps the selection or stores the group.
        False (nothing done) when no harmonic is found. */
    bool accept();
    /** Cancel (or the window's close button): the live selection as it was. */
    void cancel();
    bool isDone() const noexcept { return done_; }
    /** The stored group's id after a Store accept, else 0. */
    int storedGroup() const noexcept { return storedGroup_; }

    /** Called once, by accept (true) or cancel (false). */
    std::function<void (bool accepted)> onDone;

    juce::Slider& maxOrderSlider() noexcept { return maxOrder_; }
    juce::ComboBox& whichBox() noexcept { return which_; }
    juce::Slider& thresholdSlider() noexcept { return threshold_; }
    juce::Slider& presenceSlider() noexcept { return presence_; }
    juce::ComboBox& bandBox() noexcept { return band_; }
    juce::ToggleButton& otherPatternsToggle() noexcept { return others_; }
    juce::TextButton& okButton() noexcept { return ok_; }
    juce::TextButton& resetButton() noexcept { return reset_; }
    juce::TextButton& cancelButton() noexcept { return cancel_; }

    void resized() override;
    void paint (juce::Graphics& g) override;

    /** Opens the dialog (modal, deletes itself); `after` runs when it
        closes, with whether OK was pressed. With answerForTests set, no
        window: the view is built, searched, handed to it (it presses OK or
        Cancel; Cancel when it does neither), then `after` runs. */
    static void show (Application& app, Request request, juce::Component* near,
                      std::function<void (bool accepted)> after = {});
    static inline std::function<void (HarmonicsView&)> answerForTests;

private:
    void timerCallback() override;
    void changed();
    void applyPreview();
    void addRow (const juce::String& text, juce::Component& c, const juce::String& tip);

    Application& app;
    Request req_;
    const void* doc_ = nullptr;      // the document the dialog was opened on
    SpectralSelection original_;     // the live selection when it opened
    sc::harmonics::Options base_;    // the fields the dialog does not show
    sc::harmonics::Result result_;
    double lastMs_ = 0.0;
    bool pending_ = false, done_ = false, revealed_ = false;
    int storedGroup_ = 0;

    juce::Slider maxOrder_, threshold_, presence_;
    juce::ComboBox which_, band_;
    juce::ToggleButton others_ { "Leave out lines that follow another pattern" };
    juce::Label status_;
    juce::TextButton reset_ { "Reset" }, cancel_ { "Cancel" }, ok_;
    struct Row { std::unique_ptr<juce::Label> label; juce::Component* control; };
    std::vector<Row> rows_;
};
