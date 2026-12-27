// SpectroCraft Mobile - application entry point (issue #73).
#include <JuceHeader.h>
#include "AppContext.h"
#include "AudioRoute.h"
#include "LiveAudio.h"
#include "MainScreen.h"
#include "MobileDocument.h"
#include "MobileStyle.h"
#include "MotionInput.h"
#include "Recorder.h"
#include "Telemetry.h"
#include "TimeViewport.h"
#include "VideoCapture.h"

namespace scm
{
juce::String AppContext::inputKey() const
{
    if (route::platformHasRoutes())
    {
        const auto id = route::currentInputId();
        for (const auto& in : route::availableInputs())
            if (in.id == id) return in.name;
    }
    return audio.inputName();
}

bool AppContext::accelerometerChosen() const
{
    return props.getValue ("inputSource") == "accelerometer" && motion.info().available;
}

cal::InputCalibration AppContext::currentInputCalibration() const
{
    return calibrations.get (inputKey());
}

void showMessage (const juce::String& title, const juce::String& text)
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, title, text);
}

class MainWindow : public juce::DocumentWindow
{
public:
    MainWindow (const juce::String& name, juce::Component* content)
        : DocumentWindow (name, style::appBackground, DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (content, false);
       #if JUCE_IOS || JUCE_ANDROID
        setFullScreen (true);
       #else
        setResizable (true, true);
        centreWithSize (430, 900);   // a phone-sized window for development
       #endif
        setVisible (true);
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }
};

class MobileApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String&) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

        juce::PropertiesFile::Options o;
        o.applicationName = "SpectroCraftMobile";
        o.filenameSuffix = ".settings";
        o.folderName = "SpectroCraftMobile";
        o.osxLibrarySubFolder = "Application Support";
        props = std::make_unique<juce::PropertiesFile> (o);
        telemetry::initialise (*props);
        telemetry::capture ("app_opened", {});


        audio = std::make_unique<LiveAudio>();
        document = std::make_unique<MobileDocument>();
        recorder = std::make_unique<Recorder> (*audio, *document);
        view = std::make_unique<TimeViewport>();
        video = std::make_unique<VideoCapture>();
        motion = std::make_unique<MotionInput>();
        context = std::make_unique<AppContext> (AppContext { *audio, *document, *recorder, *view, *video, *motion,
                                                             *props, cal::Store (props.get()) });
        auto* screen = new MainScreen (*context);
        mainWindow = std::make_unique<MainWindow> (getApplicationName(), screen);

        audio->onDeviceChanged = [screen] { screen->audioReady ({}); };
       #if ! (JUCE_IOS || JUCE_ANDROID)
        // Development hooks (desktop builds only):
        //   SC_MOBILE_NO_AUDIO=1          do not open the microphone
        //   SC_MOBILE_OPEN=<wav>          open a file at start
        //   SC_MOBILE_TAB=<0..7>          show a panel (Files, Analyze, Generate, Calibrate, Input, Edit, Map, Markers)
        //   SC_MOBILE_SOUNDMAP=<folder>   open a sound map in the Map tab (SC_MOBILE_SOUNDMAP_MODE=0 View, 1 Survey, 2 Measure;
        //                                 SC_MOBILE_SOUNDMAP_SIDE=1 the side view; SC_MOBILE_SOUNDMAP_QUANTITY=<1..4>
        //                                 T20, EDT, C50 or strongest reflection of the reverberation takes; SC_MOBILE_SOUNDMAP_POINT=<n> selected)
        //   SC_MOBILE_SNAPSHOT=<png>      after 2.5 s, write the window to a PNG and quit
        //   SC_MOBILE_KEYS=<k>[;<k>...]   after 1 s, press these keys (juce::KeyPress descriptions)
        //   SC_MOBILE_SIZE=<w>x<h>        window size (e.g. 844x390: a phone in landscape, 1180x820: an iPad)
        //   SC_MOBILE_BAND=<step>[,<ms>]  a finger left on the Map tab's band slider after <ms> (1500: fine
        //                                 by the snapshot; 2300: not yet)
        //   SC_MOBILE_MARKER=<n>          after 1 s, the file's marker n (1 = first) selected in the Markers tab
        //   SC_MOBILE_STEREO_PAN=<name>   after 1 s, the Stereo Pan map (panPalette, panRGB, off) with its controls
        const auto env = [] (const char* n) { return juce::SystemStats::getEnvironmentVariable (n, {}); };
        if (env ("SC_MOBILE_SIZE").containsChar ('x'))
        {
            const int w = env ("SC_MOBILE_SIZE").upToFirstOccurrenceOf ("x", false, false).getIntValue();
            const int h = env ("SC_MOBILE_SIZE").fromFirstOccurrenceOf ("x", false, false).getIntValue();
            mainWindow->setSize (w, h);
            // A screen too small for the size (an iPad in portrait on a laptop):
            // the screen component still gets it, past the window's edge, so the
            // snapshot shows the layout at that size.
            if (auto* c = mainWindow->getContentComponent(); c != nullptr && (c->getWidth() < w || c->getHeight() < h))
                c->setSize (w, h);
        }
        if (env ("SC_MOBILE_OPEN").isNotEmpty())
        {
            juce::String err;
            document->open (juce::File (env ("SC_MOBILE_OPEN")), err);
        }
        if (env ("SC_MOBILE_TAB").isNotEmpty())
            screen->showTab (env ("SC_MOBILE_TAB").getIntValue());
        if (env ("SC_MOBILE_SOUNDMAP").isNotEmpty())
        {
            screen->showSoundMap (juce::File (env ("SC_MOBILE_SOUNDMAP")), env ("SC_MOBILE_SOUNDMAP_MODE").getIntValue());
            if (env ("SC_MOBILE_SOUNDMAP_SIDE") == "1") screen->showSoundMapSide();
            if (env ("SC_MOBILE_SOUNDMAP_QUANTITY").isNotEmpty()) screen->showSoundMapQuantity (env ("SC_MOBILE_SOUNDMAP_QUANTITY").getIntValue());
            if (env ("SC_MOBILE_SOUNDMAP_POINT").isNotEmpty()) screen->selectSoundMapPoint (env ("SC_MOBILE_SOUNDMAP_POINT").getIntValue());
        }
        if (env ("SC_MOBILE_ANALYSIS").isNotEmpty())   // 0 FFT Linear, 1 FFT Log, 2 1/3 octave, 3 Level vs Time
            screen->setAnalysisMode (env ("SC_MOBILE_ANALYSIS").getIntValue());
        if (env ("SC_MOBILE_PRECISE").containsChar (','))   // "fx,fy": the precision reticle, after 1.5 s
        {
            const float fx = env ("SC_MOBILE_PRECISE").upToFirstOccurrenceOf (",", false, false).getFloatValue();
            const float fy = env ("SC_MOBILE_PRECISE").fromFirstOccurrenceOf (",", false, false).getFloatValue();
            juce::Timer::callAfterDelay (1500, [screen, fx, fy] { screen->showPreciseAt (fx, fy); });
        }
        if (env ("SC_MOBILE_BAND").isNotEmpty())
        {
            const int step = env ("SC_MOBILE_BAND").upToFirstOccurrenceOf (",", false, false).getIntValue();
            const int ms = env ("SC_MOBILE_BAND").containsChar (',')
                               ? env ("SC_MOBILE_BAND").fromFirstOccurrenceOf (",", false, false).getIntValue() : 1500;
            juce::Timer::callAfterDelay (ms, [screen, step] { screen->touchSoundMapBand (step); });
        }
        if (env ("SC_MOBILE_MARKER").isNotEmpty())
        {
            const int n = env ("SC_MOBILE_MARKER").getIntValue();
            juce::Timer::callAfterDelay (1000, [screen, n] { screen->selectMarker (n); });
        }
        if (env ("SC_MOBILE_STEREO_PAN").isNotEmpty())
        {
            const auto map = colourMapFromKey (env ("SC_MOBILE_STEREO_PAN"), ColourMap::Classic);
            juce::Timer::callAfterDelay (1000, [screen, map]
            {
                screen->showStereoPan (isStereoPanMap (map) ? std::optional<ColourMap> (map) : std::optional<ColourMap>());
            });
        }
        if (env ("SC_MOBILE_KEYS").isNotEmpty())   // "command + shift + return;spacebar": keys, after 1 s
        {
            const auto keys = juce::StringArray::fromTokens (env ("SC_MOBILE_KEYS"), ";", {});
            juce::Timer::callAfterDelay (1000, [screen, keys]
            {
                for (const auto& k : keys)
                    screen->keyPressed (juce::KeyPress::createFromDescription (k.trim()));
            });
        }
        if (env ("SC_MOBILE_SNAPSHOT").isNotEmpty())
        {
            const juce::File png (env ("SC_MOBILE_SNAPSHOT"));
            juce::Timer::callAfterDelay (2500, [this, png]
            {
                if (mainWindow != nullptr)
                    if (auto* c = mainWindow->getContentComponent())
                    {
                        const auto img = c->createComponentSnapshot (c->getLocalBounds(), true, 2.0f);
                        png.deleteFile();
                        juce::FileOutputStream out (png);
                        juce::PNGImageFormat().writeImageToStream (img, out);
                    }
                quit();
            });
        }
        if (env ("SC_MOBILE_NO_AUDIO") == "1")
            return;
       #endif
        // Open the microphone once the window is up: the audio session can take
        // a moment (or, in the iOS simulator without the Mac's microphone
        // permission, block), and the screen should not stay black meanwhile.
        juce::MessageManager::callAsync ([this, screen]
        {
            audio->open (props->getIntValue ("inputChannels", 1), [screen] (juce::String err)
            {
                screen->audioReady (err);
            });
        });
    }

    void shutdown() override
    {
        if (recorder != nullptr && recorder->isRecording())
        {
            juce::String err;
            recorder->stop (err);
        }
        if (motion != nullptr) motion->stop();
        mainWindow.reset();
        context.reset();
        video.reset();
        recorder.reset();
        motion.reset();
        audio.reset();      // the callback stops before the document goes
        document.reset();
        view.reset();
        telemetry::shutdown();
        if (props) props->saveIfNeeded();
        props.reset();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void suspended() override
    {
        telemetry::flush();
        if (props) props->saveIfNeeded();
        if (mainWindow != nullptr)
            if (auto* s = dynamic_cast<MainScreen*> (mainWindow->getContentComponent())) s->suspended();
        // A take keeps recording in the background (UIBackgroundModes audio);
        // otherwise let the system have the microphone back.
        if (audio != nullptr && recorder != nullptr && ! recorder->isRecording())
            audio->release();
    }

    void resumed() override
    {
        if (audio != nullptr) audio->reacquire();
        if (mainWindow != nullptr)
            if (auto* s = dynamic_cast<MainScreen*> (mainWindow->getContentComponent())) s->resumed();
    }

    void systemRequestedQuit() override { quit(); }
    void anotherInstanceStarted (const juce::String&) override {}

private:
    style::LookAndFeel lookAndFeel;
    std::unique_ptr<juce::PropertiesFile> props;
    std::unique_ptr<LiveAudio> audio;
    std::unique_ptr<MobileDocument> document;
    std::unique_ptr<Recorder> recorder;
    std::unique_ptr<TimeViewport> view;
    std::unique_ptr<VideoCapture> video;
    std::unique_ptr<MotionInput> motion;   // the accelerometer (issue #229)
    std::unique_ptr<AppContext> context;
    std::unique_ptr<MainWindow> mainWindow;
};
} // namespace scm

START_JUCE_APPLICATION (scm::MobileApplication)
