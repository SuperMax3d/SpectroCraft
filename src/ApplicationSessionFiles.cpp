// SpectroCraft - File > Session (issue #301, Max's review of PR #302): what
// Bundle Data Files copies, and Mixdown. The parts that change the document
// (finishSessionBundle, relinkSessionFiles) are in Application.cpp, beside the
// other session edits; the rules are include/SessionFiles.h.
#include "Application.h"
#include "FileMeta.h"
#include "SessionFiles.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    /** The movies the document shows: its tracks, or the one it was opened from. */
    std::vector<juce::File> videoFilesOf (const FileDoc& d)
    {
        std::vector<juce::File> out;
        auto add = [&out] (const juce::File& f)
        {
            if (f != juce::File() && std::find (out.begin(), out.end(), f) == out.end()) out.push_back (f);
        };
        for (const auto& t : d.videoTracks) add (t.file);
        if (d.videoTracks.empty()) add (d.videoFile);
        return out;
    }
}

std::vector<juce::File> Application::sessionVideosToBundle() const
{
    std::vector<juce::File> out;
    SessionBundle with;
    if (planSessionBundle (with, nullptr, true))
        for (const auto& item : with.items)
            if (item.clip < 0) out.push_back (item.from);
    return out;
}

bool Application::planSessionBundle (SessionBundle& out, std::string* errOut, bool withVideos) const
{
    out = {};
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString(); return false; };
    const FileDoc* d = doc();
    if (d == nullptr || ! d->isSessionFile() || ! d->session.active())
        return fail ("Save the session as a session file first.");
    if (d->engine.numChannels() != d->session.totalChannels())
        return fail ("The session's channels changed (a channel was added or removed). Undo that edit first.");
    out.folder = d->file.withFileExtension ("");
    std::vector<juce::File> files;
    std::vector<int> clips;
    for (int i = 0; i < (int) d->session.clips.size(); ++i)
    {
        const auto& c = d->session.clips[(size_t) i];
        if (c.file.getFullPathName().isEmpty())   // a new document's audio: not on disk yet
            out.items.push_back ({ i, {}, out.folder.getChildFile (out.folder.getFileName() + ".wav").getNonexistentSibling(), true });
        else if (c.missing)
            out.missing.addIfNotAlreadyThere (c.file.getFileName());
        else if (std::find (files.begin(), files.end(), c.file) == files.end())   // a file several times: once
        {
            files.push_back (c.file);
            clips.push_back (i);
        }
    }
    std::vector<char> edits;
    for (int i : clips) edits.push_back (sessionFileEdited (*d, i) ? 1 : 0);
    if (withVideos)
        for (const auto& video : videoFilesOf (*d))
        {
            // A movie that is also a sound file of the session goes once -
            // unless its sound was edited: that becomes a WAV.
            const auto same = std::find (files.begin(), files.end(), video);
            if (same != files.end() && edits[(size_t) (same - files.begin())] == 0) continue;
            if (! video.existsAsFile())
                out.missing.addIfNotAlreadyThere (video.getFileName());
            else
            {
                files.push_back (video);   // the same folder rules as the sound files
                clips.push_back (-1);
                edits.push_back (0);
            }
        }
    const auto targets = sc::session::bundleTargets (files, out.folder, &out.foldersKept);
    for (size_t k = 0; k < files.size(); ++k)
    {
        if (targets[k] == files[k]) continue;
        const bool edited = edits[k] != 0;
        out.items.push_back ({ clips[k], files[k],
                               edited && ! sc::session::canWriteBack (files[k]) ? targets[k].withFileExtension (".wav").getNonexistentSibling()
                                                                                : targets[k],
                               edited });
    }
    return true;
}

bool Application::copySessionBundle (const SessionBundle& bundle, const std::function<bool (double)>& progress, std::string* errOut)
{
    double total = 0.0, done = 0.0;
    for (const auto& item : bundle.items)
        if (! item.edited) total += (double) item.from.getSize();
    juce::Array<juce::File> made, madeFolders;
    auto undo = [&]
    {
        for (const auto& f : made) f.deleteFile();
        for (int i = madeFolders.size(); --i >= 0;)   // the deepest first; only empty ones go
            if (madeFolders[i].getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
                madeFolders[i].deleteFile();
        return false;
    };
    auto makeFolder = [&] (const juce::File& folder)
    {
        std::vector<juce::File> missing;
        for (juce::File f = folder; ! f.exists() && f.getParentDirectory() != f; f = f.getParentDirectory())
            missing.push_back (f);
        if (! folder.createDirectory()) return false;
        for (auto it = missing.rbegin(); it != missing.rend(); ++it) madeFolders.add (*it);
        return true;
    };
    for (const auto& item : bundle.items)
    {
        if (item.edited) continue;   // written by finishSessionBundle
        if (progress && ! progress (total > 0.0 ? done / total : 0.0))
        {
            if (errOut != nullptr) errOut->clear();
            return undo();
        }
        made.add (item.to);
        bool ok = makeFolder (item.to.getParentDirectory()) && item.from.copyFileTo (item.to)
                  && item.to.getSize() == item.from.getSize();
        // Its metadata, when it is kept beside it.
        if (const auto side = sc::fileMetaSidecarPath (item.from); ok && side.existsAsFile())
        {
            made.add (sc::fileMetaSidecarPath (item.to));
            ok = side.copyFileTo (sc::fileMetaSidecarPath (item.to));
        }
        if (! ok)
        {
            if (errOut != nullptr)
                *errOut = ("Could not copy " + item.from.getFullPathName() + " to " + item.to.getFullPathName()
                           + " (disk full, or a folder that cannot be written?).").toStdString();
            return undo();
        }
        done += (double) item.from.getSize();
    }
    if (progress) progress (1.0);
    return true;
}

bool Application::mixdownSession (const FileDoc& d, const juce::File& target, const std::function<bool (double)>& progress,
                                  SessionMixdown* info, std::string* errOut) const
{
    auto fail = [errOut] (const juce::String& m) { if (errOut != nullptr) *errOut = m.toStdString(); return false; };
    const auto& s = d.session;
    const auto& eng = d.engine;
    if (! s.active())
        return fail ("There is no session.");
    if (eng.numChannels() != s.totalChannels())
        return fail ("The session's channels changed (a channel was added or removed). Undo that edit first.");
    if (! target.hasFileExtension ("wav"))
        return fail ("A mixdown is a WAV file.");
    for (const auto& c : s.clips)
        if (c.file == target)
            return fail (target.getFileName() + " is a file of the session: choose another name.");
    for (const auto& open : docs)
        if (open->file == target)
            return fail (target.getFileName() + " is open: close it, or choose another name.");

    ScaleCalibration scale;
    const auto& muted = eng.mutedChannels();
    const auto gains = sc::session::mixGains (s, d.scale, muted, scale);
    if (gains.empty())
        return fail ("Every channel is muted.");
    const int64_t n = eng.numSamples();
    if (n <= 0 || n > std::numeric_limits<int>::max())
        return fail ("Nothing to mix, or too long for one file.");

    const int outs = (int) gains.size(), ins = eng.numChannels();
    std::vector<std::vector<float>> mix ((size_t) outs, std::vector<float> ((size_t) n, 0.0f));
    constexpr int64_t block = 1 << 18;
    std::vector<float> in ((size_t) block);
    double peak = 0.0;
    for (int64_t pos = 0; pos < n; pos += block)
    {
        if (progress && ! progress (0.8 * (double) pos / (double) n))
            return fail ({});
        const int64_t k = std::min (block, n - pos);
        for (int ch = 0; ch < ins; ++ch)
        {
            if (std::none_of (gains.begin(), gains.end(), [ch] (const auto& g) { return g[(size_t) ch] != 0.0f; }))
                continue;
            if (! eng.readSamples (ch, pos, k, in.data()))
                return fail ("Could not read the session's audio.");
            for (int o = 0; o < outs; ++o)
                if (const float g = gains[(size_t) o][(size_t) ch]; g != 0.0f)
                    for (int64_t i = 0; i < k; ++i)
                        mix[(size_t) o][(size_t) (pos + i)] += in[(size_t) i] * g;
        }
        for (const auto& row : mix)
            for (int64_t i = pos; i < pos + k; ++i)
                peak = std::max (peak, (double) std::abs (row[(size_t) i]));
    }

    FileDoc out;
    if (! out.engine.initNew (outs, eng.sampleRate(), &mix))
        return fail ("Not enough memory for the mixdown.");
    mix.clear();
    mix.shrink_to_fit();
    d.copyMetadataTo (out, target.getParentDirectory());
    out.scale = scale;
    if (settings.saveDefaultUnit && out.scale.source == ScaleCalibration::Source::Default)
        out.scale.source = ScaleCalibration::Source::File;   // written with it (issue #325)
    out.metaMode = sc::MetaMode::Embedded;   // one file that holds it all
    if (progress && ! progress (0.9))
        return fail ({});
    if (! out.engine.saveFileAs (target))
        return fail ("Could not write " + target.getFullPathName() + " (folder not writable, file locked or disk full?).");
    if (info != nullptr)
        *info = { outs, peak, std::any_of (muted.begin(), muted.end(), [] (bool m) { return m; }) };
    return true;
}
