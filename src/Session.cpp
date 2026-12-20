#include "Session.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sc::session
{

int Session::totalChannels() const
{
    int n = 0;
    for (int c : laneChannels) n += std::max (0, c);
    return n;
}

int Session::laneFirstChannel (int lane) const
{
    if (lane < 0 || lane >= numLanes()) return -1;
    int first = 0;
    for (int i = 0; i < lane; ++i) first += std::max (0, laneChannels[(size_t) i]);
    return first;
}

int Session::laneOfChannel (int channel) const
{
    int first = 0;
    for (int i = 0; i < numLanes(); ++i)
    {
        const int n = std::max (0, laneChannels[(size_t) i]);
        if (channel >= first && channel < first + n) return i;
        first += n;
    }
    return -1;
}

bool Session::laneEmpty (int lane) const
{
    return std::none_of (clips.begin(), clips.end(), [lane] (const Clip& c) { return c.lane == lane; });
}

int64_t Session::extent() const
{
    int64_t e = 0;
    for (const auto& c : clips) e = std::max (e, c.end());
    return e;
}

int Session::clipAt (int channel, int64_t sample) const
{
    const int lane = laneOfChannel (channel);
    if (lane < 0) return -1;
    for (size_t i = 0; i < clips.size(); ++i)
        if (clips[i].lane == lane && sample >= clips[i].offset && sample < clips[i].end())
            return (int) i;
    return -1;
}

bool fits (const Session& s, int index, int lane, int64_t offset)
{
    if (index < 0 || index >= (int) s.clips.size() || lane < 0 || lane >= s.numLanes() || offset < 0)
        return false;
    const int64_t len = s.clips[(size_t) index].length;
    for (size_t j = 0; j < s.clips.size(); ++j)
    {
        if ((int) j == index || s.clips[j].lane != lane) continue;
        if (offset < s.clips[j].end() && offset + len > s.clips[j].offset)
            return false;
    }
    return true;
}

Session placeWithInsert (const Session& s, int index, int lane, int64_t offset)
{
    Session r = s;
    if (index < 0 || index >= (int) r.clips.size() || lane < 0 || lane >= r.numLanes())
        return r;
    auto& x = r.clips[(size_t) index];
    x.lane = lane;
    x.offset = std::max<int64_t> (0, offset);
    if (fits (r, index, lane, x.offset))
        return r;

    // The file the drop lands on: the earliest one it overlaps.
    int hit = -1;
    for (int j = 0; j < (int) r.clips.size(); ++j)
    {
        const auto& y = r.clips[(size_t) j];
        if (j == index || y.lane != lane || ! (x.offset < y.end() && x.end() > y.offset)) continue;
        if (hit < 0 || y.offset < r.clips[(size_t) hit].offset) hit = j;
    }
    if (hit < 0)
        return r;
    const auto y = r.clips[(size_t) hit];
    if (x.offset < y.offset + y.length / 2)
    {
        // In front: the dropped file takes its place, it and the files after
        // it in the lane move right by the dropped file's length.
        const int64_t at = y.offset;
        for (int j = 0; j < (int) r.clips.size(); ++j)
            if (j != index && r.clips[(size_t) j].lane == lane && r.clips[(size_t) j].offset >= at)
                r.clips[(size_t) j].offset += x.length;
        r.clips[(size_t) index].offset = at;
    }
    else
    {
        const int64_t f = firstFreeOffset (r, index, lane, y.end());
        r.clips[(size_t) index].offset = f >= 0 ? f : y.end();
    }
    return r;
}

int64_t snapOffset (const Session& s, int index, int64_t proposed, int64_t tolerance,
                    const std::vector<int64_t>& extraTargets)
{
    if (index < 0 || index >= (int) s.clips.size()) return proposed;
    const int64_t len = s.clips[(size_t) index].length;
    std::vector<int64_t> targets { 0 };
    for (size_t j = 0; j < s.clips.size(); ++j)
        if ((int) j != index)
        {
            targets.push_back (s.clips[j].offset);
            targets.push_back (s.clips[j].end());
        }
    targets.insert (targets.end(), extraTargets.begin(), extraTargets.end());

    int64_t best = proposed;
    int64_t bestDist = std::numeric_limits<int64_t>::max();
    for (int64_t t : targets)
        for (int64_t cand : { t, t - len })   // start on t, or end on t
        {
            if (cand < 0) continue;
            const int64_t d = std::llabs (cand - proposed);
            if (d <= tolerance && d < bestDist) { best = cand; bestDist = d; }
        }
    return best;
}

int64_t firstFreeOffset (const Session& s, int index, int lane, int64_t proposed)
{
    if (index < 0 || index >= (int) s.clips.size() || lane < 0 || lane >= s.numLanes())
        return -1;
    int64_t off = std::max<int64_t> (0, proposed);
    for (int guard = 0; guard <= (int) s.clips.size() + 1; ++guard)
    {
        if (fits (s, index, lane, off)) return off;
        // Jump past the file in the way.
        const int64_t len = s.clips[(size_t) index].length;
        int64_t next = off;
        for (size_t j = 0; j < s.clips.size(); ++j)
            if ((int) j != index && s.clips[j].lane == lane
                && off < s.clips[j].end() && off + len > s.clips[j].offset)
                next = std::max (next, s.clips[j].end());
        if (next == off) break;
        off = next;
    }
    return fits (s, index, lane, off) ? off : -1;
}

namespace
{
    void dropEmptyClips (Session& s)
    {
        for (size_t i = s.clips.size(); i-- > 1;)
            if (s.clips[i].length <= 0)
                s.clips.erase (s.clips.begin() + (std::ptrdiff_t) i);
    }

    bool someClipEndsAt (const Session& s, int lane, int64_t t, size_t except)
    {
        for (size_t j = 0; j < s.clips.size(); ++j)
            if (j != except && s.clips[j].lane == lane && s.clips[j].end() == t)
                return true;
        return false;
    }
}

namespace
{
    int64_t positiveMod (int64_t v, int64_t m) { return m > 0 ? ((v % m) + m) % m : 0; }
}

void warpForDeletion (Session& s, int64_t a, int64_t b)
{
    if (b <= a) return;
    auto w = [a, b] (int64_t t) { return t < a ? t : (t < b ? a : t - (b - a)); };
    for (auto& c : s.clips)
    {
        const int64_t start = w (c.offset), end = w (c.end());
        // A repeated clip whose start was cut: its grid follows what is left
        // after the cut (issue #273).
        if (c.repeats() && c.offset >= a && c.offset < b)
            c.loopPhase = positiveMod (c.offset + c.loopPhase - b, c.loopLength);
        c.offset = start;
        c.length = std::max<int64_t> (0, end - start);
    }
    dropEmptyClips (s);
}

void warpForInsertion (Session& s, int64_t a, int64_t len)
{
    if (len <= 0) return;
    std::vector<Clip> before = s.clips;
    Session ref = s;   // boundaries are judged on the layout before the edit
    for (size_t i = 0; i < s.clips.size(); ++i)
    {
        auto& c = s.clips[i];
        const Clip& o = before[i];
        // The insertion goes to the file it falls in. At a boundary between
        // two touching files of a lane it extends the left one; a file that
        // starts exactly there with nothing before it grows at its start.
        const bool shiftStart = o.offset > a
                                || (o.offset == a && i != 0 && someClipEndsAt (ref, o.lane, a, i));
        const bool shiftEnd = o.end() >= a;
        const int64_t start = shiftStart ? o.offset + len : o.offset;
        const int64_t end = shiftEnd ? o.end() + len : o.end();
        c.offset = start;
        c.length = std::max<int64_t> (0, end - start);
    }
}

void warpForStretch (Session& s, int64_t a, int64_t bOld, int64_t bNew)
{
    if (bOld <= a || bNew < a) return;
    const double k = (double) (bNew - a) / (double) (bOld - a);
    auto w = [=] (int64_t t) -> int64_t
    {
        if (t < a) return t;
        if (t < bOld) return a + (int64_t) std::llround ((double) (t - a) * k);
        return t + (bNew - bOld);
    };
    for (auto& c : s.clips)
    {
        const int64_t start = w (c.offset), end = w (c.end());
        c.offset = start;
        c.length = std::max<int64_t> (0, end - start);
    }
    dropEmptyClips (s);
}

std::vector<std::vector<float>> buildComposite (const Session& s,
                                                const std::vector<std::vector<std::vector<float>>>& data)
{
    const int64_t len = s.extent();
    std::vector<std::vector<float>> out ((size_t) s.totalChannels(),
                                         std::vector<float> ((size_t) std::max<int64_t> (0, len), 0.0f));
    for (size_t i = 0; i < s.clips.size() && i < data.size(); ++i)
    {
        const auto& c = s.clips[i];
        const int first = s.laneFirstChannel (c.lane);
        if (first < 0) continue;
        const int nch = s.laneChannels[(size_t) c.lane];
        for (int ch = 0; ch < nch && ch < (int) data[i].size(); ++ch)
        {
            const auto& src = data[i][(size_t) ch];
            if (c.repeats())
            {
                // Issue #273: the unit laid end to end on the clip's grid.
                const int64_t L = (int64_t) src.size();
                const int64_t n = std::min (c.length, len - c.offset);
                if (L <= 0 || n <= 0) continue;
                auto& dst = out[(size_t) (first + ch)];
                int64_t p = 0;
                while (p < n)
                {
                    const int64_t u = positiveMod (p - c.loopPhase, L);
                    const int64_t k = std::min (n - p, L - u);
                    std::copy (src.begin() + (std::ptrdiff_t) u, src.begin() + (std::ptrdiff_t) (u + k),
                               dst.begin() + (std::ptrdiff_t) (c.offset + p));
                    p += k;
                }
                continue;
            }
            const int64_t n = std::min<int64_t> ((int64_t) src.size(), std::min (c.length, len - c.offset));
            if (n > 0)
                std::copy (src.begin(), src.begin() + (std::ptrdiff_t) n,
                           out[(size_t) (first + ch)].begin() + (std::ptrdiff_t) c.offset);
        }
    }
    return out;
}

uint64_t regionHash (const Session& s, int index,
                     const std::function<bool (int, int64_t, int64_t, float*)>& read)
{
    uint64_t h = 1469598103934665603ull;   // FNV-1a offset basis
    if (index < 0 || index >= (int) s.clips.size() || read == nullptr) return h;
    const auto& c = s.clips[(size_t) index];
    const int first = s.laneFirstChannel (c.lane);
    if (first < 0) return h;
    const int nch = s.laneChannels[(size_t) c.lane];
    constexpr int64_t block = 1 << 16;
    std::vector<float> buf ((size_t) block);
    auto mix = [&h] (const float* p, int64_t n)
    {
        const auto* bytes = reinterpret_cast<const unsigned char*> (p);
        for (size_t k = 0; k < (size_t) n * sizeof (float); ++k)
        {
            h ^= bytes[k];
            h *= 1099511628211ull;
        }
    };
    auto hidden = [&] (const HiddenAudio& part, int ch)
    {
        if (part != nullptr && ch < (int) part->size())
            mix ((*part)[(size_t) ch].data(), (int64_t) (*part)[(size_t) ch].size());
    };
    for (int ch = 0; ch < nch; ++ch)
    {
        hidden (c.head, ch);
        const int64_t unit = c.unitLength(), at = c.unitStart();   // a repeated file: its own copy (#273)
        for (int64_t pos = 0; pos < unit; pos += block)
        {
            const int64_t n = std::min (block, unit - pos);
            std::fill (buf.begin(), buf.begin() + (std::ptrdiff_t) n, 0.0f);
            read (first + ch, at + pos, n, buf.data());
            mix (buf.data(), n);
        }
        hidden (c.tail, ch);
    }
    h ^= (uint64_t) (c.headLength + c.unitLength() + c.tailLength);
    return h;
}

bool splitTrimmed (const std::vector<std::vector<float>>& whole, int64_t headLength, int64_t tailLength,
                   std::vector<std::vector<float>>& visible, HiddenAudio& head, HiddenAudio& tail)
{
    head.reset();
    tail.reset();
    visible.clear();
    if (whole.empty()) return false;
    const int64_t n = (int64_t) whole[0].size();
    headLength = std::max<int64_t> (0, headLength);
    tailLength = std::max<int64_t> (0, tailLength);
    if (headLength + tailLength >= n) return false;
    std::vector<std::vector<float>> h, t;
    for (const auto& row : whole)
    {
        const auto b = row.begin();
        h.emplace_back (b, b + (std::ptrdiff_t) headLength);
        visible.emplace_back (b + (std::ptrdiff_t) headLength, row.end() - (std::ptrdiff_t) tailLength);
        t.emplace_back (row.end() - (std::ptrdiff_t) tailLength, row.end());
    }
    if (headLength > 0) head = std::make_shared<const std::vector<std::vector<float>>> (std::move (h));
    if (tailLength > 0) tail = std::make_shared<const std::vector<std::vector<float>>> (std::move (t));
    return true;
}

std::vector<std::vector<float>> joinTrimmed (const Clip& c, const std::vector<std::vector<float>>& visible)
{
    std::vector<std::vector<float>> out (visible.size());
    for (size_t ch = 0; ch < visible.size(); ++ch)
    {
        auto& row = out[ch];
        if (c.head != nullptr && ch < c.head->size()) row.insert (row.end(), (*c.head)[ch].begin(), (*c.head)[ch].end());
        row.insert (row.end(), visible[ch].begin(), visible[ch].end());
        if (c.tail != nullptr && ch < c.tail->size()) row.insert (row.end(), (*c.tail)[ch].begin(), (*c.tail)[ch].end());
    }
    return out;
}

int64_t unitIndexAt (const Clip& c, int64_t t)
{
    return positiveMod (t - c.unitStart(), c.unitLength());
}

std::vector<int64_t> repeatStarts (const Clip& c)
{
    std::vector<int64_t> out;
    const int64_t L = c.unitLength();
    if (L <= 0) return out;
    for (int64_t g = c.unitStart() - ((c.unitStart() - c.offset + L - 1) / L) * L; g < c.end(); g += L)
        out.push_back (g);
    return out;
}

int64_t repeatLeftLimit (const Clip& c, int64_t end)
{
    const int64_t L = c.unitLength(), G = c.unitStart();
    if (L <= 0) return c.offset;
    // The last grid start g with g + L <= end.
    const int64_t k = (int64_t) std::floor ((double) (end - L - G) / (double) L);
    return G + k * L;
}

int64_t repeatRightLimit (const Clip& c, int64_t start)
{
    const int64_t L = c.unitLength(), G = c.unitStart();
    if (L <= 0) return c.end();
    // The first grid start g >= start, then its end.
    const int64_t k = (int64_t) std::ceil ((double) (start - G) / (double) L);
    return G + k * L + L;
}

int64_t phaseFor (const Clip& c, int64_t start)
{
    return positiveMod (c.unitStart() - start, c.unitLength());
}

namespace
{
    void setPath (juce::DynamicObject& o, const juce::File& f, const juce::File& baseDir)
    {
        const bool none = f.getFullPathName().isEmpty();
        o.setProperty ("path", none ? juce::String() : f.getRelativePathFrom (baseDir).replaceCharacter ('\\', '/'));
        o.setProperty ("abs", f.getFullPathName());
    }

    /** The file of a reference written by setPath: where it is from the base
        folder, at its absolute path, or (moved together with the session
        into one folder) next to it. When it is nowhere, the absolute path:
        the last place it was known at. */
    juce::File resolvePath (const juce::var& ref, const juce::File& baseDir)
    {
        const juce::String rel = ref.getProperty ("path", "").toString();
        const juce::String abs = ref.getProperty ("abs", "").toString();
        const juce::File byRel = rel.isEmpty() ? juce::File() : baseDir.getChildFile (rel);
        const juce::File byAbs = juce::File::isAbsolutePath (abs) ? juce::File (abs) : juce::File();
        if (byRel != juce::File() && byRel.existsAsFile()) return byRel;
        if (byAbs != juce::File() && byAbs.existsAsFile()) return byAbs;
        if (rel.isNotEmpty())
            if (const juce::File beside = baseDir.getChildFile (rel.fromLastOccurrenceOf ("/", false, false)); beside.existsAsFile())
                return beside;
        return byAbs != juce::File() ? byAbs : byRel;
    }
}

juce::File audioFileOfMetadata (const juce::File& f)
{
    const auto name = f.getFileName();
    for (const char* suffix : { ".meta.json", ".markers.json", ".selections.json" })
        if (name.endsWithIgnoreCase (suffix) && name.length() > juce::String (suffix).length())
            return f.getSiblingFile (name.dropLastCharacters (juce::String (suffix).length()));
    return {};
}

bool isSessionFile (const juce::File& f)
{
    return f.getFileExtension().equalsIgnoreCase (kSessionFileExtension) && audioFileOfMetadata (f) == juce::File();
}

juce::File withSessionExtension (const juce::File& f)
{
    // Added, not swapped: "take 1.2" is a name, ".2" no extension.
    juce::File s = f.getFileExtension().equalsIgnoreCase (kSessionFileExtension)
                       ? f : f.getSiblingFile (f.getFileName() + kSessionFileExtension);
    for (juce::File audio = audioFileOfMetadata (s); audio != juce::File(); audio = audioFileOfMetadata (s))
        s = audio.getSiblingFile (audio.getFileName() + kSessionFileExtension);   // "x.meta" -> "x.json"
    return s;
}

MainReference mainReferenceOf (const juce::var& sessionEntry, const juce::File& baseDir)
{
    MainReference r;
    const juce::var m = sessionEntry.getProperty ("main", {});
    if (! m.isObject()) return r;
    r.file = resolvePath (m, baseDir);
    r.channels = std::clamp ((int) m.getProperty ("channels", 1), 1, 64);
    r.wholeLength = std::max<juce::int64> (0, (juce::int64) m.getProperty ("wholeLength", 0));
    r.length = std::max<juce::int64> (0, (juce::int64) m.getProperty ("length", 0));
    r.rate = (double) sessionEntry.getProperty ("sampleRate", 0.0);
    r.ownCopy = (bool) m.getProperty ("ownCopy", false);
    r.valid = std::isfinite (r.rate) && r.rate > 0.0;
    return r;
}

juce::File mainFileOf (const juce::File& sessionFile)
{
    const auto root = juce::JSON::parse (sessionFile.loadFileAsString());
    return mainReferenceOf (root.getProperty ("session", {}), sessionFile.getParentDirectory()).file;
}

juce::var toVar (const Session& s, const juce::File& baseDir, double sessionFileRate)
{
    auto* root = new juce::DynamicObject();
    if (sessionFileRate > 0.0 && ! s.clips.empty())
    {
        // A session file (issue #301): the main file is a reference too.
        const auto& m = s.clips[0];
        auto* o = new juce::DynamicObject();
        setPath (*o, m.file, baseDir);
        o->setProperty ("channels", s.laneChannels.empty() ? 1 : s.laneChannels[0]);
        o->setProperty ("wholeLength", (juce::int64) (m.headLength + m.unitLength() + m.tailLength));
        o->setProperty ("length", (juce::int64) m.length);
        if (m.ownCopy) o->setProperty ("ownCopy", true);
        root->setProperty ("sampleRate", sessionFileRate);
        root->setProperty ("main", juce::var (o));
    }
    juce::Array<juce::var> lanes;
    for (int c : s.laneChannels) lanes.add (c);
    root->setProperty ("lanes", lanes);
    if (! s.clips.empty() && s.clips[0].offset != 0)
        root->setProperty ("mainOffset", (juce::int64) s.clips[0].offset);
    if (! s.clips.empty())
    {
        // The main file trimmed or repeated (issue #273).
        const auto& m = s.clips[0];
        if (m.headLength > 0) root->setProperty ("mainTrimStart", (juce::int64) m.headLength);
        if (m.tailLength > 0) root->setProperty ("mainTrimEnd", (juce::int64) m.tailLength);
        if (m.repeats())
        {
            root->setProperty ("mainLoop", (juce::int64) m.loopLength);
            root->setProperty ("mainLoopPhase", (juce::int64) m.loopPhase);
            root->setProperty ("mainLength", (juce::int64) m.length);
        }
    }
    if (s.referencedSave != Session::SaveMode::ask)
        root->setProperty ("referencedSave", s.referencedSave == Session::SaveMode::copies ? "copies" : "overwrite");
    if (s.transformed)
        root->setProperty ("transformed", true);   // File > Transform to Session (issue #296)
    juce::Array<juce::var> files;
    for (size_t i = 1; i < s.clips.size(); ++i)
    {
        const auto& c = s.clips[i];
        auto* o = new juce::DynamicObject();
        setPath (*o, c.file, baseDir);
        o->setProperty ("lane", c.lane);
        o->setProperty ("offset", (juce::int64) c.offset);
        o->setProperty ("length", (juce::int64) c.length);
        if (c.headLength > 0) o->setProperty ("trimStart", (juce::int64) c.headLength);
        if (c.tailLength > 0) o->setProperty ("trimEnd", (juce::int64) c.tailLength);
        if (c.ownCopy) o->setProperty ("ownCopy", true);
        if (c.repeats())
        {
            o->setProperty ("loop", (juce::int64) c.loopLength);       // issue #273
            o->setProperty ("loopPhase", (juce::int64) c.loopPhase);
        }
        files.add (juce::var (o));
    }
    root->setProperty ("files", files);
    return juce::var (root);
}

Session fromVar (const juce::var& v, const juce::File& baseDir, const juce::File& mainFile,
                 int mainChannels, int64_t mainLength)
{
    Session s;
    Clip mainClip;
    mainClip.file = mainFile;
    mainClip.length = mainLength;
    s.clips.push_back (mainClip);
    s.laneChannels.push_back (std::max (1, mainChannels));

    if (!v.isObject()) return s;
    s.clips[0].offset = std::max<juce::int64> (0, (juce::int64) v.getProperty ("mainOffset", 0));
    {
        // The main file trimmed or repeated (issue #273): `length` becomes
        // what the timeline shows (openSessionOf cuts the hidden parts off).
        auto& m = s.clips[0];
        m.headLength = std::max<juce::int64> (0, (juce::int64) v.getProperty ("mainTrimStart", 0));
        m.tailLength = std::max<juce::int64> (0, (juce::int64) v.getProperty ("mainTrimEnd", 0));
        if (m.headLength + m.tailLength >= mainLength)
            m.headLength = m.tailLength = 0;   // the file is shorter now: whole
        m.length = mainLength - m.headLength - m.tailLength;
        const int64_t loop = std::max<juce::int64> (0, (juce::int64) v.getProperty ("mainLoop", 0));
        if (loop > 0)
        {
            m.loopLength = m.length;   // the visible part as it is now
            m.loopPhase = positiveMod ((juce::int64) v.getProperty ("mainLoopPhase", 0), m.loopLength);
            m.length = std::max<int64_t> (m.loopPhase + m.loopLength, (juce::int64) v.getProperty ("mainLength", (juce::int64) m.length));
        }
    }
    {
        const juce::String mode = v.getProperty ("referencedSave", "").toString();
        s.referencedSave = mode == "copies" ? Session::SaveMode::copies
                         : mode == "overwrite" ? Session::SaveMode::overwrite : Session::SaveMode::ask;
    }
    s.transformed = (bool) v.getProperty ("transformed", false);   // issue #296
    if (const auto* lanes = v.getProperty ("lanes", {}).getArray())
        for (int i = 1; i < lanes->size(); ++i)   // lane 0 is the main file's own layout
            s.laneChannels.push_back (std::clamp ((int) (*lanes)[i], 1, 64));

    if (const auto* files = v.getProperty ("files", {}).getArray())
        for (const auto& f : *files)
        {
            Clip c;
            c.file = resolvePath (f, baseDir);
            c.lane = (int) f.getProperty ("lane", 0);
            c.offset = std::max<juce::int64> (0, (juce::int64) f.getProperty ("offset", 0));
            c.length = std::max<juce::int64> (0, (juce::int64) f.getProperty ("length", 0));
            c.headLength = std::max<juce::int64> (0, (juce::int64) f.getProperty ("trimStart", 0));
            c.tailLength = std::max<juce::int64> (0, (juce::int64) f.getProperty ("trimEnd", 0));
            c.ownCopy = (bool) f.getProperty ("ownCopy", false);
            c.loopLength = std::max<juce::int64> (0, (juce::int64) f.getProperty ("loop", 0));   // issue #273
            c.loopPhase = c.loopLength > 0 ? positiveMod ((juce::int64) f.getProperty ("loopPhase", 0), c.loopLength) : 0;
            if (c.lane < 0 || c.lane >= s.numLanes() || c.file == juce::File()) continue;
            s.clips.push_back (c);
        }
    return s;
}

} // namespace sc::session
