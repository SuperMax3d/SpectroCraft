#pragma once
// SpectroCraft - the Report panel (issue #311; Window > Report, dock panel
// "report", closed by default, floats the first time).
//
// A word processor on pages: the active file's reports (any number, one
// shown at a time), typed and formatted in place - styles, fonts, sizes,
// colours, bold / italic / underline / strike, alignment, lists, links to a
// place of the file - with Insert (pictures, references to a view of the
// file, tables, page breaks, the contents, the list of figures, the title
// block), its own undo, zoom, Save as HTML / PDF and Print. A picture
// dropped on the pages goes in where it is dropped; a double-click on a
// reference shows its view again, a double-click on a link its place.
//
// Report > Properties... (Max's review of PR #312): the title page, the
// contents and the lists of figures and tables, where the captions go and
// whether they show. Insert > Field puts a report property in the text;
// Custom Colour... any colour.
//
// The header and the footer (three zones each: left, centre, right) are
// edited on the page (Max's second review): a click on their text, a
// double-click in their band or Insert > Header / Footer puts the caret in a
// zone; the toolbar formats it, an alignment button moves its text to that
// zone, Insert > Picture puts a picture (a logo) in the text, Insert > Field
// the page number. Esc or a click in the body goes back to the body.
//
// The model is include/Report.h (kept in FileDoc::reports), the pages
// include/ReportLayout.h, the PDF include/ReportPdf.h. MainWindow captures
// and restores the views (onCapture / onOpenReference / onFollowLink).
#include <JuceHeader.h>
#include "ReportLayout.h"
#include <map>
#include <optional>

class Application;
class FileDoc;

class ReportPanel : public juce::Component,
                    private juce::Timer
{
public:
    explicit ReportPanel (Application& app);
    ~ReportPanel() override;

    /** Re-reads the active document's reports (another file, an edit by AI
        control, an undo that moved their places). */
    void refresh();

    std::function<void()> onCloseRequested;
    /** Captures a view of the active file as a reference picture (set by
        MainWindow): false and a message when it cannot. */
    std::function<bool (sc::report::RefKind kind, sc::report::Block& out, juce::String& error)> onCapture;
    /** Captures again with the reference's own settings (Update Picture). */
    std::function<bool (const sc::report::Reference& ref, sc::report::Block& out, juce::String& error)> onRecapture;
    /** Shows the view a reference captured (a double-click on it). */
    std::function<void (const sc::report::Reference& ref)> onOpenReference;
    /** Goes to a link's place of the file (a double-click on a link). */
    std::function<void (const sc::report::LinkTarget& target)> onFollowLink;
    /** The current time selection as a link target (Insert > Link to Selection). */
    std::function<juce::String()> currentPlaceLink;

    // ---- reports --------------------------------------------------------
    /** The active document's report shown here (nullptr: none). */
    sc::report::Report* report();
    int activeReportId() const;
    void selectReport (int id);
    /** A new report (title, the user's name as author); shown; returns its id. */
    int createReport (const juce::String& title = {});
    /** Deletes a report (no question asked here). */
    void deleteReport (int id);
    void duplicateReport (int id);
    /** Report > Properties...: title, subtitle, author, date, page size, heading
        numbers, font, the title page and the lists, the captions' places, the
        header and the footer (one undo step). */
    void setReportProperties (const sc::report::Properties& p);
    /** The editor Report > Properties... shows in a dialog: OK calls onOk with
        what it holds, Cancel onCancel. Its controls are named (getName) after
        what they edit: "title", "titlePage", "contents", "figureCaptions",
        "showFigureCaptions", "showTableCaptions", "ok"... */
    static std::unique_ptr<juce::Component> createPropertiesEditor (const sc::report::Properties& p,
                                                                    std::function<void (const sc::report::Properties&)> onOk,
                                                                    std::function<void()> onCancel);

    // ---- the caret and the selection -----------------------------------------
    sc::report::Pos caret() const noexcept { return caret_; }
    sc::report::Pos anchor() const noexcept { return anchor_; }
    bool hasSelection() const noexcept { return caret_ != anchor_; }
    int selectedBlock() const noexcept { return selectedBlock_; }
    void setCaret (sc::report::Pos p, bool extendSelection = false);
    void selectBlock (int block);
    void selectAll();
    /** The caret in a zone of the header (kHeaderBlock) or the footer
        (kFooterBlock) as shown on page `page` (-1: the caret's page, else the
        first that shows it). False when no page shows it. */
    bool editHeaderFooter (int block, int zone = 1, int page = -1);
    /** The caret back in the body (where it was before the header or footer). */
    void leaveHeaderFooter();
    /** kHeaderBlock / kFooterBlock while the caret is in one of its zones, else 0. */
    int editingHeaderFooter() const noexcept;
    /** Types text at the caret (replacing the selection). */
    void typeText (const juce::String& text);
    /** A key as the pages get it (arrows, Enter, Backspace, shortcuts...). */
    bool handleKey (const juce::KeyPress& key);
    /** A click on page `page` at a point of the page (page pixels). */
    void clickAt (int page, juce::Point<float> pagePoint, int numClicks = 1, juce::ModifierKeys mods = {});

    // ---- formatting -----------------------------------------------------------
    void toggleBold();
    void toggleItalic();
    void toggleUnderline();
    void toggleStrike();
    void setFontSize (float points);          // 0: the style's
    void setTextColour (juce::Colour c);      // transparent: the style's (a custom one is remembered)
    void setFontFamily (const juce::String& family);   // "": the style's
    void setParagraphStyle (sc::report::Style s);
    void setAlignment (sc::report::Align a);
    void setList (sc::report::List l);        // the same again: no list
    /** The selected text becomes a link (`link` as sc::report::parseLink reads it). */
    void setLink (const juce::String& link);
    /** The format the caret types with (for the toolbar). */
    sc::report::CharFmt currentFormat() const;
    /** The custom colours used last (Custom Colour...), newest first, kept in the settings. */
    juce::Array<juce::Colour> customColours() const;

    // ---- insert ---------------------------------------------------------------
    int insertBlockAtCaret (sc::report::Block b);
    bool insertReference (sc::report::RefKind kind, juce::String* error = nullptr);
    /** In the body a figure; in the header or the footer a picture in the text (a logo). */
    bool insertPictureFile (const juce::File& f, juce::String* error = nullptr);
    /** The pictures inside the selected text (a logo) get this height in points. */
    void setInlinePictureHeight (float points);
    void insertTable (int rows, int cols);
    void insertLinkToSelection();
    /** Insert > Field: a report property (sc::report::fieldKeys()) at the caret. */
    void insertField (const juce::String& key);
    /** Captures a reference again with its own settings (its picture changes). */
    bool updatePicture (int block, juce::String* error = nullptr);
    /** What a double-click on block `block` does to a reference: its view. */
    bool openReference (int block);
    void deleteSelectedBlock();
    /** Tables: rows and columns around the caret's cell. */
    void tableInsertRow (bool below);
    void tableInsertColumn (bool right);
    void tableDeleteRow();
    void tableDeleteColumn();

    // ---- history --------------------------------------------------------------
    void undo();
    void redo();
    bool canUndo() const;
    bool canRedo() const;

    // ---- view, export -----------------------------------------------------------
    float zoom() const noexcept { return zoom_; }
    void setZoom (float z);
    void zoomToFitWidth();
    const sc::report::DocLayout& layout() const noexcept { return layout_; }
    bool exportHtmlTo (const juce::File& f, juce::String* error = nullptr);
    bool exportPdfTo (const juce::File& f, juce::String* error = nullptr);
    void print();
    /** Pictures of the panel's pages as they are on the screen (tests). */
    juce::Image snapshotForTests (int width, int height);
    juce::Component& pagesComponent();

    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    class PageView;
    class ToolButton;
    friend class PageView;

    Application& app;
    std::unique_ptr<PageView> pages_;
    juce::Viewport viewport_;

    // Toolbar
    juce::ComboBox reportBox_, styleBox_, fontBox_, sizeBox_, zoomBox_;
    std::unique_ptr<ToolButton> newBtn_, reportMenuBtn_, insertBtn_, exportBtn_, zoomOutBtn_, zoomInBtn_,
        boldBtn_, italicBtn_, underlineBtn_, strikeBtn_, colourBtn_, alignBtn_[4], bulletBtn_, numberBtn_, linkBtn_, undoBtn_, redoBtn_;
    std::vector<std::pair<juce::Component*, int>> toolOrder_;
    int toolbarH_ = 0;
    juce::TextButton emptyNewBtn_ { "New Report" };

    // State
    int docId_ = -1;
    std::map<int, int> activeByDoc_;          // docId -> report id
    sc::report::Pos caret_, anchor_;
    sc::report::Pos bodyCaret_;              // where the caret was before the header or the footer
    int zonePage_ = -1;                       // the page the header / footer is edited on
    int selectedBlock_ = -1;
    int hoverBlock_ = -1;
    std::optional<sc::report::CharFmt> pendingFmt_;   // toggled with no selection
    float zoom_ = 1.0f;
    bool fitWidth_ = true;
    sc::report::DocLayout layout_;
    sc::report::LayoutCache cache_;
    bool caretOn_ = true;
    float preferredX_ = -1.0f;                // up / down keep a column
    bool resizing_ = false;
    int resizeBlock_ = -1;
    bool dragSelecting_ = false;

    struct Snap { sc::report::Report r; sc::report::Pos caret; };
    struct History { std::vector<Snap> undo, redo; juce::uint32 lastTyping = 0; bool typing = false; };
    std::map<std::pair<int, int>, History> history_;

    void timerCallback() override;
    FileDoc* doc() const;
    History* historyFor();
    /** Before an edit: the report as it was goes on the undo stack (typing
        within a second and a half is one step). */
    void checkpoint (bool typing = false);
    /** After an edit: laid out again, shown, the file's metadata dirty. */
    void edited (bool keepPreferredX = false);
    void relayout();
    void syncToolbar();
    void rebuildReportBox();
    void layoutToolbar (int width);
    void ensureCaretVisible();
    juce::Rectangle<int> pageBoundsInView (int page) const;
    juce::Point<float> viewToPage (juce::Point<float> p, int& page) const;
    juce::Point<float> pageToView (int page, juce::Point<float> p) const;

    void moveCaret (sc::report::Pos p, bool extend);
    sc::report::Pos posLeft (sc::report::Pos p, bool word) const;
    sc::report::Pos posRight (sc::report::Pos p, bool word) const;
    sc::report::Pos posVertical (sc::report::Pos p, int lines);
    sc::report::Pos lineEdge (sc::report::Pos p, bool end) const;
    void deleteBackward (bool word);
    void deleteForward (bool word);
    bool eraseSelection();
    void applyFmt (const std::function<void (sc::report::CharFmt&)>& fn);
    void copySelection (bool cut);
    void paste();

    void showInsertMenu();
    void showExportMenu();
    void showReportMenu();
    void showColourMenu();
    void chooseCustomColour();
    void rememberCustomColour (juce::Colour c);
    void showContextMenu (const sc::report::Hit& hit, juce::Point<int> screenPos);
    void editProperties();
    void askTableSize();
    void choosePictureFile();
    void chooseExportFile (bool pdf);
    void showError (const juce::String& message);
    juce::String tooltipAt (int page, juce::Point<float> pagePoint);

    std::unique_ptr<juce::FileChooser> chooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReportPanel)
};
