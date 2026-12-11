// Issue #206: the toolbar's calculator. "Calculator" in the empty field;
// Enter stores the equation in a list (the last 10, newest first, kept after a
// restart under the settings key "calculator_history"), shown by the arrow
// right of the field (or Down); a stored item goes back in the field with its
// answer computed again; Clear List in the field's right-click menu, the
// arrow's and the list's own; the answer's Copy puts one value per line; and
// MATLAB-style ranges ("2:5", "0:0.5:2").
// The calculator is include/MainToolbar.h (sc::toolbar::calc, Calculator).
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile,
// writeWav).

namespace calc206
{
    static juce::String names (const juce::PopupMenu& m)
    {
        juce::StringArray out;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
        {
            const auto& item = it.getItem();
            if (item.isSeparator)
                continue;
            out.add (item.text + (item.isEnabled ? "" : "-"));
        }
        return out.joinIntoString ("|");
    }

    static int idOf (const juce::PopupMenu& m, const juce::String& text)
    {
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
            if (it.getItem().text == text)
                return it.getItem().itemID;
        return 0;
    }
}

static void testCalculatorModel206()
{
    namespace calc = sc::toolbar::calc;
    auto is = [] (const juce::String& in, const juce::String& want)
    {
        const auto r = calc::evaluate (in);
        CHECK (r.text == want, "calc #206: \"" + in + "\" = \"" + want + "\" (got \"" + r.text + "\")");
    };
    // Ranges, as in MATLAB.
    is ("2:5", "2, 3, 4, 5");               // the issue's example: same as 2,3,4,5
    is ("2,3,4,5", "2, 3, 4, 5");
    is ("0:0.5:2", "0, 0.5, 1, 1.5, 2");    // start:step:end
    is ("5:-1:3", "5, 4, 3");               // counting down
    is ("-2:2", "-2, -1, 0, 1, 2");
    is ("1+1:3", "2, 3");                   // + and - bind more tightly than ':'
    is ("2:5+1", "2, 3, 4, 5, 6");
    is ("1:3,10", "1, 2, 3, 10");           // ',' less tightly
    is ("(1:3)*2", "2, 4, 6");              // a range in parentheses is a list
    is ("(1:3)+(10,20,30)", "11, 22, 33");
    is ("2^(0:3)", "1, 2, 4, 8");
    is ("1.5:3", "1.5, 2.5");               // stops before passing the end
    // Completed while typing, as the rest of the calculator.
    is ("2:", "2");
    is (":5", "5");
    is ("2::4", "2, 3, 4");                 // a missing step is 1
    is ("2:0.5:", "2");                     // a missing end is the start
    // Errors.
    is ("5:2", "Error");                    // goes nowhere
    is ("1:0:3", "Error");                  // step 0
    is ("1:2:3:4", "Error");
    is ("(1,2):3", "Error");                // a list is not a bound
    is ("1:100001", "Error");               // more than kMaxRange values
    CHECK (calc::evaluate (":").empty, "calc #206: a lone colon shows nothing yet");
    {
        const auto r = calc::evaluate ("0:0.1:1");
        CHECK (r.ok && r.values.size() == 11 && std::abs (r.values.back() - 1.0) < 1e-12,
               "calc #206: 0:0.1:1 reaches 1 (11 values)");
        const auto big = calc::evaluate ("1:100000");
        CHECK (big.ok && (int) big.values.size() == calc::kMaxRange, "calc #206: kMaxRange values are fine");
    }

    // The clipboard: one value per line.
    CHECK (calc::clipboardText ({ 1.0, 2.5, 3.0 }) == "1\n2.5\n3", "calc #206: Copy gives one value per line");
    CHECK (calc::clipboardText ({ 1.0, 2.0 }, "\r\n") == "1\r\n2", "calc #206: ... with the line end asked");
    CHECK (calc::clipboardText ({ 7.0 }) == "7", "calc #206: one value, no line end");

    // The list: newest first, no copies, 10 at most.
    {
        juce::StringArray l;
        l = calc::remember (l, "1+1", 10);
        l = calc::remember (l, "2:5", 10);
        CHECK (l.joinIntoString ("|") == "2:5|1+1", "calc #206: the newest equation on top");
        l = calc::remember (l, " 1+1 ", 10);
        CHECK (l.joinIntoString ("|") == "1+1|2:5", "calc #206: an equation stored again moves up, no copy");
        l = calc::remember (l, "  ", 10);
        CHECK (l.size() == 2, "calc #206: nothing stored for an empty field");
        for (int i = 0; i < 12; ++i)
            l = calc::remember (l, juce::String (i) + "*2", 10);
        CHECK (l.size() == 10 && l[0] == "11*2" && l[9] == "2*2", "calc #206: 10 at most, the oldest leave");
        juce::StringArray odd { "(1,2,3)+1", "log(\"x\")", "2:5" };
        CHECK (calc::historyFromText (calc::historyToText (odd)) == odd,
               "calc #206: the settings text gives the list back (commas, quotes)");
        CHECK (calc::historyFromText ({}).isEmpty() && calc::historyFromText ("not json").isEmpty()
                   && calc::historyFromText ("{\"a\":1}").isEmpty(),
               "calc #206: a missing or broken setting is an empty list");
    }
}

static void testCalculatorWindow206()
{
    using calc206::idOf;
    using calc206::names;
    using Calc = sc::toolbar::Calculator;
    const juce::File wav = makeTempFile ("calc206.wav");
    writeWav (wav, 1, 8000.0, 800, [] (int, int64_t, double) { return 0.0f; });
    const juce::File store = makeTempFile ("calc206.recent");
    store.deleteFile ();
    {
        Application app (store);
        CHECK (app.openFile (wav), "calc #206: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "calc 206"));
        win->setSize (1600, 800);
        auto* c = win->calculatorComp ();
        if (c == nullptr) { CHECK (false, "calc #206: the calculator exists"); return; }

        CHECK (c->field ().getTextToShowWhenEmpty () == "Calculator", "calc #206: \"Calculator\" in the empty field");
        CHECK (c->history ().isEmpty () && names (c->historyMenu ()) == "No stored equations: Enter stores one-|Clear List-",
               "calc #206: an empty list says how to fill it, Clear List greyed");
        const auto input = c->inputBounds (), drop = c->dropButtonBounds ();
        CHECK (drop.getRight () == input.getRight () && drop.getWidth () == Calc::kDropW
                   && c->field ().getRight () == drop.getX () && c->answerBounds ().getX () == input.getRight (),
               "calc #206: the arrow right of the field, the answer after it");

        // Enter stores the equation, the result stays the expression.
        c->setExpression ("2:5");
        CHECK (c->resultText () == "= 2, 3, 4, 5", "calc #206: 2:5 = 2, 3, 4, 5");
        c->commit ();
        CHECK (c->field ().getText () == "2,3,4,5" && c->history () == juce::StringArray ({ "2:5" }),
               "calc #206: Enter stores 2:5 and keeps the result");
        c->commit ();
        CHECK (c->history ().size () == 1, "calc #206: Enter again on the result stores nothing more");
        c->setExpression ("1/0");
        c->commit ();
        CHECK (c->history ().size () == 1, "calc #206: an error is not stored");
        c->setExpression ("(1,2,3)+1");
        c->commit ();
        CHECK (c->history () == juce::StringArray ({ "(1,2,3)+1", "2:5" }), "calc #206: newest first");
        CHECK (names (c->historyMenu ()) == "(1,2,3)+1   = 2, 3, 4|2:5   = 2, 3, 4, 5|Clear List",
               "calc #206: the list shows each equation with its answer");
        CHECK (sc::toolbar::calc::historyFromText (app.recentStore->getValue ("calculator_history")) == c->history (),
               "calc #206: the list is in the settings at once");

        // A stored item goes back in the field, its answer computed again.
        c->setExpression ("7");
        c->runMenuChoice (idOf (c->historyMenu (), "2:5   = 2, 3, 4, 5"));
        CHECK (c->field ().getText () == "2:5" && c->resultText () == "= 2, 3, 4, 5",
               "calc #206: a click on a stored item puts its formula back and computes it");

        // Copy: one value per line.
       #if JUCE_WINDOWS
        const juce::String nl ("\r\n");
       #else
        const juce::String nl ("\n");
       #endif
        CHECK (c->answerClipboardText () == "2" + nl + "3" + nl + "4" + nl + "5",
               "calc #206: Copy gives one value per line");
        c->setExpression ("1/0");
        CHECK (c->answerClipboardText ().isEmpty (), "calc #206: nothing to copy from an error");

        // 10 at most.
        for (int i = 1; i <= 12; ++i)
        {
            c->setExpression (juce::String (i) + "+0.5");
            c->commit ();
        }
        CHECK (c->history ().size () == Calc::kMaxHistory && c->history ()[0] == "12+0.5",
               "calc #206: the last 10 equations");

        // The arrow is lit while there is a list.
        auto arrowBrightness = [c]
        {
            const auto img = c->createComponentSnapshot (c->getLocalBounds (), true, 1.0f);
            const auto p = c->dropButtonBounds ().getCentre ();
            return img.getPixelAt (p.x, p.y).getBrightness ();
        };
        const float lit = arrowBrightness ();

        // Clear List from the field's right-click menu.
        juce::PopupMenu fieldMenu;
        auto* field = dynamic_cast<Calc::Field*> (&c->field ());
        if (field == nullptr) { CHECK (false, "calc #206: the field is the calculator's own"); return; }
        field->addPopupMenuItems (fieldMenu, nullptr);
        CHECK (idOf (fieldMenu, "Clear List") == Calc::Field::kClearListId && idOf (fieldMenu, "Paste") != 0,
               "calc #206: the field's right-click menu has Clear List after the editing items");
        field->performPopupMenuAction (Calc::Field::kClearListId);
        CHECK (c->history ().isEmpty () && app.recentStore->getValue ("calculator_history") == "[]",
               "calc #206: Clear List empties the list and the setting");
        CHECK (lit > arrowBrightness () + 0.2f, "calc #206: the arrow is greyed with an empty list");

        // The list's own Clear List.
        c->setExpression ("3*3");
        c->commit ();
        c->runMenuChoice (idOf (c->historyMenu (), "Clear List"));
        CHECK (c->history ().isEmpty (), "calc #206: the list's Clear List");

        c->setExpression ("2:0.5:3");
        c->commit ();
        c->setExpression ("10-1");
        c->commit ();
        win.reset ();
    }
    // Kept after a restart.
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "calc 206 again"));
        auto* c = win->calculatorComp ();
        CHECK (c != nullptr && c->history () == juce::StringArray ({ "10-1", "2:0.5:3" }),
               "calc #206: the list is kept after a restart, newest first");
        win.reset ();
    }
    store.deleteFile ();
    wav.deleteFile ();
}
