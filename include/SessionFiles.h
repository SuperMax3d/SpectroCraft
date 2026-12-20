#pragma once
// SpectroCraft - the files of a session (issue #301, Max's review of PR #302),
// the part without an interface: which document a .json file opens, where
// File > Session > Bundle Data Files copies each file, how Relink Data Files
// finds a file that moved (new root, folder, scan of folders), and how
// Mixdown mixes the tracks. Application runs them on a document
// (src/ApplicationSessionFiles.cpp), the window is include/RelinkDialog.h.
#include <JuceHeader.h>

#include "ScaleCalibration.h"
#include "Session.h"

#include <atomic>
#include <functional>
#include <vector>

namespace sc::session
{

/** What File > Open opens for `f`: a .json file is a session file (itself),
    or holds a WAV's metadata (issue #301: that WAV - "<audio file>.meta.json"
    by its name, another name by the audio file of the same name beside it).
    File() with `why` when it is neither or the WAV is not there. Any other
    file: itself. */
juce::File documentFileFor (const juce::File& f, juce::String* why = nullptr);
/** True for a .json file that starts like a session file (reads its first
    bytes only: for the lists of a folder). */
bool startsLikeSession (const juce::File& f);

/** Formats a session can write a file back in; a file in another one (MP3, a
    movie, ...) is written as a WAV instead. */
bool canWriteBack (const juce::File& f);

/** The deepest folder that holds every file; File() when they share none but
    the disk's root (or are on different disks). */
juce::File commonFolder (const std::vector<juce::File>& files);

/** Bundle Data Files: their folders are recreated when every file is at most
    this many folders below the one they share; else all go side by side. */
inline constexpr int kMaxBundleDepth = 4;
/** Where each file goes in `folder`. A file already in it stays. Two files
    never share a target, and no target exists on disk yet. `foldersKept`
    (optional): whether the sub-folders are recreated. */
std::vector<juce::File> bundleTargets (const std::vector<juce::File>& files, const juce::File& folder,
                                       bool* foldersKept = nullptr);

/** Relink, New Root: `file` as it is below `root` now - the longest end of its
    former path that exists there ("/old/proj/audio/a.wav" under "/new": tries
    old/proj/audio/a.wav, proj/audio/a.wav, audio/a.wav, a.wav). File() = none. */
juce::File findUnderRoot (const juce::File& file, const juce::File& root);

/** Relink, Scan: every file with the name of one of `wanted` in `folders` and
    their sub-folders (in step with `wanted`; names compared without case).
    Runs on any thread; stops when `cancel` is set. `foldersSeen` counts. */
std::vector<std::vector<juce::File>> scanForFiles (const std::vector<juce::File>& wanted,
                                                   const std::vector<juce::File>& folders,
                                                   const std::atomic<bool>* cancel = nullptr,
                                                   std::atomic<int>* foldersSeen = nullptr);
/** The best of several finds: the most folders in common with the former path
    from its end, then the most recent one. File() when there are none. */
juce::File bestMatch (const juce::File& wanted, const std::vector<juce::File>& found);

/** Mixdown: gain[output][session channel]. As the session plays: channel i of
    a track goes to output i, a mono track to every output; as many outputs as
    the widest track has channels. The tracks add up (nothing is divided: the
    file is 32-bit float). Muted channels stay out. With different
    calibrations, each channel is brought to the mix's full-scale value
    (`mixScale`), so levels in Pa / dB-SPL stay right. Empty when every
    channel is muted. */
std::vector<std::vector<float>> mixGains (const Session& s, const ScaleCalibration& scale,
                                          const std::vector<bool>& muted, ScaleCalibration& mixScale);

} // namespace sc::session
