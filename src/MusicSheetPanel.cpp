/*
 * MusicSheetPanel.cpp - the Music Sheet panel (issue #225). See
 * include/MusicSheetPanel.h and docs/music-sheet.md.
 */
#include "MusicSheetPanel.h"
#include "Application.h"
#include "FileDialogs.h"   // system file dialogs everywhere (issue #71)
#include "PrintImages.h"
#include "WorkProgress.h"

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

void MusicSheetPanel::SheetView::rebuild (int width)
{
    const auto* d = app.doc();
    score_ = d != nullptr ? mu::buildScore (d->musicSheet) : mu::Score();
    width = std::max (120, width);
    const auto L = md::layoutPage (score_, (float) width, sp_, 0.0f, 2.0f * sp_);
    setSize (width, std::max (60, (int) std::ceil (L.height + sp_)));
    layoutHits();
    repaint();
}

void MusicSheetPanel::SheetView::layoutHits()
{
    juce::Image none (juce::Image::ARGB, 1, 1, true);
    juce::Graphics g (none);
    g.reduceClipRegion (0, 0, 0, 0);
    auto st = md::Style::page();
    md::drawPage (g, score_, (float) getWidth(), sp_, {}, {}, st, &hits_);
}

void MusicSheetPanel::SheetView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::white);
    auto st = md::Style::page();
    st.selectedNote = app.musicSelectedNote;
    st.selectedBar = app.musicSelectedBar;
    md::drawPage (g, score_, (float) getWidth(), sp_, {}, {}, st, &hits_);
    const auto* d = app.doc();
    if (d == nullptr || d->musicSheet.notes.empty())
    {
        g.setColour (juce::Colour (0xff707070));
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
    const auto* d = app.doc();
    const auto* bh = hits_.barAt (p);
    if (d == nullptr || bh == nullptr || bh->system < 0 || bh->system >= (int) hits_.systems.size()) return false;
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
    if (app.doc() == nullptr) return;
    if (e.mods.isPopupMenu())
    {
        showMenu (e);
        return;
    }
    if (const int id = hits_.noteAt (e.position); id != 0)
    {
        app.selectMusicNote (id);
        for (const auto& b : score_.bars)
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
    if (e.mods.isPopupMenu() || hits_.noteAt (e.position) != 0) return;
    double t = 0.0;
    int written = 60;
    if (placeAt (e.position, t, written))
        owner.addNoteAt (t, written);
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

void MusicSheetPanel::SheetView::showMenu (const juce::MouseEvent& e)
{
    auto* d = app.doc();
    if (d == nullptr) return;
    juce::PopupMenu m;
    juce::Component::SafePointer<MusicSheetPanel> safe (&owner);
    if (const int id = hits_.noteAt (e.position); id != 0)
    {
        app.selectMusicNote (id);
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
    else if (const auto* bh = hits_.barAt (e.position))
    {
        const int bar = bh->bar;
        Application* a = &app;
        app.selectMusicBar (bar);
        const bool anchored = bar == 0 || std::any_of (d->musicSheet.tempo.anchors.begin(), d->musicSheet.tempo.anchors.end(),
                                                       [bar] (const auto& x) { return x.first == bar; });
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
    else
        return;
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

// =============================================================== the panel ===

MusicSheetPanel::MusicSheetPanel (Application& appIn) : app (appIn)
{
    struct B { juce::Button* b; const char* id; const char* tip; };
    const B buttons[] = {
        { &detectBtn, "music-detect", "Find the notes in the time selection (or the whole file) with the settings below. The notes that start there are replaced." },
        { &addBtn, "music-add", "Add a note at the playhead: the pitch in the Note field, one beat long. A double-click on the staff adds one there too." },
        { &deleteBtn, "music-delete", "Delete the picked note (Del)." },
        { &printBtn, "music-print", "Print the sheet, with the file's name and tempo." },
        { &pngBtn, "music-png", "Save the sheet as a PNG picture." },
        { &estimateBtn, "music-estimate", "Guess the tempo from the notes' starts, and start bar 1 on the first note's beat (clears the bar map)." },
        { &doubleBtn, "music-tempo-x2", "Twice the tempo (bar 1 stays where it is)." },
        { &halfBtn, "music-tempo-half", "Half the tempo (bar 1 stays where it is)." },
        { &barAtPlayheadBtn, "music-bar-at-playhead", "Move the bar line nearest the playhead onto it: the bars before and after it follow (a bar map). Bar lines can also be dragged in the dedicated track." },
        { &clearBarsBtn, "music-clear-bars", "Forget the bar lines moved by hand: the bars follow the tempo again." },
        { &autoRangeTgl, "music-auto-range", "On: the spectral selection's band when there is one, else 50 - 2000 Hz. Off: the range typed on the right." },
        { &trackTgl, "music-track", "Show the notes in a track above the waveform and the spectrogram, on one line in time with them." },
        { &overlayTgl, "music-overlay", "Draw the notes and the bar lines over the spectrogram while this panel or the track is shown." },
    };
    for (const auto& b : buttons)
    {
        b.b->setComponentID (b.id);
        b.b->setTooltip (b.tip);
        addAndMakeVisible (b.b);
    }
    for (auto* t : { &autoRangeTgl, &trackTgl, &overlayTgl })
    {
        t->setColour (juce::ToggleButton::textColourId, kText);
        t->onClick = [this] { settingsChanged(); };
    }
    detectBtn.onClick = [this] { detect(); };
    addBtn.onClick = [this] { addNoteAtPlayhead(); };
    deleteBtn.onClick = [this] { deleteSelectedNote(); };
    printBtn.onClick = [this] { print(); };
    pngBtn.onClick = [this] { savePngWithDialog(); };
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
    styleLabel (transposeLab, "Transpose", "Semitones added to the notes written on the sheet (the audio and the spectrogram keep the real pitch).");
    styleLabel (clefLab, "Clef");
    styleLabel (spellingLab, "Accidentals", "Black keys written as sharps or as flats.");
    styleLabel (noteLab, "Note", "The picked note's written pitch: type C4, F#3, Bb2...");
    styleLabel (startLab, "Start", "The picked note's start, in seconds.");
    styleLabel (lengthLab, "Length", "The picked note's length, in seconds.");
    noteInfo.setColour (juce::Label::textColourId, kDim);
    noteInfo.setFont (juce::Font (juce::FontOptions (12.0f)));
    status.setColour (juce::Label::textColourId, kDim);
    status.setFont (juce::Font (juce::FontOptions (12.0f)));
    for (auto* l : { &rangeLab, &hzLab, &fftLab, &notesLab, &thresholdLab, &dbLab, &minLenLab, &msLab, &roundLab,
                     &tempoLab, &bpmLab, &timeLab, &slashLab, &firstBarLab, &secLab, &transposeLab, &clefLab,
                     &spellingLab, &noteLab, &startLab, &lengthLab, &noteInfo, &status })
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
        { &noteEd, "music-note", "The picked note's written pitch (C4, F#3, Bb2, or a MIDI number); also the pitch + Note adds." },
        { &startEd, "music-start", "The picked note's start (s)." },
        { &lengthEd, "music-length", "The picked note's length (s)." },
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
    for (int t = 24; t >= -24; --t)
        transposeCmb.addItem (t > 0 ? "+" + juce::String (t) : juce::String (t), t + 25);
    setupCombo (transposeCmb, "music-transpose", "Semitones added to the written notes only (+2: a B-flat instrument's part).");
    clefCmb.addItem ("Auto", 1);
    clefCmb.addItem ("Treble", 2);
    clefCmb.addItem ("Bass", 3);
    clefCmb.addItem ("Grand Staff", 4);
    setupCombo (clefCmb, "music-clef", "Auto: treble or bass by the notes' range, a grand staff when they spread over both.");
    spellingCmb.addItem ("Sharps", 1);
    spellingCmb.addItem ("Flats", 2);
    setupCombo (spellingCmb, "music-spelling", "Black keys written as sharps or as flats.");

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

    refresh();
}

MusicSheetPanel::~MusicSheetPanel()
{
    alive_->store (false);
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
    auto row = [&] { if (x > r.getX()) nextLine(); };

    place (*collapseBtn, 18);
    place (detectBtn, 62);
    place (addBtn, 56);
    place (deleteBtn, 56);
    place (printBtn, 62);
    place (pngBtn, 80);
    row();
    std::vector<juce::Component*> settings { &rangeLab, &autoRangeTgl, &fMinEd, &fMaxEd, &hzLab, &fftLab, &fftCmb,
        &notesLab, &notesCmb, &thresholdLab, &thresholdEd, &dbLab, &minLenLab, &minLenEd, &msLab, &roundLab, &roundCmb,
        &tempoLab, &bpmEd, &bpmLab, &timeLab, &beatsEd, &slashLab, &unitCmb, &firstBarLab, &firstBarEd, &secLab,
        &estimateBtn, &doubleBtn, &halfBtn, &barAtPlayheadBtn, &clearBarsBtn, &transposeLab, &transposeCmb, &clefLab,
        &clefCmb, &spellingLab, &spellingCmb, &trackTgl, &overlayTgl };
    for (auto* c : settings) c->setVisible (! settingsCollapsed_);
    if (! settingsCollapsed_)
    {
        label (rangeLab); place (autoRangeTgl, 52); place (fMinEd, 50); place (fMaxEd, 50); label (hzLab);
        label (fftLab); place (fftCmb, 76);
        row();
        label (notesLab); place (notesCmb, 92); label (thresholdLab); place (thresholdEd, 40); label (dbLab);
        label (minLenLab); place (minLenEd, 40); label (msLab); label (roundLab); place (roundCmb, 60);
        row();
        label (tempoLab); place (bpmEd, 48); label (bpmLab); label (timeLab); place (beatsEd, 28); label (slashLab);
        place (unitCmb, 48); label (firstBarLab); place (firstBarEd, 58); label (secLab);
        row();
        place (estimateBtn, 66); place (doubleBtn, 30); place (halfBtn, 30); place (barAtPlayheadBtn, 136);
        place (clearBarsBtn, 100);
        row();
        label (transposeLab); place (transposeCmb, 56); label (clefLab); place (clefCmb, 96); label (spellingLab);
        place (spellingCmb, 72); place (trackTgl, 62); place (overlayTgl, 104);
        row();
    }
    label (noteLab); place (noteEd, 46); label (startLab); place (startEd, 64); label (lengthLab); place (lengthEd, 56);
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
    for (auto* b : { &detectBtn, &addBtn, &printBtn, &pngBtn, &estimateBtn, &doubleBtn, &halfBtn, &barAtPlayheadBtn,
                     &clearBarsBtn })
        b->setEnabled (have && ! running_);
    deleteBtn.setEnabled (have && selectedNote() != nullptr);
    if (sheet_ != nullptr && viewport.getWidth() > 0)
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

    const auto& d = sh.display;
    transposeCmb.setSelectedId (std::clamp (d.transpose, -24, 24) + 25, juce::dontSendNotification);
    clefCmb.setSelectedId (d.clef == mu::Clef::treble ? 2 : d.clef == mu::Clef::bass ? 3 : d.clef == mu::Clef::grand ? 4 : 1,
                           juce::dontSendNotification);
    spellingCmb.setSelectedId (d.spelling == mu::Spelling::flats ? 2 : 1, juce::dontSendNotification);
    trackTgl.setToggleState (d.showTrack, juce::dontSendNotification);
    overlayTgl.setToggleState (d.showOverlay, juce::dontSendNotification);
}

void MusicSheetPanel::loadNoteFields()
{
    const auto* s = sheetModel();
    const auto* n = selectedNote();
    auto setText = [] (juce::TextEditor& e, const juce::String& t)
    {
        if (! e.hasKeyboardFocus (true) && e.getText() != t) e.setText (t, false);
    };
    for (auto* e : { &startEd, &lengthEd }) e->setEnabled (n != nullptr);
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
    const bool trackBefore = s->display.showTrack;
    auto& a = s->analysis;
    a.autoRange = autoRangeTgl.getToggleState();
    a.fftSize = kFftSizes[std::clamp (fftCmb.getSelectedId() - 1, 0, (int) std::size (kFftSizes) - 1)];
    a.maxNotes = std::clamp (notesCmb.getSelectedId(), 1, 8);
    a.roundTo = kRoundValues[std::clamp (roundCmb.getSelectedId() - 1, 0, (int) std::size (kRoundValues) - 1)];
    s->tempo.beatUnit = kUnits[std::clamp (unitCmb.getSelectedId() - 1, 0, (int) std::size (kUnits) - 1)];
    auto& d = s->display;
    d.transpose = transposeCmb.getSelectedId() - 25;
    const int c = clefCmb.getSelectedId();
    d.clef = c == 2 ? mu::Clef::treble : c == 3 ? mu::Clef::bass : c == 4 ? mu::Clef::grand : mu::Clef::automatic;
    d.spelling = spellingCmb.getSelectedId() == 2 ? mu::Spelling::flats : mu::Spelling::sharps;
    d.showTrack = trackTgl.getToggleState();
    d.showOverlay = overlayTgl.getToggleState();
    changed();
    if (trackBefore != d.showTrack && onTrackToggled) onTrackToggled();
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
    const auto src = app.musicSource (*d);
    const int docId = d->id;
    running_ = true;
    refresh();
    showStatus ("Finding the notes...");
    auto* prog = new sc::WorkProgressDialog ("Music Sheet", "Finding the notes...", true, nullptr);
    prog->setProgress (0.0);
    prog->beginModal();
    std::thread ([this, guard = alive_, prog, src, band, span, analysis, docId]
    {
        std::vector<mu::Note> found;
        juce::String err;
        auto last = std::make_shared<std::atomic<int>> (-1);
        const bool ok = mu::detect (src, span.getStart(), span.getEnd(), band.first, band.second, analysis, found, &err,
                                    [prog, last] (double f)
                                    {
                                        const int pct = (int) (f * 1000.0);
                                        if (last->exchange (pct) != pct)
                                            juce::MessageManager::callAsync ([prog, f] { prog->setProgress (f); });
                                        return ! prog->cancelled.load();
                                    });
        juce::MessageManager::callAsync ([this, guard, prog, ok, err, found, span, band, docId]() mutable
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
            target->musicSheet.replaceRange (span.getStart(), span.getEnd() + 1e-9, std::move (found));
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

int MusicSheetPanel::addNoteAt (double seconds, int writtenMidi)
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
    addNoteAt (app.playhead, written);
}

void MusicSheetPanel::deleteSelectedNote()
{
    auto* s = sheetModel();
    if (s == nullptr || ! s->remove (app.musicSelectedNote)) return;
    app.musicSelectedNote = 0;
    changed();
    showStatus ("Note deleted.");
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

bool MusicSheetPanel::savePng (const juce::File& target, juce::String* err)
{
    const auto* s = sheetModel();
    if (s == nullptr)
    {
        if (err != nullptr) *err = "Open a file first.";
        return false;
    }
    const auto img = md::renderImage (mu::buildScore (*s), 1600, pageTitle(), pageSubtitle());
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

void MusicSheetPanel::savePngWithDialog()
{
    if (sheetModel() == nullptr) return;
    const auto* d = app.doc();
    const auto start = d != nullptr && d->file.existsAsFile()
                           ? d->file.getSiblingFile (pageTitle() + " - sheet.png")
                           : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("sheet.png");
    chooser_ = std::make_unique<juce::FileChooser> ("Save the Sheet as PNG", start, "*.png", sc::files::useNativeDialogs());
    juce::Component::SafePointer<MusicSheetPanel> safe (this);
    chooser_->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                               | juce::FileBrowserComponent::warnAboutOverwriting,
                           [safe] (const juce::FileChooser& fc)
                           {
                               if (! safe) return;
                               auto f = fc.getResult();
                               if (f == juce::File()) return;
                               if (! f.hasFileExtension ("png")) f = f.withFileExtension ("png");
                               juce::String err;
                               if (safe->savePng (f, &err)) safe->showStatus ("Saved " + f.getFileName() + ".");
                               else safe->showStatus (err, true);
                           });
}

std::vector<juce::Image> MusicSheetPanel::printPages() const
{
    const auto* s = sheetModel();
    if (s == nullptr) return {};
    // A4 at 150 dpi; the print dialog fits each page to the paper chosen.
    return md::renderPages (mu::buildScore (*s), 1240, 1754, pageTitle(), pageSubtitle());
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
