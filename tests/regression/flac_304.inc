// Issue #304 (Max): what happens to a 32-bit float file saved as FLAC?
//  - Before: 16 bits, cut at 0 dBFS without a word, the metadata in a sidecar.
//  - Now: 24 bits; a signal above 0 dBFS is divided by a power of two, the
//    factor is in the file (SPECTROCRAFT_SCALE) and is multiplied back on
//    reading; the metadata (the WAV's RIFF chunks) is in the FLAC; its tags
//    and pictures are kept.
// SC_FLAC304_KEEP=<folder> keeps the files, to check them with other tools
// (flac -t, metaflac --list, flac -d --keep-foreign-metadata).
// Included by tests/UnitTests.cpp (uses CHECK, makeTempFile, writeWav).

namespace flac304
{
inline float sampleOf (int ch, int64_t n)
{
    return (ch == 0 ? 3.7f : 0.4f) * std::sin ((float) n * (0.031f + 0.01f * (float) ch)) + 0.01f * std::sin ((float) n * 1.7f);
}

/** The largest difference between an open engine and fn (ch, n). */
template <typename Fn>
double worstError (const AudioEngine& e, Fn&& fn)
{
    double worst = 0.0;
    std::vector<float> row ((size_t) e.numSamples());
    for (int ch = 0; ch < e.numChannels(); ++ch)
    {
        if (! e.readSamples (ch, 0, e.numSamples(), row.data())) return 1e9;
        for (int64_t n = 0; n < e.numSamples(); ++n)
            worst = std::max (worst, (double) std::abs (row[(size_t) n] - fn (ch, n)));
    }
    return worst;
}

/** The bytes of the audio frames: everything after the metadata blocks. */
inline juce::MemoryBlock audioBytes (const juce::File& f)
{
    juce::FileInputStream in (f);
    std::vector<sc::flac::Block> blocks;
    juce::int64 audio = 0;
    juce::MemoryBlock out;
    if (sc::flac::readBlocks (in, blocks, nullptr, &audio) && in.setPosition (audio)) in.readIntoMemoryBlock (out);
    return out;
}

inline juce::String commentsOf (const juce::File& f)
{
    juce::String out;
    for (const auto& b : sc::flac::tagBlocks (f))
        if (b.type == 4)
            for (char c : b.data) out += (c >= 32 && c < 127) ? juce::String::charToString ((juce::juce_wchar) c) : juce::String ("|");
    return out;
}

/** The peak another program reads: JUCE's own FLAC reader, which knows
    nothing of the scale. */
inline float plainPeak (const juce::File& f)
{
    std::unique_ptr<juce::AudioFormatReader> r (juce::FlacAudioFormat().createReaderFor (new juce::FileInputStream (f), true));
    if (r == nullptr) return -1.0f;
    juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
    r->read (&b, 0, b.getNumSamples(), 0, true, true);
    return b.getMagnitude (0, b.getNumSamples());
}

inline void keep (const juce::File& f)
{
    const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_FLAC304_KEEP", {});
    if (dir.isEmpty()) return;
    juce::File (dir).createDirectory();
    f.copyFileTo (juce::File (dir).getChildFile (f.getFileName()));
}

inline sc::flac::Block tagBlock (const std::vector<std::string>& entries)
{
    auto u32 = [] (size_t v) { std::string s; for (int i = 0; i < 4; ++i) s.push_back ((char) ((v >> (8 * i)) & 255)); return s; };
    std::string d = u32 (4) + "test" + u32 (entries.size());
    for (const auto& e : entries) d += u32 (e.size()) + e;
    return { 4, d };
}
} // namespace flac304

// The level: above 0 dBFS it comes back, 24-bit samples come back the same.
static void testFlacLevel304()
{
    using namespace flac304;
    progress ("regression #304: the level of a float file saved as FLAC");
    CHECK (sc::flac::scaleFor (-1.0f, 1.0f) == 1.0 && sc::flac::scaleFor (-0.2f, 1.0001f) == 2.0
               && sc::flac::scaleFor (-3.8f, 0.0f) == 4.0 && sc::flac::scaleFor (-1.0f, 5000.0f) == 8192.0 && sc::flac::scaleFor (0.0f, 0.0f) == 1.0,
           "#304: the scale is the smallest power of two that fits");
    const juce::File wav = makeTempFile ("flac304_loud.wav"), flac = makeTempFile ("flac304_loud.flac");
    const int64_t len = 300001;   // more than one block of the writer
    writeWav (wav, 2, 48000.0, len, [] (int ch, int64_t n, double) { return sampleOf (ch, n); });
    AudioEngine e;
    CHECK (e.loadFile (wav) && e.saveFileAs (flac), "#304: a file peaking at +11 dBFS saved as FLAC");
    const float peak = plainPeak (flac);
    CHECK (peak > 0.9f && peak < 0.94f, "#304: other programs read it unclipped, 4 times lower: peak " + juce::String (peak, 4));
    CHECK (commentsOf (flac).contains ("SPECTROCRAFT_SCALE=4"), "#304: the factor is in the file: " + commentsOf (flac));
    AudioEngine back;
    CHECK (back.loadFile (flac) && back.numChannels() == 2 && back.numSamples() == len && back.sampleRate() == 48000.0, "#304: reopened");
    const double err = worstError (back, sampleOf);
    CHECK (err <= 4.0 * 0.5 / 8388608.0 + 1e-9, "#304: at its own level, within half a 24-bit step: " + juce::String (err * 1e9, 1) + "e-9");
    // streamed instead of in memory, read from the middle
    AudioEngine streamed;
    streamed.setMaxInMemorySampleChannels (1000);
    CHECK (streamed.loadFile (flac) && ! streamed.fullyInMemory(), "#304: streamed");
    std::vector<float> some (5000);
    double worst = 0.0;
    for (const int64_t at : { (int64_t) 200000, (int64_t) 1234, (int64_t) 295000 })
    {
        CHECK (streamed.readSamples (0, at, 5000, some.data()), "#304: read from the middle");
        for (int i = 0; i < 5000; ++i) worst = std::max (worst, (double) std::abs (some[(size_t) i] - sampleOf (0, at + i)));
    }
    CHECK (worst < 1e-6, "#304: streamed at its own level too: " + juce::String (worst * 1e9, 1) + "e-9");
    // a streamed file saved as FLAC
    const juce::File again = makeTempFile ("flac304_again.flac");
    CHECK (streamed.saveFileAs (again) && audioBytes (again) == audioBytes (flac), "#304: saved again while streamed: the same frames");
    sc::MergeSource m;
    CHECK (sc::readMergeSource (flac, 0.0, m) && m.data.size() == 2 && std::abs (m.data[0][50] - sampleOf (0, 50)) < 1e-6f,
           "#304: merged at its own level");
    keep (flac);

    // Every 24-bit value is kept, the extremes included, and a level under
    // 0 dBFS adds no factor.
    const juce::File grid = makeTempFile ("flac304_grid.wav"), gridFlac = makeTempFile ("flac304_grid.flac");
    auto gridAt = [] (int, int64_t n, double) -> float
    {
        if (n < 2) return n == 0 ? -1.0f : 8388607.0f / 8388608.0f;
        return (float) ((n * 7919) % 16777216 - 8388608) / 8388608.0f;
    };
    writeWav (grid, 1, 44100.0, 100000, gridAt);
    AudioEngine g, gBack;
    CHECK (g.loadFile (grid) && g.saveFileAs (gridFlac) && gBack.loadFile (gridFlac), "#304: a 24-bit signal saved and reopened");
    CHECK (worstError (gBack, [&] (int ch, int64_t n) { return gridAt (ch, n, 0.0); }) == 0.0, "#304: bit for bit");
    CHECK (! commentsOf (gridFlac).contains ("SPECTROCRAFT_SCALE"), "#304: no factor when the signal fits");

    // What FLAC cannot hold is refused with the reason, the target left alone.
    const juce::File many = makeTempFile ("flac304_many.wav"), manyFlac = makeTempFile ("flac304_many.flac");
    writeWav (many, 9, 48000.0, 1000, [] (int, int64_t, double) { return 0.1f; });
    manyFlac.replaceWithText ("untouched");
    const juce::File store = makeTempFile ("flac304.recent");
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (many), "#304: 9 channels open");
        std::string why;
        CHECK (! app.saveDocument (*app.doc(), manyFlac, true, &why) && juce::String (why).contains ("8 channels at most and this one has 9")
                   && manyFlac.loadFileAsString() == "untouched" && app.doc()->file == many,
               "#304: 9 channels do not fit in a FLAC, the message says so: " + juce::String (why));
    }
    CHECK (sc::flac::limitNote (8, 192000.0).isEmpty() && sc::flac::limitNote (1, 44100.5).isNotEmpty()
               && sc::flac::limitNote (1, 88200.0).isEmpty() && sc::flac::limitNote (1, 96001.0).isNotEmpty(), "#304: FLAC's sample rates");

    // AIFF: 24 bits too (JUCE's default is 16).
    const juce::File aiff = makeTempFile ("flac304.aiff");
    AudioEngine a, aBack;
    CHECK (a.loadFile (grid) && a.saveFileAs (aiff) && aBack.loadFile (aiff), "#304: AIFF saved and reopened");
    CHECK (worstError (aBack, [&] (int ch, int64_t n) { return gridAt (ch, n, 0.0); }) <= 1.5 / 8388608.0, "#304: AIFF in 24 bits");
    for (const auto& f : { wav, flac, again, grid, gridFlac, many, manyFlac, aiff, store }) f.deleteFile();
}

// The metadata: in the FLAC, read, switched and patched as in a WAV.
static void testFlacMetadata304()
{
    using namespace flac304;
    progress ("regression #304: the metadata inside a FLAC");
    const juce::File wav = makeTempFile ("flac304_meta.wav"), flac = makeTempFile ("flac304_meta.flac");
    const juce::File sidecar = sc::fileMetaSidecarPath (flac);
    const juce::File store = makeTempFile ("flac304m.recent");
    store.deleteFile();
    writeWav (wav, 2, 48000.0, 48000, [] (int ch, int64_t n, double) { return sampleOf (ch, n); });
    // Left by an older version's save under the same name: must not win.
    sidecar.replaceWithText ("{\"version\":1,\"markers\":[{\"id\":1,\"name\":\"stale\",\"start\":0.1}]}");
    {
        Application app (store);
        CHECK (app.openFile (wav), "#304: open the WAV");
        FileDoc& d = *app.doc();
        Marker m;
        m.id = 1; m.name = juce::String::fromUTF8 ("R\xc3\xa9gion"); m.comment = "a note"; m.start = 0.25; m.end = 0.5;
        d.markers.restore ({ m });
        d.setTranscription ({ { 0.1, 0.4, "hello" } });
        d.riffInfo["IART"] = "Somebody";
        d.riffInfo["DISP"] = "Shown title";
        d.scale.unit = ScaleCalibration::Unit::Pascal;
        d.scale.fullScaleValue = 20.0;
        std::string err;
        CHECK (app.saveDocument (d, flac, true, &err), "#304: Save As FLAC: " + juce::String (err));
        CHECK (d.metaMode == sc::MetaMode::Embedded && ! sidecar.existsAsFile(), "#304: the metadata is in the FLAC, the old sidecar is gone");
    }
    CHECK (sc::wavHasMetadataChunks (flac) && sc::readFileMarkers (flac).size() == 1 && sc::readFileTranscription (flac).segments.size() == 1,
           "#304: the file's markers and transcription are found without opening it");
    keep (flac);
    const auto frames = audioBytes (flac);
    {
        Application app (store);
        CHECK (app.openFile (flac), "#304: reopen the FLAC");
        FileDoc& d = *app.doc();
        const auto& ms = d.markers.markers();
        CHECK (d.metaMode == sc::MetaMode::Embedded && ms.size() == 1 && ms[0].name == juce::String::fromUTF8 ("R\xc3\xa9gion")
                   && ms[0].comment == "a note" && std::abs (ms[0].start - 0.25) < 1e-9 && std::abs (ms[0].end - 0.5) < 1e-9,
               "#304: the marker came back");
        CHECK (d.sctt.segments.size() == 1 && d.sctt.segments[0].text == "hello" && d.riffInfo["IART"] == "Somebody"
                   && d.riffInfo["DISP"] == "Shown title" && d.scale.unit == ScaleCalibration::Unit::Pascal
                   && std::abs (d.scale.fullScaleValue - 20.0) < 1e-9,
               "#304: so did the transcription, File Info and the calibration");
        {
            FileInfoPanel panel (app);
            CHECK (panel.isEditable() && panel.noteText().contains ("FLAC"), "#304: File Info edits a FLAC: " + panel.noteText());
        }

        // Save Metadata: the audio frames are not touched, the level neither.
        d.markers.restore ({});
        d.riffInfo["IART"] = "Somebody else";
        d.metaDirty = true;
        std::string err;
        CHECK (app.saveActiveDocMeta (&err) && ! sidecar.existsAsFile(), "#304: Save Metadata: " + juce::String (err));
        CHECK (audioBytes (flac) == frames && commentsOf (flac).contains ("SPECTROCRAFT_SCALE=4"), "#304: ... the audio is the same bytes");
        CHECK (sc::readFileMarkers (flac).empty() && sc::riffinfo::readFromWav (flac)["IART"] == "Somebody else", "#304: ... the new metadata");

        // File > Metadata: outside, and back inside.
        CHECK (app.setActiveDocMetaMode (sc::MetaMode::External) && sidecar.existsAsFile() && ! sc::wavHasMetadataChunks (flac)
                   && sc::riffinfo::readFromWav (flac)["IART"] == "Somebody else",
               "#304: External Json file: out of the FLAC (File Info stays)");
        CHECK (app.setActiveDocMetaMode (sc::MetaMode::Embedded) && ! sidecar.existsAsFile() && sc::wavHasMetadataChunks (flac)
                   && audioBytes (flac) == frames,
               "#304: and back inside");
    }
    std::string err;
    CHECK (sc::migrateFileMetadata (flac, sc::MetaSaveTarget::External, &err) && sidecar.existsAsFile() && ! sc::wavHasMetadataChunks (flac)
               && sc::migrateFileMetadata (flac, sc::MetaSaveTarget::Embedded, &err) && ! sidecar.existsAsFile(),
           "#304: the command line's --meta-mode too: " + juce::String (err));
    CHECK (! sc::canEmbedMetadata (juce::File ("/x/a.ogg")) && sc::canEmbedMetadata (juce::File ("/x/a.FLAC")), "#304: WAV and FLAC only");
    for (const auto& f : { wav, flac, sidecar, store }) f.deleteFile();
}

// The blocks: tags and pictures kept, large chunks, broken files.
static void testFlacBlocks304()
{
    using namespace flac304;
    progress ("regression #304: a FLAC's metadata blocks");
    const juce::File wav = makeTempFile ("flac304_b.wav"), flac = makeTempFile ("flac304_b.flac"), out = makeTempFile ("flac304_c.flac");
    writeWav (wav, 1, 48000.0, 9600, [] (int, int64_t n, double) { return 0.5f * std::sin ((float) n * 0.05f); });
    AudioEngine e;
    CHECK (e.loadFile (wav) && e.saveFileAs (flac), "#304: blocks: save");
    sc::flac::Edit tags;
    const std::string picture (70000, 'p');
    tags.tags = { tagBlock ({ "TITLE=A song", "spectrocraft_scale=8" }), { 6, picture } };
    std::string err;
    CHECK (sc::flac::rewrite (flac, tags, &err), "#304: blocks: tags added: " + juce::String (err));
    AudioEngine t;
    CHECK (t.loadFile (flac), "#304: blocks: reopen");
    CHECK (worstError (t, [] (int, int64_t n) { return 8.0f * 0.5f * std::sin ((float) n * 0.05f); }) < 1e-5, "#304: the factor's name in any case");
    CHECK (t.saveFileAs (out), "#304: blocks: Save As");
    const auto kept = sc::flac::tagBlocks (out);
    CHECK (commentsOf (out).contains ("TITLE=A song") && commentsOf (out).contains ("SPECTROCRAFT_SCALE=4")
               && ! commentsOf (out).contains ("scale=8") && kept.size() == 2 && kept[1].data == picture,
           "#304: the tags and the picture follow, one factor: " + commentsOf (out));
    CHECK (t.saveFile (out) && sc::flac::tagBlocks (out).size() == 2 && commentsOf (out).indexOf ("TITLE") == commentsOf (out).lastIndexOf ("TITLE"),
           "#304: saved again: nothing twice");

    // A chunk larger than a block (16 MB), an odd one, and their removal.
    RiffPatchEntry big, odd;
    std::memcpy (big.fourcc, "SCMD", 4);
    big.payload.resize ((size_t) 35 * 1000 * 1000 + 1);
    for (size_t i = 0; i < big.payload.size(); ++i) big.payload[i] = (char) ('a' + (i * 31 + i / 977) % 26);
    std::memcpy (odd.fourcc, "bkdk", 4);
    odd.payload = std::string ("abc\0\0", 5);
    const auto frames = audioBytes (out);
    CHECK (patchRiffChunks (out, { big, odd }, &err), "#304: a 35 MB chunk: " + juce::String (err));
    std::string got, gotOdd;
    CHECK (readRiffChunkPayload (out, "SCMD", got) && got == big.payload && readRiffChunkPayload (out, "bkdk", gotOdd, false, true)
               && gotOdd == odd.payload && audioBytes (out) == frames,
           "#304: ... reads back the same, with its neighbour");
    big.present = false;
    CHECK (patchRiffChunks (out, { big }, &err) && ! readRiffChunkPayload (out, "SCMD", got) && readRiffChunkPayload (out, "bkdk", gotOdd, false, true)
               && out.getSize() < 200000,
           "#304: ... and goes, the other chunk stays");

    // An ID3v2 tag before the stream (some taggers write one).
    juce::MemoryBlock bytes;
    out.loadFileAsData (bytes);
    juce::MemoryBlock id3 ("ID3\x04\0\0\0\0\x01\x05", 10);   // 133 bytes follow
    id3.append (juce::MemoryBlock (133, true).getData(), 133);
    id3.append (bytes.getData(), bytes.getSize());
    const juce::File tagged = makeTempFile ("flac304_id3.flac");
    tagged.replaceWithData (id3.getData(), id3.getSize());
    CHECK (patchRiffChunks (tagged, { odd }, &err) && sc::flac::tagBlocks (tagged).size() == 2 && audioBytes (tagged) == frames
               && readRiffChunkPayload (tagged, "bkdk", gotOdd, false, true),
           "#304: an ID3 tag in front: " + juce::String (err));

    // Cut short or not a FLAC: refused, left as it is, nothing crashes.
    for (const int size : { 0, 3, 20, 41, 60, 5000 })
    {
        const juce::File broken = makeTempFile ("flac304_broken.flac");
        broken.replaceWithData (bytes.getData(), (size_t) size);
        CHECK (! patchRiffChunks (broken, { odd }, &err) && broken.getSize() == size && ! sc::wavHasMetadataChunks (broken)
                   && sc::readFileMarkers (broken).empty() && sc::riffinfo::readFromWav (broken).empty() && sc::flac::tagBlocks (broken).empty(),
               "#304: a file cut at " + juce::String (size) + " bytes");
        broken.deleteFile();
    }
    wav.copyFileTo (tagged);   // a WAV under a FLAC's name
    CHECK (! patchRiffChunks (tagged, { odd }, &err) && juce::String (err).contains ("FLAC"), "#304: not a FLAC: " + juce::String (err));
    for (const auto& f : { wav, flac, out, tagged }) f.deleteFile();
}
