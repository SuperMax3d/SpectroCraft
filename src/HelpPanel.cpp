// SpectroCraft - the Help panel and the tutorials' subtitles (issue #238); see include/HelpPanel.h
#include "HelpPanel.h"
#include "Application.h"
#include "AcppSetup.h"
#include "AI/GenerateService.h"
#include "Markdown.h"

#include <map>
#include <thread>

namespace sc::help
{
namespace
{
const juce::Colour kBg (38, 40, 44), kInk (225, 228, 234), kFaint (150, 156, 166), kAccent (255, 176, 32),
    kRowSel (60, 90, 140), kListBg (30, 32, 35);

juce::String watchedKey() { return "help_watched"; }
juce::String readAloudKey() { return "help_read_aloud"; }
juce::String voiceKey() { return "help_voice"; }

// A spoken subtitle's file name in the cache: the voice and the text, hashed.
juce::String cacheName (const juce::String& voice, const juce::String& text)
{
    return juce::String::toHexString ((voice + "|" + text).hashCode64()) + "_" + juce::String (text.length()) + ".wav";
}

void styleHeader (juce::Label& l, const juce::String& text)
{
    l.setText (text, juce::dontSendNotification);
    l.setColour (juce::Label::textColourId, kInk);
    l.setFont (juce::FontOptions (13.5f, juce::Font::bold));
}

// A tick: the tutorial was watched.
void drawCheck (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
{
    juce::Path p;
    p.startNewSubPath (r.getX() + r.getWidth() * 0.1f, r.getCentreY());
    p.lineTo (r.getX() + r.getWidth() * 0.4f, r.getBottom() - r.getHeight() * 0.15f);
    p.lineTo (r.getRight() - r.getWidth() * 0.05f, r.getY() + r.getHeight() * 0.1f);
    g.setColour (c);
    g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void drawPlayMark (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
{
    juce::Path t;
    t.addTriangle (r.getX(), r.getY(), r.getX(), r.getBottom(), r.getRight(), r.getCentreY());
    g.setColour (c);
    g.fillPath (t);
}
} // namespace

// ---------------------------------------------------------------- subtitles

SubtitleOverlay::SubtitleOverlay()
{
    setInterceptsMouseClicks (false, false);
    setComponentID ("help-subtitles");
}

void SubtitleOverlay::setSubtitle (const juce::String& text)
{
    if (text == text_) return;
    text_ = text;
    repaint();
}

void SubtitleOverlay::setPointer (juce::Point<float> p, float click, bool visible)
{
    if (p == pointer_ && click == click_ && visible == pointerOn_) return;
    pointer_ = p;
    click_ = click;
    pointerOn_ = visible;
    repaint();
}

juce::Font SubtitleOverlay::subtitleFont() const
{
    const float h = juce::jlimit (22.0f, 46.0f, (float) getWidth() / 30.0f);
    return juce::Font (juce::FontOptions (h, juce::Font::bold));
}

juce::Rectangle<float> SubtitleOverlay::subtitleBox() const
{
    if (text_.isEmpty()) return {};
    const auto f = subtitleFont();
    const float maxW = (float) getWidth() * 0.86f;
    juce::GlyphArrangement ga;
    ga.addFittedText (f, text_, 0.0f, 0.0f, maxW, f.getHeight() * 2.4f, juce::Justification::centred, 2, 1.0f);
    auto b = ga.getBoundingBox (0, -1, true);
    return b.withPosition (((float) getWidth() - b.getWidth()) * 0.5f, (float) getHeight() - b.getHeight() - f.getHeight() * 0.9f);
}

void SubtitleOverlay::paint (juce::Graphics& g)
{
    if (text_.isNotEmpty())
    {
        // Large, plain, white letters with a dark outline and a soft shadow:
        // readable over anything under them.
        const auto f = subtitleFont();
        const float maxW = (float) getWidth() * 0.86f;
        juce::GlyphArrangement ga;
        ga.addFittedText (f, text_, ((float) getWidth() - maxW) * 0.5f, 0.0f, maxW, f.getHeight() * 2.4f,
                          juce::Justification::centredBottom, 2, 1.0f);
        const auto b = ga.getBoundingBox (0, -1, true);
        ga.moveRangeOfGlyphs (0, -1, 0.0f, (float) getHeight() - f.getHeight() * 0.9f - b.getBottom());
        juce::Path p;
        ga.createPath (p);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillPath (p, juce::AffineTransform::translation (2.0f, 3.0f));
        g.setColour (juce::Colours::black.withAlpha (0.85f));
        g.strokePath (p, juce::PathStrokeType (std::max (3.0f, f.getHeight() * 0.11f), juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));
        g.setColour (juce::Colours::white);
        g.fillPath (p);
    }
    if (pointerOn_)
    {
        // The "click": a ring that grows and fades.
        if (click_ >= 0.0f)
        {
            const float r = 8.0f + 22.0f * click_;
            g.setColour (kAccent.withAlpha (1.0f - click_));
            g.drawEllipse (pointer_.x - r, pointer_.y - r, 2.0f * r, 2.0f * r, 3.0f);
        }
        // An arrow pointer, its tip at the point.
        juce::Path a;
        a.startNewSubPath (0.0f, 0.0f);
        a.lineTo (0.0f, 24.0f);
        a.lineTo (6.5f, 18.5f);
        a.lineTo (11.0f, 28.0f);
        a.lineTo (15.0f, 26.0f);
        a.lineTo (10.5f, 17.0f);
        a.lineTo (18.0f, 17.0f);
        a.closeSubPath();
        a.applyTransform (juce::AffineTransform::translation (pointer_));
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillPath (a, juce::AffineTransform::translation (2.0f, 2.0f));
        g.setColour (juce::Colours::white);
        g.fillPath (a);
        g.setColour (juce::Colours::black);
        g.strokePath (a, juce::PathStrokeType (1.4f));
    }
}

// ---------------------------------------------------------------- parts

class HelpPanel::IconButton : public juce::Button
{
public:
    enum class Kind { play, pause, stop, speaker };
    IconButton (Kind k, const juce::String& tip) : juce::Button (tip), kind (k) { setTooltip (tip); }
    Kind kind;
    bool lit = false;
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (3.0f);
        const auto c = ! isEnabled() ? kFaint.withAlpha (0.5f) : (over || down || lit) ? juce::Colours::white : kInk;
        g.setColour (c);
        const float s = std::min (r.getWidth(), r.getHeight());
        r = r.withSizeKeepingCentre (s, s);
        switch (kind)
        {
            case Kind::play: drawPlayMark (g, r.reduced (s * 0.12f), c); break;
            case Kind::pause:
                g.fillRect (r.reduced (s * 0.15f).removeFromLeft (s * 0.25f));
                g.fillRect (r.reduced (s * 0.15f).removeFromRight (s * 0.25f));
                break;
            case Kind::stop: g.fillRect (r.reduced (s * 0.18f)); break;
            case Kind::speaker:
            {
                juce::Path p;
                const auto q = r.reduced (s * 0.1f);
                p.startNewSubPath (q.getX(), q.getY() + q.getHeight() * 0.35f);
                p.lineTo (q.getX() + q.getWidth() * 0.3f, q.getY() + q.getHeight() * 0.35f);
                p.lineTo (q.getX() + q.getWidth() * 0.6f, q.getY());
                p.lineTo (q.getX() + q.getWidth() * 0.6f, q.getBottom());
                p.lineTo (q.getX() + q.getWidth() * 0.3f, q.getY() + q.getHeight() * 0.65f);
                p.lineTo (q.getX(), q.getY() + q.getHeight() * 0.65f);
                p.closeSubPath();
                g.fillPath (p);
                if (lit)
                    for (int i = 1; i <= 2; ++i)
                    {
                        juce::Path w;
                        const float rr = q.getWidth() * (0.18f * (float) i);
                        w.addCentredArc (q.getX() + q.getWidth() * 0.62f, q.getCentreY(), rr, rr * 1.4f, 0.0f, 0.5f, 2.6f, true);
                        g.strokePath (w, juce::PathStrokeType (1.4f));
                    }
                break;
            }
        }
    }
};

struct HelpPanel::ListModel : public juce::ListBoxModel
{
    explicit ListModel (HelpPanel& p) : panel (p) {}
    HelpPanel& panel;
    int getNumRows() override { return (int) tutorials().size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) tutorials().size())) return;
        const auto& t = tutorials()[(size_t) row];
        if (selected) g.fillAll (kRowSel);
        const bool playing = panel.player_.active() && panel.player_.tutorialId() == t.id;
        g.setColour (playing ? kAccent : kInk);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (t.title, 10, 0, w - 40, h, juce::Justification::centredLeft, true);
        if (panel.isWatched (t.id))
            drawCheck (g, { (float) w - 26.0f, (float) h * 0.25f, 14.0f, (float) h * 0.5f }, juce::Colour (110, 220, 120));
    }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (juce::isPositiveAndBelow (row, (int) tutorials().size())) panel.playTutorial (tutorials()[(size_t) row].id);
    }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu() || ! juce::isPositiveAndBelow (row, (int) tutorials().size())) return;
        const auto id = tutorials()[(size_t) row].id;
        juce::PopupMenu m;
        m.addItem (1, "Play");
        m.addItem (2, "Reset", panel.isWatched (id));
        m.addSeparator();
        m.addItem (3, "Reset All", ! panel.watched_.isEmpty());
        juce::Component::SafePointer<HelpPanel> safe (&panel);
        m.showMenuAsync (juce::PopupMenu::Options(), [safe, id] (int r)
        {
            if (safe == nullptr) return;
            if (r == 1) safe->playTutorial (id);
            else if (r == 2) safe->resetWatched (id);
            else if (r == 3) safe->resetAllWatched();
        });
    }
    juce::String getTooltipForRow (int row) override
    {
        if (! juce::isPositiveAndBelow (row, (int) tutorials().size())) return {};
        const auto& t = tutorials()[(size_t) row];
        return t.title + " (" + juce::String ((int) t.steps.size()) + " steps). Double-click to play; right-click to reset.";
    }
};

struct HelpPanel::TopicItem : public juce::TreeViewItem
{
    TopicItem (HelpPanel& p, const Topic* t) : panel (p), topic (t) {}
    HelpPanel& panel;
    const Topic* topic;   // nullptr = the root
    bool mightContainSubItems() override { return getNumSubItems() > 0; }
    juce::String getUniqueName() const override { return topic != nullptr ? topic->id : juce::String ("root"); }
    int getItemHeight() const override { return 22; }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        if (topic == nullptr) return;
        if (isSelected()) g.fillAll (kRowSel);
        g.setColour (kInk);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (topic->title, 4, 0, w - 24, h, juce::Justification::centredLeft, true);
        if (! topic->tutorials.isEmpty())   // a tutorial is available
            drawPlayMark (g, { (float) w - 16.0f, (float) h * 0.3f, 8.0f, (float) h * 0.4f }, kAccent);
    }
    void itemSelectionChanged (bool now) override
    {
        if (now && topic != nullptr) panel.showTopic (topic->id);
    }
};

struct HelpPanel::TextView : public juce::Component
{
    juce::AttributedString text;
    juce::TextLayout layout;
    void setMarkdown (const juce::String& md, int width)
    {
        text = sc::markdown::toAttributed (md, 13.5f, kInk);
        text.setWordWrap (juce::AttributedString::byWord);
        relayout (width);
    }
    void relayout (int width)
    {
        layout.createLayout (text, (float) std::max (60, width - 16));
        setSize (std::max (60, width), (int) std::ceil (layout.getHeight()) + 16);
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        layout.draw (g, getLocalBounds().toFloat().reduced (8.0f));
    }
};

// Each subtitle spoken by a Generate Speech model, cached, played on a device
// of its own (the file's playback stays as it is).
struct HelpPanel::Narration
{
    juce::File cacheDir() const { return sc::acpp::dir().getChildFile ("speech-cache"); }
    juce::File fileFor (const juce::String& voice, const juce::String& text) const
    {
        return cacheDir().getChildFile (cacheName (voice, text));
    }
    double secondsOf (const juce::String& voice, const juce::String& text)
    {
        const auto f = fileFor (voice, text);
        const auto key = f.getFullPathName();
        if (auto it = lengths.find (key); it != lengths.end()) return it->second;
        if (! f.existsAsFile()) return 0.0;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (f.createInputStream().release(), true));
        const double s = r != nullptr && r->sampleRate > 0.0 ? (double) r->lengthInSamples / r->sampleRate : 0.0;
        lengths[key] = s;
        return s;
    }

    void play (const juce::File& f)
    {
#if ! (defined(SC_NO_AUDIO_DEVICE) && SC_NO_AUDIO_DEVICE)
        stop();
        if (! f.existsAsFile()) return;
        if (device == nullptr)
        {
            device = std::make_unique<juce::AudioDeviceManager>();
            if (device->initialiseWithDefaultDevices (0, 2).isNotEmpty())
            {
                device.reset();
                return;
            }
            device->addAudioCallback (&player);
            player.setSource (&transport);
        }
        juce::WavAudioFormat wav;
        auto* reader = wav.createReaderFor (f.createInputStream().release(), true);
        if (reader == nullptr) return;
        source = std::make_unique<juce::AudioFormatReaderSource> (reader, true);
        transport.setSource (source.get(), 0, nullptr, reader->sampleRate);
        transport.start();
#else
        juce::ignoreUnused (f);
#endif
    }
    void pause (bool p)
    {
        if (source == nullptr) return;
        if (p) transport.stop();
        else transport.start();
    }
    void stop()
    {
        transport.stop();
        transport.setSource (nullptr);
        source.reset();
    }
    ~Narration()
    {
        stop();
        if (device != nullptr)
        {
            player.setSource (nullptr);
            device->removeAudioCallback (&player);
        }
    }

    std::map<juce::String, double> lengths;
    std::unique_ptr<juce::AudioDeviceManager> device;
    juce::AudioSourcePlayer player;
    juce::AudioTransportSource transport;
    std::unique_ptr<juce::AudioFormatReaderSource> source;
    std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>> (false);
    bool preparing = false;
};

// ---------------------------------------------------------------- the panel

HelpPanel::HelpPanel (Application& a) : app (a), narration_ (std::make_unique<Narration>())
{
    setComponentID ("help-panel");
    if (app.recentStore != nullptr)
    {
        watched_ = parseWatched (app.recentStore->getValue (watchedKey()));
        readAloud_ = app.recentStore->getIntValue (readAloudKey(), 0) != 0;
        voiceId_ = app.recentStore->getValue (voiceKey(), "pocket-tts-7m");
    }
    if (! sc::acpp::generationSpec (voiceId_).has_value()) voiceId_ = "pocket-tts-7m";

    styleHeader (playingLabel_, "Currently Playing: -");
    stepLabel_.setColour (juce::Label::textColourId, kFaint);
    stepLabel_.setFont (juce::FontOptions (12.0f));
    stepLabel_.setJustificationType (juce::Justification::centredRight);
    styleHeader (tutorialsLabel_, "All Tutorials");
    styleHeader (topicsLabel_, "Topics");
    searchLabel_.setText ("Search:", juce::dontSendNotification);
    searchLabel_.setColour (juce::Label::textColourId, kInk);
    searchLabel_.setFont (juce::FontOptions (13.0f));
    styleHeader (topicTitle_, {});
    topicTitle_.setJustificationType (juce::Justification::centred);
    status_.setColour (juce::Label::textColourId, kFaint);
    status_.setFont (juce::FontOptions (12.0f));
    for (auto* l : { &playingLabel_, &stepLabel_, &tutorialsLabel_, &topicsLabel_, &searchLabel_, &status_, &topicTitle_ })
        addAndMakeVisible (*l);

    playBtn_ = std::make_unique<IconButton> (IconButton::Kind::play, "Play / Pause the tutorial");
    stopBtn_ = std::make_unique<IconButton> (IconButton::Kind::stop, "Stop the tutorial");
    speakerBtn_ = std::make_unique<IconButton> (IconButton::Kind::speaker, "Read Subtitles Aloud (Configure to choose or download the voice)");
    playBtn_->onClick = [this]
    {
        if (player_.active()) pauseOrResume();
        else
        {
            const int row = list_.getSelectedRow();
            playTutorial (juce::isPositiveAndBelow (row, (int) tutorials().size()) ? tutorials()[(size_t) row].id
                                                                                  : tutorials().front().id);
        }
    };
    stopBtn_->onClick = [this] { stopTutorial(); };
    speakerBtn_->onClick = [this] { setReadAloud (! readAloud_); };
    for (auto* b : { playBtn_.get(), stopBtn_.get(), speakerBtn_.get() })
        addAndMakeVisible (*b);
    progress_.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (progress_);

    configureBtn_.setTooltip ("Read the subtitles aloud, choose and download the voice");
    configureBtn_.onClick = [this]
    {
        juce::Component::SafePointer<HelpPanel> safe (this);
        configureMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&configureBtn_),
                                       [safe] (int r) { if (safe != nullptr && r != 0) safe->runConfigureItem (r); });
    };
    resetAllBtn_.setTooltip ("Forget which tutorials were watched");
    resetAllBtn_.onClick = [this] { resetAllWatched(); };
    playTopicBtn_.onClick = [this]
    {
        if (const auto* t = topic (topicId_); t != nullptr && ! t->tutorials.isEmpty()) playTutorial (t->tutorials[0]);
    };
    for (auto* b : { &configureBtn_, &resetAllBtn_, &playTopicBtn_ })
        addAndMakeVisible (*b);

    listModel_ = std::make_unique<ListModel> (*this);
    list_.setModel (listModel_.get());
    list_.setRowHeight (24);
    list_.setColour (juce::ListBox::backgroundColourId, kListBg);
    addAndMakeVisible (list_);

    search_.setTextToShowWhenEmpty ("words to find", kFaint);
    search_.onTextChange = [this] { setSearch (search_.getText()); };
    addAndMakeVisible (search_);
    tree_.setRootItemVisible (false);
    tree_.setDefaultOpenness (true);
    tree_.setColour (juce::TreeView::backgroundColourId, kListBg);
    tree_.setIndentSize (16);
    addAndMakeVisible (tree_);

    text_ = std::make_unique<TextView>();
    textViewport_.setViewedComponent (text_.get(), false);
    textViewport_.setScrollBarsShown (true, false);
    addAndMakeVisible (textViewport_);

    rebuildTree();
    showTopic ("intro");
    refreshTransport();
    setSize (420, 700);
}

HelpPanel::~HelpPanel()
{
    alive_->store (false);
    narration_->cancel->store (true);
    stopTimer();
    if (player_.active()) player_.stop();
    tree_.setRootItem (nullptr);
    list_.setModel (nullptr);
}

void HelpPanel::saveSettings() const
{
    if (app.recentStore == nullptr) return;
    app.recentStore->setValue (watchedKey(), serialiseWatched (watched_));
    app.recentStore->setValue (readAloudKey(), readAloud_ ? 1 : 0);
    app.recentStore->setValue (voiceKey(), voiceId_);
}

void HelpPanel::rebuildTree()
{
    tree_.setRootItem (nullptr);
    root_ = std::make_unique<TopicItem> (*this, nullptr);
    const auto shown = search (search_.getText());
    listed_ = (int) shown.size();
    const bool filtering = search_.getText().trim().isNotEmpty();
    std::map<juce::String, TopicItem*> items;
    for (const auto* t : shown)
    {
        auto* item = new TopicItem (*this, t);
        TopicItem* parent = static_cast<TopicItem*> (root_.get());
        if (! filtering && t->parent.isNotEmpty())
            if (auto it = items.find (t->parent); it != items.end()) parent = it->second;
        parent->addSubItem (item);
        items[t->id] = item;
    }
    tree_.setRootItem (root_.get());
}

void HelpPanel::setSearch (const juce::String& text)
{
    if (search_.getText() != text) search_.setText (text, false);
    rebuildTree();
    // The first topic found shows at once.
    const auto shown = search (text);
    if (text.trim().isNotEmpty() && ! shown.empty()) showTopic (shown.front()->id);
}

void HelpPanel::showTopic (const juce::String& id)
{
    const auto* t = topic (id);
    if (t == nullptr) return;
    topicId_ = id;
    topicTitle_.setText (t->title.toUpperCase(), juce::dontSendNotification);
    text_->setMarkdown (t->body, std::max (120, textViewport_.getMaximumVisibleWidth()));
    textViewport_.setViewPosition (0, 0);
    if (! t->tutorials.isEmpty())
        if (const auto* tut = tutorial (t->tutorials[0]))
        {
            playTopicBtn_.setButtonText ("Play the tutorial: " + tut->title);
            playTopicBtn_.setVisible (true);
            resized();
            return;
        }
    playTopicBtn_.setVisible (false);
    resized();
}

juce::String HelpPanel::shownTopicText() const
{
    return text_ != nullptr ? text_->text.getText() : juce::String();
}

// ---------------------------------------------------------------- tutorials

void HelpPanel::playTutorial (const juce::String& id)
{
    const auto* t = tutorial (id);
    if (t == nullptr) return;
    if (player_.active()) player_.stop();
    for (int i = 0; i < (int) tutorials().size(); ++i)
        if (tutorials()[(size_t) i].id == id) list_.selectRow (i, true, true);
    if (! readAloud_)
    {
        startNow (*t);
        return;
    }
    if (! voiceReady())
    {
        status_.setText ("Read aloud: the voice is not installed yet (Configure > Download Voice...).", juce::dontSendNotification);
        startNow (*t);
        return;
    }
    // Speak: every subtitle not spoken yet is made first (in the background).
    juce::StringArray todo;
    for (const auto& s : t->steps)
        if (s.text.isNotEmpty() && ! narration_->fileFor (voiceId_, s.text).existsAsFile()) todo.addIfNotAlreadyThere (s.text);
    if (todo.isEmpty())
    {
        startNow (*t);
        return;
    }
    const auto spec = *sc::acpp::generationSpec (voiceId_);
    const auto options = sc::acpp::modelOptions (voiceId_);
    const juce::File model = options.empty() ? juce::File() : options.front().file;
    const juce::String backend = sc::acpp::backendForChoiceId (app.settings.acppBackend);
    const juce::File cache = narration_->cacheDir();
    const juce::String voice = voiceId_;
    auto cancel = narration_->cancel;
    cancel->store (false);
    narration_->preparing = true;
    status_.setText ("Preparing the voice: 0 / " + juce::String (todo.size()) + "...", juce::dontSendNotification);
    refreshTransport();
    const Tutorial copy = *t;
    std::thread ([this, guard = alive_, todo, spec, model, backend, cache, voice, cancel, copy]
    {
        cache.createDirectory();
        juce::String error;
        for (int i = 0; i < todo.size() && ! cancel->load(); ++i)
        {
            sc::GenerateService::Request req;
            req.modelId = juce::String (spec.id);
            req.model = model;
            req.backend = backend;
            req.prompt = todo[i];
            req.workDir = cache.getChildFile ("work");
            auto res = sc::GenerateService::run (req, nullptr, [cancel] { return cancel->load(); });
            if (! res.ok)
            {
                error = res.error + (res.detail.isNotEmpty() ? " " + res.detail.getLastCharacters (200) : juce::String());
                break;
            }
            const auto dest = cache.getChildFile (cacheName (voice, todo[i]));
            res.outputFile.moveFileTo (dest);
            juce::MessageManager::callAsync ([this, guard, i, n = todo.size()]
            {
                if (guard->load()) status_.setText ("Preparing the voice: " + juce::String (i + 1) + " / " + juce::String (n) + "...",
                                                    juce::dontSendNotification);
            });
        }
        cache.getChildFile ("work").deleteRecursively();
        juce::MessageManager::callAsync ([this, guard, error, cancel, copy]
        {
            if (! guard->load()) return;
            narration_->preparing = false;
            if (cancel->load()) { status_.setText ("Stopped.", juce::dontSendNotification); refreshTransport(); return; }
            if (error.isNotEmpty()) status_.setText ("The voice failed (" + error + "): playing without it.", juce::dontSendNotification);
            else status_.setText ({}, juce::dontSendNotification);
            startNow (copy);
        });
    }).detach();
}

void HelpPanel::startNow (const Tutorial& t)
{
    player_.start (t);
    if (player_.active()) startTimerHz (30);
    refreshTransport();
}

void HelpPanel::pauseOrResume()
{
    if (player_.state() == TutorialPlayer::State::playing) player_.pause();
    else if (player_.state() == TutorialPlayer::State::paused) player_.resume();
    refreshTransport();
}

void HelpPanel::stopTutorial()
{
    if (narration_->preparing) narration_->cancel->store (true);
    if (player_.active()) player_.stop();
    refreshTransport();
}

void HelpPanel::resetWatched (const juce::String& id)
{
    watched_.removeString (id);
    saveSettings();
    list_.repaint();
}

void HelpPanel::resetAllWatched()
{
    watched_.clear();
    saveSettings();
    list_.repaint();
}

void HelpPanel::refreshTransport()
{
    const bool active = player_.active();
    playBtn_->kind = player_.state() == TutorialPlayer::State::playing ? IconButton::Kind::pause : IconButton::Kind::play;
    playBtn_->setTooltip (player_.state() == TutorialPlayer::State::playing ? "Pause the tutorial" : "Play the tutorial");
    playBtn_->setEnabled (! narration_->preparing);
    stopBtn_->setEnabled (active || narration_->preparing);
    playBtn_->repaint();
    playingLabel_.setText ("Currently Playing: " + (active ? player_.tutorialTitle() : juce::String ("-")), juce::dontSendNotification);
    stepLabel_.setText (active ? juce::String (player_.stepIndex() + 1) + " / " + juce::String (player_.numSteps()) : juce::String(),
                        juce::dontSendNotification);
    progressValue_ = player_.progress();
    speakerBtn_->lit = readAloud_;
    speakerBtn_->repaint();
    list_.repaint();
    repaint (progress_.getBounds());
}

void HelpPanel::timerCallback()
{
    static double last = 0.0;
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double dt = (last > 0.0 && now - last < 0.5) ? now - last : 1.0 / 30.0;
    last = now;
    player_.advance (dt);
    if (! player_.active())
    {
        stopTimer();
        last = 0.0;
    }
    refreshTransport();
}

// ---------------------------------------------------------------- read aloud

void HelpPanel::setReadAloud (bool on)
{
    readAloud_ = on;
    saveSettings();
    if (on && ! voiceReady())
        status_.setText ("Read aloud: the voice is downloaded the first time (Configure > Download Voice...).", juce::dontSendNotification);
    else
        status_.setText (on ? "The subtitles will be read aloud." : juce::String(), juce::dontSendNotification);
    refreshTransport();
}

void HelpPanel::setVoiceId (const juce::String& id)
{
    if (! sc::acpp::generationSpec (id).has_value()) return;
    voiceId_ = id;
    saveSettings();
}

bool HelpPanel::voiceReady() const
{
    if (! sc::acpp::platformSupported() || ! sc::acpp::binaryCanGenerate()) return false;
    const auto o = sc::acpp::modelOptions (voiceId_);
    return ! o.empty() && o.front().installed();
}

juce::PopupMenu HelpPanel::configureMenu() const
{
    juce::PopupMenu m;
    m.addItem (CfgReadAloud, "Read Subtitles Aloud", sc::acpp::platformSupported(), readAloud_);
    m.addSeparator();
    const auto voices = sc::acpp::speechChoices();
    for (size_t i = 0; i < voices.size(); ++i)
    {
        const auto o = sc::acpp::modelOptions (juce::String (voices[i].id));
        const bool installed = ! o.empty() && o.front().installed();
        m.addItem (CfgVoiceBase + (int) i, voices[i].label + (installed ? juce::String() : juce::String ("  (Download Required)")),
                   true, voiceId_ == juce::String (voices[i].id));
    }
    m.addItem (CfgDownload, "Download Voice...", sc::acpp::platformSupported() && ! voiceReady());
    m.addSeparator();
    m.addItem (CfgSpeechWindow, "Generate Speech...", sc::acpp::platformSupported());
    return m;
}

void HelpPanel::runConfigureItem (int id)
{
    const auto voices = sc::acpp::speechChoices();
    if (id == CfgReadAloud) setReadAloud (! readAloud_);
    else if (id >= CfgVoiceBase && id < CfgVoiceBase + (int) voices.size()) setVoiceId (juce::String (voices[(size_t) (id - CfgVoiceBase)].id));
    else if (id == CfgDownload) downloadVoice();
    else if (id == CfgSpeechWindow && onOpenSpeechWindow) onOpenSpeechWindow();
}

void HelpPanel::downloadVoice()
{
    const auto options = sc::acpp::modelOptions (voiceId_);
    if (options.empty()) return;
    const auto option = options.front();
    int binaryChoice = -1;
    const juce::String backend = sc::acpp::backendForChoiceId (app.settings.acppBackend);
    if (! sc::acpp::confirmMissing ("Read Subtitles Aloud", sc::acpp::dir(), backend, &option, this, &binaryChoice, true))
        return;
    std::optional<sc::acpp::ModelOption> want;
    if (! option.installed()) want = option;
    status_.setText ("Downloading the voice...", juce::dontSendNotification);
    juce::Component::SafePointer<HelpPanel> safe (this);
    sc::acpp::downloadMissing (this, sc::acpp::dir(), binaryChoice, want, alive_,
        [safe] (bool ok, bool cancelled, juce::String err)
        {
            if (safe == nullptr) return;
            safe->status_.setText (ok ? (safe->voiceReady() ? juce::String ("The voice is ready.") : juce::String ("The download finished, but the voice is not complete."))
                                      : cancelled ? juce::String ("Download cancelled.") : "Download failed: " + err,
                                   juce::dontSendNotification);
        });
}

// ---------------------------------------------------------------- the player's host

juce::Point<float> HelpPanel::targetPoint (const juce::String& target)
{
    return onTarget ? onTarget (target) : juce::Point<float> { -1.0f, -1.0f };
}

void HelpPanel::perform (const Step& step)
{
    if (onPerform) onPerform (step);
}

void HelpPanel::showSubtitle (const juce::String& text)
{
    if (overlay == nullptr) return;
    overlay->setSubtitle (text);
    overlay->setVisible (text.isNotEmpty() || overlay->pointerVisible());
    if (overlay->isVisible()) overlay->toFront (false);
}

void HelpPanel::showPointer (juce::Point<float> p, float click, bool visible)
{
    if (overlay == nullptr) return;
    overlay->setPointer (p, click, visible);
    overlay->setVisible (visible || overlay->subtitle().isNotEmpty());
}

double HelpPanel::speechSeconds (const juce::String& text)
{
    return readAloud_ ? narration_->secondsOf (voiceId_, text) : 0.0;
}

void HelpPanel::speak (const juce::String& text)
{
    if (readAloud_) narration_->play (narration_->fileFor (voiceId_, text));
}

void HelpPanel::pauseSpeech (bool paused) { narration_->pause (paused); }
void HelpPanel::stopSpeech() { narration_->stop(); }

void HelpPanel::finished (const juce::String& id, bool completed)
{
    if (completed && id.isNotEmpty())
    {
        watched_.addIfNotAlreadyThere (id);
        saveSettings();
    }
    if (overlay != nullptr) overlay->setVisible (false);
    refreshTransport();
}

// ---------------------------------------------------------------- layout

void HelpPanel::resized()
{
    auto b = getLocalBounds().reduced (8, 6);
    {
        auto row = b.removeFromTop (26);
        stopBtn_->setBounds (row.removeFromRight (24));
        row.removeFromRight (4);
        playBtn_->setBounds (row.removeFromRight (24));
        row.removeFromRight (6);
        playingLabel_.setBounds (row);
    }
    {
        auto row = b.removeFromTop (16);
        stepLabel_.setBounds (row.removeFromRight (60));
        progress_.setBounds (row.reduced (0, 4));
    }
    status_.setBounds (b.removeFromTop (18));
    b.removeFromTop (4);
    {
        auto row = b.removeFromTop (26);
        speakerBtn_->setBounds (row.removeFromRight (26));
        row.removeFromRight (2);
        configureBtn_.setBounds (row.removeFromRight (84));
        row.removeFromRight (6);
        resetAllBtn_.setBounds (row.removeFromRight (78));
        tutorialsLabel_.setBounds (row);
    }
    const int listH = juce::jlimit (60, 160, (int) tutorials().size() * 24 + 4);
    list_.setBounds (b.removeFromTop (listH));
    b.removeFromTop (8);
    {
        auto row = b.removeFromTop (26);
        topicsLabel_.setBounds (row.removeFromLeft (70));
        searchLabel_.setBounds (row.removeFromLeft (56));
        search_.setBounds (row.reduced (0, 2));
    }
    const int treeH = juce::jmax (80, b.getHeight() * 2 / 5);
    tree_.setBounds (b.removeFromTop (treeH));
    b.removeFromTop (6);
    topicTitle_.setBounds (b.removeFromTop (22));
    if (playTopicBtn_.isVisible())
        playTopicBtn_.setBounds (b.removeFromBottom (26));
    textViewport_.setBounds (b);
    if (text_ != nullptr) text_->relayout (std::max (120, textViewport_.getMaximumVisibleWidth()));
}

void HelpPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    const auto r = progress_.getBounds().toFloat();
    g.setColour (juce::Colour (24, 26, 29));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (kAccent);
    g.fillRoundedRectangle (r.withWidth (r.getWidth() * (float) std::clamp (progressValue_, 0.0, 1.0)), 3.0f);
}

} // namespace sc::help
