/*
 * MusicSheetPanel.cpp - the Music Sheet panel (issue #225). See
 * include/MusicSheetPanel.h and docs/music-sheet.md.
 */
#include "MusicSheetPanel.h"
#include "Application.h"
#include "FileDialogs.h"   // system file dialogs everywhere (issue #71)
#include "PrintImages.h"
#include "WorkProgress.h"
#include "CellEditor.h"      // the slow second click's delay (TableCellEditor::delayMs)

#include <algorithm>
#include <cmath>
#include <thread>

namespace mu = sc::music;
namespace md = sc::music::draw;

namespace
{
    const juce::Colour kBg    = juce::Colour::fromRGB (45, 45, 48);
    const juce::Colour kText  = juce::Colour::fromRGB (225, 225, 230);
    const juce::Colour kDim   = juce::Colour::fromRGB (150, 150, 160);
    const juce::Colour kError = juce::Colour::fromRGB (255, 120, 110);

    void styleLabel (juce::Label& l, const juce::String& text, const juce::String& tip = {})
    {
        l.setText (text, juce::dontSendNotification);
        l.setColour (juce::Label::textColourId, kText);
        l.setFont (juce::Font (juce::FontOptions (12.0f)));
        l.setMinimumHorizontalScale (0.8f);
        if (tip.isNotEmpty()) l.setTooltip (tip);
    }

    bool parseDouble (const juce::String& s, double& out)
    {
        const auto t = s.trim();
        if (t.isEmpty() || ! t.containsOnly ("0123456789.-+eE")) return false;
        const double v = t.getDoubleValue();
        if (! std::isfinite (v)) return false;
        out = v;
        return true;
    }

    int labelWidth (const juce::Label& l)
    {
        // The label's own border takes 5 px each side.
        return (int) std::ceil (juce::GlyphArrangement::getStringWidth (l.getFont(), l.getText())) + 14;
    }

    /** Wide enough for its longest item and the arrow (the #227 review: Round to and
        Accidentals were cut). */
    int comboWidth (juce::ComboBox& c, int minW = 44)
    {
        // The look-and-feel's own text size for a box 22 px high.
        const int h0 = c.getHeight();
        if (h0 != 22) c.setSize (std::max (1, c.getWidth()), 22);
        const juce::Font f = c.getLookAndFeel().getComboBoxFont (c);
        if (h0 != 22) c.setSize (c.getWidth(), h0);
        float w = 0.0f;
        for (int i = 0; i < c.getNumItems(); ++i)
            w = std::max (w, juce::GlyphArrangement::getStringWidth (f, c.getItemText (i)));
        return std::max (minW, (int) std::ceil (w) + 44);   // the arrow (30) and the label's borders (10)
    }

    const int kRoundValues[] = { 0, 2, 4, 8, 16, 32 };
    const int kFftSizes[] = { 0, 2048, 4096, 8192, 16384, 32768 };
    const int kUnits[] = { 2, 4, 8, 16 };
}

// ================================================================ the page ===

MusicSheetPanel::SheetView::SheetView (Application& a, MusicSheetPanel& o) : app (a), owner (o)
{
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);
}

MusicSheetPanel::SheetView::~SheetView()
{
    stopTimer();
    if (textEd_ != nullptr)
    {
        textEd_->onFocusLost = nullptr;   // no commit while it goes
        textEd_.reset();
    }
}

void MusicSheetPanel::SheetView::rebuild (int width)
{
    const auto* d = app.doc();
    parts_ = d != nullptr ? mu::buildParts (d->musicSheet) : std::vector<mu::Score> { mu::Score() };
    if (parts_.empty()) parts_.emplace_back();
    score_ = parts_.front();
    width = std::max (120, width);
    const auto header = owner.pageHeader();
    const auto L = md::layoutPage (parts_, (float) width, sp_, md::titleHeight (header, sp_), 2.0f * sp_,
                                   md::labelWidth (parts_, sp_));
    setSize (width, std::max (60, (int) std::ceil (L.height + sp_)));
    layoutHits();
    repaint();
}

void MusicSheetPanel::SheetView::layoutHits()
{
    juce::Image none (juce::Image::ARGB, 1, 1, true);
    juce::Graphics g (none);
    g.reduceClipRegion (0, 0, 0, 0);
    auto st = md::Style::theme (app.musicView.panelDark);
    md::drawPage (g, parts_, (float) getWidth(), sp_, owner.pageHeader(), st, &hits_);
}

void MusicSheetPanel::SheetView::paint (juce::Graphics& g)
{
    // The app's colours or white (the #227 review); Print and PNG stay white.
    auto st = md::Style::theme (app.musicView.panelDark);
    g.fillAll (st.background);
    st.selectedNote = app.musicSelectedNote;
    st.alsoSelected = app.musicExtraNotes;
    st.selectedBar = app.musicSelectedBar;
    md::drawPage (g, parts_, (float) getWidth(), sp_, owner.pageHeader(), st, &hits_);
    // The picked text (its slow second click edits it).
    if (pickedText_ && ! editing_)
        for (const auto& t : hits_.texts)
            if (t == *pickedText_)
            {
                g.setColour (st.selected.withAlpha (0.7f));
                g.drawRoundedRectangle (t.box.expanded (2.0f, 1.0f), 3.0f, 1.0f);
            }
    // The red playhead, as in the tracks (Max's third round on PR #227).
    g.setColour (juce::Colours::red);
    for (const auto& l : playheadLines())
        g.drawLine (l, 1.5f);
    const auto* d = app.doc();
    if (d == nullptr || d->musicSheet.notes.empty())
    {
        g.setColour (st.faint);
        g.setFont (12.0f);
        g.drawText (d == nullptr ? juce::String ("Open a file to write its notes here.")
                                 : juce::String ("No notes yet: Detect finds them in the selection (or the whole file)."),
                    getLocalBounds().reduced (8).removeFromBottom (18), juce::Justification::centredLeft, true);
    }
}

juce::Point<float> MusicSheetPanel::SheetView::headCentre (int noteId) const
{
    for (const auto& h : hits_.notes)
        if (h.noteId == noteId) return h.box.getCentre();
    return { -1.0f, -1.0f };
}

bool MusicSheetPanel::SheetView::placeAt (juce::Point<float> p, double& seconds, int& writtenMidi) const
{
    int part = 0;
    return placeAt (p, seconds, writtenMidi, part);
}

bool MusicSheetPanel::SheetView::placeAt (juce::Point<float> p, double& seconds, int& writtenMidi, int& part) const
{
    const auto* d = app.doc();
    const auto* bh = hits_.barAt (p);
    if (d == nullptr || bh == nullptr || bh->system < 0 || bh->system >= (int) hits_.systems.size()) return false;
    part = bh->part;
    const auto& geo = hits_.systems[(size_t) bh->system];
    const int staff = geo.staffAtY (p.y);
    writtenMidi = std::clamp (mu::naturalMidi (geo.stepAtY (staff, p.y)), 0, 127);
    const mu::BarMap map (d->musicSheet.tempo);
    const double g = mu::gridQuarters (d->musicSheet.analysis.roundTo);
    double pos = std::floor (bh->posAt (p.x) / g + 1e-9) * g;
    pos = std::clamp (pos, 0.0, std::max (0.0, map.quartersPerBar() - g));
    seconds = map.timeOfQuarter ((double) bh->bar * map.quartersPerBar() + pos);
    return true;
}

void MusicSheetPanel::SheetView::mouseDown (const juce::MouseEvent& e)
{
    dragNote_ = 0;
    dragged_ = false;
    if (textEd_ != nullptr) commitTextEdit();
    if (app.doc() == nullptr) return;
    if (e.mods.isPopupMenu())
    {
        stopTimer();
        showMenu (e);
        return;
    }
    // A text: the first click picks it, a slow second click on it edits it in
    // place, as a file is renamed in a file browser (Max's third round on PR #227).
    if (const auto* t = hits_.textAt (e.position); t != nullptr && ! e.mods.isShiftDown())
    {
        if (pickedText_ && *pickedText_ == *t && e.getNumberOfClicks() == 1)
        {
            pendingText_ = *t;
            startTimer (sc::ui::TableCellEditor::delayMs());
        }
        else
        {
            stopTimer();
            pickedText_ = *t;
        }
        repaint();
        return;
    }
    stopTimer();
    if (pickedText_)
    {
        pickedText_.reset();
        repaint();
    }
    if (const int id = hits_.noteAt (e.position); id != 0)
    {
        if (e.mods.isShiftDown())   // more notes picked (Max's comment on PR #227)
        {
            app.toggleMusicNote (id);
            return;
        }
        app.selectMusicNote (id);
        for (const auto& part : parts_)   // every track's staff (Multi Track)
            for (const auto& b : part.bars)
                for (const auto& ev : b.events)
                    for (const auto& n : ev.notes)
                        if (n.noteId == id)
                        {
                            dragNote_ = id;
                            dragStep0_ = n.step;
                            dragAlter0_ = n.midi - mu::naturalMidi (n.step);
                            dragStaff_ = ev.staff;
                        }
        dragY0_ = e.position.y;
        return;
    }
    if (const auto* bh = hits_.barAt (e.position))
        app.selectMusicBar (bh->bar);
    else
        app.clearMusicSelection();
}

void MusicSheetPanel::SheetView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragNote_ == 0) return;
    auto* d = app.doc();
    auto* n = d != nullptr ? d->musicSheet.find (dragNote_) : nullptr;
    if (n == nullptr) return;
    const int steps = (int) std::lround ((dragY0_ - e.position.y) / (sp_ * 0.5f));
    if (steps == 0 && ! dragged_) return;
    dragged_ = true;
    // Up or down the staff, on its notes (the accidental stays only where it started).
    const int written = steps == 0 ? mu::naturalMidi (dragStep0_) + dragAlter0_ : mu::naturalMidi (dragStep0_ + steps);
    const int sounding = std::clamp (written - d->musicSheet.display.transpose, 0, 127);
    if (sounding == n->midi) return;
    n->midi = sounding;
    n->hz = 0.0;
    owner.changed();
}

void MusicSheetPanel::SheetView::mouseUp (const juce::MouseEvent&)
{
    dragNote_ = 0;
    dragged_ = false;
}

void MusicSheetPanel::SheetView::mouseDoubleClick (const juce::MouseEvent& e)
{
    stopTimer();   // a double-click never edits a text
    pendingText_.reset();
    if (e.mods.isPopupMenu() || hits_.noteAt (e.position) != 0 || hits_.textAt (e.position) != nullptr) return;
    double t = 0.0;
    int written = 60, part = 0;
    if (placeAt (e.position, t, written, part))
        owner.addNoteAt (t, written, part);
}

bool MusicSheetPanel::SheetView::keyPressed (const juce::KeyPress& k)
{
    if (app.musicSelectedNote == 0 || owner.selectedNote() == nullptr)
    {
        if (k == juce::KeyPress::escapeKey && app.musicSelectedBar != INT_MIN)
        {
            app.clearMusicSelection();
            return true;
        }
        return false;
    }
    const bool shift = k.getModifiers().isShiftDown();
    const int code = k.getKeyCode();
    if (code == juce::KeyPress::upKey)    { owner.changeSelectedPitch (shift ? 12 : 1); return true; }
    if (code == juce::KeyPress::downKey)  { owner.changeSelectedPitch (shift ? -12 : -1); return true; }
    if (code == juce::KeyPress::leftKey)  { shift ? owner.resizeSelectedNote (-1) : owner.moveSelectedNote (-1); return true; }
    if (code == juce::KeyPress::rightKey) { shift ? owner.resizeSelectedNote (1) : owner.moveSelectedNote (1); return true; }
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
    {
        owner.deleteSelectedNote();
        return true;
    }
    if (code == juce::KeyPress::escapeKey)
    {
        app.clearMusicSelection();
        return true;
    }
    return false;
}

juce::PopupMenu MusicSheetPanel::SheetView::menuAt (juce::Point<float> p)
{
    juce::PopupMenu m;
    auto* d = app.doc();
    if (d == nullptr) return m;
    juce::Component::SafePointer<MusicSheetPanel> safe (&owner);
    // The texts, Transpose, Clef, Accidentals and instruments (Max's third round on PR #227).
    m.addItem ("Configure Sheet...", [safe] { if (safe) safe->showConfigureSheet(); });
    if (const auto* t = hits_.textAt (p))
    {
        const auto hit = *t;
        juce::Component::SafePointer<SheetView> me (this);
        m.addItem ("Edit Text", [me, hit] { if (me) me->beginTextEdit (hit); });
    }
    m.addItem (app.musicPlaybackActive() ? "Stop Playing" : "Play Notes", ! d->musicSheet.notes.empty() || app.musicPlaybackActive(),
               false, [safe] { if (safe) safe->togglePlayNotes(); });
    if (const int id = hits_.noteAt (p); id != 0)
    {
        app.selectMusicNote (id);
        m.addSeparator();
        m.addItem ("Up a Semitone", [safe] { if (safe) safe->changeSelectedPitch (1); });
        m.addItem ("Down a Semitone", [safe] { if (safe) safe->changeSelectedPitch (-1); });
        m.addItem ("Up an Octave", [safe] { if (safe) safe->changeSelectedPitch (12); });
        m.addItem ("Down an Octave", [safe] { if (safe) safe->changeSelectedPitch (-12); });
        m.addSeparator();
        m.addItem ("Longer", [safe] { if (safe) safe->resizeSelectedNote (1); });
        m.addItem ("Shorter", [safe] { if (safe) safe->resizeSelectedNote (-1); });
        m.addSeparator();
        m.addItem ("Delete Note", [safe] { if (safe) safe->deleteSelectedNote(); });
    }
    else if (const auto* bh = hits_.barAt (p))
    {
        const int bar = bh->bar;
        Application* a = &app;
        app.selectMusicBar (bar);
        const bool anchored = bar == 0 || std::any_of (d->musicSheet.tempo.anchors.begin(), d->musicSheet.tempo.anchors.end(),
                                                       [bar] (const auto& x) { return x.first == bar; });
        m.addSeparator();
        m.addItem ("Start Bar " + juce::String (bar + 1) + " at the Playhead", [safe, a, bar]
        {
            if (! safe || a->musicSheet() == nullptr) return;
            mu::moveBarLine (a->musicSheet()->tempo, bar, std::max (0.0, a->playhead));
            safe->changed();
        });
        m.addItem ("Remove Bar " + juce::String (bar + 1) + "'s Anchor", bar != 0 && anchored, false, [safe, a, bar]
        {
            if (! safe || a->musicSheet() == nullptr) return;
            if (mu::removeBarAnchor (a->musicSheet()->tempo, bar)) safe->changed();
        });
    }
    return m;
}

void MusicSheetPanel::SheetView::showMenu (const juce::MouseEvent& e)
{
    auto m = menuAt (e.position);
    if (m.getNumItems() > 0)
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

// ------------------------------------------------- texts edited in place ---

juce::String MusicSheetPanel::SheetView::textOf (const md::TextHit& t) const
{
    const auto* s = app.doc() != nullptr ? &app.doc()->musicSheet : nullptr;
    if (s == nullptr) return {};
    using K = md::TextHit::Kind;
    switch (t.kind)
    {
        case K::title:     return s->info.title.trim().isNotEmpty() ? s->info.title : owner.pageTitle();
        case K::artist:    return s->info.artist;
        case K::text:      return s->info.text;
        case K::trackName: return t.id >= 0 && t.id < (int) s->parts.size() ? s->parts[(size_t) t.id].name : juce::String();
        case K::lyric:     if (const auto* n = s->find (t.id)) return n->text; return {};
    }
    return {};
}

void MusicSheetPanel::SheetView::applyText (const md::TextHit& t, const juce::String& textIn)
{
    auto* d = app.doc();
    if (d == nullptr) return;
    auto& s = d->musicSheet;
    using K = md::TextHit::Kind;
    const auto text = t.kind == K::text ? textIn.trimEnd() : textIn.trim().replaceCharacters ("\r\n", "  ");
    bool any = false;
    auto set = [&any] (juce::String& field, const juce::String& v) { if (field != v) { field = v; any = true; } };
    switch (t.kind)
    {
        case K::title:
            // the file's name, untouched, stays "no title"
            if (s.info.title.trim().isEmpty() && text == owner.pageTitle()) break;
            set (s.info.title, text);
            break;
        case K::artist:    set (s.info.artist, text); break;
        case K::text:      set (s.info.text, text); break;
        case K::trackName:
            if (t.id >= 0 && t.id < 64)
            {
                s.ensureParts (t.id + 1);
                set (s.parts[(size_t) t.id].name, text);
            }
            break;
        case K::lyric:
            if (auto* n = s.find (t.id)) set (n->text, text.substring (0, 200));
            break;
    }
    if (any) owner.changed();
}

bool MusicSheetPanel::SheetView::beginTextEdit (const md::TextHit& t)
{
    stopTimer();
    pendingText_.reset();
    if (textEd_ != nullptr) commitTextEdit();
    const auto it = std::find (hits_.texts.begin(), hits_.texts.end(), t);
    if (it == hits_.texts.end() || app.doc() == nullptr) return false;
    const auto hit = *it;
    using K = md::TextHit::Kind;
    std::unique_ptr<juce::TextEditor> ed;
    if (hit.kind == K::text) ed = std::make_unique<sc::ui::LineBreakEditor>();   // Shift+Enter: a new line
    else ed = std::make_unique<juce::TextEditor>();
    const auto st = md::Style::theme (app.musicView.panelDark);
    ed->setFont (juce::Font (juce::FontOptions (std::clamp (hit.fontHeight, 9.0f, 40.0f),
                                                hit.kind == K::title ? juce::Font::bold
                                                                     : (hit.kind == K::artist || hit.kind == K::lyric ? juce::Font::italic
                                                                                                                      : juce::Font::plain))));
    ed->setColour (juce::TextEditor::backgroundColourId, st.background);
    ed->setColour (juce::TextEditor::textColourId, st.ink);
    ed->setColour (juce::TextEditor::outlineColourId, st.selected);
    ed->setColour (juce::TextEditor::focusedOutlineColourId, st.selected);
    ed->setColour (juce::CaretComponent::caretColourId, st.ink);
    ed->setJustification (hit.kind == K::title || hit.kind == K::lyric ? juce::Justification::centred
                          : hit.kind == K::artist || hit.kind == K::trackName ? juce::Justification::centredRight
                                                                             : juce::Justification::topLeft);
    ed->setText (textOf (hit), false);
    ed->setComponentID ("music-text-edit");
    auto box = hit.box.expanded (3.0f, 2.0f);
    const float minW = hit.kind == K::lyric ? 60.0f : 140.0f;
    if (box.getWidth() < minW) box = box.withSizeKeepingCentre (minW, box.getHeight());
    if (hit.kind == K::text) box = box.withWidth (std::max (box.getWidth(), (float) getWidth() * 0.6f)).withHeight (box.getHeight() + hit.fontHeight * 1.6f);
    box = box.constrainedWithin (getLocalBounds().toFloat());
    ed->setBounds (box.toNearestInt());
    editing_ = hit;
    pickedText_ = hit;
    juce::Component::SafePointer<SheetView> me (this);
    ed->onReturnKey = [me] { if (me) me->commitTextEdit(); };
    ed->onEscapeKey = [me] { if (me) me->cancelTextEdit(); };
    ed->onFocusLost = [me] { if (me) juce::MessageManager::callAsync ([me] { if (me && me->textEd_ != nullptr && ! me->textEd_->hasKeyboardFocus (true)) me->commitTextEdit(); }); };
    textEd_ = std::move (ed);
    addAndMakeVisible (*textEd_);
    textEd_->grabKeyboardFocus();
    textEd_->selectAll();
    repaint();
    return true;
}

void MusicSheetPanel::SheetView::commitTextEdit()
{
    if (textEd_ == nullptr || committing_) return;
    committing_ = true;
    const auto text = textEd_->getText();
    const auto hit = editing_;
    textEd_->onFocusLost = nullptr;
    removeChildComponent (textEd_.get());
    textEd_.reset();
    editing_.reset();
    if (hit) applyText (*hit, text);
    committing_ = false;
    repaint();
}

void MusicSheetPanel::SheetView::cancelTextEdit()
{
    if (textEd_ == nullptr) return;
    textEd_->onFocusLost = nullptr;
    removeChildComponent (textEd_.get());
    textEd_.reset();
    editing_.reset();
    repaint();
}

void MusicSheetPanel::SheetView::timerCallback()
{
    stopTimer();
    if (const auto t = pendingText_)
    {
        pendingText_.reset();
        beginTextEdit (*t);
    }
}

std::vector<juce::Line<float>> MusicSheetPanel::SheetView::playheadLines() const
{
    const auto* d = app.doc();
    if (d == nullptr || d->musicSheet.notes.empty()) return {};
    return hits_.timeLines (owner.playheadTime(), mu::BarMap (d->musicSheet.tempo));
}

// =============================================================== the panel ===

MusicSheetPanel::MusicSheetPanel (Application& appIn) : app (appIn)
{
    struct B { juce::Button* b; const char* id; const char* tip; };
    const B buttons[] = {
        { &detectBtn, "music-detect", "Find the notes in the time selection (or the whole file) with the settings below. The notes that start there are replaced." },
        { &addBtn, "music-add", "Add the note a spectral selection stands for (its time, the pitch of its strongest partial); without one, a note at the playhead (the pitch in the Note field, one beat long). A double-click on the staff adds one there too." },
        { &autotuneBtn, "music-autotune", "Autotune: mark each note's pitch on the spectrogram (yellow) and its correction (green: the note's own pitch). Redraw a green line by dragging it with the Move tool, then Apply. Notes of the time selection, else all." },
        { &viewBtn, "music-view", "What is shown: the dedicated track, the notes over the spectrogram, the colour themes; Reset Settings." },
        { &exportBtn, "music-export", "Print the sheet, save it as a PNG picture (both on white) or as a MIDI file." },
        { &applyTuneBtn, "music-autotune-apply", "Shift the audio so each yellow line follows its green one (one undo step)." },
        { &resetTuneBtn, "music-autotune-reset", "Every green line back to its note's pitch." },
        { &cancelTuneBtn, "music-autotune-cancel", "Hide the Autotune lines; the audio is not changed." },
        { &estimateBtn, "music-estimate", "Guess the tempo from the notes' starts, and start bar 1 on the first note's beat (clears the bar map)." },
        { &doubleBtn, "music-tempo-x2", "Twice the tempo (bar 1 stays where it is)." },
        { &halfBtn, "music-tempo-half", "Half the tempo (bar 1 stays where it is)." },
        { &barAtPlayheadBtn, "music-bar-at-playhead", "Move the bar line nearest the playhead onto it: the bars before and after it follow (a bar map). Bar lines can also be dragged in the dedicated track." },
        { &clearBarsBtn, "music-clear-bars", "Forget the bar lines moved by hand: the bars follow the tempo again." },
        { &autoRangeTgl, "music-auto-range", "On: the spectral selection's band when there is one, else 50 - 2000 Hz. Off: the range typed on the right." },
        { &multiTrackTgl, "music-multi-track", "Each channel of the file is analysed on its own and becomes a track of the sheet, with its own staff, name and instrument. Off: the visible channels are mixed into one track." },
    };
    for (const auto& b : buttons)
    {
        b.b->setComponentID (b.id);
        b.b->setTooltip (b.tip);
        addAndMakeVisible (b.b);
    }
    for (auto* t : { &autoRangeTgl, &multiTrackTgl })
        t->setColour (juce::ToggleButton::textColourId, kText);
    autoRangeTgl.onClick = [this] { settingsChanged(); };
    multiTrackTgl.onClick = [this] { settingsChanged(); };
    detectBtn.onClick = [this] { detect(); };
    addBtn.onClick = [this] { addNote(); };
    autotuneBtn.setClickingTogglesState (false);
    autotuneBtn.onClick = [this] { app.autotuneShown() ? cancelAutotune() : (void) startAutotune(); };
    applyTuneBtn.onClick = [this] { applyAutotune(); };
    resetTuneBtn.onClick = [this] { app.resetAutotuneTargets(); showStatus ("The green lines are back on their notes."); };
    cancelTuneBtn.onClick = [this] { cancelAutotune(); };
    juce::Component::SafePointer<MusicSheetPanel> safe (this);
    viewBtn.onClick = [this, safe]
    {
        viewMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&viewBtn),
                                  [safe] (int id) { if (safe && id != 0) safe->runMenuItem (id); });
    };
    exportBtn.onClick = [this, safe]
    {
        exportMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&exportBtn),
                                    [safe] (int id) { if (safe && id != 0) safe->runMenuItem (id); });
    };
    estimateBtn.onClick = [this] { estimateTempo(); };
    doubleBtn.onClick = [this] { scaleTempo (2.0); };
    halfBtn.onClick = [this] { scaleTempo (0.5); };
    barAtPlayheadBtn.onClick = [this] { barLineAtPlayhead(); };
    clearBarsBtn.onClick = [this] { clearBarMap(); };

    styleLabel (rangeLab, "Range", "The frequencies searched for notes.");
    styleLabel (hzLab, "Hz");
    styleLabel (fftLab, "FFT", "Analysis window. Auto: one bin per semitone at the lowest note; smaller follows faster notes, larger separates low notes.");
    styleLabel (notesLab, "Notes at once", "1 for a melody; more for chords (the strongest notes of each moment).");
    styleLabel (thresholdLab, "Threshold", "The weakest note kept: its fundamental's level.");
    styleLabel (dbLab, "dB");
    styleLabel (minLenLab, "Shortest", "Notes shorter than this are dropped.");
    styleLabel (msLab, "ms");
    styleLabel (roundLab, "Round to", "The note value starts and durations round to on the sheet.");
    styleLabel (tempoLab, "Tempo", "Beats per minute; the beat is the time signature's lower number.");
    styleLabel (bpmLab, "bpm");
    styleLabel (timeLab, "Time", "Time signature: beats per bar / beat value.");
    styleLabel (slashLab, "/");
    styleLabel (firstBarLab, "Bar 1 at", "Where bar 1 starts in the file.");
    styleLabel (secLab, "s");
    styleLabel (tuneLab, "Autotune", "Yellow: the pitch measured under each note. Green: its correction. With the Move tool, drag on a green line to redraw it (a drag on a note moves it in time and pitch, Alt+drag its pitch only).");
    styleLabel (noteLab, "Note", "The picked note's written pitch: type C4, F#3, Bb2...");
    styleLabel (startLab, "Start", "The picked note's start, in seconds.");
    styleLabel (lengthLab, "Length", "The picked note's length, in seconds.");
    styleLabel (lyricLab, "Lyric", "The picked note's lyric, written over the staff at the note.");
    styleLabel (strengthLab, "Strength", "How far Apply moves the pitch towards the green line.");
    styleLabel (pctLab, "%");
    styleLabel (speedLab, "Speed", "The time the correction takes to reach the green line (0 = at once).");
    styleLabel (tuneMsLab, "ms");
    styleLabel (toleranceLab, "Tolerance", "Deviations this small are left alone.");
    styleLabel (centsLab, "cents");
    styleLabel (vibratoLab, "Vibrato", "How much of the measured wobble (vibrato) the green lines keep around their note's pitch: 0 % = a flat line, 100 % = all of it.");
    styleLabel (vibPctLab, "%");
    styleLabel (engineLab, "Engine", "How Apply shifts the pitch.");
    noteInfo.setColour (juce::Label::textColourId, kDim);
    noteInfo.setFont (juce::Font (juce::FontOptions (12.0f)));
    status.setColour (juce::Label::textColourId, kDim);
    status.setFont (juce::Font (juce::FontOptions (12.0f)));
    for (auto* l : { &rangeLab, &hzLab, &fftLab, &notesLab, &thresholdLab, &dbLab, &minLenLab, &msLab, &roundLab,
                     &tempoLab, &bpmLab, &timeLab, &slashLab, &firstBarLab, &secLab, &tuneLab,
                     &noteLab, &startLab, &lengthLab, &noteInfo, &status, &lyricLab, &strengthLab, &pctLab, &speedLab,
                     &tuneMsLab, &toleranceLab, &centsLab, &vibratoLab, &vibPctLab, &engineLab })
        addAndMakeVisible (l);

    struct E { juce::TextEditor* e; const char* id; const char* tip; };
    const E editors[] = {
        { &fMinEd, "music-fmin", "Lowest frequency searched (Hz), used when Auto is off." },
        { &fMaxEd, "music-fmax", "Highest frequency searched (Hz), used when Auto is off." },
        { &thresholdEd, "music-threshold", "The weakest note kept, in dBFS (its fundamental)." },
        { &minLenEd, "music-min-length", "Shortest note kept, in milliseconds." },
        { &bpmEd, "music-bpm", "Tempo in beats per minute." },
        { &beatsEd, "music-beats", "Beats per bar." },
        { &firstBarEd, "music-first-bar", "Start of bar 1, in seconds." },
        { &noteEd, "music-note", "The picked note's written pitch (C4, F#3, Bb2, or a MIDI number); also the pitch Add Note gives a note at the playhead." },
        { &startEd, "music-start", "The picked note's start (s)." },
        { &lengthEd, "music-length", "The picked note's length (s)." },
        { &lyricEd, "music-lyric", "The picked note's lyric, written over the staff at the note. Enter keeps it and picks the next note of its track." },
        { &strengthEd, "music-autotune-strength", "How far Apply moves the pitch towards the green line: 100 % = onto it, 50 % = halfway." },
        { &speedEd, "music-autotune-speed", "The time the correction takes to reach the green line (0 = at once). Slower keeps more of the slides into the notes and of the vibrato." },
        { &toleranceEd, "music-autotune-tolerance", "Deviations up to this many cents are left alone; only what is beyond is corrected (no jump at the edge)." },
        { &vibratoEd, "music-autotune-vibrato", "How much of the measured wobble (vibrato) the green lines keep around their note's pitch: 0 % = a flat line on the note, 100 % = all of it." },
    };
    for (const auto& e : editors)
    {
        e.e->setComponentID (e.id);
        e.e->setTooltip (e.tip);
        e.e->setFont (juce::Font (juce::FontOptions (12.0f)));
        e.e->setSelectAllWhenFocused (true);
        e.e->onReturnKey = [this] { commitEdits(); };
        e.e->onFocusLost = [this] { commitEdits(); };
        addAndMakeVisible (e.e);
    }
    lyricEd.onReturnKey = [this] { lyricEntered(); };
    // A press on a greyed field says why it is greyed (Max's fourth round on PR #227).
    for (auto* e : { &startEd, &lengthEd, &lyricEd, &fMinEd, &fMaxEd })
    {
        e->getProperties().set ("scBaseTip", e->getTooltip());
        e->addMouseListener (&fieldHintListener_, true);
    }
    for (auto* e : { &strengthEd, &speedEd, &toleranceEd, &vibratoEd })
        e->setInputRestrictions (6, "0123456789.");

    auto setupCombo = [this] (juce::ComboBox& c, const char* id, const char* tip)
    {
        c.setComponentID (id);
        c.setTooltip (tip);
        c.onChange = [this] { settingsChanged(); };
        addAndMakeVisible (c);
    };
    fftCmb.addItem ("Auto", 1);
    for (int i = 1; i < (int) std::size (kFftSizes); ++i) fftCmb.addItem (juce::String (kFftSizes[i]), i + 1);
    setupCombo (fftCmb, "music-fft", "Analysis window size (samples).");
    for (int i = 1; i <= 6; ++i) notesCmb.addItem (i == 1 ? juce::String ("1 (melody)") : juce::String (i), i);
    setupCombo (notesCmb, "music-notes", "Notes found at the same moment: 1 for a melody, more for chords.");
    roundCmb.addItem ("Off", 1);
    for (int i = 1; i < (int) std::size (kRoundValues); ++i) roundCmb.addItem ("1/" + juce::String (kRoundValues[i]), i + 1);
    setupCombo (roundCmb, "music-round", "The note value the starts and durations round to on the sheet (Off: a 32nd).");
    for (int i = 0; i < (int) std::size (kUnits); ++i) unitCmb.addItem (juce::String (kUnits[i]), i + 1);
    setupCombo (unitCmb, "music-unit", "The beat's note value (4 = a quarter note).");
    engineCmb.addItem ("SoundTouch", 1);
    engineCmb.addItem ("PSOLA", 2);
    engineCmb.setComponentID ("music-autotune-engine");
    engineCmb.setTooltip ("SoundTouch: the engine of Audacity's Change Pitch (resampled, then stretched back by WSOLA). PSOLA: grains of the voice laid one target period apart (keeps the voice's formants).");
    engineCmb.onChange = [this]
    {
        if (loading_) return;
        app.setAutotuneMethod (engineCmb.getSelectedId() == 2 ? sc::pitchfix::Method::psola : sc::pitchfix::Method::soundTouch);
    };
    addAndMakeVisible (engineCmb);

    collapseBtn = std::make_unique<sc::ui::CollapseChevron>();
    collapseBtn->setComponentID ("music-collapse");
    collapseBtn->setTooltip ("Hide or show the settings");
    collapseBtn->onClick = [this] { setSettingsCollapsed (! settingsCollapsed_); };
    addAndMakeVisible (*collapseBtn);
    if (app.recentStore != nullptr)
        settingsCollapsed_ = app.recentStore->getBoolValue ("music_settings_collapsed", false);
    collapseBtn->collapsed = settingsCollapsed_;

    sheet_ = std::make_unique<SheetView> (app, *this);
    viewport.setViewedComponent (sheet_.get(), false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    // The play button over the page's top left corner (Max's third round on PR #227).
    struct PlayButton : juce::Button
    {
        explicit PlayButton (Application& a) : juce::Button ("Play Notes"), app (a) {}
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            md::drawPlayButton (g, getLocalBounds().toFloat(), getToggleState(), over || down,
                                md::Style::theme (app.musicView.panelDark));
        }
        Application& app;
    };
    playBtn = std::make_unique<PlayButton> (app);
    playBtn->setComponentID ("music-play");
    playBtn->setTooltip ("Play the notes of the sheet from the playhead (from the first note when the playhead is not among them), each track with its instrument; again to stop.");
    playBtn->onClick = [this] { togglePlayNotes(); };
    addAndMakeVisible (*playBtn);

    refresh();
}

MusicSheetPanel::~MusicSheetPanel()
{
    alive_->store (false);
    for (auto* e : { &startEd, &lengthEd, &lyricEd, &fMinEd, &fMaxEd })
        e->removeMouseListener (&fieldHintListener_);
    hintBubble_.reset();
}

juce::String MusicSheetPanel::fieldHint (const juce::Component& field) const
{
    if (field.isEnabled()) return {};
    if (&field == &startEd || &field == &lengthEd || &field == &lyricEd) return "First select a note";
    if (&field == &fMinEd || &field == &fMaxEd) return "Uncheck Auto to change the frequency range by hand";
    return {};
}

juce::String MusicSheetPanel::shownHint() const
{
    return hintBubble_ != nullptr && hintBubble_->isVisible() ? hintShown_ : juce::String();
}

void MusicSheetPanel::updateFieldTips()
{
    for (auto* e : { &startEd, &lengthEd, &lyricEd, &fMinEd, &fMaxEd })
    {
        const auto base = e->getProperties()["scBaseTip"].toString();
        const auto hint = fieldHint (*e);
        const auto tip = hint.isEmpty() ? base : hint + ". " + base;
        if (e->getTooltip() != tip) e->setTooltip (tip);
    }
}

void MusicSheetPanel::showFieldHint (juce::Component& field)
{
    const auto text = fieldHint (field);
    if (text.isEmpty()) return;
    // In the window rather than the panel: room for it even in a small panel.
    juce::Component* parent = getTopLevelComponent();
    if (parent == nullptr) parent = this;
    if (hintBubble_ == nullptr)
    {
        hintBubble_ = std::make_unique<juce::BubbleMessageComponent> (150);
        hintBubble_->setComponentID ("music-field-hint");
        hintBubble_->setColour (juce::BubbleComponent::backgroundColourId, juce::Colour (0xff3a3a3a));
        hintBubble_->setColour (juce::BubbleComponent::outlineColourId, juce::Colour (0xff8a8a8a));
        hintBubble_->setAllowedPlacement (juce::BubbleComponent::below | juce::BubbleComponent::above);
        hintBubble_->setInterceptsMouseClicks (false, false);
    }
    if (hintBubble_->getParentComponent() != parent) parent->addChildComponent (*hintBubble_);
    juce::AttributedString message;
    message.append (text, juce::Font (juce::FontOptions (13.0f)), juce::Colour (0xffe8e8e8));
    message.setJustification (juce::Justification::centred);
    hintBubble_->showAt (&field, message, 2500, true, false);
    hintBubble_->toFront (false);
    hintShown_ = text;
}

void MusicSheetPanel::FieldHintListener::mouseDown (const juce::MouseEvent& e)
{
    // The press may land on a part of the field (its text holder): find the field.
    for (auto* c = e.originalComponent; c != nullptr && c != &panel; c = c->getParentComponent())
        for (auto* f : { &panel.startEd, &panel.lengthEd, &panel.lyricEd, &panel.fMinEd, &panel.fMaxEd })
            if (c == f)
            {
                panel.showFieldHint (*f);
                return;
            }
}

void MusicSheetPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}

void MusicSheetPanel::setSettingsCollapsed (bool c)
{
    settingsCollapsed_ = c;
    collapseBtn->setCollapsed (c);
    if (app.recentStore != nullptr) app.recentStore->setValue ("music_settings_collapsed", c);
    resized();
}

void MusicSheetPanel::layoutControls (juce::Rectangle<int>& r)
{
    // Rows that wrap when the panel is narrow.
    const int h = 22, gap = 4;
    int x = r.getX(), y = r.getY();
    auto nextLine = [&] { x = r.getX(); y += h + gap; };
    auto place = [&] (juce::Component& c, int w)
    {
        if (x > r.getX() && x + w > r.getRight()) nextLine();
        c.setBounds (x, y, std::min (w, r.getWidth()), h);
        x += w + gap;
    };
    auto label = [&] (juce::Label& l) { place (l, labelWidth (l)); };
    auto combo = [&] (juce::ComboBox& c, int minW = 44) { place (c, comboWidth (c, minW)); };
    auto row = [&] { if (x > r.getX()) nextLine(); };

    place (*collapseBtn, 18);
    place (detectBtn, 62);
    place (addBtn, 70);
    place (autotuneBtn, 72);
    place (viewBtn, 54);       // just before Export (the #227 review)
    place (exportBtn, 62);
    row();
    const bool tuning = app.autotuneShown();
    for (auto* c : std::initializer_list<juce::Component*> { &tuneLab, &applyTuneBtn, &resetTuneBtn, &cancelTuneBtn,
                                                             &vibratoLab, &vibratoEd, &vibPctLab, &engineLab, &engineCmb,
                                                             &strengthLab, &strengthEd, &pctLab, &speedLab, &speedEd, &tuneMsLab,
                                                             &toleranceLab, &toleranceEd, &centsLab })
        c->setVisible (tuning);
    if (tuning)
    {
        label (tuneLab); place (applyTuneBtn, 56); place (resetTuneBtn, 84); place (cancelTuneBtn, 62);
        label (vibratoLab); place (vibratoEd, 40); label (vibPctLab); label (engineLab); combo (engineCmb);
        row();
        label (strengthLab); place (strengthEd, 40); label (pctLab); label (speedLab); place (speedEd, 44);
        label (tuneMsLab); label (toleranceLab); place (toleranceEd, 36); label (centsLab);
        row();
    }
    std::vector<juce::Component*> settings { &rangeLab, &autoRangeTgl, &fMinEd, &fMaxEd, &hzLab, &fftLab, &fftCmb,
        &notesLab, &notesCmb, &thresholdLab, &thresholdEd, &dbLab, &minLenLab, &minLenEd, &msLab, &roundLab, &roundCmb,
        &multiTrackTgl, &tempoLab, &bpmEd, &bpmLab, &timeLab, &beatsEd, &slashLab, &unitCmb, &firstBarLab, &firstBarEd,
        &secLab, &estimateBtn, &doubleBtn, &halfBtn, &barAtPlayheadBtn, &clearBarsBtn };
    for (auto* c : settings) c->setVisible (! settingsCollapsed_);
    if (! settingsCollapsed_)
    {
        label (rangeLab); place (autoRangeTgl, 52); place (fMinEd, 50); place (fMaxEd, 50); label (hzLab);
        label (fftLab); combo (fftCmb);
        row();
        label (notesLab); combo (notesCmb); label (thresholdLab); place (thresholdEd, 40); label (dbLab);
        label (minLenLab); place (minLenEd, 40); label (msLab); label (roundLab); combo (roundCmb);
        place (multiTrackTgl, 96);
        row();
        label (tempoLab); place (bpmEd, 48); label (bpmLab); label (timeLab); place (beatsEd, 28); label (slashLab);
        combo (unitCmb); label (firstBarLab); place (firstBarEd, 58); label (secLab);
        row();
        place (estimateBtn, 66); place (doubleBtn, 30); place (halfBtn, 30); place (barAtPlayheadBtn, 136);
        place (clearBarsBtn, 100);
        row();
    }
    label (noteLab); place (noteEd, 46); label (startLab); place (startEd, 64); label (lengthLab); place (lengthEd, 56);
    label (lyricLab); place (lyricEd, 90);
    place (noteInfo, std::max (120, r.getRight() - x));
    row();
    r.setTop (y);
}

void MusicSheetPanel::resized()
{
    auto r = getLocalBounds().reduced (4);
    status.setBounds (r.removeFromBottom (18));
    layoutControls (r);
    viewport.setBounds (r);
    if (playBtn != nullptr)
    {
        playBtn->setBounds (r.getX() + 4, r.getY() + 4, 22, 22);
        playBtn->toFront (false);
    }
    sheet_->rebuild (viewport.getMaximumVisibleWidth() > 0 ? viewport.getWidth() - viewport.getScrollBarThickness()
                                                           : r.getWidth());
}

sc::music::Sheet* MusicSheetPanel::sheetModel() const
{
    return app.musicSheet();
}

sc::music::Note* MusicSheetPanel::selectedNote() const
{
    auto* s = sheetModel();
    return s != nullptr && app.musicSelectedNote != 0 ? s->find (app.musicSelectedNote) : nullptr;
}

void MusicSheetPanel::showStatus (const juce::String& text, bool error)
{
    status.setColour (juce::Label::textColourId, error ? kError : kDim);
    status.setText (text, juce::dontSendNotification);
}

void MusicSheetPanel::refresh()
{
    loading_ = true;
    loadControls();
    loadNoteFields();
    loading_ = false;
    const bool have = sheetModel() != nullptr && app.audioEngine().isFileLoaded();
    for (auto* b : { &detectBtn, &addBtn, &exportBtn, &estimateBtn, &doubleBtn, &halfBtn, &barAtPlayheadBtn,
                     &clearBarsBtn, &autotuneBtn })
        b->setEnabled (have && ! running_);
    if (playBtn != nullptr)
    {
        playBtn->setEnabled (have && (app.musicPlaybackActive() || ! sheetModel()->notes.empty()));
        playBtn->setToggleState (app.musicPlaybackActive(), juce::dontSendNotification);
        playBtn->repaint();
    }
    // The Autotune row comes and goes with the lines.
    const bool tuning = app.autotuneShown();
    autotuneBtn.setToggleState (tuning, juce::dontSendNotification);
    engineCmb.setSelectedId (app.autotune.method == sc::pitchfix::Method::psola ? 2 : 1, juce::dontSendNotification);
    {
        auto setText = [] (juce::TextEditor& e, const juce::String& t)
        {
            if (! e.hasKeyboardFocus (true) && e.getText() != t) e.setText (t, false);
        };
        const auto& sh = app.autotune.shaping;
        setText (strengthEd, juce::String (juce::roundToInt (sh.strength * 100.0)));
        setText (speedEd, juce::String (juce::roundToInt (sh.speedMs)));
        setText (toleranceEd, juce::String (juce::roundToInt (sh.toleranceCents)));
        setText (vibratoEd, juce::String (juce::roundToInt (app.autotune.vibrato * 100.0)));
    }
    if (tuning != applyTuneBtn.isVisible() && getWidth() > 0)
        resized();
    else if (sheet_ != nullptr && viewport.getWidth() > 0)
        sheet_->rebuild (viewport.getWidth() - viewport.getScrollBarThickness());
}

void MusicSheetPanel::loadControls()
{
    const auto* s = sheetModel();
    const mu::Sheet def;
    const auto& sh = s != nullptr ? *s : def;
    auto setText = [] (juce::TextEditor& e, const juce::String& t)
    {
        if (! e.hasKeyboardFocus (true) && e.getText() != t) e.setText (t, false);
    };
    const auto& a = sh.analysis;
    autoRangeTgl.setToggleState (a.autoRange, juce::dontSendNotification);
    setText (fMinEd, juce::String (a.fMin, 1));
    setText (fMaxEd, juce::String (a.fMax, 1));
    fMinEd.setEnabled (! a.autoRange);
    fMaxEd.setEnabled (! a.autoRange);
    updateFieldTips();
    if (a.autoRange && s != nullptr)
    {
        const auto band = app.musicDetectionBand();
        setText (fMinEd, juce::String (band.first, 1));
        setText (fMaxEd, juce::String (band.second, 1));
    }
    int fi = 1;
    for (int i = 0; i < (int) std::size (kFftSizes); ++i) if (kFftSizes[i] == a.fftSize) fi = i + 1;
    fftCmb.setSelectedId (fi, juce::dontSendNotification);
    notesCmb.setSelectedId (std::clamp (a.maxNotes, 1, 6), juce::dontSendNotification);
    setText (thresholdEd, juce::String (a.thresholdDb, 1));
    setText (minLenEd, juce::String (a.minNoteMs, 0));
    int ri = 1;
    for (int i = 0; i < (int) std::size (kRoundValues); ++i) if (kRoundValues[i] == a.roundTo) ri = i + 1;
    roundCmb.setSelectedId (ri, juce::dontSendNotification);

    const auto& t = sh.tempo;
    setText (bpmEd, juce::String (t.bpm, std::abs (t.bpm - std::round (t.bpm)) < 1e-9 ? 0 : 1));
    setText (beatsEd, juce::String (t.beatsPerBar));
    int ui = 2;
    for (int i = 0; i < (int) std::size (kUnits); ++i) if (kUnits[i] == t.beatUnit) ui = i + 1;
    unitCmb.setSelectedId (ui, juce::dontSendNotification);
    setText (firstBarEd, juce::String (t.firstBar, 3));
    clearBarsBtn.setButtonText (t.anchors.empty() ? "Clear Bar Map" : "Clear Bar Map (" + juce::String ((int) t.anchors.size()) + ")");

    multiTrackTgl.setToggleState (a.multiTrack, juce::dontSendNotification);
}

int MusicSheetPanel::shownPart() const
{
    // a new note goes on the picked note's track, else the first
    const auto* n = selectedNote();
    return n != nullptr ? std::max (0, n->part) : 0;
}

void MusicSheetPanel::loadNoteFields()
{
    const auto* s = sheetModel();
    const auto* n = selectedNote();
    auto setText = [] (juce::TextEditor& e, const juce::String& t)
    {
        if (! e.hasKeyboardFocus (true) && e.getText() != t) e.setText (t, false);
    };
    for (auto* e : { &startEd, &lengthEd, &lyricEd }) e->setEnabled (n != nullptr);
    updateFieldTips();
    // The Lyric field follows the picked note even while it has the keyboard; a
    // lyric typed for the note picked before (no Enter yet) stays on that note.
    const int lyricWas = lyricNoteId_;
    lyricNoteId_ = n != nullptr ? n->id : 0;
    if (lyricWas != lyricNoteId_)
    {
        if (s != nullptr && lyricEd.hasKeyboardFocus (true))
            if (auto* old = app.musicSheet() != nullptr ? app.musicSheet()->find (lyricWas) : nullptr)
                if (const auto typed = lyricEd.getText().trim().substring (0, 200); typed != old->text)
                {
                    old->text = typed;
                    if (auto* d = app.doc()) d->metaDirty = true;
                }
        lyricEd.setText (n != nullptr ? n->text : juce::String(), false);
    }
    if (n == nullptr || s == nullptr)
    {
        setText (startEd, {});
        setText (lengthEd, {});
        noteInfo.setText (s != nullptr && ! s->notes.empty() ? juce::String ((int) s->notes.size()) + " notes" : juce::String(),
                          juce::dontSendNotification);
        return;
    }
    const int written = std::clamp (n->midi + s->display.transpose, 0, 127);
    setText (noteEd, mu::noteName (written, s->display.spelling));
    setText (startEd, juce::String (n->start, 3));
    setText (lengthEd, juce::String (n->length(), 3));
    setText (lyricEd, n->text);
    juce::String info = juce::String (n->frequency(), 1) + " Hz";
    if (n->hz > 0.0) info << ", " << juce::String (n->levelDb, 0) << " dB";
    if (s->display.transpose != 0) info << ", sounds " << mu::noteName (n->midi, s->display.spelling);
    noteInfo.setText (info, juce::dontSendNotification);
}

void MusicSheetPanel::changed()
{
    app.musicSheetChanged();
    if (! app.onMusicSheetChanged) refresh();
}

void MusicSheetPanel::settingsChanged()
{
    auto* s = sheetModel();
    if (loading_ || s == nullptr) return;
    auto& a = s->analysis;
    a.autoRange = autoRangeTgl.getToggleState();
    a.multiTrack = multiTrackTgl.getToggleState();
    a.fftSize = kFftSizes[std::clamp (fftCmb.getSelectedId() - 1, 0, (int) std::size (kFftSizes) - 1)];
    a.maxNotes = std::clamp (notesCmb.getSelectedId(), 1, 8);
    a.roundTo = kRoundValues[std::clamp (roundCmb.getSelectedId() - 1, 0, (int) std::size (kRoundValues) - 1)];
    s->tempo.beatUnit = kUnits[std::clamp (unitCmb.getSelectedId() - 1, 0, (int) std::size (kUnits) - 1)];
    app.rememberMusicSettings();   // the next files start with them (the #227 review)
    changed();
}

void MusicSheetPanel::commitEdits()
{
    auto* s = sheetModel();
    if (loading_ || s == nullptr) return;
    bool any = false;
    double v = 0.0;
    auto& a = s->analysis;
    if (! a.autoRange)
    {
        if (parseDouble (fMinEd.getText(), v) && v >= 1.0 && v != a.fMin) { a.fMin = v; any = true; }
        if (parseDouble (fMaxEd.getText(), v) && v > a.fMin && v != a.fMax) { a.fMax = v; any = true; }
    }
    if (parseDouble (thresholdEd.getText(), v) && v != a.thresholdDb) { a.thresholdDb = std::clamp (v, -140.0, 0.0); any = true; }
    if (parseDouble (minLenEd.getText(), v) && v >= 0.0 && v != a.minNoteMs) { a.minNoteMs = std::min (v, 10000.0); any = true; }
    if (any) app.rememberMusicSettings();
    // The Autotune's Strength, Speed and Tolerance (remembered for every file).
    {
        auto sh = app.autotune.shaping;
        if (parseDouble (strengthEd.getText(), v)) sh.strength = std::clamp (v, 0.0, 100.0) / 100.0;
        if (parseDouble (speedEd.getText(), v)) sh.speedMs = std::clamp (v, 0.0, 2000.0);
        if (parseDouble (toleranceEd.getText(), v)) sh.toleranceCents = std::clamp (v, 0.0, 100.0);
        if (! (sh == app.autotune.shaping)) app.setAutotuneShaping (sh);
        // the vibrato's strength (Max's third round on PR #227)
        if (parseDouble (vibratoEd.getText(), v) && std::abs (std::clamp (v, 0.0, 100.0) / 100.0 - app.autotune.vibrato) > 1e-9)
            app.setAutotuneVibrato (std::clamp (v, 0.0, 100.0) / 100.0);
    }
    auto& t = s->tempo;
    if (parseDouble (bpmEd.getText(), v) && v >= 1.0 && v <= 1000.0 && std::abs (v - t.bpm) > 1e-9) { t.bpm = v; any = true; }
    if (parseDouble (beatsEd.getText(), v) && v >= 1.0 && v <= 32.0 && (int) v != t.beatsPerBar) { t.beatsPerBar = (int) v; any = true; }
    if (parseDouble (firstBarEd.getText(), v) && std::abs (v - t.firstBar) > 5e-4)
    {
        mu::moveBarLine (t, 0, v);
        any = true;
    }
    if (auto* n = selectedNote())
    {
        int written = 0;
        if (mu::parseNoteName (noteEd.getText(), written))
        {
            const int sounding = std::clamp (written - s->display.transpose, 0, 127);
            if (sounding != n->midi) { n->midi = sounding; n->hz = 0.0; any = true; }
        }
        if (parseDouble (startEd.getText(), v) && v >= 0.0 && std::abs (v - n->start) > 5e-4)
        {
            const double len = n->length();
            n->start = v;
            n->end = v + len;
            any = true;
        }
        if (parseDouble (lengthEd.getText(), v) && v > 1e-3 && std::abs (v - n->length()) > 5e-4)
        {
            n->end = n->start + v;
            any = true;
        }
        if (const auto lyric = lyricEd.getText().trim().substring (0, 200); lyric != n->text)
        {
            n->text = lyric;
            any = true;
        }
        if (any) s->sort();
    }
    if (any) changed();
    else loadNoteFields();
}

// --------------------------------------------------------------- actions ---

bool MusicSheetPanel::detectNow()
{
    commitEdits();
    juce::String err;
    const auto span = app.musicDetectionSpan();
    const auto band = app.musicDetectionBand();
    if (! app.detectMusicNotes (&err))
    {
        showStatus (err, true);
        return false;
    }
    const auto* s = sheetModel();
    int inSpan = 0;
    if (s != nullptr)
        for (const auto& n : s->notes)
            if (n.start >= span.getStart() - 1e-9 && n.start < span.getEnd() + 1e-9) ++inSpan;
    showStatus (juce::String (inSpan) + (inSpan == 1 ? " note" : " notes") + " found between "
                + juce::String (span.getStart(), 2) + " s and " + juce::String (span.getEnd(), 2) + " s ("
                + juce::String (band.first, 0) + " - " + juce::String (band.second, 0) + " Hz).");
    if (! app.onMusicSheetChanged) refresh();
    return true;
}

void MusicSheetPanel::detect()
{
    if (running_) return;
    commitEdits();
    auto* d = app.doc();
    if (d == nullptr || ! d->engine.isFileLoaded())
    {
        showStatus ("Open a file first.", true);
        return;
    }
    const auto span = app.musicDetectionSpan();
    // A short range is quick: no progress dialog.
    if (span.getLength() < 20.0 || ! juce::MessageManager::getInstance()->isThisTheMessageThread())
    {
        detectNow();
        return;
    }
    const auto band = app.musicDetectionBand();
    const auto analysis = d->musicSheet.analysis;
    const auto sources = app.musicSources (*d);
    const int docId = d->id;
    running_ = true;
    refresh();
    showStatus ("Finding the notes...");
    auto* prog = new sc::WorkProgressDialog ("Music Sheet", "Finding the notes...", true, nullptr);
    prog->setProgress (0.0);
    prog->beginModal();
    std::thread ([this, guard = alive_, prog, sources, band, span, analysis, docId]
    {
        std::vector<mu::Note> found;
        juce::String err;
        auto last = std::make_shared<std::atomic<int>> (-1);
        const bool ok = mu::detectTracks (sources, span.getStart(), span.getEnd(), band.first, band.second, analysis,
                                          found, &err,
                                    [prog, last] (double f)
                                    {
                                        const int pct = (int) (f * 1000.0);
                                        if (last->exchange (pct) != pct)
                                            juce::MessageManager::callAsync ([prog, f] { prog->setProgress (f); });
                                        return ! prog->cancelled.load();
                                    });
        juce::MessageManager::callAsync ([this, guard, prog, ok, err, found, span, band, docId, sources]() mutable
        {
            delete prog;
            if (! guard->load()) return;
            running_ = false;
            FileDoc* target = nullptr;
            for (auto& p : app.docs)
                if (p->id == docId) target = p.get();
            if (! ok || target == nullptr)
            {
                refresh();
                showStatus (! ok ? (err == "cancelled" ? juce::String ("Cancelled.") : err)
                                 : juce::String ("The file was closed."), ok || err != "cancelled");
                return;
            }
            const int count = (int) found.size();
            app.applyDetectedTracks (*target, sources);
            target->musicSheet.replaceRange (span.getStart(), span.getEnd() + 1e-9, std::move (found));
            if (target == app.doc()) app.stopAutotune();
            target->metaDirty = true;
            if (target == app.doc()) app.musicSelectedNote = 0;
            app.musicSheetChanged();
            if (! app.onMusicSheetChanged) refresh();
            refresh();
            showStatus (juce::String (count) + (count == 1 ? " note" : " notes") + " found between "
                        + juce::String (span.getStart(), 2) + " s and " + juce::String (span.getEnd(), 2) + " s ("
                        + juce::String (band.first, 0) + " - " + juce::String (band.second, 0) + " Hz).");
        });
    }).detach();
}

void MusicSheetPanel::estimateTempo()
{
    auto* s = sheetModel();
    if (s == nullptr) return;
    double bpm = 0.0, first = 0.0;
    if (! mu::estimateTempo (s->notes, s->tempo.beatsPerBar, s->tempo.beatUnit, bpm, first))
    {
        showStatus ("Needs at least four notes: Detect first.", true);
        return;
    }
    s->tempo.bpm = bpm;
    s->tempo.anchors.clear();
    s->tempo.firstBar = std::max (0.0, first);
    changed();
    showStatus ("Tempo about " + juce::String (bpm, 1) + " bpm, bar 1 at " + juce::String (s->tempo.firstBar, 3)
                + " s. x2 or /2 if it counts half or twice the beats.");
}

void MusicSheetPanel::scaleTempo (double factor)
{
    auto* s = sheetModel();
    if (s == nullptr || ! (factor > 0.0)) return;
    s->tempo.bpm = std::clamp (s->tempo.bpm * factor, 1.0, 1000.0);
    // Anchored bars keep their place: bar k becomes bar k * factor when that is a bar.
    std::vector<std::pair<int, double>> kept;
    for (const auto& [bar, t] : s->tempo.anchors)
    {
        const double nb = bar * factor;
        if (std::abs (nb - std::round (nb)) < 1e-9 && (int) std::lround (nb) != 0) kept.emplace_back ((int) std::lround (nb), t);
    }
    s->tempo.anchors = std::move (kept);
    changed();
    showStatus ("Tempo " + juce::String (s->tempo.bpm, 1) + " bpm.");
}

void MusicSheetPanel::barLineAtPlayhead()
{
    auto* s = sheetModel();
    if (s == nullptr) return;
    const double t = std::max (0.0, app.playhead);
    const mu::BarMap map (s->tempo);
    const int bar = (int) std::lround (map.barAt (t));
    mu::moveBarLine (s->tempo, bar, t);
    app.musicSelectedBar = bar;
    changed();
    showStatus ("Bar " + juce::String (bar + 1) + " starts at " + juce::String (t, 3) + " s.");
}

void MusicSheetPanel::clearBarMap()
{
    auto* s = sheetModel();
    if (s == nullptr || s->tempo.anchors.empty()) return;
    s->tempo.anchors.clear();
    changed();
    showStatus ("The bars follow the tempo again.");
}

double MusicSheetPanel::gridSeconds (double at) const
{
    const auto* s = sheetModel();
    if (s == nullptr) return 0.1;
    const mu::BarMap map (s->tempo);
    const double q = map.quarterAt (at);
    return map.timeOfQuarter (q + mu::gridQuarters (s->analysis.roundTo)) - map.timeOfQuarter (q);
}

int MusicSheetPanel::addNoteAt (double seconds, int writtenMidi, int part)
{
    auto* s = sheetModel();
    if (s == nullptr) return 0;
    const mu::BarMap map (s->tempo);
    const double g = mu::gridQuarters (s->analysis.roundTo);
    const double beat = 4.0 / std::max (1, s->tempo.beatUnit);
    const double q = std::round (map.quarterAt (std::max (0.0, seconds)) / g) * g;
    mu::Note n;
    n.start = std::max (0.0, map.timeOfQuarter (q));
    n.end = map.timeOfQuarter (q + std::max (g, beat));
    n.midi = std::clamp (writtenMidi - s->display.transpose, 0, 127);
    n.hz = 0.0;
    n.levelDb = 0.0f;
    n.part = std::clamp (part, 0, 63);
    s->ensureParts (n.part + 1);
    const int id = s->add (n);
    app.musicSelectedNote = id;
    app.musicSelectedBar = INT_MIN;
    changed();
    showStatus ("Added " + mu::noteName (writtenMidi, s->display.spelling) + " at " + juce::String (n.start, 3) + " s.");
    return id;
}

void MusicSheetPanel::addNoteAtPlayhead()
{
    const auto* s = sheetModel();
    if (s == nullptr) return;
    int written = std::clamp (60 + s->display.transpose, 0, 127);
    if (const auto* n = selectedNote()) written = std::clamp (n->midi + s->display.transpose, 0, 127);
    int typed = 0;
    if (mu::parseNoteName (noteEd.getText(), typed)) written = typed;
    // On the picked note's track, else the one the Track field shows.
    const int part = selectedNote() != nullptr ? selectedNote()->part : shownPart();
    addNoteAt (app.playhead, written, part);
}

void MusicSheetPanel::deleteSelectedNote()
{
    // every picked note (Shift+click picks more; Max's comment on PR #227)
    const int n = app.deleteMusicNotes();
    if (n == 0) return;
    if (! app.onMusicSheetChanged) refresh();
    showStatus (n == 1 ? juce::String ("Note deleted.") : juce::String (n) + " notes deleted.");
}

void MusicSheetPanel::lyricEntered()
{
    commitEdits();
    const auto* s = sheetModel();
    const auto* n = selectedNote();
    if (s == nullptr || n == nullptr) return;
    // the next note of the same track (the notes are sorted by start, then pitch)
    const mu::Note* next = nullptr;
    for (const auto& m : s->notes)
        if (m.id != n->id && m.part == n->part && (m.start > n->start + 1e-9 || (std::abs (m.start - n->start) <= 1e-9 && m.midi > n->midi)))
        {
            next = &m;
            break;
        }
    if (next == nullptr) { showStatus ("That was the last note."); return; }
    app.selectMusicNote (next->id);
    lyricEd.setText (next->text, false);
    lyricEd.grabKeyboardFocus();
    lyricEd.selectAll();
}

void MusicSheetPanel::changeSelectedPitch (int semitones)
{
    auto* n = selectedNote();
    if (n == nullptr) return;
    const int m = std::clamp (n->midi + semitones, 0, 127);
    if (m == n->midi) return;
    n->midi = m;
    n->hz = 0.0;
    changed();
}

void MusicSheetPanel::moveSelectedNote (int steps)
{
    auto* s = sheetModel();
    auto* n = selectedNote();
    if (s == nullptr || n == nullptr || steps == 0) return;
    const mu::BarMap map (s->tempo);
    const double g = mu::gridQuarters (s->analysis.roundTo);
    const double q0 = map.quarterAt (n->start), q1 = map.quarterAt (n->end);
    double a = std::round (q0 / g) * g + steps * g;
    const double len = std::max (g, std::round (q1 / g) * g - std::round (q0 / g) * g);
    a = std::max (a, std::ceil (map.quarterAt (0.0) / g) * g);
    n->start = map.timeOfQuarter (a);
    n->end = map.timeOfQuarter (a + len);
    s->sort();
    changed();
}

void MusicSheetPanel::resizeSelectedNote (int steps)
{
    auto* s = sheetModel();
    auto* n = selectedNote();
    if (s == nullptr || n == nullptr || steps == 0) return;
    const mu::BarMap map (s->tempo);
    const double g = mu::gridQuarters (s->analysis.roundTo);
    const double a = std::round (map.quarterAt (n->start) / g) * g;
    double b = std::round (map.quarterAt (n->end) / g) * g + steps * g;
    b = std::max (b, a + g);
    n->end = std::max (n->start + 1e-3, map.timeOfQuarter (b));
    changed();
}

juce::String MusicSheetPanel::pageTitle() const
{
    const auto* s = sheetModel();
    if (s != nullptr && s->info.title.trim().isNotEmpty()) return s->info.title.trim();
    const auto* d = app.doc();
    return d != nullptr ? d->name.upToLastOccurrenceOf (".", false, false) : juce::String();
}

juce::String MusicSheetPanel::pageSubtitle() const
{
    const auto* s = sheetModel();
    if (s == nullptr) return {};
    juce::String t = "Tempo " + juce::String (s->tempo.bpm, std::abs (s->tempo.bpm - std::round (s->tempo.bpm)) < 1e-9 ? 0 : 1)
                   + " bpm, " + juce::String (s->tempo.beatsPerBar) + "/" + juce::String (s->tempo.beatUnit);
    if (! s->tempo.anchors.empty()) t << ", bars placed by hand";
    if (s->display.transpose != 0)
        t << ", transposed " << (s->display.transpose > 0 ? "+" : "") << s->display.transpose << " semitones";
    return t;
}

md::Header MusicSheetPanel::pageHeader() const
{
    md::Header h;
    const auto* s = sheetModel();
    if (s == nullptr) return h;
    h.title = pageTitle();
    h.subtitle = pageSubtitle();
    h.artist = s->info.artist.trim();
    h.text = s->info.text;
    return h;
}

bool MusicSheetPanel::savePng (const juce::File& target, juce::String* err)
{
    const auto* s = sheetModel();
    if (s == nullptr)
    {
        if (err != nullptr) *err = "Open a file first.";
        return false;
    }
    const auto img = md::renderImage (mu::buildParts (*s), 1600, pageHeader());
    target.deleteFile();
    juce::FileOutputStream os (target);
    juce::PNGImageFormat png;
    if (! os.openedOk() || ! png.writeImageToStream (img, os))
    {
        if (err != nullptr) *err = "Could not write " + target.getFullPathName();
        return false;
    }
    return true;
}

namespace
{
    /** Asks where to save, next to the file (or in Documents), then runs `save`. */
    void saveWithDialog (MusicSheetPanel& panel, std::unique_ptr<juce::FileChooser>& chooser, const juce::String& title,
                         const juce::File& start, const juce::String& ext,
                         std::function<void (MusicSheetPanel&, const juce::File&)> save)
    {
        chooser = std::make_unique<juce::FileChooser> (title, start, "*." + ext, sc::files::useNativeDialogs());
        juce::Component::SafePointer<MusicSheetPanel> safe (&panel);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe, ext, save] (const juce::FileChooser& fc)
                              {
                                  if (! safe) return;
                                  auto f = fc.getResult();
                                  if (f == juce::File()) return;
                                  if (! f.hasFileExtension (ext)) f = f.withFileExtension (ext);
                                  save (*safe, f);
                              });
    }
}

void MusicSheetPanel::savePngWithDialog()
{
    if (sheetModel() == nullptr) return;
    const auto* d = app.doc();
    const auto start = d != nullptr && d->file.existsAsFile()
                           ? d->file.getSiblingFile (pageTitle() + " - sheet.png")
                           : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("sheet.png");
    saveWithDialog (*this, chooser_, "Save the Sheet as PNG", start, "png", [] (MusicSheetPanel& p, const juce::File& f)
    {
        juce::String err;
        if (p.savePng (f, &err)) p.showStatus ("Saved " + f.getFileName() + ".");
        else p.showStatus (err, true);
    });
}

bool MusicSheetPanel::saveMidi (const juce::File& target, juce::String* err)
{
    const auto* s = sheetModel();
    if (s == nullptr)
    {
        if (err != nullptr) *err = "Open a file first.";
        return false;
    }
    if (s->notes.empty())
    {
        if (err != nullptr) *err = "No notes to save: Detect first.";
        return false;
    }
    auto sheet = *s;
    if (sheet.info.title.trim().isEmpty()) sheet.info.title = pageTitle();
    return mu::writeMidi (sheet, target, err);
}

void MusicSheetPanel::saveMidiWithDialog()
{
    if (sheetModel() == nullptr) return;
    const auto* d = app.doc();
    const auto start = d != nullptr && d->file.existsAsFile()
                           ? d->file.getSiblingFile (pageTitle() + ".mid")
                           : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("sheet.mid");
    saveWithDialog (*this, chooser_, "Save the Sheet as MIDI", start, "mid", [] (MusicSheetPanel& p, const juce::File& f)
    {
        juce::String err;
        if (p.saveMidi (f, &err)) p.showStatus ("Saved " + f.getFileName() + ".");
        else p.showStatus (err, true);
    });
}

std::vector<juce::Image> MusicSheetPanel::printPages() const
{
    const auto* s = sheetModel();
    if (s == nullptr) return {};
    // A4 at 150 dpi; the print dialog fits each page to the paper chosen.
    return md::renderPages (mu::buildParts (*s), 1240, 1754, pageHeader());
}

void MusicSheetPanel::print()
{
    const auto pages = printPages();
    if (pages.empty()) return;
    juce::String err;
    if (sc::print::printImages (pages, pageTitle().isNotEmpty() ? pageTitle() : juce::String ("Music Sheet"), &err))
        showStatus (pages.size() == 1 ? juce::String ("Sent to the printer.")
                                      : "Sent " + juce::String ((int) pages.size()) + " pages to the printer.");
    else
        showStatus (err, true);
}

// ------------------------------------------------- View, Export, Autotune ---

juce::PopupMenu MusicSheetPanel::viewMenu()
{
    const auto v = app.musicView;
    juce::PopupMenu m;
    m.addItem (ViewTrack, "Dedicated Track", true, v.track);
    m.addItem (ViewOverlay, "Spectrogram", true, v.overlay);
    m.addSeparator();
    juce::PopupMenu panelTheme, trackTheme;
    panelTheme.addItem (ViewPanelDark, "Dark", true, v.panelDark);
    panelTheme.addItem (ViewPanelLight, "Light", true, ! v.panelDark);
    trackTheme.addItem (ViewTrackDark, "Dark", true, v.trackDark);
    trackTheme.addItem (ViewTrackLight, "Light", true, ! v.trackDark);
    m.addSubMenu ("Panel Theme", panelTheme);
    m.addSubMenu ("Dedicated Track Theme", trackTheme);
    m.addSeparator();
    m.addItem (ViewReset, "Reset Settings");
    return m;
}

juce::PopupMenu MusicSheetPanel::exportMenu()
{
    const bool have = sheetModel() != nullptr && app.audioEngine().isFileLoaded();
    const bool notes = have && ! sheetModel()->notes.empty();
    juce::PopupMenu m;
    m.addItem (ExportPrint, "Print...", have);
    m.addItem (ExportPng, "Save as PNG...", have);
    m.addItem (ExportMidi, "Save as MIDI...", notes);
    return m;
}

void MusicSheetPanel::runMenuItem (int id)
{
    auto v = app.musicView;
    const auto before = v;
    switch (id)
    {
        case ViewTrack:      v.track = ! v.track; break;
        case ViewOverlay:    v.overlay = ! v.overlay; break;
        case ViewPanelDark:  v.panelDark = true; break;
        case ViewPanelLight: v.panelDark = false; break;
        case ViewTrackDark:  v.trackDark = true; break;
        case ViewTrackLight: v.trackDark = false; break;
        case ViewReset:
            app.resetMusicSettings();
            loading_ = true;
            loadControls();
            loading_ = false;
            if (onTrackToggled) onTrackToggled();
            changed();
            showStatus ("Settings reset.");
            return;
        case ExportPrint:    print(); return;
        case ExportPng:      savePngWithDialog(); return;
        case ExportMidi:     saveMidiWithDialog(); return;
        default:             return;
    }
    if (v == before) return;
    app.setMusicView (v);
    if ((v.track != before.track || v.trackDark != before.trackDark) && onTrackToggled) onTrackToggled();
    refresh();
}

bool MusicSheetPanel::startAutotune()
{
    commitEdits();
    juce::String err;
    if (! app.startAutotune (&err))
    {
        showStatus (err, true);
        refresh();
        return false;
    }
    if (! app.musicView.overlay)
    {
        // The lines are drawn on the spectrogram: show it.
        auto v = app.musicView;
        v.overlay = true;
        app.setMusicView (v);
    }
    const int n = (int) app.autotune.lines.size();
    showStatus (juce::String (n) + (n == 1 ? " note" : " notes")
                + " measured: yellow, the pitch heard; green, the correction. Drag a green line with the Move tool to redraw it, then Apply.");
    refresh();
    return true;
}

void MusicSheetPanel::applyAutotune()
{
    if (! app.autotuneShown()) return;
    const int n = (int) app.autotune.lines.size();
    if (app.onApplyAutotune)
        app.onApplyAutotune();
    else
    {
        std::string err;
        if (! app.applyAutotune (&err))
        {
            showStatus (juce::String (err), true);
            return;
        }
    }
    if (! app.autotuneShown())
        showStatus ("Autotune applied to " + juce::String (n) + (n == 1 ? " note." : " notes."));
    refresh();
}

void MusicSheetPanel::cancelAutotune()
{
    app.stopAutotune();
    showStatus ("Autotune lines hidden.");
    refresh();
}

// ------------------------------------- Max's third round on PR #227 ---

void MusicSheetPanel::setPlayhead (double t)
{
    if (t == playheadT_) return;
    const auto before = sheet_ != nullptr ? sheet_->playheadLines() : std::vector<juce::Line<float>>();
    playheadT_ = t;
    if (sheet_ == nullptr) return;
    const auto after = sheet_->playheadLines();
    // repaint only around the old and the new line
    for (const auto* lines : { &before, &after })
        for (const auto& l : *lines)
            sheet_->repaint (juce::Rectangle<float> (l.getStart(), l.getEnd()).expanded (3.0f, 2.0f).getSmallestIntegerContainer());
    // While playing, the page scrolls to keep the playhead in sight.
    if (! after.empty() && app.audioEngine().isPlaying())
    {
        const auto& l = after.front();
        const int top = (int) std::min (l.getStartY(), l.getEndY()) - 20;
        const int bottom = (int) std::max (l.getStartY(), l.getEndY()) + 20;
        const auto view = viewport.getViewArea();
        if (top < view.getY() || bottom > view.getBottom())
            viewport.setViewPosition (view.getX(), std::max (0, top - 10));
    }
}

void MusicSheetPanel::addNote()
{
    auto* s = sheetModel();
    const auto* d = app.doc();
    if (s == nullptr || d == nullptr) return;
    if (d->spectralSel.empty())
    {
        addNoteAtPlayhead();
        return;
    }
    // The note the spectral selection stands for (Max's third round on PR #227).
    mu::Note n;
    juce::String err;
    if (! app.musicNoteFromSelection (n, &err))
    {
        showStatus (err, true);
        return;
    }
    const int id = app.addMusicNote (n.start, n.end, n.midi, shownPart());
    if (id == 0) return;
    if (! app.onMusicSheetChanged) refresh();
    showStatus ("Added " + mu::noteName (std::clamp (n.midi + s->display.transpose, 0, 127), s->display.spelling) + " ("
                + juce::String (n.hz, 1) + " Hz) from " + juce::String (n.start, 3) + " s to " + juce::String (n.end, 3)
                + " s, from the spectral selection.");
}

void MusicSheetPanel::showConfigureSheet()
{
    if (sheetModel() == nullptr) return;
    commitEdits();
    juce::Component::SafePointer<MusicSheetPanel> safe (this);
    MusicSheetConfigView::show (app, this, [safe] (bool accepted)
    {
        if (! safe || ! accepted) return;
        safe->changed();
        safe->showStatus ("Sheet configured.");
    });
}

void MusicSheetPanel::togglePlayNotes()
{
    if (app.musicPlaybackActive())
    {
        app.stopMusicPlayback();
        showStatus ("Stopped.");
    }
    else
    {
        commitEdits();
        juce::String err;
        if (app.startMusicPlayback (&err)) showStatus ("Playing the notes (the play button or Space stops).");
        else showStatus (err, true);
    }
    refresh();
}

// ---------------------------------------------------- Configure Sheet ---

namespace
{
    /** The window around a MusicSheetConfigView: Esc and the close button cancel. */
    class SheetConfigWindow : public juce::DialogWindow
    {
    public:
        SheetConfigWindow (MusicSheetConfigView* view, std::function<void (bool)> after)
            : juce::DialogWindow ("Configure Sheet", kBg, true, true), after_ (std::move (after))
        {
            setUsingNativeTitleBar (true);
            view->onDone = [this] (bool accepted)
            {
                accepted_ = accepted;
                juce::Component::SafePointer<SheetConfigWindow> me (this);
                juce::MessageManager::callAsync ([me] { if (me) me->exitModalState (0); });
            };
            setContentOwned (view, true);
            setResizable (false, false);
            centreWithSize (getWidth(), getHeight());
        }
        ~SheetConfigWindow() override
        {
            if (after_) after_ (accepted_);
        }
        void closeButtonPressed() override
        {
            if (auto* v = dynamic_cast<MusicSheetConfigView*> (getContentComponent()); v != nullptr && ! v->isDone())
                v->cancel();
            else
                exitModalState (0);
        }
        bool escapeKeyPressed() override
        {
            closeButtonPressed();
            return true;
        }
    private:
        std::function<void (bool)> after_;
        bool accepted_ = false;
    };
}

MusicSheetConfigView::MusicSheetConfigView (Application& a) : app (a)
{
    const auto* s = app.musicSheet();
    const mu::Sheet def;
    const auto& sh = s != nullptr ? *s : def;
    parts_ = sh.parts;
    if (parts_.empty()) parts_.emplace_back();

    styleLabel (titleLab, "Title", "The sheet's title (empty: the file's name).");
    styleLabel (artistLab, "Artist", "Written at the right, under the title (empty: not written).");
    styleLabel (textLab, "Text", "Free text under the title (Shift+Enter starts a new line; empty: none).");
    styleLabel (transposeLab, "Transpose", "Semitones added to the notes written on the sheet (the audio and the spectrogram keep the real pitch). Save as MIDI and Play Notes play the written notes.");
    styleLabel (clefLab, "Clef");
    styleLabel (spellingLab, "Accidentals", "Black keys written as sharps or as flats.");
    styleLabel (partLab, "Track", "The track whose name and instrument are on the right (Multi Track makes one per channel).");
    styleLabel (partNameLab, "Name", "The track's description, written before its staff (an instrument's name...; empty: none).");
    styleLabel (instrumentLab, "Instrument", "The track's General MIDI instrument: Save as MIDI, and the voice Play Notes uses.");
    styleLabel (hint, "A text shown on the sheet can also be edited there: click it, then click it again slowly.");
    hint.setColour (juce::Label::textColourId, kDim);
    for (auto* l : { &titleLab, &artistLab, &textLab, &transposeLab, &clefLab, &spellingLab, &partLab, &partNameLab,
                     &instrumentLab, &hint })
        addAndMakeVisible (l);

    const auto* doc = app.doc();
    titleEd.setTextToShowWhenEmpty (doc != nullptr ? doc->name.upToLastOccurrenceOf (".", false, false) : juce::String(), kDim);
    titleEd.setText (sh.info.title, false);
    artistEd.setText (sh.info.artist, false);
    textEd.setText (sh.info.text, false);
    textEd.setScrollbarsShown (true);
    struct E { juce::TextEditor* e; const char* id; };
    for (const auto& e : { E { &titleEd, "music-title" }, E { &artistEd, "music-artist" }, E { &textEd, "music-text" },
                           E { &partNameEd, "music-part-name" } })
    {
        e.e->setComponentID (e.id);
        e.e->setFont (juce::Font (juce::FontOptions (13.0f)));
        e.e->onReturnKey = [this] { accept(); };
        addAndMakeVisible (e.e);
    }
    textEd.onReturnKey = [this] { accept(); };

    for (int t = 24; t >= -24; --t)
        transposeCmb.addItem (t > 0 ? "+" + juce::String (t) : juce::String (t), t + 25);
    transposeCmb.setSelectedId (std::clamp (sh.display.transpose, -24, 24) + 25, juce::dontSendNotification);
    transposeCmb.setTooltip ("Semitones added to the written notes only (+2: a B-flat instrument's part).");
    clefCmb.addItem ("Auto", 1);
    clefCmb.addItem ("Treble", 2);
    clefCmb.addItem ("Bass", 3);
    clefCmb.addItem ("Grand Staff", 4);
    clefCmb.setSelectedId (sh.display.clef == mu::Clef::treble ? 2 : sh.display.clef == mu::Clef::bass ? 3
                           : sh.display.clef == mu::Clef::grand ? 4 : 1, juce::dontSendNotification);
    clefCmb.setTooltip ("Auto: treble or bass by the notes' range, a grand staff when they spread over both.");
    spellingCmb.addItem ("Sharps", 1);
    spellingCmb.addItem ("Flats", 2);
    spellingCmb.setSelectedId (sh.display.spelling == mu::Spelling::flats ? 2 : 1, juce::dontSendNotification);
    for (int p = 0; p < (int) parts_.size(); ++p)
    {
        juce::String t = "Track " + juce::String (p + 1);
        if (parts_[(size_t) p].channel >= 0) t << " (Ch " << (parts_[(size_t) p].channel + 1) << ")";
        partCmb.addItem (t, p + 1);
    }
    partCmb.setSelectedId (1, juce::dontSendNotification);
    partCmb.setEnabled (parts_.size() > 1);
    partCmb.onChange = [this] { showPart (std::max (0, partCmb.getSelectedId() - 1)); };
    for (int i = 0; i < 128; ++i)
        instrumentCmb.addItem (juce::String (i + 1) + " " + mu::instrumentName (i), i + 1);
    struct C { juce::ComboBox* c; const char* id; };
    for (const auto& c : { C { &transposeCmb, "music-transpose" }, C { &clefCmb, "music-clef" },
                           C { &spellingCmb, "music-spelling" }, C { &partCmb, "music-part" },
                           C { &instrumentCmb, "music-instrument" } })
    {
        c.c->setComponentID (c.id);
        addAndMakeVisible (c.c);
    }
    shownPart_ = 0;
    partNameEd.setText (parts_.front().name, false);
    partNameEd.setTextToShowWhenEmpty (parts_.size() > 1 ? juce::String ("Track 1") : juce::String ("(none)"), kDim);
    instrumentCmb.setSelectedId (std::clamp (parts_.front().program, 0, 127) + 1, juce::dontSendNotification);

    okBtn.onClick = [this] { accept(); };
    cancelBtn.onClick = [this] { cancel(); };
    okBtn.setTooltip ("Write these on the sheet (Enter).");
    cancelBtn.setTooltip ("Close without changing anything (Esc).");
    addAndMakeVisible (okBtn);
    addAndMakeVisible (cancelBtn);
    setSize (560, 330);
}

void MusicSheetConfigView::showPart (int p)
{
    if (p == shownPart_ || p < 0 || p >= (int) parts_.size()) return;
    parts_[(size_t) shownPart_].name = partNameEd.getText().trim();
    if (instrumentCmb.getSelectedId() > 0) parts_[(size_t) shownPart_].program = instrumentCmb.getSelectedId() - 1;
    shownPart_ = p;
    partNameEd.setText (parts_[(size_t) p].name, false);
    partNameEd.setTextToShowWhenEmpty (parts_.size() > 1 ? "Track " + juce::String (p + 1) : juce::String ("(none)"), kDim);
    instrumentCmb.setSelectedId (std::clamp (parts_[(size_t) p].program, 0, 127) + 1, juce::dontSendNotification);
}

void MusicSheetConfigView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}

void MusicSheetConfigView::resized()
{
    auto r = getLocalBounds().reduced (12);
    const int labelW = 78, h = 24, gap = 6;
    auto rowOf = [&] (int height)
    {
        auto row = r.removeFromTop (height);
        r.removeFromTop (gap);
        return row;
    };
    auto field = [&] (juce::Label& l, juce::Component& c, int height)
    {
        auto row = rowOf (height);
        l.setBounds (row.removeFromLeft (labelW));
        c.setBounds (row);
    };
    field (titleLab, titleEd, h);
    field (artistLab, artistEd, h);
    field (textLab, textEd, 3 * h);
    {
        auto row = rowOf (h);
        transposeLab.setBounds (row.removeFromLeft (labelW));
        transposeCmb.setBounds (row.removeFromLeft (70));
        row.removeFromLeft (12);
        clefLab.setBounds (row.removeFromLeft (40));
        clefCmb.setBounds (row.removeFromLeft (120));
        row.removeFromLeft (12);
        spellingLab.setBounds (row.removeFromLeft (84));
        spellingCmb.setBounds (row);
    }
    {
        auto row = rowOf (h);
        partLab.setBounds (row.removeFromLeft (labelW));
        partCmb.setBounds (row.removeFromLeft (140));
        row.removeFromLeft (12);
        partNameLab.setBounds (row.removeFromLeft (48));
        partNameEd.setBounds (row);
    }
    field (instrumentLab, instrumentCmb, h);
    auto buttons = r.removeFromBottom (h + 4);
    hint.setBounds (r.removeFromBottom (20));
    cancelBtn.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    okBtn.setBounds (buttons.removeFromRight (90));
}

bool MusicSheetConfigView::accept()
{
    if (done_) return false;
    auto* d = app.doc();
    if (d == nullptr) { cancel(); return false; }
    auto& s = d->musicSheet;
    s.info.title = titleEd.getText().trim();
    s.info.artist = artistEd.getText().trim();
    s.info.text = textEd.getText().trimEnd();
    s.display.transpose = transposeCmb.getSelectedId() - 25;
    const int c = clefCmb.getSelectedId();
    s.display.clef = c == 2 ? mu::Clef::treble : c == 3 ? mu::Clef::bass : c == 4 ? mu::Clef::grand : mu::Clef::automatic;
    s.display.spelling = spellingCmb.getSelectedId() == 2 ? mu::Spelling::flats : mu::Spelling::sharps;
    parts_[(size_t) shownPart_].name = partNameEd.getText().trim();
    if (instrumentCmb.getSelectedId() > 0) parts_[(size_t) shownPart_].program = instrumentCmb.getSelectedId() - 1;
    s.ensureParts ((int) parts_.size());
    for (size_t p = 0; p < parts_.size() && p < s.parts.size(); ++p)
    {
        s.parts[p].name = parts_[p].name;
        s.parts[p].program = std::clamp (parts_[p].program, 0, 127);
    }
    app.rememberMusicSettings();   // Transpose, Clef, Accidentals for the next files
    app.musicSheetChanged();
    done_ = true;
    if (onDone) onDone (true);
    return true;
}

void MusicSheetConfigView::cancel()
{
    if (done_) return;
    done_ = true;
    if (onDone) onDone (false);
}

void MusicSheetConfigView::show (Application& app, juce::Component* near, std::function<void (bool)> after)
{
    if (answerForTests)
    {
        MusicSheetConfigView v (app);
        bool accepted = false;
        v.onDone = [&accepted] (bool a) { accepted = a; };
        answerForTests (v);
        if (! v.isDone()) v.cancel();
        if (after) after (accepted);
        return;
    }
    auto* w = new SheetConfigWindow (new MusicSheetConfigView (app), std::move (after));
    if (near != nullptr)
        if (auto* top = near->getTopLevelComponent())
        {
            const auto tb = top->getScreenBounds();
            w->setTopLeftPosition (tb.getCentreX() - w->getWidth() / 2, tb.getCentreY() - w->getHeight() / 2);
        }
    w->setVisible (true);
    w->enterModalState (true, nullptr, true);
}
