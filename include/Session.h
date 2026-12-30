#pragma once
#include <JuceHeader.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

/*  Sessions (issue #21, experimental): a main WAV document that references
    other WAV files placed on its timeline, one after the other in a lane or
    in parallel lanes.

    While a session is open the document's AudioEngine holds the COMPOSITE:
    every lane is a group of consecutive channels (lane 0 = the main file's
    channels first), and each file sits in its lane's channels from its offset
    on, silence elsewhere. All editing, playback and drawing therefore work on
    the composite as on any document, and files touching each other in a lane
    form one continuous signal (no spectrogram seam). Saving writes every file
    back from its own region of the composite.

    Everything here is pure data work on that model; Application wires it to
    the document, undo and saving. */
namespace sc::session
{

/** One file of the session. clips[0] of a Session is always the main file,
    on lane 0; it can move along the timeline (its offset is saved as the
    session's "mainOffset"). Offsets and lengths are in samples at the
    session's (= the main file's) sample rate. */
/** Samples of a file hidden by a trim, one row per channel. Never changed
    once made, so the copies of a session (undo steps) share them. */
using HiddenAudio = std::shared_ptr<const std::vector<std::vector<float>>>;

struct Clip
{
    juce::File file;
    int lane = 0;
    int64_t offset = 0;
    int64_t length = 0;     // the part on the timeline (the composite holds it)
    /** Content fingerprint of the whole file - hidden start, the region on
        the timeline, hidden end - when it was loaded or last saved: a
        referenced file is only rewritten when that changed (a trim alone
        does not change it). */
    uint64_t savedHash = 0;
    /** Trims (PR #24 review): the file's first headLength / last tailLength
        samples are hidden, not deleted - kept here and written back on save.
        The lengths are what the session entry stores; head / tail hold the
        samples once the file is loaded. */
    int64_t headLength = 0, tailLength = 0;
    HiddenAudio head, tail;
    /** The same fingerprint as savedHash, taken when the copies of this
        file (the same file added several times) were last made identical:
        after an edit, the copy whose content no longer matches it is the one
        that was edited, and the others follow it. */
    uint64_t linkHash = 0;
    /** A copy this session saved instead of overwriting the original (Save
        as Copies): later saves write it in place. */
    bool ownCopy = false;
    /** Repeats (issue #273; Shift + drag of an edge with Move): the file's
        visible part - loopLength samples, the whole file less its trims - is
        laid end to end over [offset, end()), one copy starting at
        offset + loopPhase (0 <= loopPhase < loopLength) and the others on
        that grid. That copy is the file's own audio (saved, hashed); an edit
        of another copy goes to it and every copy follows. 0: no repeat. */
    int64_t loopLength = 0, loopPhase = 0;
    /** Session files (issue #301): the file could not be read when the
        session was opened. Its place is kept, silent, with its reference;
        nothing is written to it. */
    bool missing = false;

    bool repeats() const noexcept { return loopLength > 0; }
    /** The file's visible part, once (all of the clip when it does not repeat). */
    int64_t unitLength() const noexcept { return repeats() ? loopLength : length; }
    /** Where the copy that is the file's own audio starts on the timeline. */
    int64_t unitStart() const noexcept { return repeats() ? offset + loopPhase : offset; }
    int64_t end() const noexcept { return offset + length; }
    /** Where the whole file would start / end on the timeline (its copy at
        unitStart() with its trims). */
    int64_t fileStart() const noexcept { return unitStart() - headLength; }
    int64_t fileEnd() const noexcept { return unitStart() + unitLength() + tailLength; }
    bool operator== (const Clip& o) const
    {
        return file == o.file && lane == o.lane && offset == o.offset && length == o.length
            && savedHash == o.savedHash && headLength == o.headLength && tailLength == o.tailLength
            && head == o.head && tail == o.tail && linkHash == o.linkHash && ownCopy == o.ownCopy
            && loopLength == o.loopLength && loopPhase == o.loopPhase && missing == o.missing;
    }
};

struct Session
{
    std::vector<int> laneChannels;   // channel count of each lane; [0] = the main file's
    std::vector<Clip> clips;         // [0] = the main file
    /** How edited referenced files are saved (PR #24 review): asked the
        first time one has to be written, then remembered with the session
        in the main file's metadata. */
    enum class SaveMode { ask = 0, overwrite = 1, copies = 2 };
    SaveMode referencedSave = SaveMode::ask;
    /** File > Transform to Session (issue #296): the main file alone is a
        session - its border shows and its edges trim or repeat it - even
        before anything else changes. Saved as "transformed". */
    bool transformed = false;

    /** True when the document references at least one other file, has a
        track besides the main file's (an empty track added with Add Track),
        its main file was moved away from 0, or it was transformed into a
        session. */
    bool active() const noexcept
    {
        return clips.size() > 1 || laneChannels.size() > 1
            || (transformed && ! clips.empty())   // issue #296
            || (! clips.empty() && (clips[0].offset != 0 || clips[0].headLength > 0 || clips[0].tailLength > 0
                                    || clips[0].repeats()));   // the main file trimmed or repeated (#273)
    }
    /** True when lane `lane` holds no file (a track added and still empty). */
    bool laneEmpty (int lane) const;
    int numLanes() const noexcept { return (int) laneChannels.size(); }
    int totalChannels() const;
    /** First composite channel of a lane (-1 for an unknown lane). */
    int laneFirstChannel (int lane) const;
    /** Lane holding a composite channel (-1 when none). */
    int laneOfChannel (int channel) const;
    /** End of the last file, in samples. */
    int64_t extent() const;
    /** Index of the file covering `sample` in the lane of `channel`, or -1. */
    int clipAt (int channel, int64_t sample) const;

    bool operator== (const Session& o) const
    {
        return laneChannels == o.laneChannels && clips == o.clips && referencedSave == o.referencedSave
            && transformed == o.transformed;
    }
    bool operator!= (const Session& o) const { return !(*this == o); }
};

/** True when clip `index` could sit at [offset, offset + its length) in
    `lane` without overlapping another file of that lane (files of one lane
    must not overlap: the composite could not tell them apart when saving). */
bool fits (const Session& s, int index, int lane, int64_t offset);

/** Shift-snapping while a file is dragged: the proposed offset moves so that
    the file's start or end lands on the nearest target within `tolerance`
    samples. Targets: 0, every other file's start and end (any lane) and the
    extra times given (e.g. the playhead). Returns the proposed offset when
    nothing is close enough. */
int64_t snapOffset (const Session& s, int index, int64_t proposed, int64_t tolerance,
                    const std::vector<int64_t>& extraTargets = {});

/** The layout after clip `index` is dropped at `offset` in `lane` (PR #24
    review): where it is free, it goes there. On another file, it goes right
    after that file when the drop is in its second half (or the first free
    place after it), or in front of it when the drop is in its first half -
    that file and every later one of the lane then shift right by the
    dropped file's length to make room. */
Session placeWithInsert (const Session& s, int index, int lane, int64_t offset);

/** Nearest offset >= 0 at or after `proposed` where clip `index` fits in
    `lane`, or -1 when none (cannot happen: the end of the lane is free). */
int64_t firstFreeOffset (const Session& s, int index, int lane, int64_t proposed);

/** Time warps after a length-changing edit of the composite (all lanes at
    once): [a, b) samples removed, or `len` samples inserted at `a`. A file fully inside a removed range is
    dropped from the session (its own file is left untouched). The main file
    always stays (it shifts like the others). */
void warpForDeletion (Session& s, int64_t a, int64_t b);
void warpForInsertion (Session& s, int64_t a, int64_t len);
/** Any other change of the timeline (a stretch): `w` gives a sample's new place. */
void warpTime (Session& s, const std::function<int64_t (int64_t)>& w);

/** Places every file's data in a zeroed composite: one row per composite
    channel, extent() samples long. data[i] is clip i's audio (one row per
    channel of its lane); a repeated clip's data is its visible part once
    (unitLength() samples), laid on its grid over the clip (issue #273). */
std::vector<std::vector<float>> buildComposite (const Session& s,
                                                const std::vector<std::vector<std::vector<float>>>& data);

/** FNV-1a fingerprint of a clip's whole file: per channel its hidden start,
    its region read through `read(ch, start, n, dst)` (composite channels,
    samples; a repeated clip: its copy at unitStart()) and its hidden end - so
    moving a trim does not change it. */
uint64_t regionHash (const Session& s, int index,
                     const std::function<bool (int, int64_t, int64_t, float*)>& read);

/** Splits a whole file's audio into the hidden start, the part on the
    timeline and the hidden end of `c` (its head/tail lengths). False when
    the file is too short for them. */
bool splitTrimmed (const std::vector<std::vector<float>>& whole, int64_t headLength, int64_t tailLength,
                   std::vector<std::vector<float>>& visible, HiddenAudio& head, HiddenAudio& tail);
/** The whole file again: hidden start + `visible` + hidden end. */
std::vector<std::vector<float>> joinTrimmed (const Clip& c, const std::vector<std::vector<float>>& visible);

/** Repeats (issue #273). The sample of the unit shown at timeline sample t of
    a repeated clip ((t - unitStart()) modulo loopLength). */
int64_t unitIndexAt (const Clip& c, int64_t t);
/** The grid's copies of a repeated clip: their starts on the timeline (the
    first may start before the clip, the last end after it). */
std::vector<int64_t> repeatStarts (const Clip& c);
/** For an edge drag with repeats: [start, end) keeps at least one whole copy
    of the unit on the grid of `c` (whose unit is its visible part, repeated or
    not). The left edge moves to at most the last grid start that leaves a
    whole copy before `end`; the right edge to at least the end of the first
    whole copy after `start`. */
int64_t repeatLeftLimit (const Clip& c, int64_t end);
int64_t repeatRightLimit (const Clip& c, int64_t start);
/** The phase of `c` once its clip is [start, ...): the same grid. */
int64_t phaseFor (const Clip& c, int64_t start);

/** Session files (issue #301): "<name>.json", a JSON document that holds
    the session and all of its metadata and refers to every WAV file, the main
    one included (which then is a file like the others: written only when its
    audio changed). */
inline constexpr const char* kSessionFileExtension = ".json";
inline constexpr const char* kSessionFileFormat = "SpectroCraft session";
inline constexpr int kSessionFileVersion = 1;
/** True when `f` is named like one: ".json", but not the metadata beside an
    audio file ("<audio file>.meta.json", ...). A document's file is a .json
    file only when it is a session (documentFileFor, include/SessionFiles.h,
    looks inside the others before anything is opened). */
bool isSessionFile (const juce::File& f);
/** The audio file whose metadata `f` holds, by its name ("main.wav.meta.json",
    and the older "main.wav.markers.json" / ".selections.json"); File() = none. */
juce::File audioFileOfMetadata (const juce::File& f);
/** `f` itself when it is named like a session file, else with the extension
    added (and never the name of an audio file's metadata). */
juce::File withSessionExtension (const juce::File& f);

/** Relink Data Files: a file of the session and where it is now. */
struct Relink { juce::File from, to; };

/** The main file as a session file refers to it. */
struct MainReference
{
    bool valid = false;
    juce::File file;
    int channels = 1;
    int64_t wholeLength = 0;   // samples at `rate`, hidden parts included
    int64_t length = 0;        // what its clip shows
    double rate = 0.0;         // the session's sample rate
    bool ownCopy = false;
};
/** Reads the "main" object of a session file's "session" entry. */
MainReference mainReferenceOf (const juce::var& sessionEntry, const juce::File& baseDir);
/** The main file a session file refers to (File() when it cannot be read). */
juce::File mainFileOf (const juce::File& sessionFile);

/** The "session" metadata entry: every referenced file (not the main one)
    with its lane, offset and length, plus the lane layout (empty tracks
    included). Paths are stored relative to `baseDir` (the main file's folder)
    when possible, with the absolute path as a fallback.
    `sessionFileRate` > 0: the entry of a session file (issue #301) at that
    sample rate, which also refers to the main file ("main") and holds the
    rate; `baseDir` is then the session file's folder. */
juce::var toVar (const Session& s, const juce::File& baseDir, double sessionFileRate = 0.0);
/** Reads it back; clips[0] (the main file) is filled from `mainFile`,
    `mainChannels` and `mainLength`. Returns an inactive session when `v` is
    not a session entry. */
Session fromVar (const juce::var& v, const juce::File& baseDir, const juce::File& mainFile,
                 int mainChannels, int64_t mainLength);

} // namespace sc::session
