// SpectroCraft - audio.cpp stem-separation support (external CLI tool).
//
// The "Stem Separation" and "Super Resolution" effects drive the pre-built
// audiocpp_cli binary from the 0xShug0/audio.cpp project: audiocpp_cli.exe
// (Windows x64, release .zip) or audiocpp_cli plus its shared libraries
// (macOS arm64 / x64 with Metal, Linux x64; release .tar.gz). The binary and
// the model weights live in <application data>/SpectroCraft/models/audiocpp/
// and are downloaded on first use (GitHub release / Hugging Face). This
// module owns:
//   - folder + file discovery (binary, models),
//   - downloads with progress/cancel,
//   - binary installation from the release archive,
//   - command-line construction and process execution.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "AcppArguments.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sc { namespace acpp {

/** Folder holding the CLI binary and the model weights:
    <application data>/SpectroCraft/models/audiocpp (created on demand;
    %APPDATA% on Windows, ~/Library on macOS, ~/.config on Linux). When the
    SC_MODELS_DIR environment variable holds an absolute folder (tests, CI),
    <SC_MODELS_DIR>/audiocpp is used instead, on every platform. */
juce::File dir();

/** File name of the CLI executable: audiocpp_cli.exe on Windows,
    audiocpp_cli elsewhere. */
juce::String binaryFileName();

/** Path of the CLI binary inside dir(). */
juce::File binaryPath(const juce::File& d = {});

/** True when a usable CLI binary exists in d (default: dir()). */
bool hasBinary(const juce::File& d = {});

/** Catalogue platform tag of this build: "windows-x64", "macos-arm64",
    "macos-x64", "linux-x64" (or e.g. "linux-arm64", which has no CLI build). */
std::string platformTag();

/** True when the audio.cpp release offers a CLI build for this platform
    (binaryChoices() is not empty). */
bool platformSupported();

/** Every platform tag the release offers a CLI build for (the models run
    wherever the CLI does). */
std::vector<std::string> supportedPlatformTags();

/** All sam-audio-*.gguf model files in d, and the .gguf files of any name whose
    metadata says sam_audio (issue #321), sorted by name. */
std::vector<juce::File> listModels(const juce::File& d = {});

/** All *.gguf model files in d/HTDemucs-6stems-GGUF (the htdemucs_6stems family), sorted by name. */
std::vector<juce::File> listDemucs6Models(const juce::File& d = {});

/** The htdemucs_ft model directory (d/htdemucs_ft) when it exists and holds at least one .gguf file; an empty File otherwise. */
juce::File demucsFtModelDir(const juce::File& d = {});

/** All *.gguf model files in d/HTDemucs-WhineHiss-v1-GGUF (the htdemucs-whine-hiss_v1 family), sorted by name. */
std::vector<juce::File> listWhineHissModels(const juce::File& d = {});

/** All *.gguf model files in d/HTDemucs-WhineHiss-ClickBump-v1-GGUF (the htdemucs-whine-hiss-click-bump_v1 family), sorted by name. */
std::vector<juce::File> listWhineHissClickBumpModels(const juce::File& d = {});

/** All *.gguf model files in d/HTDemucs-WhineHiss-v2-GGUF (the htdemucs-whine-hiss_v2 family), sorted by name. */
std::vector<juce::File> listWhineHissV2Models(const juce::File& d = {});

/** All *.gguf model files in d/HTDemucs-ClicksSpeech-v1-GGUF (the htdemucs-whine-hiss_clicks_speech_v1 family), sorted by name. */
std::vector<juce::File> listClicksSpeechModels(const juce::File& d = {});

// ---------------------------------------------------------------------------
// Super Resolution (FlashSR / AudioSR) support.
// ---------------------------------------------------------------------------

/** The FlashSR model file (d/flashsr/flashsr.safetensors) when it exists;
    an empty File otherwise. */
juce::File flashSrModelFile(const juce::File& d = {});

/** All *.gguf files in d/AudioSR-GGUF, sorted by name. */
std::vector<juce::File> listAudioSRModels(const juce::File& d = {});

// ---------------------------------------------------------------------------
// Models the user adds, and the arguments (issue #321).
// ---------------------------------------------------------------------------

/** The folder that holds a model family's files (modelOptions names, plus
    "gencustom" / "speechcustom": Generate AI's / Generate Speech's added
    models). A model file put there is listed. "sam" is d itself. */
juce::File modelFolder(const juce::String& family, const juce::File& d = {});

/** The CLI's --family for a modelOptions family ("whinehiss" -> "htdemucs");
    "" for the custom families, whose models say it themselves. */
juce::String cliFamilyFor(const juce::String& family);

/** The arguments a family's runs use until the user changes them (see
    AcppArguments.h). `model`: a GGUF that says it is of another family than
    the mode's gets that one (the tool refuses a wrong --family). */
juce::String defaultArguments(const juce::String& family, const juce::File& model = {});

/** One downloadable super-resolution model file (path relative to dir()). */
struct SuperResModelSpec
{
    std::string file;        // e.g. "flashsr/flashsr.safetensors"
    int64_t sizeBytes = 0;   // exact download size
    std::string sha256;      // 64 lowercase hex chars of the file ("" = unknown)
};

/** The FlashSR model files offered for download. */
std::vector<SuperResModelSpec> flashSrChoices();

/** Download URL for one FlashSR model file (audio.cpp repo asset). */
juce::String flashSrUrl(const juce::String& fileName);

/** The AudioSR GGUF models offered for download. */
std::vector<SuperResModelSpec> audioSRChoices();

/** Hugging Face resolve URL for one AudioSR model file. */
juce::String audioSRUrl(const juce::String& fileName);

// ---------------------------------------------------------------------------
// Download catalogue (v0.9.2-drama3-base-small release).
// ---------------------------------------------------------------------------

/** The audio.cpp release the download catalogue pins ("v0.9.7"). */
juce::String releaseTag();

/** Release recorded when the app installed the CLI (release.txt in d);
    "" for an install made before the marker existed (v0.9.2) or by hand. */
juce::String installedRelease(const juce::File& d = {});

/** True when a release tag ("v0.9.7", "v0.9.2-drama3-base-small") is at
    least major.minor.patch; false for an empty or unreadable tag. */
bool releaseAtLeast(const juce::String& tag, int major, int minor, int patch);

/** True when the installed CLI can run the Generate AI models (v0.9.5 or
    later, as recorded by installBinaryFromArchive). */
bool binaryCanGenerate(const juce::File& d = {});

/** One downloadable binary variant of the CLI (for this platform). */
struct BinarySpec
{
    std::string id;          // "cpu", "cuda12.4", "cuda13.3", "vulkan", "metal"
    juce::String label;      // user-facing name
    std::string url;         // GitHub release asset URL
    int64_t sizeBytes = 0;   // exact size of the release archive
    std::string sha256;      // SHA-256 of the release archive ("" = unknown)
    std::string exeSha256;   // SHA-256 of the CLI executable inside the archive
    int64_t exeSizeBytes = 0;
    // Non-empty: the variant must not be installed by the model catalogue
    // (sc::ai::ModelCatalog), with the reason. The setup dialogs still offer it.
    std::string catalogBlocker;
};

/** The CLI variants offered for download on this platform: Windows x64 (cpu,
    cuda12.4, cuda13.3, vulkan), macOS arm64 or x64 (metal), Linux x64 (cpu,
    vulkan); empty elsewhere. */
std::vector<BinarySpec> binaryChoices();

/** File name of the downloaded release archive inside dir():
    audiocpp_bin.zip on Windows, audiocpp_bin.tar.gz elsewhere. */
juce::String archiveFileName();

/** One row of the Backend combo of the Stem Separation / Super Resolution
    windows. */
struct BackendChoice
{
    juce::String label;      // "Cpu", "Cuda", "Vulkan", "Metal"
    juce::String cli;        // --backend value: "cpu", "cuda", "vulkan", "metal"
};

/** Rows of the Backend combo, in id order (id = index + 1, the stored
    acppBackend setting): Cpu, Cuda, Vulkan, plus Metal on macOS. */
std::vector<BackendChoice> backendChoices();

/** --backend value of combo id `id` (1-based); "cpu" when out of range. */
juce::String backendForChoiceId(int id);

/** False when the installed variant (installedVariant()) certainly lacks
    `backend` (a CLI --backend value); true for an unknown variant. */
bool variantSupportsBackend(const juce::String& variant, const juce::String& backend);

/** True for a --backend value the services accept: cpu, cuda, vulkan, metal. */
bool isKnownBackend(const juce::String& backend);

/** One downloadable SAM-Audio GGUF model from Hugging Face. */
struct ModelSpec
{
    std::string file;        // e.g. "sam-audio-small-q8_0.gguf"
    int64_t sizeBytes = 0;   // exact download size
    std::string sha256;      // 64 lowercase hex chars of the file ("" = unknown)
};

/** The SAM-Audio GGUF models offered for download. */
std::vector<ModelSpec> modelChoices();

/** Hugging Face resolve URL for one of the catalogue model files. */
juce::String modelUrl(const juce::String& fileName);

/** One downloadable htdemucs engine model from the Super3dMax Hugging Face
    repos (htdemucs-whine-hiss_v1, -click-bump_v1, _v2 and
    _clicks_speech_v1). */
struct DemucsEngineSpec
{
    int mode = 0;          // StemService::Mode id: 4 to 7
    std::string file;      // gguf file name inside the family folder
    int64_t sizeBytes = 0; // exact download size
    std::string sha256;    // 64 lowercase hex chars of the file ("" = unknown)
};

/** The htdemucs engine models offered for download, in mode then name order. */
std::vector<DemucsEngineSpec> demucsEngineChoices();

/** Hugging Face resolve URL for one of the demucsEngineChoices() files. */
juce::String demucsEngineUrl(const juce::String& fileName);

/** SHA-256 published for one of the catalogue download URLs above (binary
    zips, SAM-Audio, FlashSR and AudioSR files); "" when the URL is unknown.
    downloadFile() uses it when the caller passes no hash. */
std::string knownSha256ForUrl(const std::string& url);

/** Exact size published for one of the catalogue download URLs; 0 when unknown. */
int64_t knownSizeForUrl(const std::string& url);

// ---------------------------------------------------------------------------
// Effects > Generate AI (issue #131): text to sound effects or music.
// ---------------------------------------------------------------------------

/** One generation model the app can download and run. */
struct GenModelSpec
{
    std::string id;          // "moss-sfx", "magenta-small", "magenta-base" (also modelOptions' family)
    juce::String label;      // what the window lists ("Small SFX: MOSS-SoundEffect v2")
    std::string family;      // the CLI's --family
    std::string file;        // path relative to dir()
    std::string url;         // Hugging Face download URL
    int64_t sizeBytes = 0;   // exact download size
    std::string sha256;      // 64 lowercase hex chars of the file
    bool music = false;      // false: sound effects
    double maxSeconds = 30.0;   // the longest request the model takes
    int channels = 1;        // what it produces (48 kHz)
    std::string license;     // SPDX id of the weights
    std::string source;      // the model card
    // Effects > Generate Speech (issue #238): text to speech ("tts") instead
    // of "gen"; the predefined voice and its file, kept beside the model.
    std::string task = "gen";
    std::string voiceId;         // --voice-id
    std::string voiceFile;       // relative to dir() (the model's own embeddings folder)
    std::string voiceUrl;
    int64_t voiceSizeBytes = 0;
    std::string voiceSha256;
    bool speech() const { return task == "tts"; }
};

/** The generation models, in the window's order: Small SFX
    (MOSS-SoundEffect v2, Apache-2.0), Small Music (Magenta RealTime 2 Small,
    CC-BY-4.0), Medium Music (Magenta RealTime 2 Base, CC-BY-4.0). */
std::vector<GenModelSpec> generationChoices();

/** Effects > Generate Speech (issue #238): the text-to-speech models, small
    first (PocketTTS Small 7M ReFL, English, CC-BY-4.0: light enough to read
    the Help panel's tutorials aloud), then PocketTTS Small 18M ReFL. Both
    take the predefined "alba" voice that comes with them. */
std::vector<GenModelSpec> speechChoices();

/** The model with that id, if any (generation or speech). */
std::optional<GenModelSpec> generationSpec(const juce::String& id);

/** Generate AI's (speech: Generate Speech's) models the user added, sorted by
    name: the .gguf files of modelFolder ("gencustom" / "speechcustom"). id
    "custom/<file name>", label the file's name, family from the file ("" when
    it does not say); no URL, no licence. A speech model takes the first voice
    of an embeddings folder beside it, if there is one. */
std::vector<GenModelSpec> customGenerationModels(bool speech, const juce::File& d = {});

/** True for the id of a model the user added. */
inline bool isCustomModelId(const std::string& id) { return id.rfind ("custom/", 0) == 0; }

/** Full argument vector for one text-to-speech run (issue #238):
    --task tts --family <f> --model <m> --backend <b> --voice-id <v>
    --text <text> --out <o> --log */
juce::StringArray buildSpeechCliArgs(const GenModelSpec& spec, const juce::File& model,
                                     const juce::String& backend, const juce::String& text, const juce::File& outWav);

/** Seconds as the CLI gets them: one decimal ("10.0"). */
juce::String formatGenSeconds(double secs);

/** Full argument vector (exe path excluded) for one generation run:
    --task gen --family <f> --model <m> --backend <b> --text <prompt>
    --request-option duration_sec=<s> [--request-option seed=<n>]
    --out <o> --log   (seed < 0: none, the tool picks one) */
juce::StringArray buildGenerateCliArgs(const GenModelSpec& spec, const juce::File& model,
                                       const juce::String& backend, const juce::String& prompt,
                                       double seconds, int64_t seed, const juce::File& outWav);

// ---------------------------------------------------------------------------
// Model versions shown in the Stem Separation / Super Resolution windows
// (issue #38): every version of the family, installed or not.
// ---------------------------------------------------------------------------

/** One version of a model family, as the windows list it. */
struct ModelOption
{
    juce::String name;       // file name shown in the list ("sam-audio-small-q8_0.gguf")
    juce::File file;         // the installed file (or folder); empty = not installed
    juce::String url;        // download URL; empty = not downloadable (manual family)
    int64_t sizeBytes = 0;   // download size (0 = unknown)
    juce::File dest;         // where a download goes
    // Files the model needs beside it (a speech model's voice, issue #238):
    // downloaded with it; the option is installed only when they are there.
    struct Extra { juce::String url; juce::File dest; int64_t sizeBytes = 0; };
    std::vector<Extra> extras;
    bool installed() const { return file != juce::File(); }
    /** Not one of the app's downloads: put there by the user. */
    bool custom() const { return url.isEmpty(); }
};

/** The settings key of a model's own arguments (Settings::acppArguments): the
    family for the app's models (one set for all its versions), the family and
    the file's name for a model the user added. */
juce::String argumentsKey(const juce::String& family, const ModelOption* model);

/** Families: a GenModelSpec id (its one file), "sam" (Sam Audio), "demucs6" (htdemucs_6stems), "demucsft"
    (htdemucs_ft), "whinehiss" (htdemucs-whine-hiss_v1), "whinehissclickbump"
    (htdemucs-whine-hiss-click-bump_v1), "whinehissv2" (htdemucs-whine-hiss_v2),
    "clicksspeech" (htdemucs-whine-hiss_clicks_speech_v1), "flashsr", "audiosr";
    "stemcustom" / "srcustom" (issue #321): any other separation / enhancement
    model of audio.cpp, added by the user.
    The download
    catalogue's versions first, in its order (installed or not), then the
    installed files the catalogue does not know. The manual families
    (demucs6, demucsft) list only what is installed. */
std::vector<ModelOption> modelOptions(const juce::String& family, const juce::File& d = {});

/** Index in binaryChoices() of the build that matches a --backend value
    ("cuda" -> the first CUDA build, ...); 0 when none does. */
int binaryChoiceForBackend(const juce::String& backendCli);

// ---------------------------------------------------------------------------
// Installed-binary variant marker (written when we install a binary).
// ---------------------------------------------------------------------------

/** Variant id ("cpu", "cuda12.4", ...) recorded at install time; "" if the
    binary was placed there manually or no marker exists. */
juce::String installedVariant(const juce::File& d = {});

void setInstalledVariant(const juce::String& variantId, const juce::File& d = {});

// ---------------------------------------------------------------------------
// Downloads (blocking - call from a worker thread).
// ---------------------------------------------------------------------------

/** Download url to dest via dest.part + rename. An interrupted attempt keeps
    the .part file and the next call resumes from where it stopped (HTTP
    Range), so multi-GB models survive flaky connections (#98). onProgress
    (fraction 0..1) returning false cancels the transfer. Returns true on
    success: a 2xx HTTP status, a complete transfer (no network error,
    Content-Length honoured), when expectedBytes > 0 exactly that many bytes
    and, when a SHA-256 is known (expectedSha256, else knownSha256ForUrl(url)),
    bytes with exactly that digest. Any other failure deletes the .part file
    (an interrupted transfer keeps it for resume) and leaves dest untouched.
    WinINet on Windows, juce::WebInputStream elsewhere (NSURLSession on macOS,
    libcurl on Linux). */
bool downloadFile(const std::string& url, const juce::File& dest,
                  const std::function<bool(float)>& onProgress,
                  std::string* errOut, int64_t expectedBytes = 0,
                  const std::string& expectedSha256 = {});

/** Parse an HTTP Content-Length header value (64-bit); 0 when absent or
    malformed. */
int64_t parseContentLength(const char* text);

/** Split an http(s) URL into host / port / path; false when url is not a
    plain absolute URL. Used by the Windows ranged-resume request. */
struct ParsedUrl { std::string host; int port = 443; std::string path; };
bool parseHttpUrl(const std::string& url, ParsedUrl& out);

/** Resume support (#98): offset to continue a download of dest from, based on
    any "dest.part" file left by an interrupted attempt. Stale partials (at or
    above the expected size, when that is known) are deleted and 0 returned. */
int64_t prepareResume(const juce::File& dest, int64_t expectedBytes);

/** Empty when a finished transfer may be installed, else the user-facing
    reason. httpStatus / contentLength / expectedBytes of 0 mean unknown. */
juce::String validateDownload(int httpStatus, int64_t contentLength, int64_t expectedBytes,
                              int64_t received, bool transferError);

/** Empty when actualSha256 matches expectedSha256 (or nothing is expected),
    else the user-facing reason. Comparison is case-insensitive. */
juce::String validateSha256(const std::string& expectedSha256, const std::string& actualSha256);

/** Final step of downloadFile (platform-independent, exposed for tests):
    validates the transfer, the SHA-256 of the received bytes (when
    expectedSha256 is non-empty) and the bytes on disk, then renames part to
    dest. On failure dest is left untouched and errOut is set; an interrupted
    transfer keeps part for the next resume (#98), any other failure deletes it. */
bool commitDownload(const juce::File& part, const juce::File& dest,
                    int httpStatus, int64_t contentLength, int64_t expectedBytes,
                    int64_t received, bool transferError, std::string* errOut,
                    const std::string& expectedSha256 = {},
                    const std::string& actualSha256 = {});

/** Streaming SHA-256 of a file, 64 lowercase hex chars; "" when the file
    cannot be read or onProgress (fraction 0..1) returned false. */
std::string sha256OfFile(const juce::File& f,
                         const std::function<bool(float)>& onProgress = nullptr);

/** Install the CLI from a downloaded release archive into d and record the
    variant marker. The format is read from the first bytes of the file:
      - .zip (Windows builds): audiocpp_cli.exe only (binaryFileName());
      - .tar.gz (macOS / Linux builds): the executable plus the shared
        libraries next to it (lib*.so*, *.dylib), made executable; the
        library names are kept in runtime-files.txt so that a later install
        or removeInstalledBinary() deletes them.
    The archive itself is deleted afterwards. When the catalogue knows the
    executable's SHA-256 for variantId, the extracted file must match it
    (else nothing is installed and the call fails). A refused archive leaves
    an installed binary, its libraries and its variant marker untouched. */
bool installBinaryFromArchive(const juce::File& archivePath, const juce::String& variantId,
                              const juce::File& d = {}, std::string* errOut = nullptr);

/** Extract the runtime files of a .tar.gz release archive into destDir: the
    executable (binaryFileName()) and the shared libraries (lib*.so*,
    *.dylib), top-level entries only; everything else (tools, model specs,
    the other executables) is skipped. Handles ustar / GNU / pax headers and
    symbolic links between extracted files (copied). Returns the extracted
    file names; empty on failure, with errOut set (not a tar.gz, truncated,
    no executable inside). Exposed for tests. */
std::vector<juce::String> extractRuntimeFromTarGz(const juce::File& archive, const juce::File& destDir,
                                                  std::string* errOut = nullptr);

/** Delete the installed CLI binary, its libraries (runtime-files.txt) and
    the variant marker from d. Returns false when the executable could not be
    deleted (running?). */
bool removeInstalledBinary(const juce::File& d = {});

/** File names of the libraries a .tar.gz install put next to the executable
    in d (runtime-files.txt); empty for a Windows install. */
juce::StringArray installedRuntimeLibraries(const juce::File& d = {});

// ---------------------------------------------------------------------------
// CLI invocation. The run functions take the user's own arguments (issue #321,
// a template of AcppArguments.h) last; empty = the ones documented here.
// ---------------------------------------------------------------------------

/** One include/exclude time range for a description. Times are in seconds
    relative to the start of the input WAV handed to the tool (NOT relative
    to the whole source document). */
struct Anchor
{
    bool include = true;     // true = "+", false = "-"
    double startSecs = 0.0;
    double stopSecs = 0.0;
};

/** Format one time value for the anchors option: up to 4 decimals with
    trailing zeros trimmed (0.1 -> "0.1", 6.9 -> "6.9"). */
juce::String formatAnchorTime(double secs);

/** Build the --request-option value for a non-empty anchor list, e.g.
    anchors=[[\"-\",0.1,0.5],[\"+\",1.5,4.9]]  - empty string when no anchors. */
juce::String buildAnchorsOption(const std::vector<Anchor>& anchors);

/** Average every channel of a multichannel buffer into one mono track
    (shorter channels are padded with zeros before averaging). A single-
    channel input is returned as-is; an empty input gives an empty result. */
std::vector<float> downmixToMono(const std::vector<std::vector<float>>& in);

/** Full argument vector (exe path excluded) in the documented order:
    --task s2s --family sam_audio --model <m> --backend <b> --audio <a>
    --text <t> [--request-option anchors=...] --out-dir <d> --log */
juce::StringArray buildCliArgs(const juce::File& model, const juce::String& backend,
                               const juce::File& audioIn, const juce::String& text,
                               const std::vector<Anchor>& anchors,
                               const juce::File& outDir);

/** Full argument vector (exe path excluded) in the documented order for the plain separation task used by the htdemucs families:
    --task sep --family <f> --model <m> --backend <b> --audio <a> --out-dir <d> --log */
juce::StringArray buildSepCliArgs(const juce::String& family, const juce::File& model,
                                  const juce::String& backend, const juce::File& audioIn,
                                  const juce::File& outDir);

/** Result of one CLI run. */
struct RunResult
{
    int exitCode = -1;
    juce::String stdoutText;
    juce::String stderrText;
    bool cancelled = false;   // true when the user stopped the run
};

/** Blocking stem-separation run (call from a worker thread). The process is
    polled every 200 ms: shouldContinue() returning false terminates it (on
    macOS / Linux its whole process group), and onLogLine() receives each
    completed stdout line as it arrives (--log progress). stdin is the null
    device. On success outDir contains target.wav + residual.wav. */
bool runStemSeparation(const juce::File& binary, const juce::File& model,
                       const juce::String& backend, const juce::File& audioIn,
                       const juce::String& text, const std::vector<Anchor>& anchors,
                       const juce::File& outDir,
                       const std::function<bool()>& shouldContinue,
                       const std::function<void(const juce::String&)>& onLogLine,
                       RunResult* resOut, std::string* errOut,
                       const juce::String& arguments = {});

/** Blocking run of the plain separation task (call from a worker thread). Same polling/cancellation contract as runStemSeparation; on success outDir holds one named .wav file per stem. */
bool runSepTask(const juce::File& binary, const juce::String& family, const juce::File& model,
                const juce::String& backend, const juce::File& audioIn, const juce::File& outDir,
                const std::function<bool()>& shouldContinue,
                const std::function<void(const juce::String&)>& onLogLine,
                RunResult* resOut, std::string* errOut,
                const juce::String& arguments = {});

/** Full argument vector (exe path excluded) for one super-resolution run:
    FlashSR (mode 1): --task s2s --family builtin_audio_utils --model <m>
        --load-option utility=flashsr --backend <b> --audio <a> --out <o> --log
    AudioSR (mode 2): --task s2s --family audiosr --model <m>
        --backend <b> --audio <a> --out <o> --log
    A model the user added (mode 3, issue #321): as AudioSR, with the family
    its file names; empty when it names none. */
juce::StringArray buildSuperResCliArgs(int mode, const juce::File& model,
                                       const juce::String& backend,
                                       const juce::File& audioIn, const juce::File& outWav);

/** Blocking super-resolution run (call from a worker thread). Same polling/
    cancellation contract as runStemSeparation; on success outWav holds the
    enhanced result (mono 48 kHz for both families - they downmix and
    resample internally, so the input may be any rate/channel count). */
bool runSuperResTask(const juce::File& binary, int mode, const juce::File& model,
                     const juce::String& backend, const juce::File& audioIn,
                     const juce::File& outWav,
                     const std::function<bool()>& shouldContinue,
                     const std::function<void(const juce::String&)>& onLogLine,
                     RunResult* resOut, std::string* errOut,
                     const juce::String& arguments = {});

/** Blocking generation run (call from a worker thread). Same polling/
    cancellation contract as runStemSeparation; on success outWav holds the
    generated audio (48 kHz; mono for MOSS-SoundEffect, stereo for Magenta). */
bool runGenerateTask(const juce::File& binary, const GenModelSpec& spec, const juce::File& model,
                     const juce::String& backend, const juce::String& prompt, double seconds,
                     int64_t seed, const juce::File& outWav,
                     const std::function<bool()>& shouldContinue,
                     const std::function<void(const juce::String&)>& onLogLine,
                     RunResult* resOut, std::string* errOut,
                     const juce::String& arguments = {});

/** Blocking text-to-speech run (issue #238; same contract as runGenerateTask). */
bool runSpeechTask(const juce::File& binary, const GenModelSpec& spec, const juce::File& model,
                   const juce::String& backend, const juce::String& text, const juce::File& outWav,
                   const std::function<bool()>& shouldContinue,
                   const std::function<void(const juce::String&)>& onLogLine,
                   RunResult* resOut, std::string* errOut,
                   const juce::String& arguments = {});

}} // namespace sc::acpp
