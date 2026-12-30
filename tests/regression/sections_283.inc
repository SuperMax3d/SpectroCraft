// Issue #283: collapsible sections on the time axis. A time selection becomes a
// section (right-click > New Collapsible Section): a grey band on the time
// ruler with an icon; a click on the icon collapses it (the tracks skip its
// time, the icon stays to expand it again), a right-click gives Collapse All,
// Expand All, Remove. A selection across a collapsed section takes its data;
// the sections are saved with the file (collapsed state included) and follow
// the edits like the markers.
// Included by tests/UnitTests.cpp; uses its helpers (CHECK, writeWav,
// makeTempFile, mkMouse).

namespace sections283
{
inline bool same283 (double a, double b, double tol = 1e-9) { return std::abs (a - b) <= tol; }
}

static void testSectionsModel283()
{
    progress ("regression #283: collapsible sections, the model");
    using namespace sc::csec;
    using sections283::same283;

    SectionList l;
    CHECK (l.add (2.0, 4.0) == 0 && l.add (6.0, 7.0) == 1 && l.items.size() == 2, "#283: two sections");
    CHECK (l.add (1.0, 1.00001) == -1 && l.items.size() == 2, "#283: a range too short makes none");
    CHECK (l.add (8.0, 7.5) == 2 && same283 (l.items[2].start, 7.5) && same283 (l.items[2].end, 8.0),
           "#283: a range given backwards");
    l.items.pop_back();
    {
        SectionList m = l;
        m.setCollapsed (1, true);
        CHECK (m.add (3.5, 6.5) == 0 && m.items.size() == 1 && same283 (m.items[0].start, 2.0) && same283 (m.items[0].end, 7.0)
                   && ! m.items[0].collapsed,
               "#283: a new section merges those it overlaps (expanded)");
    }

    CHECK (l.setCollapsed (0, true) && ! l.setCollapsed (0, true) && ! l.setCollapsed (5, true),
           "#283: collapse one; again or out of range: no change");
    const Fold f = l.fold();
    CHECK (f.gaps.size() == 1 && same283 (f.gaps[0].first, 2.0) && same283 (f.gaps[0].second, 4.0), "#283: one collapsed range");
    CHECK (same283 (f.toShown (1.0), 1.0) && same283 (f.toShown (3.0), 2.0) && same283 (f.toShown (4.0), 2.0)
               && same283 (f.toShown (5.0), 3.0),
           "#283: real -> shown time (inside: where the range was)");
    CHECK (same283 (f.toReal (1.0), 1.0) && same283 (f.toReal (2.0), 2.0) && same283 (f.toReal (2.0, true), 4.0)
               && same283 (f.toReal (3.0), 5.0),
           "#283: shown -> real time (at the range: its start, or its end)");
    CHECK (f.hides (3.0) && ! f.hides (2.0) && ! f.hides (4.0), "#283: hides strictly inside");
    CHECK (same283 (f.shownSpan (0.0, 10.0), 8.0), "#283: shown length");
    {
        const auto p = f.pieces (0.0, 10.0);
        CHECK (p.size() == 2 && same283 (p[0].first, 0.0) && same283 (p[0].second, 2.0) && same283 (p[1].first, 4.0)
                   && same283 (p[1].second, 10.0),
               "#283: the visible parts");
        CHECK (f.pieces (2.5, 3.5).empty() && f.pieces (3.0, 5.0).size() == 1 && same283 (f.pieces (3.0, 5.0)[0].first, 4.0),
               "#283: none inside, a part after");
    }
    {
        SectionList m = l;
        m.items.push_back ({ 3.0, 5.0, true });   // overlapping, as a hand-written file could have
        const Fold g = Fold::of (m.items);
        CHECK (g.gaps.size() == 1 && same283 (g.gaps[0].second, 5.0), "#283: overlapping collapsed ranges merge");
    }
    CHECK (l.setAllCollapsed (true) && same283 (l.fold().toShown (10.0), 7.0) && ! l.setAllCollapsed (true),
           "#283: collapse all");
    CHECK (l.setAllCollapsed (false) && l.fold().empty(), "#283: expand all");

    // The views' pan and zoom in shown time (no fold: the plain arithmetic).
    {
        const Fold none;
        auto p = panWindow (none, 0.0, 2.0, 1.0, 10.0);
        CHECK (same283 (p.first, 1.0) && same283 (p.second, 3.0), "#283: pan without a fold");
        p = panWindow (none, 8.0, 10.0, 1.0, 10.0);
        CHECK (same283 (p.first, 8.0) && same283 (p.second, 10.0), "#283: pan stops at the end");
        auto z = zoomWindow (none, 0.0, 10.0, 0.5, 2.0, 10.0);
        CHECK (same283 (z.first, 2.5) && same283 (z.second, 7.5), "#283: zoom without a fold");
        p = panWindow (f, 0.0, 2.0, 1.0, 10.0);
        CHECK (same283 (p.first, 1.0) && same283 (p.second, 5.0), "#283: a pan skips the collapsed range");
        z = zoomWindow (f, 0.0, 10.0, 0.5, 2.0, 10.0);
        CHECK (same283 (z.first, 4.0) && same283 (z.second, 8.0), "#283: a zoom in shown time");
    }

    // The edits move them like markers.
    {
        SectionList m;
        m.add (2.0, 4.0);
        m.add (6.0, 7.0);
        m.warp ([] (double t) { return t < 1.0 ? t : (t >= 3.0 ? t - 2.0 : 1.0); });   // [1, 3] deleted
        CHECK (m.items.size() == 2 && same283 (m.items[0].start, 1.0) && same283 (m.items[0].end, 2.0)
                   && same283 (m.items[1].start, 4.0) && same283 (m.items[1].end, 5.0),
               "#283: a cut trims and moves them");
        m.warp ([] (double t) { return t < 3.5 ? t : (t >= 5.5 ? t - 2.0 : 3.5); });   // [3.5, 5.5] deleted
        CHECK (m.items.size() == 1, "#283: a section cut away goes");
    }

    // JSON.
    {
        SectionList m;
        m.add (2.0, 4.0);
        m.add (6.0, 7.0);
        m.setCollapsed (1, true);
        SectionList back;
        SectionList::fromVar (juce::JSON::parse (juce::JSON::toString (m.toVar())), back);
        CHECK (back == m, "#283: written and read back, the collapsed state too");
        SectionList::fromVar (juce::JSON::parse (R"({"items":[{"start":5,"end":6},{"start":1,"end":5.5,"collapsed":true},)"
                                                 R"({"start":8,"end":8}]})"),
                              back);
        CHECK (back.items.size() == 1 && same283 (back.items[0].start, 1.0) && same283 (back.items[0].end, 6.0)
                   && back.items[0].collapsed,
               "#283: a hand-written list: sorted, merged, empty ones dropped");
    }
}

static void testSectionsApplication283()
{
    progress ("regression #283: collapsible sections, actions, edits, saved");
    using sections283::same283;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("sections283.recent");
    store.deleteFile();
    const juce::File wav = makeTempFile ("sections283.wav");
    writeWav (wav, 1, 8000.0, 8000 * 10, [] (int, int64_t n, double) { return (float) (0.3 * std::sin ((double) n * 0.07)); });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#283: open");
        auto* d = app.doc();
        if (d == nullptr) return;
        int changes = 0;
        app.onSectionsChanged = [&changes] { ++changes; };
        app.viewStart = 0.0;
        app.viewEnd = 10.0;
        d->metaDirty = false;

        CHECK (app.addCollapsibleSection ({ 2.0, 4.0 }) == 0 && d->sections.items.size() == 1
                   && ! d->sections.items[0].collapsed && d->metaDirty && changes == 1 && app.timeFold().empty(),
               "#283: New Collapsible Section: an expanded section, the metadata to save");
        CHECK (app.addCollapsibleSection ({ 3.0, 3.0 }) == -1 && changes == 1, "#283: an empty selection makes none");

        // The whole file in view: still the whole file.
        CHECK (app.setSectionCollapsed (0, true) && app.timeFold().gaps.size() == 1 && same283 (app.viewStart, 0.0)
                   && same283 (app.viewEnd, 10.0),
               "#283: collapsed; the whole file still fits");
        // Zoomed in: the left edge and the shown length stay, the rest slides in.
        app.setSectionCollapsed (0, false);
        app.viewStart = 0.0;
        app.viewEnd = 4.0;
        app.setSectionCollapsed (0, true);
        CHECK (same283 (app.viewStart, 0.0) && same283 (app.viewEnd, 6.0, 1e-6), "#283: collapsing in view: 0-6 s shown in 4 s");
        // A section at the window's left edge: the window starts after it,
        // and expanding it shows it again.
        app.setSectionCollapsed (0, false);
        app.viewStart = 2.0;
        app.viewEnd = 6.0;
        app.setSectionCollapsed (0, true);
        CHECK (same283 (app.viewStart, 4.0) && same283 (app.viewEnd, 8.0, 1e-6), "#283: collapsed at the left edge: 4-8 s");
        app.setSectionCollapsed (0, false);
        CHECK (same283 (app.viewStart, 2.0) && same283 (app.viewEnd, 6.0, 1e-6), "#283: expanded again: 2-6 s");
        app.viewStart = 0.0;
        app.viewEnd = 10.0;

        // Collapse All, Expand All, Remove; the icon's menu.
        CHECK (app.addCollapsibleSection ({ 6.0, 7.0 }) == 1, "#283: a second section");
        CHECK (app.setAllSectionsCollapsed (true) && d->sections.items[0].collapsed && d->sections.items[1].collapsed,
               "#283: Collapse All");
        CHECK (app.setAllSectionsCollapsed (false) && ! d->sections.items[0].collapsed && ! d->sections.items[1].collapsed,
               "#283: Expand All");
        {
            juce::StringArray texts;
            std::vector<bool> enabled;
            const auto menu = sc::csec::view::menuFor (d->sections, 0);
            for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
                if (! it.getItem().isSeparator) { texts.add (it.getItem().text); enabled.push_back (it.getItem().isEnabled); }
            CHECK (texts.joinIntoString ("|") == "Collapse|Collapse All|Expand All|Remove|Remove All" && enabled.size() == 5
                       && enabled[1] && ! enabled[2],
                   "#283: the icon's menu, got " + texts.joinIntoString ("|"));
        }
        CHECK (sc::csec::view::runMenuItem (app, 0, sc::csec::view::kMenuToggle) && d->sections.items[0].collapsed,
               "#283: the menu's Collapse");
        CHECK (sc::csec::view::runMenuItem (app, 1, sc::csec::view::kMenuCollapseAll) && d->sections.items[1].collapsed,
               "#283: the menu's Collapse All");
        CHECK (sc::csec::view::runMenuItem (app, 1, sc::csec::view::kMenuExpandAll) && ! d->sections.items[0].collapsed
                   && ! d->sections.items[1].collapsed,
               "#283: the menu's Expand All");
        CHECK (sc::csec::view::runMenuItem (app, 1, sc::csec::view::kMenuRemove) && d->sections.items.size() == 1,
               "#283: the menu's Remove");
        app.setSectionCollapsed (0, true);

        // The edits move it like a marker; undo puts it back.
        app.setSelection ({ 0.0, 1.0 });
        CHECK (app.del(), "#283: cut 0-1 s");
        CHECK (d->sections.items.size() == 1 && same283 (d->sections.items[0].start, 1.0, 1e-3)
                   && same283 (d->sections.items[0].end, 3.0, 1e-3) && d->sections.items[0].collapsed,
               "#283: the cut moves it 1 s earlier, still collapsed");
        app.undoSteps (1);
        CHECK (same283 (d->sections.items[0].start, 2.0, 1e-3) && same283 (d->sections.items[0].end, 4.0, 1e-3),
               "#283: undo puts it back");
        app.setSelection ({ 0.0, 1.0 });
        app.copy();
        app.setSelection ({});
        app.setPlayhead (0.5);
        CHECK (app.paste(), "#283: paste 1 s at 0.5 s");
        CHECK (same283 (d->sections.items[0].start, 3.0, 1e-3) && same283 (d->sections.items[0].end, 5.0, 1e-3),
               "#283: data added before it moves it later");
        app.undoSteps (1);
        app.setSelection ({ 1.0, 9.0 });
        CHECK (app.trimSelection(), "#283: Trim Selection to 1-9 s");
        CHECK (same283 (d->sections.items[0].start, 1.0, 1e-3) && same283 (d->sections.items[0].end, 3.0, 1e-3),
               "#283: the trim moves it");
        app.undoSteps (1);
        app.setSelection ({ 1.5, 4.5 });
        CHECK (app.del() && d->sections.items.empty(), "#283: a cut over all of it removes it");
        app.undoSteps (1);
        CHECK (d->sections.items.size() == 1 && same283 (d->sections.items[0].start, 2.0, 1e-3) && d->sections.items[0].collapsed,
               "#283: and undo brings it back, collapsed");

        // Saved with the file, its state too.
        app.addCollapsibleSection ({ 6.0, 7.0 });
        std::string err;
        CHECK (app.saveActiveDocMeta (&err), "#283: Save Metadata: " + juce::String (err));
        const auto saved = d->sections;
        app.onSectionsChanged = nullptr;
        {
            Application app2 (store);
            CHECK (app2.openFile (wav) && app2.doc() != nullptr && app2.doc()->sections == saved
                       && app2.doc()->sections.items.size() == 2 && app2.doc()->sections.items[0].collapsed
                       && ! app2.doc()->sections.items[1].collapsed,
                   "#283: the sections are saved with the file and read back, collapsed or not");
        }
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#283: no JUCE assertion (application)");
}

static void testSectionsViews283()
{
    progress ("regression #283: collapsible sections in the tracks");
    using sections283::same283;
    const int assertsBefore = scAssertCounter().count.load();
    const juce::File store = makeTempFile ("sections283v.recent");
    store.deleteFile();
    // 10 s: silence, except loud noise in 2-4 s (bright over the whole spectrogram).
    const juce::File wav = makeTempFile ("sections283v.wav");
    writeWav (wav, 1, 8000.0, 8000 * 10, [] (int, int64_t n, double r)
    {
        const double t = (double) n / r;
        const uint32_t h = (uint32_t) n * 2654435761u;   // a fixed pseudo-random value per sample
        return t >= 2.0 && t < 4.0 ? (float) (0.9 * ((double) (h >> 8) / (double) (1u << 24) * 2.0 - 1.0)) : 0.0f;
    });
    {
        Application app (store);
        CHECK (app.openFile (wav), "#283: open");
        std::unique_ptr<MainWindow> win (new MainWindow (app, "sections283"));
        win->setSize (1200, 800);
        auto* wave = win->waveformViewComp();
        auto* spec = win->spectralViewComp();
        CHECK (wave != nullptr && spec != nullptr, "#283: both views");
        if (wave == nullptr || spec == nullptr) { win.reset(); return; }
        win->syncSharedState();
        wave->setViewRange (0.0, 10.0);
        const juce::ModifierKeys lmb (juce::ModifierKeys::leftButtonModifier);

        // Right-click > New Collapsible Section, offered with a time selection.
        auto specMenuHas = [&] (bool& enabled)
        {
            const auto m = SpectralView::contextMenuFor (app, 1.0, 1000.0, false, 2048, { 512, 2048, 8192 }, -1, -1);
            for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
                if (it.getItem().text == "New Collapsible Section") { enabled = it.getItem().isEnabled; return true; }
            return false;
        };
        app.setSelection ({});
        bool enabled = true;
        CHECK (specMenuHas (enabled) && ! enabled, "#283: the spectrogram's menu has it, greyed without a selection");
        app.setSelection ({ 2.0, 4.0 });
        CHECK (specMenuHas (enabled) && enabled, "#283: ... enabled with one");
        win->handleContextMenuAction (CtxNewCollapsibleSection);
        const FileDoc* d = app.doc();
        CHECK (d != nullptr && d->sections.items.size() == 1 && same283 (d->sections.items[0].start, 2.0)
                   && same283 (d->sections.items[0].end, 4.0),
               "#283: New Collapsible Section makes it from the selection");
        app.setSelection ({});
        win->syncSharedState();

        // Its band and icon on the ruler of the view that shows it.
        auto* ruled = wave->showsTimeRuler() ? (juce::Component*) wave : (juce::Component*) spec;
        auto itemsOf = [&] { return wave->showsTimeRuler() ? wave->sectionItems() : spec->sectionItems(); };
        auto items = itemsOf();
        CHECK (items.size() == 1 && ! items[0].collapsed && same283 (items[0].x0, wave->timeToX (2.0), 1.0)
                   && same283 (items[0].x1, wave->timeToX (4.0), 1.0),
               "#283: an expanded section's band on the ruler");
        CHECK ((wave->showsTimeRuler() ? spec->sectionItems() : wave->sectionItems()).empty(),
               "#283: only the view with the ruler shows the icons");

        auto loudWavePixels = [&]
        {
            const auto img = wave->createComponentSnapshot (wave->getLocalBounds());
            const auto pr = wave->plotRect();
            const int mid = pr.getCentreY(), reach = pr.getHeight() / 5;
            int n = 0;
            for (int x = pr.getX() + 2; x < pr.getRight() - 2; ++x)
                for (int y = pr.getY(); y < pr.getBottom(); ++y)
                    if (std::abs (y - mid) > reach)
                    {
                        const auto c = img.getPixelAt (x, y);
                        if (c.getGreen() > 150 && c.getRed() < 90) ++n;   // the waveform's teal
                    }
            return n;
        };
        auto brightSpecPixels = [&]
        {
            spec->invalidateImage();
            const auto img = spec->createComponentSnapshot (spec->getLocalBounds());
            const auto pr = spec->plotRect();
            int n = 0;
            for (int x = pr.getX() + 2; x < pr.getRight() - 2; ++x)
                for (int y = pr.getY(); y < pr.getBottom(); ++y)
                    if (img.getPixelAt (x, y).getPerceivedBrightness() > 0.6f) ++n;
            return n;
        };
        const int loudBefore = loudWavePixels(), brightBefore = brightSpecPixels();
        CHECK (loudBefore > 100 && brightBefore > 1000, "#283: the noise shows while expanded ("
               + juce::String (loudBefore) + ", " + juce::String (brightBefore) + ")");

        // A click on the icon collapses it: the tracks skip 2-4 s.
        {
            const auto c = items[0].icon.getCentre();
            ruled->mouseDown (mkMouse (*ruled, c.x, c.y, lmb));
            ruled->mouseUp (mkMouse (*ruled, c.x, c.y, {}));
        }
        CHECK (d->sections.items[0].collapsed && same283 (app.viewStart, 0.0) && same283 (app.viewEnd, 10.0),
               "#283: a click on the icon collapses it (the whole file still in view)");
        CHECK (same283 (wave->timeToX (2.0), wave->timeToX (4.0), 0.01) && same283 (wave->timeToX (3.0), wave->timeToX (2.0), 0.01)
                   && same283 (spec->timeToX (2.0), spec->timeToX (4.0), 0.01),
               "#283: its time takes no room in both views");
        CHECK (same283 (wave->timeToX (10.0), wave->plotRect().getRight(), 0.5) && same283 (wave->timeToX (0.0), wave->plotRect().getX(), 0.5),
               "#283: the rest fills the width");
        CHECK (same283 (wave->xToTime ((int) std::lround (wave->timeToX (1.0))), 1.0, 0.02)
                   && same283 (wave->xToTime ((int) std::lround (wave->timeToX (5.0))), 5.0, 0.02)
                   && same283 (spec->xToTime ((int) std::lround (spec->timeToX (6.0))), 6.0, 0.02),
               "#283: x -> time skips it too");
        const int loudAfter = loudWavePixels(), brightAfter = brightSpecPixels();
        CHECK (loudAfter < loudBefore / 10 && brightAfter < brightBefore / 10,
               "#283: the hidden noise is not drawn (" + juce::String (loudAfter) + ", " + juce::String (brightAfter) + ")");
        items = itemsOf();
        CHECK (items.size() == 1 && items[0].collapsed && same283 (items[0].x0, wave->timeToX (2.0), 1.0),
               "#283: the icon stays where it was");

        // A selection dragged across it takes its data.
        {
            const int y = wave->plotRect().getCentreY();
            const int x1 = (int) std::lround (wave->timeToX (1.5)), x2 = (int) std::lround (wave->timeToX (5.0));
            wave->mouseDown (mkMouse (*wave, x1, y, lmb));
            wave->mouseDrag (mkMouse (*wave, x2, y, lmb));
            wave->mouseUp (mkMouse (*wave, x2, y, {}));
            CHECK (same283 (app.selection.getStart(), 1.5, 0.02) && same283 (app.selection.getEnd(), 5.0, 0.02),
                   "#283: a drag across the collapsed section selects 1.5-5 s, got "
                   + juce::String (app.selection.getStart()) + "-" + juce::String (app.selection.getEnd()));
        }

        // Zoom and pan go by the shown time.
        const auto& fold = app.timeFold();
        wave->zoomHorizontalAtCenter (2.0);
        CHECK (same283 (fold.shownSpan (app.viewStart, app.viewEnd), 4.0, 0.01) && same283 (fold.toShown (app.viewStart), 2.0, 0.01)
                   && same283 (app.viewEnd, 8.0, 0.01),
               "#283: zoom x2 about the middle of the 8 s shown: 2-6 s shown (real 2-8 s), got "
               + juce::String (app.viewStart) + "-" + juce::String (app.viewEnd));
        {
            // A drag on the ruler towards the right shows earlier time, at
            // half the mouse's speed, across the section.
            const auto strip = wave->showsTimeRuler() ? wave->sectionStrip() : spec->sectionStrip();
            const int y = strip.getCentreY(), x = strip.getX() + strip.getWidth() / 2;
            const double shownBefore = fold.toShown (app.viewStart);
            const double expected = 150.0 * 0.5 * 4.0 / (double) wave->plotRect().getWidth();
            ruled->mouseDown (mkMouse (*ruled, x, y, lmb));
            ruled->mouseDrag (mkMouse (*ruled, x + 150, y, lmb));
            ruled->mouseUp (mkMouse (*ruled, x + 150, y, {}));
            CHECK (same283 (fold.toShown (app.viewStart), shownBefore - expected, 0.01)
                       && same283 (fold.shownSpan (app.viewStart, app.viewEnd), 4.0, 0.01) && app.viewStart < 2.0
                       && app.viewEnd - app.viewStart > 5.9,
                   "#283: a pan across the collapsed section keeps 4 s shown, got "
                   + juce::String (app.viewStart) + "-" + juce::String (app.viewEnd));
        }
        wave->setViewRange (0.0, 10.0);

        // Click again: expanded, the noise is back.
        app.setSelection ({});
        win->syncSharedState();
        items = itemsOf();
        {
            const auto c = items[0].icon.getCentre();
            ruled->mouseDown (mkMouse (*ruled, c.x, c.y, lmb));
            ruled->mouseUp (mkMouse (*ruled, c.x, c.y, {}));
        }
        CHECK (! d->sections.items[0].collapsed && ! same283 (wave->timeToX (2.0), wave->timeToX (4.0), 1.0)
                   && loudWavePixels() > loudBefore / 2,
               "#283: a second click expands it");
        const int brightAgain = brightSpecPixels();
        CHECK (brightAgain > brightBefore / 2, "#283: ... the spectrogram shows the noise again ("
               + juce::String (brightAgain) + " / " + juce::String (brightBefore) + ")");

        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_SEC283_SNAPSHOT", {}); dir.isNotEmpty())
        {
            app.addCollapsibleSection ({ 6.0, 7.5 });
            app.setSectionCollapsed (0, true);
            juce::File (dir).createDirectory();
            auto shot = [&] (juce::Component& c, const char* name)
            {
                const auto img = c.createComponentSnapshot (c.getLocalBounds());
                juce::File f (juce::File (dir).getChildFile (name));
                f.deleteFile();
                juce::FileOutputStream os (f);
                juce::PNGImageFormat().writeImageToStream (img, os);
            };
            shot (*wave, "sections283_wave.png");
            spec->invalidateImage();
            shot (*spec, "sections283_spec.png");
        }
        win.reset();
    }
    store.deleteFile();
    wav.deleteFile();
    CHECK (scAssertCounter().count.load() == assertsBefore, "#283: no JUCE assertion (views)");
}
