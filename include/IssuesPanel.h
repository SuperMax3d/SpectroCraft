#pragma once
// SpectroCraft - the Issues panel (issue #258; Window > Issues, dock panel
// "issues": closed for a new user, in the top-left group the first time).
//
// The active file's issues (include/IssueTracker.h): one row per issue (an
// arrow, its description, status, severity and time stamp, issue #277's
// order; the description stretches), and, when its arrow is unfolded, one row
// per comment of its discussion (text and time stamp). Top: Sort (Newest
// First / Oldest First) and a Show menu (Open, Resolved, the four
// severities), kept in the settings. Bottom: a field and Add Comment, for the
// selected issue. A click on an issue selects its place and brings it into
// view (Application::focusIssue). F2 edits the description (a comment's row:
// its text); a slow second click edits a time stamp, a description or a
// comment in place; Shift+Enter adds a line (a text on several lines takes one
// row per line, issue #288). DEL deletes the
// selected issues (or comments); right-click: Resolve / Reopen, Severity,
// Delete, Delete Comment, Expand / Collapse.
#include <JuceHeader.h>
#include "Application.h"
#include "CellEditor.h"
#include "ColumnWidths.h"
#include "IssueTracker.h"
#include "LineBreakEditor.h"

class IssuesPanel : public juce::Component
{
public:
    explicit IssuesPanel (Application& app);
    ~IssuesPanel() override;

    /** Re-reads the active document's issues (after any change). */
    void refresh();

    /** A row: an issue's (comment -1) or one of its comments'. Issue #288: a
        description or a comment with several lines takes one row per line
        (`line`, 0 = the first; the status, severity, time and arrow are on
        it), like a marker; the list selects and edits it as a whole. */
    struct Row { int issueId = 0; int commentId = -1; int line = 0; };
    int numRows() const { return (int) rows_.size(); }
    Row rowAt (int r) const { return r >= 0 && r < numRows() ? rows_[(size_t) r] : Row {}; }
    /** The first row of an issue (-1: not shown). */
    int rowOfIssue (int issueId) const;
    /** The rows [start, end) of the issue or comment shown on `row`. */
    juce::Range<int> entryRows (int row) const;

    /** What the list shows: sort and filters (kept in the settings). */
    const sc::issues::Filter& filter() const noexcept { return filter_; }
    void setFilter (const sc::issues::Filter& f);
    juce::PopupMenu buildShowMenu() const;
    void runShowMenuItem (int id);

    void setExpanded (int issueId, bool expanded);
    bool isExpanded (int issueId) const;
    void setAllExpanded (bool expanded);

    /** The issues the selected rows stand for (a comment's row: its issue). */
    std::vector<int> selectedIssueIds() const;
    /** As a click on an issue's row: selects it, and its place in the views. */
    void selectIssue (int issueId);
    void deleteSelected();
    void setStatusOfSelected (sc::issues::Status s);
    void setSeverityOfSelected (sc::issues::Severity s);
    /** Adds the bottom field's text (or `text`) to the one selected issue. */
    bool addComment (const juce::String& text);
    /** After Create Issue: the new issue's row selected and in sight (its
        place is already the selection: the views are left as they are). */
    void revealIssue (int issueId);

    enum MenuItem { ctxResolve = 1, ctxReopen, ctxDelete, ctxDeleteComment, ctxEditComment, ctxExpand, ctxCollapse,
                    ctxExpandAll, ctxCollapseAll, ctxSeverityBase = 20 };
    juce::PopupMenu buildContextMenu (int row);
    void runContextMenuItem (int id, int row);

    juce::TableListBox& listTable() { return table_; }
    sc::ui::TableCellEditor& cellEditor() { return cellEdit_; }
    juce::TextEditor& commentField() { return commentField_; }
    juce::TextButton& addCommentButton() { return addBtn_; }
    juce::ComboBox& sortBox() { return sortBox_; }

    std::function<void()> onCloseRequested;

    void resized() override;
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;

private:
    class Model;
    Application& app;
    std::unique_ptr<Model> model_;
    juce::TableListBox table_;
    sc::ui::TableCellEditor cellEdit_ { table_ };
    sc::ui::FillLastColumn columns_ { table_ };
    juce::Label sortLabel_;
    juce::ComboBox sortBox_;
    juce::TextButton showBtn_ { "Show" };
    juce::TextEditor commentField_;
    juce::TextButton addBtn_ { "Add Comment" };
    sc::issues::Filter filter_;
    std::vector<Row> rows_;
    std::vector<int> expanded_;
    const FileDoc* rowsDoc_ = nullptr;

    sc::issues::IssueList* list();
    void rebuildRows();
    void saveFilter();
    void selectionChanged();
    void updateButtons();
    void changed();   // after an edit: saved, the views and the panel follow

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IssuesPanel)
};

/** Create Issue's short popup (issue #258; Ctrl+F8 or the views' right-click):
    where the issue goes, a field for its description (Shift+Enter: a new
    line; Enter submits), its Severity (Medium by default), Submit and Cancel. */
class IssueCreateView : public juce::Component
{
public:
    explicit IssueCreateView (const juce::String& placeText);

    std::function<void (const juce::String& description, sc::issues::Severity severity)> onSubmit;
    /** Submit (with a description) or Cancel: the window closes. */
    void submit();
    void cancel();

    sc::ui::LineBreakEditor& descriptionField() { return description_; }
    juce::ComboBox& severityBox() { return severity_; }
    juce::TextButton& submitButton() { return submitBtn_; }

    /** Opens the popup as a modal window centred on `near`'s window. */
    static void launch (juce::Component* near, std::unique_ptr<IssueCreateView> view);

    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    juce::Label place_, descLabel_, sevLabel_;
    sc::ui::LineBreakEditor description_;
    juce::ComboBox severity_;
    juce::TextButton submitBtn_ { "Submit" }, cancelBtn_ { "Cancel" };
    bool done_ = false;
    void close();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IssueCreateView)
};
