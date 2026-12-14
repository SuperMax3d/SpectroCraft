#pragma once
// SpectroCraft - the Help panel's content (issue #238): the topics (a tree,
// short Markdown texts) and the tutorials (steps that drive the application
// while a subtitle says what is done). Plain data, no component: the panel is
// include/HelpPanel.h, the timing include/TutorialPlayer.h, the actions are
// performed by MainWindow (MainWindow::performTutorialStep).
//
// Keep the texts short and in plain words; a new panel or effect gets a topic
// here (and a tutorial when one helps).
#include <JuceHeader.h>
#include <vector>

namespace sc::help
{

struct Topic
{
    juce::String id, parent;     // parent "" = a top-level topic
    juce::String title;
    juce::String body;           // Markdown (sc::markdown)
    juce::StringArray tutorials; // ids of the tutorials about it
};

/** Every topic, parents before their children, in the panel's order. */
const std::vector<Topic>& topics();
const Topic* topic (const juce::String& id);
/** The topics whose title or text holds every word of `query` (any case);
    an empty query gives them all. */
std::vector<const Topic*> search (const juce::String& query);

/** What a tutorial step does (MainWindow::performTutorialStep). */
enum class Action
{
    none,
    openDemo,          // opens the tutorial's demo file (writeDemoFile), whole file in view
    zoomTo,            // a .. b seconds in view
    zoomFit,
    select,            // the time selection a .. b seconds
    clearSelection,    // no time or spectral selection
    setTool,           // arg: timerange, marquee, lasso, brush, line, move
    spectralRect,      // a spectral selection: a .. b seconds, c .. d Hz
    setPlayhead,       // a seconds
    play,
    playSpectral,      // Transport > Play Spectral Selection, then play
    stop,
    openPanel,         // arg: the dock panel's id, brought to the front
    showMenu,          // arg: a menu bar name, opened (closed at the next step)
};

struct Step
{
    juce::String text;           // the subtitle
    Action action = Action::none;
    juce::String target;         // where the pointer goes first ("" = nowhere): see MainWindow::tutorialTarget
    juce::String arg;
    double a = 0.0, b = 0.0, c = 0.0, d = 0.0;
    double seconds = 3.5;        // the shortest time the subtitle stays
};

struct Tutorial
{
    juce::String id, title, topic;
    std::vector<Step> steps;
};

const std::vector<Tutorial>& tutorials();
const Tutorial* tutorial (const juce::String& id);

/** The demo file the tutorials open: 8 s, stereo 44.1 kHz, three notes with
    harmonics, a glide, a noise burst and a quiet room tone. */
bool writeDemoFile (const juce::File& f);
/** Where it is written (the temporary folder). */
juce::File demoFile();

/** The watched tutorials, as saved (store key "help_watched": a JSON array). */
juce::StringArray parseWatched (const juce::String& json);
juce::String serialiseWatched (const juce::StringArray& ids);

} // namespace sc::help
