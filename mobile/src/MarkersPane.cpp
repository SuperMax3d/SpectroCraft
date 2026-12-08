#include "MarkersPane.h"
#include "MobileStyle.h"
#include "Telemetry.h"
#include <algorithm>

namespace scm
{
// The header row: a fold chevron and "Markers (n)"; a tap folds or unfolds
// the list.
class MarkersPane::Header : public juce::Component
{
public:
    std::function<void()> onTap;
    juce::String text;
    bool folded = false;

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        const auto chev = r.removeFromLeft (28.0f).withSizeKeepingCentre (10.0f, 10.0f);
        juce::Path p;
        if (folded) p.addTriangle (chev.getX() + 2.0f, chev.getY(), chev.getRight(), chev.getCentreY(), chev.getX() + 2.0f, chev.getBottom());
        else        p.addTriangle (chev.getX(), chev.getY() + 2.0f, chev.getRight(), chev.getY() + 2.0f, chev.getCentreX(), chev.getBottom());
        g.setColour (style::textDim);
        g.fillPath (p);
        g.setColour (style::text);
        g.setFont (style::font (15.0f, true));
        g.drawText (text, r, juce::Justification::centredLeft, true);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! e.mouseWasDraggedSinceMouseDown() && onTap) onTap();
    }
};

MarkersPane::MarkersPane (MobileDocument& d, juce::PropertiesFile& p)
    : document (d), props (p)
{
    folded = props.getBoolValue ("markersFolded", false);
    header = std::make_unique<Header>();
    header->onTap = [this] { setFolded (! folded); };
    addAndMakeVisible (*header);

    addButton.onClick = [this] { pressAdd(); };
    titleButton.onClick = [this] { showTitleDialog(); };
    deleteButton.onClick = [this] { confirmDelete(); };
    for (auto* b : { &addButton, &titleButton, &deleteButton }) addAndMakeVisible (b);

    startField.onChange = [this]
    {
        if (const auto* m = find (selected); m != nullptr && startField.getValue())
            retimeSelected (*startField.getValue(), m->end >= 0.0 ? std::optional<double> (m->end) : std::nullopt);
    };
    endField.onChange = [this]
    {
        if (const auto* m = find (selected); m != nullptr && endField.getValue())
            retimeSelected (m->start, endField.getValue());
    };
    addChildComponent (startField);
    addChildComponent (endField);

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

int MarkersPane::preferredHeight (int available) const
{
    if (! document.hasAudio() && ! recording()) return 0;
    const int n = getNumRowsConst();
    if (folded || n == 0) return kHeaderH;
    // the rows take at most 40 % of the views (at least one row shows)
    const int editor = find (selected) != nullptr ? kEditorH : 0;
    const int room = std::max (kRowH, available * 2 / 5 - kHeaderH - editor);
    const int rows = std::min (n, std::max (1, room / kRowH));
    return kHeaderH + rows * kRowH + editor;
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
    const int n = getNumRowsConst();
    header->text = n == 0 ? juce::String ("Markers: none") : "Markers (" + juce::String (n) + ")";
    header->folded = folded;
    header->repaint();

    if (rec) addButton.setButtonText (liveTake.isOpen() ? "Stop Marker" : "Start Marker");
    else addButton.setButtonText ("Add Marker");
    addButton.setColour (juce::TextButton::buttonColourId,
                         rec && liveTake.isOpen() ? style::record.darker (0.3f) : juce::Colours::yellow.darker (0.75f));
    addButton.setEnabled (rec || document.hasAudio());

    const auto* m = find (selected);
    const bool editing = m != nullptr && ! folded;
    for (auto* c : std::initializer_list<juce::Component*> { &startField, &endField, &titleButton, &deleteButton })
        c->setVisible (editing);
    list.setVisible (! folded && n > 0);
    if (m != nullptr)
    {
        const bool open = liveTake.isOpen() && m->id == liveTake.openId();
        startField.setValue (m->start);
        endField.setValue (m->end >= 0.0 ? std::optional<double> (m->end) : std::nullopt);
        endField.setEnabled (! open);   // Stop Marker sets the end of the marker being recorded
    }
    resized();
    repaint();
}

void MarkersPane::changed()
{
    refresh();
    document.changed();   // the title shows the unsaved mark
    if (onChanged) onChanged();
}

void MarkersPane::setFolded (bool f)
{
    if (folded == f) return;
    folded = f;
    props.setValue ("markersFolded", folded);
    updateControls();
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
    if (folded) { folded = false; props.setValue ("markersFolded", false); }
    changed();
    if (const int row = rowOf (selected); row >= 0) list.scrollToEnsureRowIsOnscreen (row);
}

void MarkersPane::select (int id)
{
    const auto* m = find (id);
    if (m == nullptr) return;
    selected = id;
    if (folded) { folded = false; props.setValue ("markersFolded", false); }
    if (! recording())
    {
        if (m->end >= 0.0) document.setSelection ({ m->start, m->end });
        else { document.setSelection ({}); document.setPlayhead (m->start); }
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
    changed();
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
    g.setColour (style::border);
    g.drawHorizontalLine (0, 0.0f, (float) getWidth());
    if (startField.isVisible())
    {
        g.setColour (style::textDim);
        g.setFont (style::font (12.0f));
        g.drawText ("Start", startLabel, juce::Justification::bottomLeft, false);
        g.drawText (endField.isEnabled() ? "End" : "End (Stop Marker)", endLabel, juce::Justification::bottomLeft, false);
    }
}

void MarkersPane::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (kHeaderH).reduced (style::kGap, 3);
    addButton.setBounds (top.removeFromRight (juce::jlimit (110, 150, top.getWidth() / 3)));
    header->setBounds (top);
    if (folded) return;
    if (startField.isVisible())
    {
        auto ed = r.removeFromBottom (kEditorH).reduced (style::kGap, 3);
        auto labels = ed.removeFromTop (16);
        const int gap = 4, w = (ed.getWidth() - 3 * gap) / 4;
        startLabel = labels.removeFromLeft (w).withTrimmedLeft (2); labels.removeFromLeft (gap);
        endLabel = labels.removeFromLeft (w + gap + w).withTrimmedLeft (2);
        startField.setBounds (ed.removeFromLeft (w)); ed.removeFromLeft (gap);
        endField.setBounds (ed.removeFromLeft (w)); ed.removeFromLeft (gap);
        titleButton.setBounds (ed.removeFromLeft (w)); ed.removeFromLeft (gap);
        deleteButton.setBounds (ed);
    }
    list.setBounds (r);
    // the strip's height follows the selection (the editing row): keep the
    // selected row in sight in the list's new height
    if (const int row = rowOf (selected); row >= 0)
        list.scrollToEnsureRowIsOnscreen (row);
}
} // namespace scm
