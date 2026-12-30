// SpectroCraft — generic AI model manager (Phase 0 of the AI plan).
//
// A small registry of known models, each described by a set of files with
// download URLs + SHA-256 checksums. Models are stored under
// %APPDATA%/SpectroCraft/models/<model-id>/ and are downloaded on first use
// (auto-download with progress), verified against their checksums, and never
// committed to the git repository. If a download fails, callers show a popup
// explaining how to install the files manually into that folder.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace juce { class File; }

namespace sc { namespace ai {

struct ModelFileSpec {
    std::string url;         // absolute download URL
    std::string sha256;      // 64 lowercase hex chars, verified after download ("" = skip hash check)
    int64_t sizeBytes = 0;   // expected size in bytes (0 = unknown)
    std::string name;        // destination filename (derived from the URL basename when empty)
};

struct ModelSpec {
    std::string id;          // directory name under the models root
    std::string displayName; // user-facing name for dialogs/menus
    std::vector<ModelFileSpec> files;
    int64_t minFreeDiskBytes = 32 * 1024 * 1024;
};

class ModelManager {
public:
    static ModelManager& instance();

    explicit ModelManager(std::string rootOverride = "");

    const std::vector<ModelSpec>& registry() const;

    /** A registry model, or one the user added (issue #321) while its files
        are there. The pointer stays valid as long as this manager. */
    const ModelSpec* find(const std::string& id) const;

    // --- Models the user adds (issue #321) --------------------------------
    // The folder is the only record: what is put there, by the app or by
    // hand, is listed. `kind`: "whisper" (one ggml .bin per model),
    // "denseunet", "deepfilternet2" or "deepfilternet3" (OpenVINO: a folder
    // per model; files put straight in the kind's folder count as one more).
    // Ids: "<kind>-custom/<file or folder>", so an id starting with
    // "whisper-" is a transcription model whoever added it.
    /** modelRoot()/<kind>-custom. */
    juce::File customFolder(const std::string& kind) const;
    std::vector<ModelSpec> customModels(const std::string& kind) const;
    static bool isCustomId(const std::string& id);
    /** What runs the model: "deepfilternet3" for "deepfilternet3" and for
        "deepfilternet3-custom/mine", "whisper" for every whisper model. */
    static std::string kindOf(const std::string& id);
    /** Why find() gave nothing, for the user. */
    std::string unknownModelText(const std::string& id) const;
    /** The file the engine opens: the whisper .bin, the OpenVINO .xml. */
    juce::File mainFile(const ModelSpec& spec) const;
    /** `id`, and for an added model its file's size and date: a model
        replaced under the same name is not taken for the loaded one. */
    std::string cacheKey(const ModelSpec& spec) const;

    // %APPDATA%/SpectroCraft/models, or $SC_MODELS_DIR when it holds an
    // absolute folder (every platform), or the override given to the ctor.
    juce::File modelRoot() const;
    /** The folder of the model's files. */
    juce::File dirFor(const std::string& modelId) const;

    // True when every file of `spec` exists in dirFor(spec.id) with the
    // expected size. (Checksums are verified at download time and by
    // verifyInstalled().)
    // If missingOut is non-null it is cleared, then filled with exactly the
    // basenames of the files that are absent or wrongly sized.
    bool isInstalled(const ModelSpec& spec, std::vector<std::string>* missingOut = nullptr) const;

    // Re-check existing files against their SHA-256 checksums.
    bool verifyInstalled(const ModelSpec& spec, std::string* badFileOut = nullptr) const;

    // Download any missing (or size-mismatched) files. BLOCKING — call from a
    // worker thread. onProgress(fraction 0..1, statusText); returning false
    // cancels the download. Returns true when all files are present + verified.
    // A file:// URL is copied from the local file with the same size and
    // SHA-256 checks (offline mirror, unit-test fixtures).
    using ProgressFn = std::function<bool(float, const std::string&)>;
    bool ensureInstalled(const ModelSpec& spec, ProgressFn onProgress,
                         std::string* errOut = nullptr);

    // Destination file name of a spec file (its name, else the URL basename).
    static std::string fileName(const ModelFileSpec& f);

    // Process-wide record of files whose SHA-256 matched (keyed by path, with
    // the size + modification time seen then), shared with ModelCatalog so a
    // file verified once is not hashed again until it changes.
    static bool wasVerified(const juce::File& f);
    static void markVerified(const juce::File& f);
    static void forgetVerified(const juce::File& f);

private:
    static bool downloadFile(const std::string& url, const juce::File& dest,
                             const std::string& expectedSha256, int64_t expectedSize,
                             ProgressFn onProgress, std::string* errOut);
    static int64_t freeDiskSpaceBytes(const juce::File& dir);

    std::string _rootOverride;
    mutable std::mutex _customMutex;
    mutable std::vector<std::unique_ptr<ModelSpec>> _custom;   // what find() gave for added models
};

}} // namespace sc::ai
