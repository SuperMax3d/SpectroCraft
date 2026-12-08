// Issue #173: the views shown (both / waveform only / spectrogram only) and
// the ratio between the waveform and the spectrogram survive a restart. Each
// window below is a new "launch" on the same settings store.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, makeTempFile...).

static void testViewLayoutRemembered173()
{
    const juce::File store = makeTempFile ("view_layout173.recent");
    store.deleteFile ();
    auto launch = [&store] (Application& app, const char* name)
    {
        std::unique_ptr<MainWindow> win (new MainWindow (app, name));
        win->setSize (1200, 800);
        return win;
    };

    {   // a new user: both views, the default split
        Application app (store);
        auto win = launch (app, "v173 first");
        CHECK (win->waveformVisible () && win->spectrogramVisible (), "#173: both views on a first launch");
        CHECK (std::abs (win->splitterRatio () - 0.55) < 1e-9, "#173: the default split on a first launch");

        // The divider dragged (applySplitterRatio, then the release).
        win->applySplitterRatio (0.3);
        auto* bar = dynamic_cast<ViewSplitter*> (win->viewSplitterComp ());
        CHECK (bar != nullptr && bar->onRelease != nullptr, "#173: the divider's release saves");
        if (bar != nullptr && bar->onRelease) bar->onRelease ();
        CHECK (std::abs (app.recentStore->getDoubleValue ("view_split_ratio", 0.0) - 0.3) < 1e-9,
               "#173: the ratio is saved");
        win.reset ();
    }
    {   // the ratio comes back; then F9: waveform only
        Application app (store);
        auto win = launch (app, "v173 ratio");
        CHECK (win->waveformVisible () && win->spectrogramVisible ()
                   && std::abs (win->splitterRatio () - 0.3) < 1e-9,
               "#173: the ratio is remembered after a restart");
        auto* wave = win->waveformViewComp ();
        auto* spec = win->spectralViewComp ();
        CHECK (wave != nullptr && spec != nullptr && wave->getHeight () < spec->getHeight (),
               "#173: the remembered ratio is applied to the views");
        win->cycleViewVisibility (true);
        CHECK (win->waveformVisible () && ! win->spectrogramVisible (), "#173: F9: waveform only");
        win.reset ();
    }
    {   // waveform only comes back; the View menu shows the spectrogram and hides the waveform
        Application app (store);
        auto win = launch (app, "v173 waveform");
        CHECK (win->waveformVisible () && ! win->spectrogramVisible (), "#173: waveform only is remembered");
        const int vIdx = win->getMenuBarNames ().indexOf ("View");
        win->menuItemSelected (MainWindow::ViewShowSpectral, vIdx);
        win->menuItemSelected (MainWindow::ViewShowWaveform, vIdx);
        CHECK (! win->waveformVisible () && win->spectrogramVisible (), "#173: View menu: spectrogram only");
        win.reset ();
    }
    {   // spectrogram only comes back, the ratio too; the divider snaps the waveform back
        Application app (store);
        auto win = launch (app, "v173 spectrogram");
        CHECK (! win->waveformVisible () && win->spectrogramVisible (), "#173: spectrogram only is remembered");
        CHECK (std::abs (win->splitterRatio () - 0.3) < 1e-9, "#173: the ratio is kept while a view is hidden");
        win->applySplitterRatio (0.6);
        if (auto* bar = dynamic_cast<ViewSplitter*> (win->viewSplitterComp ()); bar != nullptr && bar->onRelease)
            bar->onRelease ();
        win.reset ();
    }
    {   // both views again, at the new ratio; the control API's view.show saves too
        Application app (store);
        auto win = launch (app, "v173 both");
        CHECK (win->waveformVisible () && win->spectrogramVisible ()
                   && std::abs (win->splitterRatio () - 0.6) < 1e-9,
               "#173: both views and the dragged ratio are remembered");
        CHECK (win->setViewVisible ("spectral", false), "#173: hide the spectrogram (control API)");
        win.reset ();
    }
    {
        Application app (store);
        auto win = launch (app, "v173 api");
        CHECK (win->waveformVisible () && ! win->spectrogramVisible (), "#173: a view hidden by the control API is remembered");
        win.reset ();
    }
    {   // damaged values fall back to the defaults
        Application app (store);
        app.recentStore->setValue ("view_layout", 7);
        app.recentStore->setValue ("view_split_ratio", 0.99);
        auto win = launch (app, "v173 damaged");
        CHECK (win->waveformVisible () && win->spectrogramVisible (), "#173: an unknown layout shows both views");
        CHECK (std::abs (win->splitterRatio () - 0.55) < 1e-9, "#173: an out-of-range ratio keeps the default split");
        win.reset ();
    }
    store.deleteFile ();
}
