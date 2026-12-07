// SpectroCraft Mobile - unit tests for the video pane's geometry and for the
// movie's sync with the recording's playhead (mobile/src/VideoSync.h).
#include <JuceHeader.h>
#include "LoopBuffer.h"
#include "VideoSync.h"

namespace
{
using scm::video::split;
using scm::video::syncStep;
using scm::video::SyncInput;
using scm::video::kHeaderHeight;

class VideoTests : public juce::UnitTest
{
public:
    VideoTests() : juce::UnitTest ("video pane", "SpectroCraftMobile") {}

    void runTest() override
    {
        // ------------------------------------------------------------ layout
        beginTest ("a phone held upright: the portrait picture is a panel at the bottom (issue #86)");
        {
            const juce::Rectangle<int> views (0, 100, 390, 330);
            const auto s = split (views, 9.0 / 16.0, false);
            expectEquals (s.pane.getBottom(), views.getBottom());
            expectEquals (s.pane.getWidth(), views.getWidth());
            expect (s.pane.getHeight() <= views.getHeight() / 2, "at most half the height");
            expect (s.pane.getHeight() >= 120, "a picture large enough to see: " + s.pane.toString());
            expectEquals (s.rest.getY(), views.getY());
            expect (! s.rest.intersects (s.pane));
        }

        beginTest ("a landscape movie on an upright phone: a panel at the bottom, as wide as the views");
        {
            const juce::Rectangle<int> views (0, 100, 390, 330);
            const auto s = split (views, 16.0 / 9.0, false);
            expectEquals (s.pane.getBottom(), views.getBottom());
            expectEquals (s.pane.getWidth(), views.getWidth());
            expect (s.pane.getHeight() <= views.getHeight() / 2, "at most half the height");
            // the picture under the title row: as wide as the views, unless that
            // passes half the height (here: 390 x 9 / 16 = 219 > 330 / 2 - 28 = 137)
            expectEquals (s.pane.getHeight() - kHeaderHeight, std::min (juce::roundToInt (390.0 * 9.0 / 16.0), 330 / 2 - kHeaderHeight));
            expectEquals (s.rest.getY(), views.getY());
            expect (s.rest.getBottom() < s.pane.getY());
        }

        beginTest ("tall views (tablet portrait): a landscape picture fills the width");
        {
            const juce::Rectangle<int> views (0, 0, 800, 700);
            const auto s = split (views, 16.0 / 9.0, false);
            expectEquals (s.pane.getHeight(), 350);   // half the height
            expect (s.rest.getHeight() >= 340);
        }

        beginTest ("collapsed: only the title row, at the bottom");
        {
            const juce::Rectangle<int> views (10, 50, 390, 330);
            for (double aspect : { 9.0 / 16.0, 16.0 / 9.0 })
            {
                const auto s = split (views, aspect, true);
                expect (s.pane == juce::Rectangle<int> (10, 50 + 330 - kHeaderHeight, 390, kHeaderHeight), s.pane.toString());
                expectEquals (s.rest.getY(), 50);
                expectEquals (s.rest.getBottom(), 50 + 330 - kHeaderHeight - scm::video::kGap);
                expectEquals (s.rest.getWidth(), 390);
            }
            expect (split ({}, 1.0, false).pane.isEmpty());
        }

        // ------------------------------------------------------------ sync
        beginTest ("play: the movie starts at the playhead minus its offset");
        {
            SyncInput in;
            in.docTime = 3.0; in.docPlaying = true; in.offset = 0.25; in.duration = 10.0;
            in.moviePos = 0.0; in.moviePlaying = false;
            const auto a = syncStep (in);
            expect (a.play && ! a.pause);
            expect (a.seek);
            expectWithinAbsoluteError (a.seekTo, 2.75, 1e-9);
        }

        beginTest ("playing: a small drift is left alone, a large one is corrected (not right after one)");
        {
            SyncInput in;
            in.docTime = 5.0; in.docPlaying = true; in.offset = 0.0; in.duration = 10.0;
            in.moviePlaying = true;
            in.moviePos = 5.1;
            auto a = syncStep (in);
            expect (! a.seek && ! a.play && ! a.pause);
            in.moviePos = 5.5;
            a = syncStep (in);
            expect (a.seek);
            expectWithinAbsoluteError (a.seekTo, 5.0, 1e-9);
            in.mayCorrect = false;
            expect (! syncStep (in).seek);
        }

        beginTest ("paused: the frame under the playhead, without a seek per tick");
        {
            SyncInput in;
            in.docTime = 4.0; in.docPlaying = false; in.offset = 1.0; in.duration = 10.0;
            in.moviePos = 0.0; in.moviePlaying = true;
            auto a = syncStep (in);
            expect (a.pause);
            expect (a.seek);
            expectWithinAbsoluteError (a.seekTo, 3.0, 1e-9);
            // the player reports its old position while the seek runs: no second seek
            in.moviePlaying = false; in.moviePos = 0.0; in.lastSeek = 3.0;
            a = syncStep (in);
            expect (! a.seek && ! a.pause && ! a.play);
            in.docTime = 4.5;   // the playhead moved
            a = syncStep (in);
            expect (a.seek);
            expectWithinAbsoluteError (a.seekTo, 3.5, 1e-9);
        }

        beginTest ("outside the movie: its first frame before, a frame near its end after");
        {
            SyncInput in;
            in.offset = 2.0; in.duration = 5.0;
            in.docTime = 1.0; in.docPlaying = true; in.moviePos = 1.0;
            auto a = syncStep (in);
            expect (! a.play);
            expect (a.seek);
            expectWithinAbsoluteError (a.seekTo, 0.0, 1e-9);
            in.docTime = 9.0; in.moviePos = 0.0; in.moviePlaying = true;
            a = syncStep (in);
            expect (a.pause && ! a.play);
            expect (a.seek);
            expectWithinAbsoluteError (a.seekTo, 5.0 - scm::video::kLastFrameMargin, 1e-9);
            // a negative offset (a wrapped loop: the movie started before the file)
            in = {};
            in.offset = -20.0; in.duration = 30.0; in.docTime = 0.0; in.docPlaying = true;
            a = syncStep (in);
            expect (a.play);
            expectWithinAbsoluteError (a.seekTo, 20.0, 1e-9);
        }

        beginTest ("duration not known yet: plays from the playhead");
        {
            SyncInput in;
            in.docTime = 2.0; in.docPlaying = true;
            const auto a = syncStep (in);
            expect (a.play);
            expectWithinAbsoluteError (a.seekTo, 2.0, 1e-9);
        }

        // ------------------------------------------------------------ loop take
        beginTest ("a wrapped loop dropped the frames before the file's first frame");
        {
            scm::LoopPlan plan;
            plan.capacity = 48000;
            plan.written = 30000;
            expectEquals (plan.droppedAtStop(), (int64_t) 0);
            plan.written = 48000;
            expectEquals (plan.droppedAtStop(), (int64_t) 0);
            plan.written = 96000 + 123;
            expectEquals (plan.droppedAtStop(), (int64_t) 48123);
            scm::LoopPlan unlimited;
            unlimited.written = 1000000;
            expectEquals (unlimited.droppedAtStop(), (int64_t) 0);
        }

        // ------------------------------------------------------------ Android camera
        beginTest ("Android: the app's window is hardware accelerated, or the camera preview stays black (issue #145)");
        {
            // JUCE's Android camera preview is a TextureView: in a software-rendered
            // window it draws nothing and never gets its surface, so the preview,
            // the stills and the filming never start.
            const auto manifest = juce::File (SC_MOBILE_SOURCE_DIR).getChildFile ("android/app/src/main/AndroidManifest.xml");
            expect (manifest.existsAsFile(), manifest.getFullPathName());
            const auto xml = juce::XmlDocument::parse (manifest);
            expect (xml != nullptr, "the manifest parses");
            if (xml != nullptr)
            {
                const auto* app = xml->getChildByName ("application");
                expect (app != nullptr, "an <application> element");
                if (app != nullptr)
                {
                    expectEquals (app->getStringAttribute ("android:hardwareAccelerated", "true"), juce::String ("true"));
                    for (const auto* activity : app->getChildWithTagNameIterator ("activity"))
                        expectEquals (activity->getStringAttribute ("android:hardwareAccelerated", "true"), juce::String ("true"),
                                      activity->getStringAttribute ("android:name"));
                }
            }
        }
    }
};

static VideoTests videoTests;
} // namespace
