// Issue #237 (Max): Record goes into the open file, from the playhead, in the
// file's channels and rate (Application::startRecording / pullRecFrames /
// writeRecFrames / stopRecording; include/RecordTake.h); stopping is one undo
// step. Recording Options > Record into a New File brings the old way back.
// Uses the fake recorder plugin (tests/plugins/fake_rec): "dev2ch" = 8 kHz,
// 440 Hz on channel 1 and silence on channel 2; "dev4ch" = 16 kHz, 100 / 200
// / 300 / 400 Hz. Included by tests/UnitTests.cpp.

namespace rec237
{
    // The frequency of a sine from its zero crossings (rising ones).
    static double frequencyOf (const std::vector<float>& x, double rate)
    {
        int first = -1, last = -1, n = 0;
        for (size_t i = 1; i < x.size(); ++i)
            if (x[i - 1] < 0.0f && x[i] >= 0.0f)
            {
                if (first < 0) first = (int) i;
                last = (int) i;
                ++n;
            }
        return n >= 2 ? (n - 1) * rate / (double) (last - first) : 0.0;
    }

    static std::vector<float> read (AudioEngine& eng, int ch, int64_t start, int64_t count)
    {
        std::vector<float> v ((size_t) std::max<int64_t> (0, count), 0.0f);
        if (count > 0) eng.readSamples (ch, start, count, v.data());
        return v;
    }

    // A file whose samples say where they are: channel c, frame n -> a ramp.
    static float marker (int c, int64_t n) { return (float) ((double) (n % 1000) / 4000.0 + 0.3 * c - 0.1); }

    static bool sameAsMarker (AudioEngine& eng, int ch, int64_t from, int64_t to)
    {
        const auto v = read (eng, ch, from, to - from);
        for (int64_t i = 0; i < (int64_t) v.size(); ++i)
            if (std::abs (v[(size_t) i] - marker (ch, from + i)) > 1e-6f) return false;
        return true;
    }

    static void recordFor (Application& app, int64_t frames)
    {
        scDriveRecordingUntil (app, [&] { return app.recording.framesRecorded >= frames; });
        app.stopRecording();
    }
}

static void testRecordTakeHelpers237()
{
    // Channels: a picked device channel, or the device's channels in order.
    const std::vector<float> four { 1, 2, 3, 4, 5, 6, 7, 8 };   // 2 frames x 4 channels
    std::vector<float> out;
    sc::rec::mapChannels (four.data(), 4, 2, 1, -1, out);
    CHECK ((out == std::vector<float> { 1, 5 }), "#237: mono file: the device's first channel");
    sc::rec::mapChannels (four.data(), 4, 2, 2, 2, out);
    CHECK ((out == std::vector<float> { 3, 3, 7, 7 }), "#237: a picked channel goes to every channel");
    const std::vector<float> mono { 1, 2 };
    sc::rec::mapChannels (mono.data(), 1, 2, 3, -1, out);
    CHECK ((out == std::vector<float> { 1, 1, 1, 2, 2, 2 }), "#237: more file channels than device ones: the last one repeated");

    // Same rate: copied as is.
    sc::rec::StreamResampler r;
    r.reset (2, 48000.0, 48000.0);
    out.clear();
    r.process (four.data(), 4, out);   // 4 frames of 2 channels
    CHECK (! r.converts() && out == four, "#237: same rate: unchanged");

    // 8 kHz -> 44.1 kHz in uneven blocks: one stream, the sine kept.
    for (const double outRate : { 44100.0, 6000.0 })
    {
        r.reset (1, 8000.0, outRate);
        std::vector<float> in (8000);
        for (size_t i = 0; i < in.size(); ++i) in[i] = (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) i / 8000.0);
        out.clear();
        size_t at = 0;
        for (const size_t block : { 7, 333, 1000, 1, 2659 })
        {
            r.process (in.data() + at, (int64_t) block, out);
            at += block;
        }
        r.process (in.data() + at, (int64_t) (in.size() - at), out);
        r.flush (out);
        const double expectFrames = (double) in.size() * outRate / 8000.0;
        CHECK (std::abs ((double) out.size() - expectFrames) <= 2.0,
               "#237: " + juce::String (outRate) + " Hz: the take's length in the new rate: " + juce::String ((int) out.size()));
        double worst = 0.0;
        for (size_t i = 10; i + 10 < out.size(); ++i)
            worst = std::max (worst, std::abs ((double) out[i] - std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * (double) i / outRate)));
        CHECK (worst < (outRate > 8000.0 ? 0.02 : 0.05), "#237: " + juce::String (outRate) + " Hz: the sine is the same sine: " + juce::String (worst, 4));
    }
}

static void testRecordIntoFile237()
{
    using namespace rec237;
    if (scFakeRecorderOrSkip ("record into the open file (#237)") == nullptr) return;
    const int assertsBefore = scAssertCounter().count.load();

    // 1. A mono 8 kHz file, from the playhead, inside the file.
    const juce::File wav = makeTempFile ("record237.wav");
    writeWav (wav, 1, 8000.0, 8000 * 12, [] (int c, int64_t n, double) { return marker (c, n); });
    {
        Application app;
        app.recording.pluginId = "fake";
        app.recording.deviceId = "dev2ch";
        app.recording.channels = 2;
        app.recording.rate = 8000.0;
        app.recording.bitDepth = 32;
        app.recording.newFile = false;
        app.setRecordingMode (Application::RecordingState::Mode::Unlimited);
        CHECK (app.openFile (wav), "#237: open a mono file");
        auto& eng = app.audioEngine();
        const size_t docsBefore = app.docs.size();
        const int64_t fileLen = eng.numSamples();
        app.setPlayhead (0.5);
        std::string err;
        CHECK (app.startRecording (&err), "#237: start: " + err);
        if (! app.recording.active) return;
        CHECK (app.recDoc() == app.doc() && app.docs.size() == docsBefore && app.recording.intoFile,
               "#237: no new document: the take goes into the open file");
        recordFor (app, 4000);
        const int64_t take = app.recording.framesRecorded;
        CHECK (take >= 4000 && 4000 + take < fileLen, "#237: half a second or more recorded, inside the file: " + juce::String (take));
        CHECK (eng.numChannels() == 1 && std::abs (eng.sampleRate() - 8000.0) < 1e-9 && eng.numSamples() == fileLen,
               "#237: still one channel at 8 kHz, same length (the take stayed inside)");
        CHECK (sameAsMarker (eng, 0, 0, 4000), "#237: before the playhead: unchanged");
        CHECK (sameAsMarker (eng, 0, 4000 + take, fileLen), "#237: after the take: unchanged");
        const auto got = read (eng, 0, 4000, take);
        CHECK (std::abs (frequencyOf (got, 8000.0) - 440.0) < 2.0, "#237: the take is the device's first channel (440 Hz): "
                                                                        + juce::String (frequencyOf (got, 8000.0), 1));
        CHECK (std::abs (app.playhead - (4000.0 + (double) take) / 8000.0) < 1e-9, "#237: the playhead ends at the take's end");
        CHECK (app.doc()->undo.canUndo() && app.doc()->undo.lastRecorded().description == "Record", "#237: one undo step, Record");
        app.undoSteps (1);
        CHECK (eng.numSamples() == fileLen && sameAsMarker (eng, 0, 0, fileLen), "#237: Undo puts the file back as it was");
        app.redoSteps (1);
        CHECK (std::abs (frequencyOf (read (eng, 0, 4000, take), 8000.0) - 440.0) < 2.0 && eng.numSamples() == fileLen,
               "#237: Redo brings the take back");

        // 2. Past the end: the file grows; undo gives its length back.
        app.undoSteps (1);
        app.setPlayhead (11.75);
        err.clear();
        CHECK (app.startRecording (&err), "#237: start near the end: " + err);
        recordFor (app, 6000);
        const int64_t take2 = app.recording.framesRecorded;
        CHECK (eng.numSamples() == 94000 + take2, "#237: the file grows by what ran past its end: " + juce::String (eng.numSamples()));
        CHECK (sameAsMarker (eng, 0, 0, 94000), "#237: before the playhead: unchanged");
        app.undoSteps (1);
        CHECK (eng.numSamples() == fileLen && sameAsMarker (eng, 0, 0, fileLen), "#237: Undo: the old length and samples");

        // 3. Loop Mode inside the file: 0.25 s from the playhead, over and over.
        app.setRecordingMode (Application::RecordingState::Mode::Loop, 0.25);
        app.setPlayhead (0.5);
        err.clear();
        CHECK (app.startRecording (&err), "#237: loop start: " + err);
        recordFor (app, 5000);
        CHECK (eng.numSamples() == fileLen && sameAsMarker (eng, 0, 0, 4000) && sameAsMarker (eng, 0, 6000, fileLen),
               "#237: Loop Mode: only the loop's quarter second changed");
        CHECK (std::abs (frequencyOf (read (eng, 0, 4000, 2000), 8000.0) - 440.0) < 3.0, "#237: the loop holds the take");
        app.undoSteps (1);
        CHECK (sameAsMarker (eng, 0, 0, fileLen), "#237: Undo after a loop");
        app.setRecordingMode (Application::RecordingState::Mode::Unlimited);

        // 4. Record into a New File: the old way.
        app.recording.newFile = true;
        err.clear();
        CHECK (app.startRecording (&err), "#237: new-file start: " + err);
        CHECK (app.recDoc() != nullptr && app.docs.size() == docsBefore + 1 && app.doc()->name.startsWith ("Recording_")
                   && app.audioEngine().numChannels() == 2,
               "#237: Record into a New File: a new two-channel document");
        app.stopRecording();
        app.recording.newFile = false;
    }

    // 5. A stereo 44.1 kHz file from the 4-channel 16 kHz device: channels in
    //    order, resampled; then one picked channel in both.
    const juce::File st = makeTempFile ("record237_st.wav");
    writeWav (st, 2, 44100.0, 44100, [] (int c, int64_t n, double) { return marker (c, n); });
    {
        Application app;
        app.recording.pluginId = "fake";
        app.recording.deviceId = "dev4ch";
        app.recording.channels = 4;
        app.recording.rate = 16000.0;
        app.recording.bitDepth = 32;
        app.recording.newFile = false;
        app.setRecordingMode (Application::RecordingState::Mode::Unlimited);
        CHECK (app.openFile (st), "#237: open a stereo 44.1 kHz file");
        auto& eng = app.audioEngine();
        app.setPlayhead (0.0);
        std::string err;
        CHECK (app.startRecording (&err), "#237: stereo start: " + err);
        recordFor (app, 22050);
        const int64_t take = app.recording.framesRecorded;
        CHECK (eng.numChannels() == 2 && std::abs (eng.sampleRate() - 44100.0) < 1e-9 && std::abs (app.recording.rate - 16000.0) < 1e-9,
               "#237: the file keeps its two channels and 44.1 kHz; the chosen device rate is unchanged");
        const auto l = read (eng, 0, 0, std::min<int64_t> (take, 44100));
        const auto r = read (eng, 1, 0, std::min<int64_t> (take, 44100));
        CHECK (std::abs (frequencyOf (l, 44100.0) - 100.0) < 1.5 && std::abs (frequencyOf (r, 44100.0) - 200.0) < 1.5,
               "#237: device channels 1 and 2, resampled to 44.1 kHz: " + juce::String (frequencyOf (l, 44100.0), 1) + " / "
                   + juce::String (frequencyOf (r, 44100.0), 1) + " Hz");
        app.undoSteps (1);
        app.recording.channelMode = 3;   // Channel 3 only (300 Hz)
        app.setPlayhead (0.0);           // the last take left it at its end
        err.clear();
        CHECK (app.startRecording (&err), "#237: picked channel start: " + err);
        recordFor (app, 22050);
        const int64_t take2 = std::min<int64_t> (app.recording.framesRecorded, 44100);
        const double f0 = frequencyOf (read (eng, 0, 0, take2), 44100.0), f1 = frequencyOf (read (eng, 1, 0, take2), 44100.0);
        CHECK (std::abs (f0 - 300.0) < 2.0 && std::abs (f1 - 300.0) < 2.0,
               "#237: the picked device channel in both of the file's channels: " + juce::String (f0, 1) + " / " + juce::String (f1, 1) + " Hz");
        app.recording.channelMode = 0;
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "#237: no JUCE assertion");
    wav.deleteFile();
    st.deleteFile();
}
