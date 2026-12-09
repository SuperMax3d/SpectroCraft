// SpectroCraft Mobile - markers (issue #174): Add Marker as on the desktop,
// Start / Stop Marker during a take (unlimited and loop), editing while
// recording, the Markers tab's controls, the views' tap pick, a marker's
// edges dragged by a finger, Undo as on the desktop, and the markers saved
// inside the WAV file (cue / adtl and the metadata chunk, no side file).
#include <JuceHeader.h>
#include "FileDoc.h"
#include "LiveAudio.h"
#include "MarkerTake.h"
#include "MarkersPane.h"
#include "MobileDocument.h"
#include "Recorder.h"
#include "TimeViewport.h"
#include "WaveformPane.h"
#include <cmath>
#include <cstdlib>

namespace
{
const Marker* byName (const std::vector<Marker>& list, const juce::String& name)
{
    for (const auto& m : list)
        if (m.name == name) return &m;
    return nullptr;
}

/** Feeds `seconds` of a quiet tone through the simulated device, polling the
    recorder as the app's timer does. */
void feed (scm::LiveAudio& audio, scm::Recorder& rec, double seconds)
{
    const int block = 480;   // 10 ms: the take time moves in exact steps
    std::vector<float> in ((size_t) block), outL ((size_t) block), outR ((size_t) block);
    static int64_t frame = 0;
    const int blocks = (int) std::lround (seconds * 48000.0 / block);
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < block; ++i) in[(size_t) i] = 0.1f * (float) std::sin (0.05 * (double) (frame + i));
        frame += block;
        const float* ins[] = { in.data() };
        float* outs[] = { outL.data(), outR.data() };
        audio.audioDeviceIOCallbackWithContext (ins, 1, outs, 2, block, {});
        rec.poll();
    }
}

const Marker* byId (const MarkerManager& m, int id)
{
    for (const auto& x : m.markers())
        if (x.id == id) return &x;
    return nullptr;
}

/** A finger on a view (one touch: the main mouse source). */
juce::MouseEvent finger (juce::Component& c, juce::Point<float> at, juce::Point<float> down, bool dragged)
{
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             &c, &c, now, down, now, 1, dragged);
}

/** A finger put down at `from`, moved to `to` in steps, lifted. */
void swipe (juce::Component& c, juce::Point<float> from, juce::Point<float> to)
{
    c.mouseDown (finger (c, from, from, false));
    for (int i = 1; i <= 8; ++i)
        c.mouseDrag (finger (c, from + (to - from) * ((float) i / 8.0f), from, true));
    c.mouseUp (finger (c, to, from, true));
}
} // namespace

class MarkerTests : public juce::UnitTest
{
public:
    MarkerTests() : juce::UnitTest ("markers (#174)", "SpectroCraftMobile") {}

    void runTest() override
    {
        beginTest ("Add Marker: a region over the selection, else a point at the playhead, named as on the desktop");
        {
            MarkerManager m;
            const int a = scm::markers::addAt (m, { 1.0, 2.5 }, 0.0);
            const int b = scm::markers::addAt (m, {}, 4.25);
            expectEquals ((int) m.count(), 2);
            const auto& l = m.markers();
            expect (l[0].id == a && l[0].name == "Marker 01" && l[0].start == 1.0 && l[0].end == 2.5);
            expect (l[1].id == b && l[1].name == "Marker 02" && l[1].start == 4.25 && l[1].end < 0.0);
            expect (l[0].colour == juce::Colours::yellow, "yellow, as on the desktop");
        }

        beginTest ("Start / Stop Marker: a region from start to stop; a stop at the start keeps a point");
        {
            MarkerManager m;
            scm::markers::Take take;
            const int id = take.start (m, 1.0);
            expect (take.isOpen() && take.openId() == id);
            expect (m.markers()[0].end < 0.0, "a point while it runs");
            take.stop (m, 3.5);
            expect (! take.isOpen());
            expect (m.markers()[0].start == 1.0 && m.markers()[0].end == 3.5);
            take.start (m, 5.0);
            take.stop (m, 5.0);
            expect (m.markers()[1].end < 0.0, "stopped at its start: a point");
            const int open = take.start (m, 6.0);
            take.forget (open);
            expect (! take.isOpen(), "a deleted open marker is forgotten");
        }

        beginTest ("while recording: the open marker runs to the write head");
        {
            MarkerManager m;
            scm::markers::Take take;
            take.start (m, 2.0);
            const auto shown = scm::markers::shownWhileRecording (m.markers(), take.openId(), 3.25, 0.0);
            expect (shown.size() == 1 && shown[0].start == 2.0 && shown[0].end == 3.25);
            expect (m.markers()[0].end < 0.0, "the marker itself is not changed");
        }

        beginTest ("loop take: markers shown in the loop window, split across the write position");
        {
            MarkerManager m;
            m.addPointMarker (12.0, "gone");          // before the window [15, 25]
            m.addPointMarker (17.0, "point");         // -> 7
            m.addRegionMarker (14.0, 22.0, "split");  // [15, 22] -> [5, 10] and [0, 2]
            m.addRegionMarker (21.0, 24.0, "inside"); // -> [1, 4]
            const int open = m.addPointMarker (23.0, "open");   // runs to 25 -> [3, 5]
            const auto shown = scm::markers::shownWhileRecording (m.markers(), open, 25.0, 10.0);
            expect (byName (shown, "gone") == nullptr);
            const auto* p = byName (shown, "point");
            expect (p != nullptr && std::abs (p->start - 7.0) < 1e-9 && p->end < 0.0);
            const auto* s = byName (shown, "split");
            expect (s != nullptr && std::abs (s->start - 5.0) < 1e-9 && std::abs (s->end - 10.0) < 1e-9);
            int pieces = 0;
            for (const auto& x : shown)
                if (s != nullptr && x.id == s->id)
                {
                    ++pieces;
                    if (x.name.isEmpty()) expect (x.start == 0.0 && std::abs (x.end - 2.0) < 1e-9, "the second piece");
                }
            expectEquals (pieces, 2);
            const auto* in = byName (shown, "inside");
            expect (in != nullptr && std::abs (in->start - 1.0) < 1e-9 && std::abs (in->end - 4.0) < 1e-9);
            const auto* o = byName (shown, "open");
            expect (o != nullptr && std::abs (o->start - 3.0) < 1e-9 && std::abs (o->end - 5.0) < 1e-9);
            // not wrapped yet: the take's times are the document's
            const auto early = scm::markers::shownWhileRecording (m.markers(), 0, 9.0, 10.0);
            const auto* e = byName (early, "gone");
            expect (e == nullptr, "12 s is after the write head at 9 s");
        }

        beginTest ("loop take stopped: the file's times");
        {
            MarkerManager m;
            m.addPointMarker (12.0, "gone");
            m.addRegionMarker (5.0, 10.0, "ended before");
            m.addPointMarker (17.0, "point");
            m.addRegionMarker (14.0, 22.0, "cut");
            const auto f = scm::markers::toFileTimes (m.markers(), 15.0);
            expect (byName (f, "gone") == nullptr && byName (f, "ended before") == nullptr);
            const auto* p = byName (f, "point");
            expect (p != nullptr && std::abs (p->start - 2.0) < 1e-9);
            const auto* c = byName (f, "cut");
            expect (c != nullptr && c->start == 0.0 && std::abs (c->end - 7.0) < 1e-9);
            expect (scm::markers::toFileTimes (m.markers(), 0.0).size() == 4, "nothing dropped: unchanged");
        }

        beginTest ("a tap on a marker's title band picks it");
        {
            MarkerManager m;
            const int region = m.addRegionMarker (1.0, 3.0, "Marker 01");
            const int point = m.addPointMarker (6.0, "Marker 02");
            const juce::Rectangle<float> plot (32.0f, 22.0f, 800.0f, 200.0f);
            const auto x = [plot] (double t) { return (double) plot.getX() + t * 100.0; };
            const auto at = [&] (double t, float dy) { return juce::Point<float> ((float) x (t), plot.getY() + dy); };
            expectEquals (scm::markers::pick (m.markers(), at (1.2, 12.0f), plot, x), region);
            expectEquals (scm::markers::pick (m.markers(), at (2.9, 4.0f), plot, x), region);
            expectEquals (scm::markers::pick (m.markers(), at (6.1, 12.0f), plot, x), point);
            expectEquals (scm::markers::pick (m.markers(), at (1.2, 120.0f), plot, x), 0);   // below the band: a normal tap
            expectEquals (scm::markers::pick (m.markers(), at (4.5, 12.0f), plot, x), 0);    // between the markers
            juce::Image img (juce::Image::ARGB, 900, 260, true);
            {
                juce::Graphics g (img);
                scm::markers::draw (g, m.markers(), plot, x);
            }
            const auto yellowNear = [&img] (double px, int y)
            {
                for (int xx = (int) px - 1; xx <= (int) px + 1; ++xx)
                {
                    const auto c = img.getPixelAt (xx, y);
                    if (c.getAlpha() > 40 && c.getRed() > 150 && c.getGreen() > 150 && c.getBlue() < 100) return true;
                }
                return false;
            };
            expect (yellowNear (x (1.0), 150) && yellowNear (x (3.0), 150), "yellow lines down the plot at the region's ends");
            expect (yellowNear (x (6.0), 150), "a yellow line at the point");
            expect (! yellowNear (x (4.5), 150), "nothing between the markers");
        }

        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("scm-markers-" + juce::String (juce::Random::getSystemRandom().nextInt (1 << 30)));
        dir.createDirectory();
        setenv ("SC_MOBILE_RECORDINGS", dir.getFullPathName().toRawUTF8(), 1);
        scm::LiveAudio audio;
        audio.simulateDevice (48000.0, 1);
        scm::MobileDocument doc;
        scm::Recorder rec (audio, doc);
        scm::MarkersPane pane (doc);
        pane.isRecording = [&rec] { return rec.isRecording(); };
        pane.takeTime = [&rec] { return rec.elapsed(); };
        pane.setSize (390, 300);

        // MainScreen::stopRecording, without the screen
        const auto stopTake = [&]
        {
            pane.takeStopping();
            juce::String err;
            rec.stop (err, [&]
            {
                if (auto* d = doc.doc(); d != nullptr && rec.droppedSeconds() > 0.0)
                    d->markers.restore (scm::markers::toFileTimes (d->markers.markers(), rec.droppedSeconds()));
            });
            pane.refresh();
        };

        beginTest ("no document: no marker, no fields");
        expect (pane.selectedId() == 0 && ! pane.editorShown());

        beginTest ("recording: Start Marker, rename and retime while recording, Stop Marker");
        {
            juce::String err;
            rec.setMode (scm::Recorder::Mode::Unlimited, 0.0);
            expect (rec.start ({}, err), err);
            pane.takeStarted();
            expectEquals (pane.addButtonText(), juce::String ("Start Marker"));
            feed (audio, rec, 1.0);
            pane.pressAdd();
            expectEquals (pane.addButtonText(), juce::String ("Stop Marker"));
            expect (pane.take().isOpen() && pane.selectedId() == pane.take().openId());
            expect (pane.editorShown(), "the open marker can be edited");
            expect (pane.draggableId() == 0, "no edge dragging in the views while recording");
            feed (audio, rec, 0.5);
            pane.renameSelected ("Engine start", "cold, first try");
            pane.retimeSelected (0.9, 5.0);   // the end of a running marker is Stop Marker's
            feed (audio, rec, 0.5);
            pane.pressAdd();   // Stop Marker at 2.0 s
            expectEquals (pane.addButtonText(), juce::String ("Start Marker"));
            feed (audio, rec, 0.5);
            pane.pressAdd();   // a second one at 2.5 s, still open when the take stops at 3.0 s
            feed (audio, rec, 0.5);
            stopTake();
            expectEquals (pane.addButtonText(), juce::String ("Add Marker"));
            const auto& l = doc.doc()->markers.markers();
            expectEquals ((int) l.size(), 2);
            if (l.size() == 2)
            {
                expect (l[0].name == "Engine start" && l[0].comment == "cold, first try");
                expectWithinAbsoluteError (l[0].start, 0.9, 1e-6);
                expectWithinAbsoluteError (l[0].end, 2.0, 1e-6);
                expect (l[1].name == "Marker 02");
                expectWithinAbsoluteError (l[1].start, 2.5, 1e-6);
                expectWithinAbsoluteError (l[1].end, 3.0, 1e-6);   // closed by the end of the take
            }
            expect (doc.hasUnsavedChanges());
        }

        beginTest ("saved inside the WAV file: cue / adtl and the metadata chunk, no side file");
        {
            juce::String err;
            expect (doc.save (err), err);
            const auto wav = doc.file();
            expect (wav.existsAsFile());
            const auto files = dir.findChildFiles (juce::File::findFiles, false, "*");
            for (const auto& f : files)
                expect (f == wav, "no side file: " + f.getFileName());
            MarkerManager cue;
            expect (cue.loadFromWavFile (wav, 48000.0), "the cue / adtl chunks hold the markers");
            expectEquals ((int) cue.count(), 2);
            if (cue.count() == 2)
            {
                expectEquals (cue.markers()[0].name, juce::String ("Engine start"));
                expectWithinAbsoluteError (cue.markers()[0].end, 2.0, 1e-4);
            }
            FileDoc back;
            expect (back.load (wav));
            expectEquals ((int) back.markers.count(), 2);
            if (back.markers.count() == 2)
            {
                expectEquals (back.markers.markers()[0].comment, juce::String ("cold, first try"));
                expectWithinAbsoluteError (back.markers.markers()[1].start, 2.5, 1e-6);
            }
            expect (doc.open (wav, err), err);
            pane.refresh();
            expectEquals ((int) doc.doc()->markers.count(), 2, "an opened file shows its markers");
        }

        beginTest ("not recording: Add Marker over the selection, select, retime, delete");
        {
            expectEquals (pane.addButtonText(), juce::String ("Add Marker"));
            doc.setSelection ({ 0.25, 0.75 });
            pane.pressAdd();
            const int id = pane.selectedId();
            const auto& l = doc.doc()->markers.markers();
            const auto* m = [&] () -> const Marker* { for (auto& x : l) if (x.id == id) return &x; return nullptr; } ();
            expect (m != nullptr && m->name == "Marker 03" && m->start == 0.25 && m->end == 0.75);
            doc.setSelection ({});
            doc.setPlayhead (2.75);
            pane.pressAdd();
            expect (pane.selectedId() != id);
            pane.select (id);
            expect (doc.selection() == juce::Range<double> (0.25, 0.75), "picking a marker selects its range");
            {
                // a short Markers tab with the fields shown: the selected row
                // stays in sight
                pane.select (l.back().id);   // the last row
                pane.setSize (390, scm::MarkersPane::kHeaderH + scm::MarkersPane::kRowH + scm::MarkersPane::kEditorH);
                auto* lb = [&pane] () -> juce::ListBox* { for (auto* c : pane.getChildren()) if (auto* l = dynamic_cast<juce::ListBox*> (c)) return l; return nullptr; } ();
                expect (lb != nullptr);
                if (lb != nullptr)
                {
                    const int row = lb->getSelectedRow();
                    expect (row >= 0 && lb->getRowPosition (row, true).getY() >= 0
                                && lb->getRowPosition (row, true).getBottom() <= lb->getHeight(),
                            "the selected row is in sight");
                    expect (row == (int) l.size() - 1);
                }
                pane.setSize (390, 300);
                pane.select (id);
            }
            pane.retimeSelected (0.5, 9.0);   // clamped to the file
            const auto* r = [&] () -> const Marker* { for (auto& x : l) if (x.id == id) return &x; return nullptr; } ();
            expect (r != nullptr && r->start == 0.5 && std::abs (r->end - doc.duration()) < 1e-9);
            pane.retimeSelected (1.0, std::nullopt);
            r = [&] () -> const Marker* { for (auto& x : l) if (x.id == id) return &x; return nullptr; } ();
            expect (r != nullptr && r->start == 1.0 && r->end < 0.0, "no end: a point");
            expect (doc.selection().isEmpty() && std::abs (doc.playhead() - 1.0) < 1e-9, "the playhead follows a point");
            // Length, as the desktop's: the end moves; 0 makes a point
            pane.setSelectedLength (0.5);
            r = byId (doc.doc()->markers, id);
            expect (r != nullptr && r->start == 1.0 && std::abs (r->end - 1.5) < 1e-9);
            expect (pane.lengthShown() && std::abs (*pane.lengthShown() - 0.5) < 1e-9 && pane.endShown()
                        && std::abs (*pane.endShown() - 1.5) < 1e-9, "the fields show the new times");
            expect (doc.selection() == juce::Range<double> (1.0, 1.5), "the selection follows the marker");
            pane.setSelectedLength (0.0);
            r = byId (doc.doc()->markers, id);
            expect (r != nullptr && r->end < 0.0 && ! pane.endShown(), "Length 0: a point");
            const int before = (int) l.size();
            pane.deleteSelected();
            expectEquals ((int) doc.doc()->markers.count(), before - 1);
            expect (pane.selectedId() == 0 && ! pane.editorShown());
        }

        beginTest ("a finger on the selected marker's handle drags its edge; elsewhere it selects time");
        {
            scm::TimeViewport view;
            view.setDuration (doc.duration(), false);
            view.setRange (0.0, 3.0);
            scm::WaveformPane wave (doc, view);
            wave.setSize (scm::WaveformPane::kAxisW + 400, scm::WaveformPane::kRulerH + 178);
            int ended = 0;
            wave.markersToShow = [&doc] { return doc.doc()->markers.markers(); };
            wave.onMarkerTapped = [&pane] (int i) { pane.select (i); };
            wave.draggableMarker = [&pane] { return pane.draggableId(); };
            wave.onMarkerEdgeDrag = [&pane] (int i, scm::markers::Edge e, double t) { return pane.dragEdge (i, e, t); };
            wave.onMarkerEdgeDragEnd = [&ended] (int) { ++ended; };
            const juce::Rectangle<float> plot ((float) scm::WaveformPane::kAxisW, (float) scm::WaveformPane::kRulerH, 400.0f, 178.0f);
            const auto x = [&view, plot] (double t) { return (float) view.timeToX (t, plot); };
            const float handleY = plot.getY() + 34.0f;   // the handles hang under the title band
            const double px = 3.0 / 400.0;               // one pixel's time

            doc.setSelection ({ 1.0, 2.0 });
            pane.pressAdd();
            const int id = pane.selectedId();
            expect (pane.draggableId() == id, "the selected marker's edges can be dragged");

            swipe (wave, { x (2.0), handleY }, { x (2.5), handleY });
            const auto* m = byId (doc.doc()->markers, id);
            expect (m != nullptr && std::abs (m->start - 1.0) < 1e-9 && std::abs (m->end - 2.5) < 2 * px, "the end moved");
            expect (std::abs (doc.selection().getEnd() - 2.5) < 2 * px && std::abs (doc.selection().getStart() - 1.0) < 1e-9,
                    "the selection follows the marker");
            expect (ended == 1 && pane.endShown() && std::abs (*pane.endShown() - m->end) < 1e-9, "the Markers tab shows it");
            expect (doc.hasUnsavedChanges(), "a change to save");

            swipe (wave, { x (1.0), handleY }, { x (2.8), handleY });   // the start dragged past the end
            m = byId (doc.doc()->markers, id);
            expect (m != nullptr && std::abs (m->start - 2.5) < 2 * px && std::abs (m->end - 2.8) < 2 * px,
                    "the edges change places: the finger holds the end");

            const auto before = *m;
            swipe (wave, { x (0.3), handleY }, { x (0.6), handleY });   // away from the edges
            m = byId (doc.doc()->markers, id);
            expect (m != nullptr && m->start == before.start && m->end == before.end, "the marker stays");
            expect (std::abs (doc.selection().getStart() - 0.3) < 2 * px && std::abs (doc.selection().getEnd() - 0.6) < 2 * px,
                    "a time selection");
            swipe (wave, { x (before.end), plot.getY() + 120.0f }, { x (1.2), plot.getY() + 120.0f });   // under the handles
            m = byId (doc.doc()->markers, id);
            expect (m != nullptr && m->end == before.end, "below the handles a finger selects time");

            pane.select (id);
            const auto savedRecording = pane.isRecording;
            pane.isRecording = [] { return true; };
            expect (pane.draggableId() == 0);
            swipe (wave, { x (before.end), handleY }, { x (0.5), handleY });
            m = byId (doc.doc()->markers, id);
            expect (m != nullptr && m->end == before.end, "not while recording");
            pane.isRecording = savedRecording;

            // a tap on a handle (no move) picks its marker: its range is the selection again
            doc.setSelection ({});
            wave.mouseDown (finger (wave, { x (before.start), handleY }, { x (before.start), handleY }, false));
            wave.mouseUp (finger (wave, { x (before.start), handleY }, { x (before.start), handleY }, false));
            m = byId (doc.doc()->markers, id);
            expect (pane.selectedId() == id && m != nullptr && m->start == before.start && m->end == before.end
                        && doc.selection() == juce::Range<double> (before.start, before.end));
        }

        beginTest ("Undo as on the desktop: an edit's markers come back with it; a marker's change is not a step");
        {
            expect (! doc.canUndo(), "adding, moving and deleting markers made no undo step");
            auto& mm = doc.doc()->markers;
            const int id = mm.addRegionMarker (2.0, 2.5, "Shifted");
            const auto withNew = mm.markers();
            doc.setSelection ({ 0.5, 1.0 });
            juce::String err;
            expect (doc.deleteSelection (err), err);
            const auto* m = byId (mm, id);
            expect (m != nullptr && std::abs (m->start - 1.5) < 1e-6 && std::abs (m->end - 2.0) < 1e-6, "the delete moved it");
            expect (doc.undo());
            expectEquals ((int) mm.count(), (int) withNew.size());
            m = byId (mm, id);
            expect (m != nullptr && std::abs (m->start - 2.0) < 1e-6 && std::abs (m->end - 2.5) < 1e-6, "Undo brings it back");
            expect (doc.redo());
            m = byId (mm, id);
            expect (m != nullptr && std::abs (m->start - 1.5) < 1e-6, "Redo moves it again");
            expect (doc.undo());
            doc.setSelection ({ 1.8, 2.2 });
            expect (doc.cropToSelection (err), err);
            m = byId (mm, id);
            expect (m != nullptr && std::abs (m->start - 0.2) < 1e-6 && std::abs (m->end - 0.4) < 1e-6, "the crop trimmed it");
            expect (doc.undo());
            m = byId (mm, id);
            expect (m != nullptr && std::abs (m->start - 2.0) < 1e-6 && std::abs (m->end - 2.5) < 1e-6, "Undo of the crop too");
            expectEquals ((int) mm.count(), (int) withNew.size(), "the markers the crop dropped are back");
            mm.removeMarker (id);
            pane.refresh();
        }

        beginTest ("loop take: a marker kept in the saved loop at the file's times");
        {
            juce::String err;
            rec.setMode (scm::Recorder::Mode::Loop, 2.0);
            expect (rec.start ({}, err), err);
            pane.takeStarted();
            feed (audio, rec, 0.5);
            pane.pressAdd();          // 0.5 s: dropped with the take's first second
            pane.pressAdd();
            feed (audio, rec, 0.7);
            pane.pressAdd();          // 1.2 s .. 2.6 s -> 0.2 s .. 1.6 s in the file
            feed (audio, rec, 1.4);
            pane.pressAdd();
            feed (audio, rec, 0.4);   // the take lasts 3.0 s; the file keeps 1.0 .. 3.0
            stopTake();
            expectWithinAbsoluteError (rec.droppedSeconds(), 1.0, 1e-6);
            const auto& l = doc.doc()->markers.markers();
            expectEquals ((int) l.size(), 1);
            if (l.size() == 1)
            {
                expectWithinAbsoluteError (l[0].start, 0.2, 1e-6);
                expectWithinAbsoluteError (l[0].end, 1.6, 1e-6);
            }
        }

        unsetenv ("SC_MOBILE_RECORDINGS");
        dir.deleteRecursively();
    }
};

static MarkerTests markerTests;
