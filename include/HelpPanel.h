#pragma once
// SpectroCraft - Help > Help (issue #238): the Help panel (dock panel "help",
// closed for a new user, floating the first time, then wherever the user
// leaves it) and the subtitles of its tutorials.
//
//  - Top: Currently Playing, Play / Pause, Stop, the tutorial's progress (it
//    shows how far it is; it cannot be dragged: the steps drive the
//    application and cannot be undone by seeking).
//  - All Tutorials (folded by its chevron, remembered under
//    "help_tutorials_collapsed"): every tutorial, an orange play mark at its
//    right, a green check once watched (saved under "help_watched"); a click
//    on either plays it; right-click: Play, Reset; Reset All. Configure: Read
//    Subtitles Aloud, the voice (Generate Speech's models), Download Voice...
//    The speaker button turns Read Subtitles Aloud on / off; held, it shows the
//    voice's volume, moved up and down while still held ("help_voice_volume").
//  - Topics: a tree with a search field; a topic with a tutorial shows a
//    small play mark that plays it. Below, the topic's text (sc::markdown)
//    and its tutorial.
//
// The tutorial's timing is sc::help::TutorialPlayer; what a step does in the
// application, and where its targets are, is MainWindow's (onPerform /
// onTarget). The subtitles and the pointer are drawn by SubtitleOverlay, a
// transparent component MainWindow keeps on top of its content.
//
// Read aloud: each subtitle is spoken by the chosen Generate Speech model
// (audio.cpp CLI, sc::GenerateService); the WAVs are kept in a cache folder
// (sc::acpp::dir()/speech-cache) and played on a device of their own, so the
// file's playback is not touched. The subtitles not spoken yet are made in
// the background, in the tutorial's order: it starts once the first
// kLeadSegments are ready, and a step whose speech is not made yet waits for it.
#include <JuceHeader.h>
#include "HelpContent.h"
#include "TutorialPlayer.h"
#include <functional>
#include <memory>

class Application;

namespace sc::help
{

/** The subtitles and the pointer, over the main window (no mouse). */
class SubtitleOverlay : public juce::Component
{
public:
    SubtitleOverlay();
    void setSubtitle (const juce::String& text);
    const juce::String& subtitle() const noexcept { return text_; }
    void setPointer (juce::Point<float> p, float click, bool visible);
    bool pointerVisible() const noexcept { return pointerOn_; }
    juce::Point<float> pointer() const noexcept { return pointer_; }
    /** Where the subtitle is drawn (empty without one). */
    juce::Rectangle<float> subtitleBox() const;
    void paint (juce::Graphics& g) override;

private:
    juce::String text_;
    juce::Point<float> pointer_;
    float click_ = -1.0f;
    bool pointerOn_ = false;
    juce::Font subtitleFont() const;
};

class HelpPanel : public juce::Component, private juce::Timer, private TutorialPlayer::Host
{
public:
    explicit HelpPanel (Application& app);
    ~HelpPanel() override;

    /** Set by MainWindow. */
    std::function<void (const Step&)> onPerform;
    std::function<juce::Point<float> (const juce::String&)> onTarget;   // in the overlay's coordinates
    SubtitleOverlay* overlay = nullptr;

    /** Read aloud starts a tutorial once this many of its subtitles are spoken. */
    static constexpr int kLeadSegments = 2;

    // Tutorials.
    void playTutorial (const juce::String& id);
    void pauseOrResume();
    void stopTutorial();
    TutorialPlayer& player() noexcept { return player_; }
    bool isWatched (const juce::String& id) const { return watched_.contains (id); }
    void resetWatched (const juce::String& id);
    void resetAllWatched();
    /** Moves a playing tutorial on (tests; the timer does it otherwise). */
    void advanceForTests (double dt) { player_.advance (dt); refreshTransport(); }
    juce::String statusText() const { return status_.getText(); }
    /** All Tutorials folded (the chevron in front of its title). */
    bool tutorialsCollapsed() const noexcept { return collapsed_; }
    void setTutorialsCollapsed (bool c);
    juce::Component& tutorialsChevron() noexcept;

    // Topics.
    void showTopic (const juce::String& id);
    const juce::String& shownTopic() const noexcept { return topicId_; }
    juce::String shownTopicText() const;
    void setSearch (const juce::String& text);
    /** The topics the tree lists (search applied). */
    int numListedTopics() const noexcept { return listed_; }

    // Read aloud.
    bool readAloud() const noexcept { return readAloud_; }
    void setReadAloud (bool on);
    const juce::String& voiceId() const noexcept { return voiceId_; }
    void setVoiceId (const juce::String& id);
    /** The chosen voice and the audio.cpp tool are installed. */
    bool voiceReady() const;
    juce::PopupMenu configureMenu() const;
    void runConfigureItem (int id);
    enum ConfigureIds { CfgReadAloud = 1, CfgVoiceBase = 10, CfgDownload = 30 };
    /** The voice's volume, 0..1 (the speaker button held). */
    float voiceVolume() const noexcept { return volume_; }
    void setVoiceVolume (float v, bool save = true);
    /** This tutorial plays, or waits for its first subtitles to be spoken. */
    bool isRunning (const juce::String& id) const;
    juce::Component& speakerButton() noexcept;
    bool volumePopupVisible() const noexcept;
    /** A tutorial waits for its first subtitles to be spoken. */
    bool startPending() const noexcept { return startWhenReady_.isNotEmpty(); }
    /** Subtitles still to be spoken by the running voice job. */
    int pendingSpeech() const noexcept { return pending_.size(); }
    /** Tests: speak with this instead of audio.cpp (it writes the WAV and
        returns an empty string, or an error), the cache in cacheDir. */
    using SpeechMaker = std::function<juce::String (const juce::String& text, const juce::File& wav)>;
    void setSpeechMakerForTests (SpeechMaker maker, const juce::File& cacheDir);

    juce::ListBox& tutorialList() noexcept { return list_; }
    juce::TreeView& topicTree() noexcept { return tree_; }

    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    struct ListModel;
    struct TopicItem;
    struct TextView;
    struct Narration;
    class IconButton;
    class SpeakerButton;
    class VolumePopup;

    Application& app;
    TutorialPlayer player_ { *this };
    juce::StringArray watched_;
    juce::String topicId_;
    int listed_ = 0;
    bool readAloud_ = false, collapsed_ = false;
    juce::String voiceId_;
    float volume_ = 1.0f, holdBase_ = 1.0f;

    juce::Label playingLabel_, stepLabel_, tutorialsLabel_, topicsLabel_, searchLabel_, status_, topicTitle_;
    std::unique_ptr<IconButton> playBtn_, stopBtn_;
    std::unique_ptr<SpeakerButton> speakerBtn_;
    std::unique_ptr<VolumePopup> volumePopup_;
    std::unique_ptr<juce::Component> chevron_;
    juce::TextButton configureBtn_ { "Configure" }, resetAllBtn_ { "Reset All" }, playTopicBtn_;
    juce::Component progress_;
    double progressValue_ = 0.0;
    std::unique_ptr<ListModel> listModel_;
    juce::ListBox list_;
    juce::TreeView tree_;
    std::unique_ptr<juce::TreeViewItem> root_;
    juce::TextEditor search_;
    std::unique_ptr<TextView> text_;
    juce::Viewport textViewport_;
    std::unique_ptr<Narration> narration_;

    // The voice job: the subtitles still to speak (message thread), its
    // counts, the tutorial waiting for its first ones.
    int jobId_ = 0, jobDone_ = 0, jobTotal_ = 0;
    juce::StringArray pending_;
    juce::String startWhenReady_, voiceError_;
    std::shared_ptr<std::atomic<bool>> jobCancel_;
    SpeechMaker speechMaker_;

    void rebuildTree();
    void refreshTransport();
    void saveSettings() const;
    void startNow (const Tutorial& t);
    void startSpeechJob (const juce::StringArray& todo);
    void cancelSpeechJob();
    void speechMade (const juce::String& text, const juce::String& error);
    void speechJobEnded();
    bool leadReady (const Tutorial& t) const;
    void maybeStartPending();
    void showVolumePopup (bool show);
    void downloadVoice();
    void timerCallback() override;

    // TutorialPlayer::Host
    juce::Point<float> targetPoint (const juce::String& target) override;
    void perform (const Step& step) override;
    void showSubtitle (const juce::String& text) override;
    void showPointer (juce::Point<float> p, float click, bool visible) override;
    double speechSeconds (const juce::String& text) override;
    void speak (const juce::String& text) override;
    void pauseSpeech (bool paused) override;
    void stopSpeech() override;
    bool speechReady (const juce::String& text) override;
    void finished (const juce::String& id, bool completed) override;

    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>> (true);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HelpPanel)
};

} // namespace sc::help
