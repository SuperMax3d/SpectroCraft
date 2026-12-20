// SpectroCraft - the files of a session: bundle, relink, mixdown; see
// include/SessionFiles.h.
#include "SessionFiles.h"

#include <algorithm>
#include <map>
#include <set>

namespace sc::session
{

namespace
{
    /** "/a/b/c.wav" -> { "a", "b", "c.wav" } (with the disk first on Windows). */
    juce::StringArray partsOf (const juce::File& f)
    {
        auto parts = juce::StringArray::fromTokens (f.getFullPathName(), juce::File::getSeparatorString(), "");
        parts.removeEmptyStrings();
        return parts;
    }

    juce::File below (const juce::File& folder, const juce::StringArray& parts, int from)
    {
        juce::File f = folder;
        for (int i = from; i < parts.size(); ++i)
            f = f.getChildFile (parts[i]);
        return f;
    }

    /** "name.wav", "name (2).wav", ...: the first one neither on disk nor planned. */
    juce::File freeTarget (const juce::File& wanted, const std::set<juce::String>& planned)
    {
        juce::File f = wanted;
        for (int k = 2; f.exists() || planned.count (f.getFullPathName().toLowerCase()) > 0; ++k)
            f = wanted.getSiblingFile (wanted.getFileNameWithoutExtension() + " (" + juce::String (k) + ")" + wanted.getFileExtension());
        return f;
    }
}

juce::File documentFileFor (const juce::File& f, juce::String* why)
{
    auto fail = [why] (const juce::String& m) { if (why != nullptr) *why = m; return juce::File(); };
    if (! f.hasFileExtension ("json") || ! f.existsAsFile())
        return f;
    if (const juce::File audio = audioFileOfMetadata (f); audio != juce::File())
        return audio.existsAsFile() ? audio
                                    : fail (f.getFileName() + " holds the metadata of " + audio.getFileName()
                                            + ", which is not beside it.");
    if (startsLikeSession (f))
        return f;
    // Metadata under another name: the audio file of the same name beside it.
    const auto root = f.getSize() < 256ll * 1024 * 1024 ? juce::JSON::parse (f.loadFileAsString()) : juce::var();
    if (root.getProperty ("format", {}).toString() == kSessionFileFormat)
        return f;   // a session file rewritten by another program
    if (root.getProperty ("app", {}).toString() == "SpectroCraft" && root.hasProperty ("markers"))
    {
        for (const char* ext : { ".wav", ".aiff", ".aif", ".flac", ".wv", ".mp3", ".ogg", ".m4a" })
            if (const auto audio = f.withFileExtension (ext); audio.existsAsFile())
                return audio;
        return fail (f.getFileName() + " holds the metadata of an audio file, but there is no "
                     + f.getFileNameWithoutExtension() + ".wav beside it.");
    }
    return fail (f.getFileName() + " is neither a session nor the metadata of an audio file.");
}

bool startsLikeSession (const juce::File& f)
{
    if (! isSessionFile (f)) return false;
    juce::FileInputStream in (f);
    if (! in.openedOk()) return false;
    char head[512] {};
    const int n = in.read (head, (int) sizeof (head) - 1);
    return n > 0 && juce::String::fromUTF8 (head, n).contains (kSessionFileFormat);
}

bool canWriteBack (const juce::File& f)
{
    return f.hasFileExtension ("wav;aif;aiff;flac;wv;ogg");
}

juce::File commonFolder (const std::vector<juce::File>& files)
{
    if (files.empty()) return {};
    juce::File folder = files.front().getParentDirectory();
    for (const auto& f : files)
        while (! f.isAChildOf (folder))
        {
            const auto up = folder.getParentDirectory();
            if (up == folder) return {};   // not even the disk's root
            folder = up;
        }
    // The root of the disk is not a folder they were put in together.
    return folder.getParentDirectory() == folder ? juce::File() : folder;
}

std::vector<juce::File> bundleTargets (const std::vector<juce::File>& files, const juce::File& folder, bool* foldersKept)
{
    std::vector<juce::File> outside;
    for (const auto& f : files)
        if (! f.isAChildOf (folder))
            outside.push_back (f);
    const juce::File common = commonFolder (outside);
    const int commonDepth = partsOf (common).size();
    const bool keep = common != juce::File()
        && std::all_of (outside.begin(), outside.end(), [commonDepth] (const juce::File& f)
                        { return partsOf (f).size() - 1 - commonDepth <= kMaxBundleDepth; });
    if (foldersKept != nullptr) *foldersKept = keep;
    std::set<juce::String> planned;
    std::vector<juce::File> out;
    for (const auto& f : files)
    {
        if (f.isAChildOf (folder)) { out.push_back (f); continue; }
        const auto target = freeTarget (keep ? below (folder, partsOf (f), commonDepth) : folder.getChildFile (f.getFileName()), planned);
        planned.insert (target.getFullPathName().toLowerCase());
        out.push_back (target);
    }
    return out;
}

juce::File findUnderRoot (const juce::File& file, const juce::File& root)
{
    const auto parts = partsOf (file);
    for (int from = 0; from < parts.size(); ++from)
    {
        if (parts[from].containsChar (':')) continue;   // a Windows disk
        if (const auto f = below (root, parts, from); f.existsAsFile())
            return f;
    }
    return {};
}

std::vector<std::vector<juce::File>> scanForFiles (const std::vector<juce::File>& wanted, const std::vector<juce::File>& folders,
                                                   const std::atomic<bool>* cancel, std::atomic<int>* foldersSeen)
{
    std::vector<std::vector<juce::File>> out (wanted.size());
    std::map<juce::String, std::vector<size_t>> byName;
    for (size_t i = 0; i < wanted.size(); ++i)
        byName[wanted[i].getFileName().toLowerCase()].push_back (i);
    auto stop = [cancel] { return cancel != nullptr && cancel->load(); };
    juce::File last;
    for (const auto& folder : folders)
    {
        if (! folder.isDirectory()) continue;
        for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles,
                                                                juce::File::FollowSymlinks::noCycles))
        {
            if (stop()) return out;
            const juce::File f = entry.getFile();
            if (foldersSeen != nullptr)
                if (const auto parent = f.getParentDirectory(); parent != last) { last = parent; ++*foldersSeen; }
            const auto it = byName.find (f.getFileName().toLowerCase());
            if (it == byName.end()) continue;
            for (size_t i : it->second)   // a folder inside another one of the list: once
                if (std::find (out[i].begin(), out[i].end(), f) == out[i].end())
                    out[i].push_back (f);
        }
    }
    return out;
}

juce::File bestMatch (const juce::File& wanted, const std::vector<juce::File>& found)
{
    const auto want = partsOf (wanted);
    auto shared = [&want] (const juce::File& f)
    {
        const auto p = partsOf (f);
        int n = 0;
        while (n < p.size() && n < want.size() && p[p.size() - 1 - n].equalsIgnoreCase (want[want.size() - 1 - n])) ++n;
        return n;
    };
    juce::File best;
    int bestShared = -1;
    for (const auto& f : found)
    {
        const int n = shared (f);
        if (n > bestShared || (n == bestShared && f.getLastModificationTime() > best.getLastModificationTime()))
        {
            best = f;
            bestShared = n;
        }
    }
    return best;
}

std::vector<std::vector<float>> mixGains (const Session& s, const ScaleCalibration& scale,
                                          const std::vector<bool>& muted, ScaleCalibration& mixScale)
{
    const int in = s.totalChannels();
    auto isMuted = [&muted] (int ch) { return ch < (int) muted.size() && muted[(size_t) ch]; };
    mixScale = scale;
    mixScale.channelFullScale.clear();
    const bool calibrated = scale.unit != ScaleCalibration::Unit::None;
    double full = 0.0;
    for (int ch = 0; ch < in; ++ch)
        if (! isMuted (ch)) full = std::max (full, scale.fullScaleFor (ch));
    if (calibrated && full > 0.0) mixScale.fullScaleValue = full;

    int outs = 1;
    bool any = false;
    for (int c : s.laneChannels) outs = std::max (outs, c);
    std::vector<std::vector<float>> gains ((size_t) outs, std::vector<float> ((size_t) std::max (0, in), 0.0f));
    for (int lane = 0; lane < s.numLanes(); ++lane)
    {
        const int first = s.laneFirstChannel (lane), n = s.laneChannels[(size_t) lane];
        for (int i = 0; i < n; ++i)
        {
            const int ch = first + i;
            if (isMuted (ch)) continue;
            any = true;
            const float g = calibrated && full > 0.0 ? (float) (scale.fullScaleFor (ch) / full) : 1.0f;
            if (n == 1)
                for (auto& out : gains) out[(size_t) ch] = g;
            else
                gains[(size_t) i][(size_t) ch] = g;
        }
    }
    if (! any) gains.clear();
    return gains;
}

} // namespace sc::session
