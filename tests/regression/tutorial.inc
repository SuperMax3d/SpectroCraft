// Tutorial Mode (Help > Tutorial Mode): the checkable menu item, the "?"
// badge geometry, the overlay's pass-through hit testing, the tutorial card,
// the subtitle demo and the generated-file demo material (src/TutorialMode.cpp).
// Included by tests/UnitTests.cpp.
#include "TutorialMode.h"

static void tutorialTest_content()
{
    progress ("tutorial: panel scripts");
    using namespace sc::tutorial;

    const auto ids = scriptIds ();
    CHECK (ids.size () >= 8, "tutorial: most panels have a tutorial");
    std::vector<std::string> sorted = ids;
    std::sort (sorted.begin (), sorted.end ());
    CHECK (std::unique (sorted.begin (), sorted.end ()) == sorted.end (),
           "tutorial: panel ids are unique");
    CHECK (std::find (sorted.begin (), sorted.end (), "editor") != sorted.end ()
               && std::find (sorted.begin (), sorted.end (), "controls") != sorted.end ()
               && std::find (sorted.begin (), sorted.end (), "fft") != sorted.end (),
           "tutorial: the panels named in the request have scripts");
    CHECK (!hasScript ("no-such-panel"), "tutorial: unknown panels have no script");

    // Every script: a title, a real overview and detailed, numbered steps.
    Application app;
    for (const auto& id : ids)
    {
        const auto s = buildScript (app, id);
        CHECK (s.title.isNotEmpty () && s.overview.length () > 60,
               "tutorial: " + id + ": the card has a title and a real overview");
        CHECK (s.steps.size () >= 3, "tutorial: " + id + ": several subtitle steps");
        for (const auto& step : s.steps)
            CHECK (step.text.length () > 40,
                   "tutorial: " + id + ": every step is a real explanation, not a stub");
    }
}

static void tutorialTest_geometry()
{
    progress ("tutorial: badge geometry (near / hit)");
    using namespace sc::tutorial;

    const std::vector<Badge> badges =
    {
        { "editor",   { 500, 30 },  { 100, 18, 800, 28 } },   // a top strip
        { "controls", { 500, 300 }, { 100, 60, 800, 480 } },
        { "empty",    { 10, 10 },   { } },                    // never matches
    };

    // Near: inside the region (expanded by the margin) picks the right badge.
    CHECK (badgeNear (badges, { 500, 25 }, kShowMargin) == 0, "tutorial: near the editor strip");
    CHECK (badgeNear (badges, { 200, 200 }, kShowMargin) == 1, "tutorial: near the controls panel");
    CHECK (badgeNear (badges, { 500, 25 }, 0) == 0, "tutorial: zero margin still hits inside");
    CHECK (badgeNear (badges, { 900, 25 }, 40) == 0, "tutorial: the margin extends the region");
    CHECK (badgeNear (badges, { 1500, 25 }, 40) == -1, "tutorial: far away matches nothing");
    CHECK (badgeNear ({ badges[2] }, { 10, 10 }, 500) == -1, "tutorial: an empty region never matches");
    CHECK (badgeNear ({}, { 0, 0 }, 10) == -1, "tutorial: no badges, no match");

    // Hit: within the click radius of the circle's centre, and not beyond.
    CHECK (badgeHit (badges, { 500, 30 }) == 0, "tutorial: hit on the editor badge");
    CHECK (badgeHit (badges, { 500 + kHitRadius, 30 }) == 0, "tutorial: hit at the radius edge");
    CHECK (badgeHit (badges, { 500 + kHitRadius + 2, 30 }) == -1, "tutorial: just outside the radius");
    CHECK (badgeHit (badges, { 500, 100 }) == -1, "tutorial: near but not on the icon");
    CHECK (badgeHit ({}, { 0, 0 }) == -1, "tutorial: no badges, no hit");
}

static void tutorialTest_overlay()
{
    progress ("tutorial: overlay shows badges only near the mouse, clicks pass through");
    using namespace sc::tutorial;

    Overlay ov;
    ov.setBounds (0, 0, 1400, 1000);
    const std::vector<Badge> badges =
    {
        { "editor",   { 500, 30 },  { 100, 18, 800, 28 } },
        { "controls", { 500, 300 }, { 100, 60, 800, 480 } },
    };
    ov.setBadges (badges);

    // Off: nothing shows, nothing hits, whatever the mouse does.
    CHECK (!ov.tutorialOn (), "tutorial: overlay off by default");
    CHECK (ov.badgeAtPoint ({ 500, 30 }) == -1, "tutorial: off, no badge near the editor");
    CHECK (!ov.takesClick ({ 500, 30 }), "tutorial: off, clicks pass through");

    ov.setTutorialOn (true);
    CHECK (ov.tutorialOn (), "tutorial: on");
    // The badge appears only near the panel it belongs to.
    CHECK (ov.badgeAtPoint ({ 500, 25 }) == 0, "tutorial: near the editor, its badge shows");
    CHECK (ov.badgeAtPoint ({ 1200, 900 }) == -1, "tutorial: far from everything, none shows");
    CHECK (ov.badgeAtPoint ({ 150, 300 }) == 1, "tutorial: near the controls panel, its badge shows");
    // A click is only taken on the icon itself: everywhere else the overlay
    // lets the click fall through to the views underneath.
    CHECK (ov.takesClick ({ 500, 30 }), "tutorial: on, a click on the icon is the overlay's");
    CHECK (!ov.takesClick ({ 500, 55 }), "tutorial: on, next to the icon the click still passes through");
    CHECK (!ov.takesClick ({ 300, 300 }), "tutorial: on, inside a panel but not on an icon, passes through");

    // mouseDown + mouseUp on the same icon fires the panel; a drag off the
    // icon (up elsewhere) does not.
    std::string got;
    ov.setOnPanel ([&] (const std::string& id) { got = id; });
    ov.pressAt ({ 500, 30 });
    ov.releaseAt ({ 500, 31 });
    CHECK (got == "editor", "tutorial: click on the badge opens its panel's tutorial");
    got.clear ();
    ov.pressAt ({ 500, 30 });
    ov.releaseAt ({ 700, 300 });
    CHECK (got.empty (), "tutorial: pressing on the icon and releasing elsewhere does nothing");

    ov.setTutorialOn (false);
    CHECK (ov.badgeAtPoint ({ 500, 25 }) == -1, "tutorial: off again, no badge");
}

static void tutorialTest_panel()
{
    progress ("tutorial: card opens on a panel, Escape closes, demo hands over");
    using namespace sc::tutorial;

    Panel panel;
    CHECK (!panel.isOpen (), "tutorial: card closed to start with");
    panel.showScript ("no-such-panel", "X", "Y");
    CHECK (!panel.isOpen (), "tutorial: an unknown panel opens nothing");

    std::string ran;
    panel.setDemoRunner ([&] (const std::string& id) { ran = id; return juce::String (); });
    panel.showScript ("controls", "Spectral Controls", "An overview of the panel.");
    CHECK (panel.isOpen (), "tutorial: a known panel opens the card");

    panel.playDemo ();
    CHECK (ran == "controls", "tutorial: Start demo runs the panel's demo");
    CHECK (panel.demoStatus ().isNotEmpty (), "tutorial: the demo result is shown");

    panel.hidePanel ();
    CHECK (!panel.isOpen (), "tutorial: Close hides the card");
}

static void tutorialTest_subtitles()
{
    progress ("tutorial: subtitles walk the steps, Back/Next/Stop work");
    using namespace sc::tutorial;

    Subtitles subs;
    CHECK (!subs.running (), "tutorial: subtitles stopped to start with");
    subs.start ("Editor", {});
    CHECK (!subs.running (), "tutorial: an empty sequence starts nothing");

    int actionsRun = 0;
    std::vector<Step> steps;
    for (const auto* t : { "First step of the demo.", "Second step of the demo.", "Last step of the demo." })
        steps.push_back (Step { juce::String (t),
                                [&actionsRun] { ++actionsRun; } });

    bool stopped = false;
    subs.setOnStopped ([&] { stopped = true; });
    subs.start ("Editor", steps);
    CHECK (subs.running () && subs.stepCount () == 3, "tutorial: the sequence runs");
    CHECK (subs.stepIndex () == 0 && subs.stepText () == "First step of the demo.",
           "tutorial: step 0 shows first");
    CHECK (actionsRun == 1, "tutorial: step 0's action ran (the demo file was made)");

    subs.nextStep ();
    CHECK (subs.stepIndex () == 1 && subs.stepText () == "Second step of the demo.",
           "tutorial: Next advances");
    CHECK (actionsRun == 2, "tutorial: the new step's action ran");
    subs.previousStep ();
    CHECK (subs.stepIndex () == 0 && actionsRun == 2,
           "tutorial: Back goes back without running the action again");

    // Pacing: longer text stays longer, within sensible bounds.
    CHECK (Subtitles::stepSeconds ("x") == 5, "tutorial: the shortest step still lasts 5 s");
    CHECK (Subtitles::stepSeconds (juce::String (juce::String::repeatedString ("a", 400))) <= 14,
           "tutorial: even long steps do not drag beyond 14 s");
    const int shortS = Subtitles::stepSeconds ("Short."), longS =
                       Subtitles::stepSeconds (juce::String (juce::String::repeatedString ("word ", 60)));
    CHECK (longS > shortS, "tutorial: longer text stays on screen longer");

    // After the last step, Next ends the demo; Stop ends it too.
    subs.showStep (2);
    subs.nextStep ();
    CHECK (!subs.running () && stopped, "tutorial: Next after the last step ends the demo");
    stopped = false;
    subs.start ("Editor", steps);
    subs.stopSubtitles ();
    CHECK (!subs.running () && stopped, "tutorial: Stop ends the demo");
    subs.nextStep ();   // no-op once stopped
    CHECK (!subs.running (), "tutorial: stopped subtitles ignore Next");
}

static void tutorialTest_menu()
{
    progress ("tutorial: Help > Tutorial Mode, checkable and persisted");
    Application app;
    std::unique_ptr<MainWindow> win (new MainWindow (app, "tutorial menu test"));

    const auto names = win->getMenuBarNames();
    const int hIdx = names.indexOf ("Help");
    auto findItem = [] (const juce::PopupMenu& m, const juce::String& text) -> const juce::PopupMenu::Item* {
        for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();)
            if (it.getItem().text == text) return &it.getItem();
        return nullptr;
    };

    const auto hm = win->getMenuForIndex (hIdx, "Help");
    const auto* item = findItem (hm, "Tutorial Mode");
    CHECK (item != nullptr && !item->isTicked && !app.settings.tutorialMode,
           "tutorial: Help menu item, unchecked by default");
    CHECK (win->tutorialOverlayComp () != nullptr && win->tutorialPanelComp () != nullptr
               && win->tutorialSubtitlesComp () != nullptr,
           "tutorial: the window owns the overlay, the card and the subtitles");
    CHECK (!win->tutorialOverlayComp ()->tutorialOn (), "tutorial: overlay starts off");

    win->menuItemSelected (MainWindow::HelpTutorialMode, hIdx);
    CHECK (app.settings.tutorialMode && win->tutorialOverlayComp ()->tutorialOn (),
           "tutorial: checked, the badges turn on");
    CHECK (findItem (win->getMenuForIndex (hIdx, "Help"), "Tutorial Mode") != nullptr
               && findItem (win->getMenuForIndex (hIdx, "Help"), "Tutorial Mode")->isTicked,
           "tutorial: the menu item shows the check");
    CHECK (app.recentStore->getIntValue ("tutorial_mode", 0) == 1,
           "tutorial: the choice is saved");

    win->menuItemSelected (MainWindow::HelpTutorialMode, hIdx);
    CHECK (!app.settings.tutorialMode && !win->tutorialOverlayComp ()->tutorialOn ()
               && app.recentStore->getIntValue ("tutorial_mode", 1) == 0,
           "tutorial: unchecked again, badges off, saved");

    // The overlay only carries badges once the window has laid out and the
    // dock panels are up; the scripted, open panels are enough for at least
    // one badge next to a panel title.
    win->setSize (1200, 800);
    win->resized ();
    CHECK (win->tutorialOverlayComp ()->badgeCount () >= 1,
           "tutorial: layout puts a badge next to each scripted panel's title");

    // Turning the mode off stops a running demo.
    win->menuItemSelected (MainWindow::HelpTutorialMode, hIdx);   // back on
    win->startTutorialScript ("markers");
    CHECK (win->tutorialSubtitlesComp ()->running (), "tutorial: Start demo runs the subtitles");
    win->menuItemSelected (MainWindow::HelpTutorialMode, hIdx);   // off again
    CHECK (!win->tutorialSubtitlesComp ()->running (), "tutorial: turning the mode off stops the demo");
}

static void tutorialTest_demo()
{
    progress ("tutorial: the demo material generates a file and selects it");
    using namespace sc::tutorial;

    // Keep the audio deterministic: with SC_NO_AUDIO_DEVICE the output init
    // completes at once without opening a device, so the demo's playback
    // path runs the same everywhere (the ctest shards set it anyway). It is
    // deliberately NOT restored: this is the last test of the run, and an
    // _putenv_s teardown after the app has torn its audio machinery down
    // takes the process with it.
#if JUCE_WINDOWS
    _putenv_s ("SC_NO_AUDIO_DEVICE", "1");
#else
    setenv ("SC_NO_AUDIO_DEVICE", "1", 1);
#endif

    Application app;
    CHECK (app.doc () == nullptr, "tutorial: no document to start with");

    juce::String err;
    CHECK (ensureDemoFile (app, false, err), "tutorial: the tone demo runs on an empty app");
    FileDoc* d = app.doc ();
    CHECK (d != nullptr, "tutorial: a new file was made for the demo");
    CHECK (d != nullptr && std::abs (d->engine.duration () - 6.0) < 0.05,
           "tutorial: the demo file is 6 seconds long");
    CHECK (d != nullptr && d->selection.getStart () == 0.0 && d->selection.getEnd () > 5.9,
           "tutorial: the whole demo file is selected");
    CHECK (d != nullptr && d->playhead == 0.0, "tutorial: playback starts from the top");

    // An open document is never replaced: the second demo generates into the
    // open one instead of opening a new file.
    FileDoc* before = d;
    CHECK (ensureDemoFile (app, true, err), "tutorial: the noise demo runs with a file open");
    CHECK (app.doc () == before, "tutorial: the open document stays open");
    CHECK (app.doc () != nullptr && std::abs (app.doc ()->engine.duration () - 6.0) < 0.05,
           "tutorial: generating over the selection keeps the length");

    // The editor script's first step runs the demo through the app: the
    // steps carry real actions, and none of them may throw. Its playback
    // step needs the audio machinery up, exactly like a real run.
    app.startAudioInitAsync ();
    CHECK (app.ensureAudioReady (5000), "tutorial: the audio init settles before playback");
    const auto script = buildScript (app, "editor");
    for (int i = 0; i < (int) script.steps.size (); ++i)
        if (script.steps[i].action) script.steps[i].action ();
    CHECK (app.doc () != nullptr, "tutorial: every editor step's action survives");
    app.stop ();
}

static void runRegression_tutorial()
{
    tutorialTest_content ();
    tutorialTest_geometry ();
    tutorialTest_overlay ();
    tutorialTest_panel ();
    tutorialTest_subtitles ();
    tutorialTest_menu ();
    tutorialTest_demo ();
}