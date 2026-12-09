#include "MarkersPane.h"
#include "MobileStyle.h"
#include "Telemetry.h"
#include <algorithm>

namespace scm
{
// The selected marker's title and comment, drawn like a field; a tap opens
// the dialog that edits them (the system keyboard would cover a field at the
// bottom of the screen).
class MarkersPane::TitleBox : public juce::Component
{
public:
    std::function<void()> onTap;
    juce::String title, comment;

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (juce::Colour (0xff2b2b2b));
        g.fillRoundedRectangle (b, 5.0f);
        g.setColour (style::border);
        g.drawRoundedRectangle (b, 5.0f, 1.0f);
        auto r = b.reduced (8.0f, 0.0f);
        g.setFont (style::font (15.0f, true));
        const auto t = title.isNotEmpty() ? title : juce::String ("(no title)");
        g.setColour (title.isNotEmpty() ? style::text : style::textDim);
        const float tw = std::min (r.getWidth(), juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), t) + 10.0f);
        g.drawText (t, r.removeFromLeft (tw), juce::Justification::centredLeft, true);
        g.setFont (style::font (13.0f));
        g.setColour (style::textDim);
        g.drawText (comment.isNotEmpty() ? comment.replaceCharacters ("\r\n", "  ") : juce::String ("Tap to add a comment"),
                    r, juce::Justification::centredLeft, true);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! e.mouseWasDraggedSinceMouseDown() && isEnabled() && onTap) onTap();
    }
};

MarkersPane::MarkersPane (MobileDocument& d)
    : document (d)
{
    addButton.onClick = [this] { pressAdd(); };
    deleteButton.onClick = [this] { confirmDelete(); };
    addAndMakeVisible (addButton);
    addChildComponent (deleteButton);
    titleBox = std::make_unique<TitleBox>();
    titleBox->onTap = [this] { showTitleDialog(); };
    addChildComponent (*titleBox);

    startField.onChange = [this]
    {
        if (const auto* m = find (selected); m != nullptr && startField.getValue())
        {
            // as on the desktop: a region keeps its end, a point moves
            if (m->end >= 0.0) retimeSelected (*startField.getValue(), m->end);
            else retimeSelected (*startField.getValue(), std::nullopt);
        }
    };
    endField.onChange = [this]
    {
        if (const auto* m = find (selected); m != nullptr && endField.getValue())
            retimeSelected (m->start, endField.getValue());
    };
    lengthField.onChange = [this]
    {
        if (lengthField.getValue()) setSelectedLength (*lengthField.getValue());
    };
    for (auto* f : { &startField, &endField, &lengthField }) addChildComponent (f);

    list.setModel (this);
    list.setRowHeight (kRowH);
    list.setColour (juce::ListBox::backgroundColourId, style::panelBackground);
    addAndMakeVisible (list);
    updateControls();
}

MarkersPane::~MarkersPane()
{
    list.setModel (nullptr);
}

MarkerManager* MarkersPane::manager() const
{
    auto* d = const_cast<MobileDocument&> (document).doc();
    return d != nullptr ? &d->markers : nullptr;
}

const Marker* MarkersPane::find (int id) const
{
    if (auto* m = manager(); m != nullptr && id > 0)
        for (const auto& mk : m->markers())
            if (mk.id == id) return &mk;
    return nullptr;
}

int MarkersPane::rowOf (int id) const
{
    if (auto* m = manager())
        for (size_t i = 0; i < m->markers().size(); ++i)
            if (m->markers()[i].id == id) return (int) i;
    return -1;
}

int MarkersPane::getNumRowsConst() const
{
    auto* m = manager();
    return m != nullptr ? (int) m->count() : 0;
}

int MarkersPane::getNumRows()
{
    return getNumRowsConst();
}

void MarkersPane::refresh()
{
    if (find (selected) == nullptr) selected = 0;
    if (liveTake.isOpen() && find (liveTake.openId()) == nullptr) liveTake.reset();
    list.updateContent();
    const int row = rowOf (selected);
    if (row >= 0) list.selectRow (row, true, true);
    else list.deselectAllRows();
    list.repaint();
    updateControls();
}

void MarkersPane::updateControls()
{
    const bool rec = recording();
    if (rec) addButton.setButtonText (liveTake.isOpen() ? "Stop Marker" : "Start Marker");
    else addButton.setButtonText ("Add Marker");
    addButton.setColour (juce::TextButton::buttonColourId,
                         rec && liveTake.isOpen() ? style::record.darker (0.3f) : juce::Colours::yellow.darker (0.75f));
    addButton.setEnabled (rec || document.hasAudio());

    list.setVisible (getNumRowsConst() > 0);   // none: a hint in its place
    const auto* m = find (selected);
    const bool editing = m != nullptr;
    const bool wasEditing = startField.isVisible();
    for (auto* c : std::initializer_list<juce::Component*> { &startField, &endField, &lengthField, titleBox.get(), &deleteButton })
        c->setVisible (editing);
    if (m != nullptr)
    {
        const bool open = liveTake.isOpen() && m->id == liveTake.openId();
        startField.setValue (m->start);
        endField.setValue (m->end >= 0.0 ? std::optional<double> (m->end) : std::nullopt);
        lengthField.setValue (m->end >= 0.0 ? m->end - m->start : 0.0);
        // Stop Marker sets the end of the marker being recorded
        endField.setEnabled (! open);
        lengthField.setEnabled (! open);
        titleBox->title = m->name;
        titleBox->comment = m->comment;
        titleBox->repaint();
    }
    if (editing != wasEditing) resized();
    repaint();
}

void MarkersPane::changed()
{
    refresh();
    document.changed();   // the title shows the unsaved mark
    if (onChanged) onChanged();
}

void MarkersPane::takeStarted()
{
    liveTake.reset();
    selected = 0;
    refresh();
}

void MarkersPane::takeStopping()
{
    if (auto* m = manager(); m != nullptr && liveTake.isOpen())
        liveTake.stop (*m, now());
    liveTake.reset();
    updateControls();
}

void MarkersPane::pressAdd()
{
    auto* m = manager();
    if (m == nullptr) return;
    const bool rec = recording();
    if (rec && liveTake.isOpen())
    {
        selected = liveTake.openId();
        liveTake.stop (*m, now());
        telemetry::capture ("marker_stopped");
    }
    else if (rec)
    {
        selected = liveTake.start (*m, now());
        telemetry::capture ("marker_added", { { "while_recording", true } });
    }
    else
    {
        if (! document.hasAudio()) return;
        selected = markers::addAt (*m, document.selection(), document.playhead());
        telemetry::capture ("marker_added", { { "while_recording", false }, { "range", ! document.selection().isEmpty() } });
    }
    changed();
    if (const int row = rowOf (selected); row >= 0) list.scrollToEnsureRowIsOnscreen (row);
}

void MarkersPane::selectRangeOf (int id)
{
    const auto* m = find (id);
    if (m == nullptr || recording()) return;
    if (m->end >= 0.0) document.setSelection ({ m->start, m->end });
    else { document.setSelection ({}); document.setPlayhead (m->start); }
}

void MarkersPane::select (int id)
{
    const auto* m = find (id);
    if (m == nullptr) return;
    selected = id;
    if (! recording())
    {
        selectRangeOf (id);
        if (showRange) showRange ({ m->start, std::max (m->start, m->end) });
    }
    refresh();
    if (const int row = rowOf (selected); row >= 0) list.scrollToEnsureRowIsOnscreen (row);
    if (onChanged) onChanged();
}

void MarkersPane::renameSelected (const juce::String& title, const juce::String& comment)
{
    auto* m = manager();
    if (m == nullptr || find (selected) == nullptr) return;
    m->renameMarker (selected, title.trim());
    m->setComment (selected, comment.trim());
    changed();
}

void MarkersPane::retimeSelected (double start, std::optional<double> end)
{
    auto* m = manager();
    if (m == nullptr || find (selected) == nullptr) return;
    // Within the recording (the take so far while recording).
    const double limit = recording() ? std::max (0.0, now()) : document.duration();
    start = juce::jlimit (0.0, limit, start);
    if (end) end = juce::jlimit (0.0, limit, *end);
    if (liveTake.isOpen() && selected == liveTake.openId()) end.reset();   // still running: its start only
    if (end && std::abs (*end - start) > 1e-9)
        m->setRegion (selected, std::min (start, *end), std::max (start, *end));
    else
    {
        m->moveMarker (selected, start);
        m->setPoint (selected);
    }
    selectRangeOf (selected);   // the selection follows the marker it shows
    changed();
}

void MarkersPane::setSelectedLength (double seconds)
{
    const auto* m = find (selected);
    if (m == nullptr) return;
    if (seconds > 1e-9) retimeSelected (m->start, m->start + seconds);
    else retimeSelected (m->start, std::nullopt);
}

void MarkersPane::deleteSelected()
{
    auto* m = manager();
    if (m == nullptr || find (selected) == nullptr) return;
    const int id = selected;
    liveTake.forget (id);
    m->removeMarker (id);
    selected = 0;
    changed();
}

markers::Edge MarkersPane::dragEdge (int id, markers::Edge e, double t)
{
    auto* m = manager();
    if (m == nullptr || recording()) return markers::Edge::None;
    const auto held = markers::moveEdge (*m, id, e, t, document.duration());
    if (held == markers::Edge::None) return held;
    selected = id;
    selectRangeOf (id);
    changed();
    return held;
}

void MarkersPane::edgeDragEnded (int id)
{
    if (find (id) == nullptr) return;
    telemetry::capture ("marker_edge_moved");
    if (const int row = rowOf (id); row >= 0) list.scrollToEnsureRowIsOnscreen (row);
}

void MarkersPane::confirmDelete()
{
    const auto* m = find (selected);
    if (m == nullptr) return;
    auto options = juce::MessageBoxOptions::makeOptionsOkCancel (juce::MessageBoxIconType::QuestionIcon,
        "Delete Marker", "Delete " + (m->name.isNotEmpty() ? m->name : juce::String ("this marker")) + "?",
        "Delete", "Cancel", this);
    juce::Component::SafePointer<MarkersPane> safe (this);
    const int id = selected;
    juce::AlertWindow::showAsync (options, [safe, id] (int ok)
    {
        if (safe == nullptr || ok != 1 || safe->selected != id) return;
        safe->deleteSelected();
    });
}

void MarkersPane::showTitleDialog()
{
    const auto* m = find (selected);
    if (m == nullptr) return;
    auto* w = new juce::AlertWindow ("Marker", {}, juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("title", m->name, "Title");
    w->addTextEditor ("comment", m->comment, "Comment");
    if (auto* c = w->getTextEditor ("comment"))
    {
        c->setMultiLine (true, true);
        c->setReturnKeyStartsNewLine (true);
        c->setSize (c->getWidth(), 90);
    }
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MarkersPane> safe (this);
    const int id = selected;
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, id] (int r)
    {
        if (safe == nullptr || r != 1 || safe->find (id) == nullptr) return;
        safe->selected = id;
        safe->renameSelected (w->getTextEditorContents ("title"), w->getTextEditorContents ("comment"));
    }), true);
}

void MarkersPane::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool isSelected)
{
    auto* m = manager();
    if (m == nullptr || ! juce::isPositiveAndBelow (row, (int) m->count())) return;
    const auto& mk = m->markers()[(size_t) row];
    if (isSelected) g.fillAll (style::accent.withAlpha (0.35f));
    g.setColour (mk.colour);
    g.fillRect (4, 5, 4, h - 10);
    const bool open = liveTake.isOpen() && mk.id == liveTake.openId();
    auto r = juce::Rectangle<int> (14, 0, w - 18, h);
    g.setFont (style::font (13.0f));
    const auto times = markers::timesText (mk, open);
    const int timesW = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), times) + 8;
    g.setColour (open ? style::record.brighter (0.3f) : style::textDim);
    g.drawText (times, r.removeFromRight (timesW), juce::Justification::centredRight, false);
    g.setColour (style::text);
    g.setFont (style::font (15.0f));
    auto text = mk.name.isNotEmpty() ? mk.name : juce::String ("(no title)");
    g.drawText (text, r, juce::Justification::centredLeft, true);
    if (mk.comment.isNotEmpty())
    {
        const int used = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), text) + 10;
        if (used < r.getWidth() - 20)
        {
            g.setColour (style::textDim);
            g.setFont (style::font (13.0f));
            g.drawText (mk.comment.replaceCharacters ("\r\n", "  "), r.withTrimmedLeft (used),
                        juce::Justification::centredLeft, true);
        }
    }
}

void MarkersPane::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    if (auto* m = manager(); m != nullptr && juce::isPositiveAndBelow (row, (int) m->count()))
        select (m->markers()[(size_t) row].id);
}

void MarkersPane::listBoxItemDoubleClicked (int row, const juce::MouseEvent& e)
{
    listBoxItemClicked (row, e);
    showTitleDialog();
}

void MarkersPane::paint (juce::Graphics& g)
{
    g.fillAll (style::panelBackground);
    const int n = getNumRowsConst();
    g.setColour (style::text);
    g.setFont (style::font (16.0f, true));
    g.drawText (n == 0 ? juce::String ("Markers: none") : "Markers (" + juce::String (n) + ")",
                headerText, juce::Justification::centredLeft, true);
    if (n == 0 && ! hintArea.isEmpty())
    {
        g.setColour (style::textDim);
        g.setFont (style::font (14.0f));
        g.drawFittedText (recording() ? "Start Marker marks the take from now; Stop Marker ends the marker."
                                      : "Add Marker marks the selection, or the playhead. While recording: "
                                        "Start Marker, then Stop Marker. A marker's edges can be dragged in the views.",
                          hintArea, juce::Justification::centredTop, 4);
    }
    if (startField.isVisible())
    {
        g.setColour (style::textDim);
        g.setFont (style::font (12.0f));
        g.drawText ("Start", startLabel, juce::Justification::bottomLeft, false);
        g.drawText (endField.isEnabled() ? "End" : "End (Stop Marker)", endLabel, juce::Justification::bottomLeft, false);
        g.drawText ("Length", lengthLabel, juce::Justification::bottomLeft, false);
    }
}

void MarkersPane::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (kHeaderH).reduced (style::kGap, 3);
    addButton.setBounds (top.removeFromRight (juce::jlimit (120, 160, top.getWidth() / 3)));
    headerText = top;
    if (startField.isVisible())
    {
        // the selected marker's fields under the list (at least one row of the list stays)
        auto ed = r.removeFromBottom (std::min (kEditorH, std::max (0, r.getHeight() - kRowH))).reduced (style::kGap, 3);
        auto labels = ed.removeFromTop (16);
        const int gap = 6, w = (ed.getWidth() - 2 * gap) / 3;
        startLabel = labels.removeFromLeft (w).withTrimmedLeft (2); labels.removeFromLeft (gap);
        endLabel = labels.removeFromLeft (w).withTrimmedLeft (2); labels.removeFromLeft (gap);
        lengthLabel = labels.withTrimmedLeft (2);
        auto fields = ed.removeFromTop (40);
        startField.setBounds (fields.removeFromLeft (w)); fields.removeFromLeft (gap);
        endField.setBounds (fields.removeFromLeft (w)); fields.removeFromLeft (gap);
        lengthField.setBounds (fields);
        ed.removeFromTop (6);
        auto row = ed.removeFromTop (40);
        deleteButton.setBounds (row.removeFromRight (std::max (84, w * 2 / 3)));
        row.removeFromRight (gap);
        titleBox->setBounds (row);
    }
    list.setBounds (r);
    hintArea = r.reduced (style::kGap * 2, style::kGap);
    // the list's height follows the selection (the fields): keep the selected
    // row in sight in the list's new height
    if (const int row = rowOf (selected); row >= 0)
        list.scrollToEnsureRowIsOnscreen (row);
}
} // namespace scm
