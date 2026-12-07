// Issue #140: the separator at the left of the workspace names in the menu
// bar row. Dragging it shows more or fewer names (down to the >> chevron
// alone); the count is remembered. Included by tests/UnitTests.cpp; uses its
// helpers (CHECK, mkMouse, makeTempFile...).

namespace ws140
{
    /** Drives the bar's separator as the mouse would, keeping the bar's right
        edge where it is (as MainWindow lays it out) after every change. The
        positions are screen x coordinates. */
    struct GripDrag
    {
        sc::dock::WorkspaceBar& bar;
        int rightEdge;

        void layOut()
        {
            const int w = bar.idealWidth ();
            bar.setBounds (rightEdge - w, 0, w, 24);
        }
        juce::MouseEvent at (int screenX)
        {
            return mkMouse (bar, screenX - bar.getX (), 12, juce::ModifierKeys::leftButtonModifier);
        }
        void drag (int fromX, int toX)
        {
            bar.mouseDown (at (fromX));
            const int steps = 8;
            for (int i = 1; i <= steps; ++i)
                bar.mouseDrag (at (fromX + (toX - fromX) * i / steps));
            bar.mouseUp (at (toX));
        }
    };
}

static void testWorkspaceBarSeparator140()
{
    // The bar on its own, with four names.
    {
        sc::dock::WorkspaceBar bar;
        bar.getItems = []
        {
            return std::vector<std::pair<juce::String, juce::String>> {
                { "a", "Default" }, { "b", "Analysis" }, { "c", "Editing" }, { "d", "Markers" } };
        };
        bar.getActive = [] { return juce::String ("a"); };
        ws140::GripDrag d { bar, 1000 };
        int changes = 0;
        bar.onMaxVisibleChanged = [&] (int) { ++changes; d.layOut (); };
        d.layOut ();

        CHECK (bar.getMaxVisible () == -1 && bar.layoutSlots ().size () == 4, "#140: all four names by default");
        const auto grip = bar.gripBounds ();
        CHECK (grip.getX () == 0 && grip.getWidth () > 0 && grip.getHeight () == bar.getHeight ()
                   && grip.getRight () <= bar.layoutSlots ()[0].r.getX (),
               "#140: the separator sits left of the first name");
        CHECK (bar.widthFor (2) < bar.widthFor (3) && bar.widthFor (-1) == bar.widthFor (4)
                   && bar.widthFor (0) > bar.chevronBounds ().getWidth (),
               "#140: the widths grow with the names shown");

        // Drag right: fewer names, the first ones stay.
        const int gripX = bar.getX () + grip.getCentreX ();
        const int twoNames = bar.widthFor (-1) - bar.widthFor (2);   // what the last two names take
        d.drag (gripX, gripX + twoNames);
        CHECK (bar.getMaxVisible () == 2 && bar.layoutSlots ().size () == 2
                   && bar.layoutSlots ()[0].id == "a" && bar.layoutSlots ()[1].id == "b",
               "#140: dragging right by two names shows the first two: " + juce::String (bar.getMaxVisible ()));
        CHECK (bar.getRight () == 1000 && bar.getWidth () == bar.widthFor (2) && changes > 0,
               "#140: the bar narrows, its right edge stays");

        // All the way right: the chevron alone.
        d.drag (bar.getX () + grip.getCentreX (), 1200);
        CHECK (bar.getMaxVisible () == 0 && bar.layoutSlots ().empty () && ! bar.chevronBounds ().isEmpty ()
                   && bar.chevronBounds ().getX () >= bar.gripBounds ().getRight (),
               "#140: all the way right leaves the chevron alone");

        // Back left by half a name and a pixel: the first name comes back.
        {
            const int x0 = bar.getX () + grip.getCentreX ();
            const int first = bar.widthFor (1) - bar.widthFor (0);
            d.drag (x0, x0 - first / 2 - 1);
            CHECK (bar.getMaxVisible () == 1, "#140: a name comes in once half of it fits: " + juce::String (bar.getMaxVisible ()));
        }

        // All the way left: every name, new ones included (-1).
        d.drag (bar.getX () + grip.getCentreX (), 0);
        CHECK (bar.getMaxVisible () == -1 && bar.layoutSlots ().size () == 4, "#140: all the way left shows them all");

        // Clicking a name still switches; the separator does not.
        juce::String picked;
        bar.onSelect = [&picked] (const juce::String& id) { picked = id; };
        bar.mouseDown (mkMouse (bar, grip.getCentreX (), 12, juce::ModifierKeys::leftButtonModifier));
        bar.mouseUp (mkMouse (bar, grip.getCentreX (), 12, {}));
        CHECK (picked.isEmpty (), "#140: pressing the separator switches nothing");
        const auto second = bar.layoutSlots ()[1].r.getCentre ();
        bar.mouseDown (mkMouse (bar, second.x, second.y, juce::ModifierKeys::leftButtonModifier));
        CHECK (picked == "b", "#140: a name still switches the workspace");
    }

    // In the window: the count is remembered, the row is laid out again, and
    // with the title bar hidden the separator is not the window's caption.
    const juce::File store = makeTempFile ("ws140.recent");
    store.deleteFile ();
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "ws 140"));
        win->setSize (1600, 800);
        auto* bar = win->workspaceBarComp ();
        if (bar == nullptr) { CHECK (false, "#140: the workspace bar"); return; }
        const int right = bar->getRight ();
        const int allW = bar->getWidth ();
        CHECK (bar->getMaxVisible () == -1 && bar->layoutSlots ().size () == win->workspaces ().entries ().size (),
               "#140: every workspace shows at first");
        const int x0 = bar->getX () + bar->gripBounds ().getCentreX ();
        const int shrink = bar->widthFor (-1) - bar->widthFor (1);
        bar->mouseDown (mkMouse (*bar, bar->gripBounds ().getCentreX (), 12, juce::ModifierKeys::leftButtonModifier));
        bar->mouseDrag (mkMouse (*bar, x0 + shrink - bar->getX (), 12, juce::ModifierKeys::leftButtonModifier));
        bar->mouseUp (mkMouse (*bar, x0 + shrink - bar->getX (), 12, {}));
        CHECK (bar->getMaxVisible () == 1 && bar->layoutSlots ().size () == 1 && bar->getRight () == right
                   && bar->getWidth () < allW,
               "#140: the window lays the narrower bar out at the same right edge: "
                   + juce::String (bar->getMaxVisible ()) + " " + juce::String (bar->getWidth ()));
        CHECK (app.recentStore->getIntValue ("workspace_bar_count", -1) == 1, "#140: the count is saved");
        if (auto* tb = win->toolbarComp (); tb != nullptr && tb->isVisible ())
            CHECK (tb->getRight () <= bar->getX (), "#140: the toolbar stays left of the bar");

        win->setTitleBarHidden (true);
        if (win->isTitleBarHidden ())
        {
            const auto g = bar->gripBounds ().translated (bar->getX (), bar->getY ()).getCentre ();
            CHECK (win->findControlAtPoint (g.toFloat ()) == juce::Component::WindowControlKind::client,
                   "#140: with the title bar hidden the separator is draggable, not the caption");
            win->setTitleBarHidden (false);
        }
        win.reset ();
    }
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "ws 140 again"));
        win->setSize (1600, 800);
        auto* bar = win->workspaceBarComp ();
        CHECK (bar != nullptr && bar->getMaxVisible () == 1 && bar->layoutSlots ().size () == 1,
               "#140: the count comes back at the next start");
        win.reset ();
    }
    store.deleteFile ();
}
