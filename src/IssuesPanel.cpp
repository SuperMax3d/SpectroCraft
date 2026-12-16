// SpectroCraft - the Issues panel (issue #258); see include/IssuesPanel.h
#include "IssuesPanel.h"
#include "LineBreakEditor.h"

namespace
{
const juce::Colour kBg (45, 45, 48), kInk (225, 226, 230), kFaint (150, 154, 162);

juce::Colour severityColour (sc::issues::Severity s)
{
    switch (s)
    {
        case sc::issues::Severity::Low:      return juce::Colour (140, 170, 200);
        case sc::issues::Severity::Medium:   return juce::Colour (235, 200, 70);
        case sc::issues::Severity::High:     return juce::Colour (240, 140, 50);
        case sc::issues::Severity::Critical: return juce::Colour (235, 70, 70);
    }
    return kInk;
}

// The lines of a text (issue #288: one row each), at least one.
juce::StringArray linesOf (const juce::String& t)
{
    juce::StringArray lines;
    lines.addLines (t);
    while (lines.size() > 1 && lines[lines.size() - 1].isEmpty())
        lines.remove (lines.size() - 1);
    if (lines.isEmpty()) lines.add ({});
    return lines;
}
juce::String lineOf (const juce::String& t, int line)
{
    const auto lines = linesOf (t);
    return line >= 0 && line < lines.size() ? lines[line] : juce::String();
}

enum Col { colArrow = 1, colTime = 2, colSeverity = 3, colStatus = 4, colText = 5 };
enum ShowItem { showOpen = 1, showResolved, showSeverityBase = 10 };
} // namespace

class IssuesPanel::Model : public juce::TableListBoxModel
{
public:
    explicit Model (IssuesPanel& p) : panel (p) {}
    int getNumRows() override { return panel.numRows(); }

    void paintRowBackground (juce::Graphics& g, int row, int w, int h, bool selected) override
    {
        if (selected) g.fillAll (juce::Colour (60, 80, 120));
        else if (panel.rowAt (row).commentId >= 0) g.fillAll (juce::Colour (38, 38, 41));
        // The line under an entry, not between the lines of one (issue #288).
        if (panel.entryRows (row).getEnd() == row + 1)
        {
            g.setColour (juce::Colour (55, 55, 60));
            g.drawHorizontalLine (h - 1, 0.0f, (float) w);
        }
    }

    void paintCell (juce::Graphics& g, int row, int col, int w, int h, bool) override
    {
        auto* list = panel.list();
        if (list == nullptr) return;
        const auto r = panel.rowAt (row);
        const auto* is = list->find (r.issueId);
        if (is == nullptr) return;
        const bool resolved = is->status == sc::issues::Status::Resolved;
        g.setFont (juce::FontOptions (12.5f));
        auto ink = resolved ? kFaint : kInk;
        if (r.commentId >= 0)
        {
            const sc::issues::Comment* c = nullptr;
            for (const auto& cc : is->discussion) if (cc.id == r.commentId) c = &cc;
            if (c == nullptr) return;
            g.setColour (kFaint);
            if (col == colTime && r.line == 0)
                g.drawText (sc::issues::timeText (c->time), 4, 0, w - 6, h, juce::Justification::centredLeft, true);
            if (col == colText)
            {
                // The arrow on the first line, the next ones under its text.
                g.setColour (ink.withAlpha (0.9f));
                const juce::String arrow (juce::CharPointer_UTF8 ("\xe2\x86\xb3 "));
                const int indent = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), arrow);
                if (r.line == 0)
                    g.drawText (arrow + lineOf (c->text, 0), 4, 0, w - 6, h, juce::Justification::centredLeft, true);
                else
                    g.drawText (lineOf (c->text, r.line), 4 + indent, 0, w - 6 - indent, h,
                                juce::Justification::centredLeft, true);
            }
            return;
        }
        if (r.line > 0)   // a description's next line (issue #288)
        {
            if (col == colText)
            {
                g.setColour (ink);
                g.drawText (textOnLine (*is, r.line), 4, 0, w - 6, h, juce::Justification::centredLeft, true);
            }
            return;
        }
        switch (col)
        {
            case colArrow:
            {
                if (is->discussion.empty()) break;
                juce::Path p;
                const float cx = w * 0.5f, cy = h * 0.5f;
                if (panel.isExpanded (is->id)) p.addTriangle (cx - 4, cy - 2, cx + 4, cy - 2, cx, cy + 3);
                else                           p.addTriangle (cx - 2, cy - 4, cx - 2, cy + 4, cx + 3, cy);
                g.setColour (kInk);
                g.fillPath (p);
                break;
            }
            case colTime:
                g.setColour (ink);
                g.drawText (sc::issues::timeText (is->time), 4, 0, w - 6, h, juce::Justification::centredLeft, true);
                break;
            case colSeverity:
                g.setColour (severityColour (is->severity).withAlpha (resolved ? 0.5f : 1.0f));
                g.fillEllipse (4.0f, h * 0.5f - 4.0f, 8.0f, 8.0f);
                g.setColour (ink);
                g.drawText (sc::issues::severityName (is->severity), 16, 0, w - 18, h, juce::Justification::centredLeft, true);
                break;
            case colStatus:
                g.setColour (resolved ? juce::Colour (110, 190, 120) : ink);
                g.drawText (sc::issues::statusName (is->status), 4, 0, w - 6, h, juce::Justification::centredLeft, true);
                break;
            case colText:
                g.setColour (ink);
                g.drawText (textOnLine (*is, 0), 4, 0, w - 6, h, juce::Justification::centredLeft, true);
                break;
            default: break;
        }
    }

    void cellClicked (int row, int col, const juce::MouseEvent& e) override
    {
        panel.cellEdit_.cellClicked (row, col, e);
        const auto r = panel.rowAt (row);
        if (col == colArrow && r.commentId < 0 && r.line == 0 && ! e.mods.isPopupMenu())
            panel.setExpanded (r.issueId, ! panel.isExpanded (r.issueId));
    }
    void cellDoubleClicked (int, int, const juce::MouseEvent&) override { panel.cellEdit_.cellDoubleClicked(); }
    void selectedRowsChanged (int) override
    {
        panel.cellEdit_.selectionChanged();
        panel.selectionChanged();
    }
    void deleteKeyPressed (int) override { panel.deleteSelected(); }
    juce::String getCellTooltip (int row, int col) override
    {
        auto* list = panel.list();
        const auto r = panel.rowAt (row);
        const auto* is = list != nullptr ? list->find (r.issueId) : nullptr;
        if (is == nullptr) return {};
        if (r.commentId >= 0)
        {
            for (const auto& c : is->discussion)
                if (c.id == r.commentId) return c.text;
            return {};
        }
        if (col == colArrow) return is->discussion.empty() ? juce::String() : "Show or hide the discussion";
        juce::String place = is->isPoint() ? "at " + juce::String (is->start, 3) + " s"
                                           : juce::String (is->start, 3) + " - " + juce::String (is->end, 3) + " s";
        if (is->hasSpectral()) place << ", " << juce::String (is->lowHz, 0) << " - " << juce::String (is->highHz, 0) << " Hz";
        return is->description + "\n(" + place + ")";
    }

private:
    IssuesPanel& panel;

    /** A line of an issue's description; how many comments it has (while
        they are folded away) at the end of its last line. */
    juce::String textOnLine (const sc::issues::Issue& is, int line) const
    {
        const auto lines = linesOf (is.description);
        juce::String t = line < lines.size() ? lines[line] : juce::String();
        if (line == lines.size() - 1 && ! is.discussion.empty() && ! panel.isExpanded (is.id))
            t << "  (" << (int) is.discussion.size() << (is.discussion.size() == 1 ? " comment)" : " comments)");
        return t;
    }
};

IssuesPanel::IssuesPanel (Application& a)
    : app (a), model_ (std::make_unique<Model> (*this)), table_ ({}, model_.get())
{
    setComponentID ("issues-panel");
    auto& header = table_.getHeader();
    const int flags = juce::TableHeaderComponent::notSortable;
    // Issue #277: Description first, then Status, Severity and Time; the
    // description takes the room the others leave.
    header.addColumn ({}, colArrow, 20, 20, 20, juce::TableHeaderComponent::notResizableOrSortable);
    header.addColumn ("Description", colText, 200, 60, -1, flags);
    header.addColumn ("Status", colStatus, 66, 40, -1, flags);
    header.addColumn ("Severity", colSeverity, 76, 40, -1, flags);
    header.addColumn ("Time", colTime, 128, 60, -1, flags);
    columns_.setFillColumn (colText);
    columns_.begin (app.recentStore != nullptr ? app.recentStore->getValue ("issues_column_widths") : juce::String());
    columns_.onUserResize = [this]
    {
        if (app.recentStore != nullptr) app.recentStore->setValue ("issues_column_widths", columns_.toString());
    };
    table_.setMultipleSelectionEnabled (true);
    table_.setColour (juce::ListBox::backgroundColourId, juce::Colour (32, 32, 35));
    table_.setRowHeight (22);
    table_.addMouseListener (this, true);
    table_.setTooltip ("A click selects the issue's place and brings it into view. F2 edits the description (or the "
                       "comment); a slow second click edits a time, a description or a comment; Shift+Enter adds a "
                       "line. DEL deletes the selected issues; right-click for Resolve / Reopen, Severity, Delete.");
    addAndMakeVisible (table_);

    // In-place edits (issue #94's editor): the time stamps, the description
    // and the comments.
    cellEdit_.canEdit = [this] (int row, int col) { return list() != nullptr && row >= 0 && row < numRows() && (col == colTime || col == colText); };
    // Issue #288: an issue or a comment on several rows is selected and
    // edited as one.
    table_.rowGroupOf = [this] (int row) { return entryRows (row); };
    cellEdit_.rowSpanOf = [this] (int row) { return entryRows (row); };
    cellEdit_.allowsLineBreaks = [] (int, int col) { return col == colText; };
    // F2 edits the description (a comment's row: its text), not the time
    // stamp (issue #277), wherever the column is.
    cellEdit_.preferredColumn = [] (int) { return (int) colText; };
    cellEdit_.textFor = [this] (int row, int col) -> juce::String
    {
        auto* l = list();
        const auto r = rowAt (row);
        auto* is = l != nullptr ? l->find (r.issueId) : nullptr;
        if (is == nullptr) return {};
        if (r.commentId >= 0)
            if (auto* c = l->findComment (r.issueId, r.commentId))
                return col == colTime ? sc::issues::timeText (c->time) : c->text;
        if (r.commentId >= 0) return {};
        return col == colTime ? sc::issues::timeText (is->time) : is->description;
    };
    cellEdit_.onCommit = [this] (int row, int col, const juce::String& text)
    {
        auto* l = list();
        const auto r = rowAt (row);
        auto* is = l != nullptr ? l->find (r.issueId) : nullptr;
        if (is == nullptr) return false;
        juce::int64 ms = 0;
        if (col == colTime && ! sc::issues::parseTimeText (text, ms)) return false;   // not a date: the old one stays
        if (col == colText && text.trim().isEmpty()) return false;   // a text is needed (Delete removes)
        if (r.commentId >= 0)
        {
            auto* c = l->findComment (r.issueId, r.commentId);
            if (c == nullptr) return false;
            if (col == colTime) c->time = ms; else c->text = text.trim();
        }
        else if (col == colTime) is->time = ms;
        else is->description = text.trim();
        changed();
        return true;
    };

    sortLabel_.setText ("Sort:", juce::dontSendNotification);
    sortLabel_.setColour (juce::Label::textColourId, kInk);
    addAndMakeVisible (sortLabel_);
    sortBox_.addItem ("Newest First", 1);
    sortBox_.addItem ("Oldest First", 2);
    sortBox_.setTooltip ("Sort the issues by their time stamp");
    sortBox_.onChange = [this]
    {
        auto f = filter_;
        f.newestFirst = sortBox_.getSelectedId() != 2;
        setFilter (f);
    };
    addAndMakeVisible (sortBox_);
    showBtn_.setTooltip ("Show or hide the open / resolved issues and each severity");
    showBtn_.onClick = [this]
    {
        juce::Component::SafePointer<IssuesPanel> safe (this);
        buildShowMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&showBtn_),
                                       [safe] (int id) { if (safe != nullptr && id > 0) safe->runShowMenuItem (id); });
    };
    addAndMakeVisible (showBtn_);

    commentField_.setMultiLine (false);
    commentField_.setTextToShowWhenEmpty ("A comment for the selected issue", juce::Colours::grey);
    commentField_.setTooltip ("Add a comment to the selected issue's discussion (Enter or Add Comment); it is stamped with the time");
    commentField_.onReturnKey = [this] { addComment ({}); };
    commentField_.onTextChange = [this] { updateButtons(); };
    addAndMakeVisible (commentField_);
    addBtn_.setTooltip ("Add the comment to the selected issue's discussion");
    addBtn_.onClick = [this] { addComment ({}); };
    addAndMakeVisible (addBtn_);

    // The sort and the filters, from the settings.
    if (app.recentStore != nullptr)
    {
        const auto v = juce::JSON::parse (app.recentStore->getValue ("issues_filter"));
        if (v.isObject())
        {
            filter_.newestFirst = (bool) v.getProperty ("newestFirst", true);
            filter_.showOpen = (bool) v.getProperty ("open", true);
            filter_.showResolved = (bool) v.getProperty ("resolved", true);
            for (int k = 0; k < 4; ++k)
                filter_.severities[k] = (bool) v.getProperty (juce::Identifier (sc::issues::severityNames()[k]), true);
        }
    }
    sortBox_.setSelectedId (filter_.newestFirst ? 1 : 2, juce::dontSendNotification);
    refresh();
}

IssuesPanel::~IssuesPanel()
{
    table_.removeMouseListener (this);
}

sc::issues::IssueList* IssuesPanel::list()
{
    auto* d = app.doc();
    return d != nullptr ? &d->issues : nullptr;
}

void IssuesPanel::rebuildRows()
{
    rows_.clear();
    auto* l = list();
    rowsDoc_ = app.doc();
    if (l == nullptr) return;
    for (int i : sc::issues::shownOrder (*l, filter_))
    {
        const auto& is = l->items[(size_t) i];
        // Issue #288: one row per line of the description, of each comment.
        for (int k = 0, n = linesOf (is.description).size(); k < n; ++k)
            rows_.push_back ({ is.id, -1, k });
        if (isExpanded (is.id))
            for (const auto& c : is.discussion)
                for (int k = 0, n = linesOf (c.text).size(); k < n; ++k)
                    rows_.push_back ({ is.id, c.id, k });
    }
}

juce::Range<int> IssuesPanel::entryRows (int row) const
{
    if (row < 0 || row >= numRows()) return { row, row + 1 };
    const int start = row - rows_[(size_t) row].line;
    int end = row + 1;
    while (end < numRows() && rows_[(size_t) end].line > 0) ++end;
    return { std::max (0, start), end };
}

void IssuesPanel::refresh()
{
    // The selected issues stay selected across the rebuild (by id).
    const bool sameDoc = rowsDoc_ == app.doc();
    std::vector<Row> before;
    if (sameDoc)
    {
        const auto sel = table_.getSelectedRows();
        for (int k = 0; k < sel.size(); ++k) before.push_back (rowAt (sel[k]));
    }
    else
        expanded_.clear();
    rebuildRows();
    table_.updateContent();
    juce::SparseSet<int> keep;
    for (int r = 0; r < numRows(); ++r)
        for (const auto& b : before)
            if (b.issueId == rows_[(size_t) r].issueId && b.commentId == rows_[(size_t) r].commentId)
                keep.addRange ({ r, r + 1 });
    table_.setSelectedRows (keep, juce::dontSendNotification);
    table_.repaint();
    updateButtons();
}

int IssuesPanel::rowOfIssue (int issueId) const
{
    for (int r = 0; r < numRows(); ++r)
        if (rows_[(size_t) r].issueId == issueId && rows_[(size_t) r].commentId < 0 && rows_[(size_t) r].line == 0) return r;
    return -1;
}

void IssuesPanel::setFilter (const sc::issues::Filter& f)
{
    filter_ = f;
    sortBox_.setSelectedId (filter_.newestFirst ? 1 : 2, juce::dontSendNotification);
    saveFilter();
    refresh();
}

void IssuesPanel::saveFilter()
{
    if (app.recentStore == nullptr) return;
    auto* o = new juce::DynamicObject();
    o->setProperty ("newestFirst", filter_.newestFirst);
    o->setProperty ("open", filter_.showOpen);
    o->setProperty ("resolved", filter_.showResolved);
    for (int k = 0; k < 4; ++k)
        o->setProperty (juce::Identifier (sc::issues::severityNames()[k]), filter_.severities[k]);
    app.recentStore->setValue ("issues_filter", juce::JSON::toString (juce::var (o), true));
}

juce::PopupMenu IssuesPanel::buildShowMenu() const
{
    juce::PopupMenu m;
    m.addItem (showOpen, "Open", true, filter_.showOpen);
    m.addItem (showResolved, "Resolved", true, filter_.showResolved);
    m.addSeparator();
    for (int k = 0; k < 4; ++k)
        m.addItem (showSeverityBase + k, sc::issues::severityNames()[k], true, filter_.severities[k]);
    return m;
}

void IssuesPanel::runShowMenuItem (int id)
{
    auto f = filter_;
    if (id == showOpen) f.showOpen = ! f.showOpen;
    else if (id == showResolved) f.showResolved = ! f.showResolved;
    else if (id >= showSeverityBase && id < showSeverityBase + 4) f.severities[id - showSeverityBase] = ! f.severities[id - showSeverityBase];
    else return;
    setFilter (f);
}

bool IssuesPanel::isExpanded (int issueId) const
{
    return std::find (expanded_.begin(), expanded_.end(), issueId) != expanded_.end();
}

void IssuesPanel::setExpanded (int issueId, bool expanded)
{
    if (expanded == isExpanded (issueId)) return;
    if (expanded) expanded_.push_back (issueId);
    else expanded_.erase (std::remove (expanded_.begin(), expanded_.end(), issueId), expanded_.end());
    refresh();
}

void IssuesPanel::setAllExpanded (bool expanded)
{
    expanded_.clear();
    if (expanded)
        if (auto* l = list())
            for (const auto& i : l->items) expanded_.push_back (i.id);
    refresh();
}

std::vector<int> IssuesPanel::selectedIssueIds() const
{
    std::vector<int> ids;
    const auto sel = table_.getSelectedRows();
    for (int k = 0; k < sel.size(); ++k)
    {
        const int id = rowAt (sel[k]).issueId;
        if (id > 0 && std::find (ids.begin(), ids.end(), id) == ids.end()) ids.push_back (id);
    }
    return ids;
}

void IssuesPanel::selectIssue (int issueId)
{
    const int r = rowOfIssue (issueId);
    if (r < 0) return;
    table_.selectRow (r);   // -> selectionChanged
}

void IssuesPanel::selectionChanged()
{
    // One issue selected: its place in the views ("the focus around the selection").
    const auto ids = selectedIssueIds();
    if (ids.size() == 1)
        app.focusIssue (ids.front());
    updateButtons();
}

void IssuesPanel::changed()
{
    app.issuesChanged();   // the document's metadata is dirty; onIssuesChanged refreshes this panel
    if (! app.onIssuesChanged) refresh();
}

void IssuesPanel::deleteSelected()
{
    auto* l = list();
    if (l == nullptr) return;
    const auto sel = table_.getSelectedRows();
    std::vector<int> issues;
    std::vector<Row> comments;
    for (int k = 0; k < sel.size(); ++k)
    {
        // An entry once, whichever of its lines (issue #288).
        const auto r = rowAt (sel[k]);
        if (r.commentId < 0)
        {
            if (std::find (issues.begin(), issues.end(), r.issueId) == issues.end()) issues.push_back (r.issueId);
        }
        else if (std::none_of (comments.begin(), comments.end(), [&r] (const Row& c)
                               { return c.issueId == r.issueId && c.commentId == r.commentId; }))
            comments.push_back (r);
    }
    if (issues.empty() && comments.empty()) return;
    if (! issues.empty()) l->remove (issues);   // a selected issue takes its comments with it
    else
        for (const auto& c : comments) l->removeComment (c.issueId, c.commentId);
    table_.deselectAllRows();
    changed();
}

void IssuesPanel::setStatusOfSelected (sc::issues::Status s)
{
    auto* l = list();
    if (l == nullptr) return;
    for (int id : selectedIssueIds())
        if (auto* i = l->find (id)) i->status = s;
    changed();
}

void IssuesPanel::setSeverityOfSelected (sc::issues::Severity s)
{
    auto* l = list();
    if (l == nullptr) return;
    for (int id : selectedIssueIds())
        if (auto* i = l->find (id)) i->severity = s;
    changed();
}

bool IssuesPanel::addComment (const juce::String& textIn)
{
    auto* l = list();
    const auto ids = selectedIssueIds();
    const auto text = (textIn.isNotEmpty() ? textIn : commentField_.getText()).trim();
    if (l == nullptr || ids.size() != 1 || text.isEmpty()) return false;
    l->addComment (ids.front(), text, juce::Time::currentTimeMillis());
    if (textIn.isEmpty()) commentField_.clear();
    setExpanded (ids.front(), true);   // the new comment shows
    changed();
    return true;
}

juce::PopupMenu IssuesPanel::buildContextMenu (int row)
{
    juce::PopupMenu m;
    const auto r = rowAt (row);
    const auto ids = selectedIssueIds();
    const bool any = ! ids.empty();
    m.addItem (ctxResolve, "Resolve", any);
    m.addItem (ctxReopen, "Reopen", any);
    juce::PopupMenu sev;
    for (int k = 0; k < 4; ++k) sev.addItem (ctxSeverityBase + k, sc::issues::severityNames()[k], any);
    m.addSubMenu ("Severity", sev, any);
    m.addSeparator();
    if (r.commentId >= 0)
    {
        m.addItem (ctxEditComment, "Edit Comment", true);
        m.addItem (ctxDeleteComment, "Delete Comment", true);
    }
    m.addItem (ctxDelete, ids.size() > 1 ? "Delete Issues\tDel" : "Delete Issue\tDel", any);
    m.addSeparator();
    if (r.issueId > 0 && r.commentId < 0)
        m.addItem (isExpanded (r.issueId) ? ctxCollapse : ctxExpand, isExpanded (r.issueId) ? "Collapse" : "Expand", true);
    m.addItem (ctxExpandAll, "Expand All", list() != nullptr && ! list()->empty());
    m.addItem (ctxCollapseAll, "Collapse All", ! expanded_.empty());
    return m;
}

void IssuesPanel::runContextMenuItem (int id, int row)
{
    const auto r = rowAt (row);
    switch (id)
    {
        case ctxResolve:  setStatusOfSelected (sc::issues::Status::Resolved); break;
        case ctxReopen:   setStatusOfSelected (sc::issues::Status::Open); break;
        case ctxDelete:   deleteSelected(); break;
        case ctxDeleteComment:
            if (auto* l = list(); l != nullptr && l->removeComment (r.issueId, r.commentId)) changed();
            break;
        case ctxEditComment: cellEdit_.beginEdit (row, colText); break;
        case ctxExpand:   setExpanded (r.issueId, true); break;
        case ctxCollapse: setExpanded (r.issueId, false); break;
        case ctxExpandAll:   setAllExpanded (true); break;
        case ctxCollapseAll: setAllExpanded (false); break;
        default:
            if (id >= ctxSeverityBase && id < ctxSeverityBase + 4)
                setSeverityOfSelected ((sc::issues::Severity) (id - ctxSeverityBase));
            break;
    }
}

void IssuesPanel::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() || sc::ui::isOnTableHeader (table_, e.eventComponent)) return;
    const auto p = e.getEventRelativeTo (&table_).getPosition();
    const int row = table_.getRowContainingPosition (p.x, p.y);
    // A right-click outside the selection selects that row alone.
    if (row >= 0 && ! table_.isRowSelected (row)) table_.selectRow (row);
    juce::Component::SafePointer<IssuesPanel> safe (this);
    buildContextMenu (row).showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ e.getScreenX(), e.getScreenY(), 1, 1 }),
                                          [safe, row] (int id) { if (safe != nullptr && id > 0) safe->runContextMenuItem (id, row); });
}

void IssuesPanel::updateButtons()
{
    const bool one = selectedIssueIds().size() == 1;
    commentField_.setEnabled (one);
    addBtn_.setEnabled (one && commentField_.getText().trim().isNotEmpty());
}

void IssuesPanel::resized()
{
    auto b = getLocalBounds().reduced (4);
    auto top = b.removeFromTop (26);
    sortLabel_.setBounds (top.removeFromLeft (40));
    sortBox_.setBounds (top.removeFromLeft (std::min (130, top.getWidth())).reduced (0, 1));
    top.removeFromLeft (8);
    showBtn_.setBounds (top.removeFromLeft (std::min (64, top.getWidth())).reduced (0, 1));
    b.removeFromTop (4);
    auto bottom = b.removeFromBottom (26);
    b.removeFromBottom (6);
    const int addW = std::min (110, bottom.getWidth() / 2);
    addBtn_.setBounds (bottom.removeFromRight (addW));
    bottom.removeFromRight (6);
    commentField_.setBounds (bottom);
    table_.setBounds (b);
    columns_.layout();
}

void IssuesPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    if (numRows() == 0)
    {
        g.setColour (kFaint);
        g.setFont (juce::FontOptions (12.5f));
        g.drawFittedText (app.doc() == nullptr ? "No file open."
                                               : "No issue. Right-click the waveform or the spectrogram > Create Issue, "
                                                 "or Ctrl+F8.",
                          table_.getBounds().reduced (12, 30), juce::Justification::centredTop, 3);
    }
}

void IssuesPanel::revealIssue (int issueId)
{
    const int r = rowOfIssue (issueId);
    if (r < 0) return;   // filtered out (Show)
    juce::SparseSet<int> one;
    one.addRange (entryRows (r));   // every line of it (issue #288)
    table_.setSelectedRows (one, juce::dontSendNotification);
    table_.scrollToEnsureRowIsOnscreen (r);
    updateButtons();
}

// ------------------------------------------------------------ Create Issue ---

IssueCreateView::IssueCreateView (const juce::String& placeText)
{
    setComponentID ("issue-create");
    place_.setText (placeText, juce::dontSendNotification);
    place_.setColour (juce::Label::textColourId, kFaint);
    addAndMakeVisible (place_);
    descLabel_.setText ("Description", juce::dontSendNotification);
    descLabel_.setColour (juce::Label::textColourId, kInk);
    addAndMakeVisible (descLabel_);
    description_.setTextToShowWhenEmpty ("What is the issue?", juce::Colours::grey);
    description_.setTooltip ("Enter submits; Shift+Enter starts a new line");
    description_.onReturnKey = [this] { submit(); };
    description_.onEscapeKey = [this] { cancel(); };
    description_.onTextChange = [this] { submitBtn_.setEnabled (description_.getText().trim().isNotEmpty()); };
    addAndMakeVisible (description_);
    sevLabel_.setText ("Severity", juce::dontSendNotification);
    sevLabel_.setColour (juce::Label::textColourId, kInk);
    addAndMakeVisible (sevLabel_);
    for (int k = 0; k < 4; ++k) severity_.addItem (sc::issues::severityNames()[k], k + 1);
    severity_.setSelectedId ((int) sc::issues::Severity::Medium + 1, juce::dontSendNotification);
    addAndMakeVisible (severity_);
    submitBtn_.setEnabled (false);
    submitBtn_.onClick = [this] { submit(); };
    cancelBtn_.onClick = [this] { cancel(); };
    addAndMakeVisible (submitBtn_);
    addAndMakeVisible (cancelBtn_);
    setSize (420, 196);
}

void IssueCreateView::submit()
{
    const auto text = description_.getText().trim();
    if (done_ || text.isEmpty()) return;
    done_ = true;
    const auto sev = (sc::issues::Severity) juce::jlimit (0, 3, severity_.getSelectedId() - 1);
    auto cb = onSubmit;
    close();
    if (cb) cb (text, sev);
}

void IssueCreateView::cancel()
{
    if (done_) return;
    done_ = true;
    close();
}

void IssueCreateView::close()
{
    if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
    {
        juce::Component::SafePointer<juce::DialogWindow> safe (w);
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->exitModalState (0); });
    }
}

namespace
{
/** The popup's window: Esc and the close button cancel. */
class IssueCreateWindow : public juce::DialogWindow
{
public:
    explicit IssueCreateWindow (IssueCreateView* view)
        : juce::DialogWindow ("Create Issue", kBg, true, true)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (view, true);
        setResizable (false, false);
        centreWithSize (getWidth(), getHeight());
    }
    void closeButtonPressed() override
    {
        if (auto* v = dynamic_cast<IssueCreateView*> (getContentComponent())) v->cancel();
        exitModalState (0);
    }
    bool escapeKeyPressed() override
    {
        closeButtonPressed();
        return true;
    }
};
} // namespace

void IssueCreateView::launch (juce::Component* near, std::unique_ptr<IssueCreateView> view)
{
    auto* field = &view->descriptionField();
    auto* w = new IssueCreateWindow (view.release());
    if (near != nullptr)
        if (auto* top = near->getTopLevelComponent())
        {
            const auto tb = top->getScreenBounds();
            w->setTopLeftPosition (tb.getCentreX() - w->getWidth() / 2, tb.getCentreY() - w->getHeight() / 2);
        }
    w->setVisible (true);
    w->enterModalState (true, nullptr, true);
    field->grabKeyboardFocus();
}

void IssueCreateView::resized()
{
    auto b = getLocalBounds().reduced (12, 10);
    place_.setBounds (b.removeFromTop (20));
    b.removeFromTop (4);
    descLabel_.setBounds (b.removeFromTop (20));
    auto buttons = b.removeFromBottom (28);
    b.removeFromBottom (8);
    auto sev = b.removeFromBottom (26);
    b.removeFromBottom (8);
    description_.setBounds (b);
    sevLabel_.setBounds (sev.removeFromLeft (70));
    severity_.setBounds (sev.removeFromLeft (130));
    cancelBtn_.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    submitBtn_.setBounds (buttons.removeFromRight (90));
}

void IssueCreateView::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
}
