// SpectroCraft - audio.cpp stem-separation support (external CLI tool).
#include "AudioCpp.h"
#include "CustomModels.h"   // sc::custom::ggufFamily
#include "AI/Sha256.h"
#include "Resampler.h"

#include <cstdint>
#include <cstdlib>   // std::strtol
#include <cstring>
#include <map>
#include <memory>

#if JUCE_WINDOWS
#  include <windows.h>
#  include <wininet.h>
#else
#  include "PythonScripts.h"   // sc::py::runProcessEx (process group, line callback)
#endif

namespace sc { namespace acpp {

juce::File dir()
{
    // SC_MODELS_DIR=<absolute folder> replaces the models root on every
    // platform (same rule as sc::ai::ModelManager): tests and CI never touch
    // the user's real folder.
    juce::File modelsRoot = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                .getChildFile ("SpectroCraft")
                                .getChildFile ("models");
    {
        const juce::String env = juce::SystemStats::getEnvironmentVariable ("SC_MODELS_DIR", {}).trim ();
        if (env.isNotEmpty () && juce::File::isAbsolutePath (env))
            modelsRoot = juce::File (env);
    }
    const juce::File d = modelsRoot.getChildFile ("audiocpp");
    if (!d.exists())
        d.createDirectory();
    return d;
}

juce::String binaryFileName()
{
#if JUCE_WINDOWS
    return "audiocpp_cli.exe";
#else
    return "audiocpp_cli";
#endif
}

juce::File binaryPath(const juce::File& d)
{
    return (d.getFullPathName().isEmpty() ? dir() : d).getChildFile (binaryFileName ());
}

bool hasBinary(const juce::File& d)
{
    const juce::File b = binaryPath (d);
    return b.existsAsFile () && b.getSize () > 0;
}

std::string platformTag()
{
#if JUCE_WINDOWS
    return "windows-x64";   // the release ships x64 executables only
#elif JUCE_MAC
#  if defined(__aarch64__) || defined(__arm64__)
    return "macos-arm64";
#  else
    return "macos-x64";
#  endif
#else
#  if defined(__x86_64__)
    return "linux-x64";
#  elif defined(__aarch64__)
    return "linux-arm64";
#  else
    return "linux-other";
#  endif
#endif
}

bool platformSupported()
{
    return !binaryChoices ().empty ();
}

std::vector<std::string> supportedPlatformTags()
{
    return { "windows-x64", "macos-arm64", "macos-x64", "linux-x64" };
}

std::vector<juce::File> listModels(const juce::File& d)
{
    std::vector<juce::File> out;
    const juce::File root = (d.getFullPathName().isEmpty() ? dir() : d);
    if (!root.isDirectory()) return out;
    for (auto entry : juce::RangedDirectoryIterator (root, false))
    {
        const juce::String name = entry.getFile().getFileName();
        if (name.endsWithIgnoreCase (".gguf")
            && (name.startsWithIgnoreCase ("sam-audio-") || sc::custom::ggufFamily (entry.getFile()) == "sam_audio"))
            out.push_back (entry.getFile());
    }
    std::sort (out.begin (), out.end (),
               [] (const juce::File& a, const juce::File& b) {
                   return a.getFileName().toLowerCase() < b.getFileName().toLowerCase(); });
    return out;
}

std::vector<juce::File> listDemucs6Models(const juce::File& d)
{
    std::vector<juce::File> out;
    // `d` is the models root, like listModels (#98: it was taken as the
    // family folder, so the window listed the root's Sam Audio files here).
    const juce::File root = (d.getFullPathName().isEmpty() ? dir() : d).getChildFile ("HTDemucs-6stems-GGUF");
    if (!root.isDirectory()) return out;
    for (auto entry : juce::RangedDirectoryIterator (root, false))
        if (entry.getFile().hasFileExtension ("gguf"))
            out.push_back (entry.getFile());
    std::sort (out.begin (), out.end (),
               [] (const juce::File& a, const juce::File& b) {
                   return a.getFileName().toLowerCase() < b.getFileName().toLowerCase(); });
    return out;
}

juce::File demucsFtModelDir(const juce::File& d)
{
    // `d` is the models root (#98: taken as the folder itself, any root with
    // a Sam Audio file passed for an installed htdemucs_ft, which then failed).
    const juce::File root = (d.getFullPathName().isEmpty() ? dir() : d).getChildFile ("htdemucs_ft");
    if (!root.isDirectory()) return {};
    for (auto entry : juce::RangedDirectoryIterator (root, false))
        if (entry.getFile().hasFileExtension ("gguf"))
            return root;
    return {};
}

namespace {
std::vector<juce::File> listGgufIn(const juce::File& d, const juce::String& folder, const juce::String& extensions = "gguf")
{
    std::vector<juce::File> out;
    // `d` is the models root (#98: it was taken as the family folder, so a
    // downloaded model in <root>/<folder> never showed as installed and Run
    // downloaded it again, while the root's Sam Audio files were listed).
    const juce::File root = (d.getFullPathName().isEmpty() ? dir() : d).getChildFile (folder);
    if (!root.isDirectory()) return out;
    for (auto entry : juce::RangedDirectoryIterator (root, false))
        if (entry.getFile().hasFileExtension (extensions))
            out.push_back (entry.getFile());
    std::sort (out.begin (), out.end (),
               [] (const juce::File& a, const juce::File& b) {
                   return a.getFileName().toLowerCase() < b.getFileName().toLowerCase (); });
    return out;
}
} // namespace

std::vector<juce::File> listWhineHissModels(const juce::File& d)
{
    return listGgufIn (d, "HTDemucs-WhineHiss-v1-GGUF");
}

std::vector<juce::File> listWhineHissClickBumpModels(const juce::File& d)
{
    return listGgufIn (d, "HTDemucs-WhineHiss-ClickBump-v1-GGUF");
}

std::vector<juce::File> listWhineHissV2Models(const juce::File& d)
{
    return listGgufIn (d, "HTDemucs-WhineHiss-v2-GGUF");
}

std::vector<juce::File> listClicksSpeechModels(const juce::File& d)
{
    return listGgufIn (d, "HTDemucs-ClicksSpeech-v1-GGUF");
}

juce::File flashSrModelFile(const juce::File& d)
{
    const juce::File f = (d.getFullPathName().isEmpty() ? dir() : d)
                             .getChildFile ("flashsr")
                             .getChildFile ("flashsr.safetensors");
    return f.existsAsFile () ? f : juce::File ();
}

std::vector<juce::File> listAudioSRModels(const juce::File& d)
{
    std::vector<juce::File> out;
    // `d` is the models root (like flashSrModelFile), not the GGUF folder.
    const juce::File root = (d.getFullPathName().isEmpty() ? dir() : d)
                                .getChildFile ("AudioSR-GGUF");
    if (!root.isDirectory()) return out;
    for (auto entry : juce::RangedDirectoryIterator (root, false))
        if (entry.getFile().hasFileExtension ("gguf"))
            out.push_back (entry.getFile());
    std::sort (out.begin (), out.end (),
               [] (const juce::File& a, const juce::File& b) {
                   return a.getFileName().toLowerCase() < b.getFileName().toLowerCase(); });
    return out;
}

juce::File modelFolder(const juce::String& family, const juce::File& d)
{
    const juce::File root = (d.getFullPathName().isEmpty() ? dir() : d);
    static const std::map<juce::String, juce::String> folders {
        { "demucs6", "HTDemucs-6stems-GGUF" },
        { "demucsft", "htdemucs_ft" },
        { "whinehiss", "HTDemucs-WhineHiss-v1-GGUF" },
        { "whinehissclickbump", "HTDemucs-WhineHiss-ClickBump-v1-GGUF" },
        { "whinehissv2", "HTDemucs-WhineHiss-v2-GGUF" },
        { "clicksspeech", "HTDemucs-ClicksSpeech-v1-GGUF" },
        { "stemcustom", "Custom-Stems" },
        { "flashsr", "flashsr" },
        { "audiosr", "AudioSR-GGUF" },
        { "srcustom", "Custom-SuperResolution" },
        { "gencustom", "Custom-Generate" },
        { "speechcustom", "Custom-Speech" } };
    if (const auto it = folders.find (family); it != folders.end())
        return root.getChildFile (it->second);
    if (const auto gen = generationSpec (family))
        return root.getChildFile (juce::String (gen->file)).getParentDirectory();
    return root;   // "sam"
}

juce::String cliFamilyFor(const juce::String& family)
{
    if (family == "sam") return "sam_audio";
    if (family == "demucs6") return "htdemucs_6stems";
    if (family == "demucsft" || family == "whinehiss" || family == "whinehissclickbump"
        || family == "whinehissv2" || family == "clicksspeech") return "htdemucs";
    if (family == "flashsr") return "builtin_audio_utils";
    if (family == "audiosr") return "audiosr";
    if (const auto gen = generationSpec (family)) return juce::String (gen->family);
    return {};
}

juce::String defaultArguments(const juce::String& family, const juce::File& model)
{
    const juce::String said = sc::custom::ggufFamily (model);
    const juce::String cli = said.isNotEmpty() ? said : cliFamilyFor (family);
    if (family == "sam") return samArguments (cli);
    if (family == "flashsr") return enhanceArguments (cli, "flashsr");
    if (family == "audiosr" || family == "srcustom") return enhanceArguments (cli);
    if (family == "gencustom") return generateArguments (cli);
    if (family == "speechcustom") return speechArguments (cli);
    if (const auto gen = generationSpec (family)) return gen->speech() ? speechArguments (cli) : generateArguments (cli);
    return separationArguments (cli);
}

juce::String argumentsKey(const juce::String& family, const ModelOption* model)
{
    return model != nullptr && model->custom() ? family + "/" + model->name : family;
}

std::vector<SuperResModelSpec> flashSrChoices()
{
    // The FlashSR weights ship as an asset of the audio.cpp repository itself.
    // SHA-256 computed 2026-11-05 from the file at the pinned commit below.
    std::vector<SuperResModelSpec> v;
    v.push_back ({ "flashsr/flashsr.safetensors", 356008,
                   "cfa15eb8576e50cff30bc9851fc2ca8e74b6ea379fbcded03c9cc44458b1c6e2" });
    return v;
}

juce::String flashSrUrl(const juce::String& fileName)
{
    // Pinned to the commit that added the file (38156353, 2026-06-25) rather
    // than "main": the published SHA-256 must keep matching the bytes served.
    return "https://github.com/0xShug0/audio.cpp/raw/38156353396fae68d10388c960b900a8fda8373f"
           "/assets/framework/audio_utilities/" + fileName;
}

std::vector<SuperResModelSpec> audioSRChoices()
{
    // AudioSR GGUF package on Hugging Face (audio-cpp/audio.cpp-gguf).
    // SHA-256 = the Git LFS object id published by Hugging Face, confirmed
    // by downloading and hashing the file (2026-11-05).
    std::vector<SuperResModelSpec> v;
    v.push_back ({ "AudioSR-GGUF/audiosr-basic-f32.gguf", 6177855616,
                   "bf92d26c638e82f5051dfd8cf5899798d64ce5366ff63bad8b5930a82fce5bff" });
    return v;
}

juce::String audioSRUrl(const juce::String& fileName)
{
    return "https://huggingface.co/audio-cpp/audio.cpp-gguf/resolve/main/" + fileName;
}

std::vector<GenModelSpec> generationChoices()
{
    // Effects > Generate AI (issue #131). Only weights whose licence allows
    // personal and commercial use without conditions beyond attribution:
    // Stable Audio 3 (Stability AI Community License: commercial use only
    // under USD 1M of yearly revenue, with registration) is not offered.
    // SHA-256 = the Git LFS object id Hugging Face publishes; the Magenta
    // RealTime 2 Small one was confirmed by downloading and hashing the file
    // (2026-12-04).
    std::vector<GenModelSpec> v;
    {
        GenModelSpec m;
        m.id = "moss-sfx";
        m.label = "Small SFX: MOSS-SoundEffect v2";
        m.family = "moss_soundeffect";
        m.file = "MOSS-SoundEffect-v2-GGUF/moss-soundeffect-v2-q8_0.gguf";
        m.url = "https://huggingface.co/audio-cpp/audio.cpp-gguf/resolve/main/"
                "MOSS-SoundEffect-v2-GGUF/moss-soundeffect-v2-q8_0.gguf";
        m.sizeBytes = 4001175520;
        m.sha256 = "99feab80176e5fdd178aa005fa5e4079f8f6a8c45e576b8c4b48f26981ce63a1";
        m.music = false;
        m.maxSeconds = 30.0;   // the model's trained window
        m.channels = 1;
        m.license = "Apache-2.0";
        m.source = "https://huggingface.co/OpenMOSS-Team/MOSS-SoundEffect-v2.0";
        v.push_back (m);
    }
    auto magenta = [&v] (const char* id, const char* label, const char* file, int64_t size, const char* sha)
    {
        GenModelSpec m;
        m.id = id;
        m.label = label;
        m.family = "magenta_realtime_2";
        m.file = std::string ("Magenta-RealTime-2-GGUF/") + file;
        m.url = std::string ("https://huggingface.co/audio-cpp/Magenta-RealTime-2-GGUF/resolve/main/") + file;
        m.sizeBytes = size;
        m.sha256 = sha;
        m.music = true;
        m.maxSeconds = 600.0;
        m.channels = 2;
        m.license = "CC-BY-4.0";
        m.source = "https://huggingface.co/google/magenta-realtime-2";
        v.push_back (m);
    };
    magenta ("magenta-small", "Small Music: Magenta RealTime 2 Small", "magenta-rt2-small-q8_0.gguf", 1326277984,
             "0b09d7a32bbb0e389fc204dd7be996a5c908699db34fbf0b3eb42f27ae2d3d99");
    magenta ("magenta-base", "Medium Music: Magenta RealTime 2 Base", "magenta-rt2-base-q8_0.gguf", 3665006528,
             "4b4068b02a2cabd31a3731f3f0730fbdf983f4fc8113f0e23a43ee7efca80db3");
    return v;
}

std::vector<GenModelSpec> speechChoices()
{
    // Effects > Generate Speech (issue #238). PocketTTS Small (Kyutai,
    // CC-BY-4.0: personal and commercial use with attribution), English, no
    // phonemizer to install (the tokenizer is in the GGUF), packaged for
    // audio.cpp's pocket_tts_small family (in the CLI since v0.9.4). Each
    // variant has its own "alba" voice next to it, in embeddings/. Sizes and
    // SHA-256 = the Git LFS objects Hugging Face publishes (2026-12-13).
    std::vector<GenModelSpec> v;
    auto pocket = [&v] (const char* id, const char* label, const char* variant, int64_t size, const char* sha,
                        int64_t voiceSize, const char* voiceSha)
    {
        const std::string folder = std::string ("PocketTTS-Small-GGUF/") + variant;
        GenModelSpec m;
        m.id = id;
        m.label = label;
        m.task = "tts";
        m.family = "pocket_tts_small";
        m.file = folder + "/" + variant + "-f32.gguf";
        m.url = "https://huggingface.co/audio-cpp/audio.cpp-gguf/resolve/main/" + m.file;
        m.sizeBytes = size;
        m.sha256 = sha;
        m.voiceId = "alba";
        m.voiceFile = folder + "/embeddings/alba.safetensors";
        m.voiceUrl = "https://huggingface.co/audio-cpp/audio.cpp-gguf/resolve/main/" + m.voiceFile;
        m.voiceSizeBytes = voiceSize;
        m.voiceSha256 = voiceSha;
        m.music = false;
        m.maxSeconds = 600.0;
        m.channels = 1;
        m.license = "CC-BY-4.0";
        m.source = "https://huggingface.co/kyutai/pocket-tts";
        v.push_back (m);
    };
    pocket ("pocket-tts-7m", "Small Voice: PocketTTS Small 7M (English)", "english-7m-refl", 66564096,
            "43aabac6b8778d7ae2d41cf5a22068119cdf05e80710815510a2b188ead82913", 1042832,
            "2132e156c08f57779a694bb4b57174b1dd8dd1ccb414e8d8df090a648fac13cd");
    pocket ("pocket-tts-18m", "Medium Voice: PocketTTS Small 18M (English)", "english-18m-refl", 111809536,
            "f19bbf172c443ce63aaf22ce2d2fbabf45726cc48694c3c4904e8ec4a8661a3c", 4163992,
            "e1aa12e17245952e044853867deef5e77ec4474df119cbeefa4ed2a3d878a7b1");
    return v;
}

std::optional<GenModelSpec> generationSpec(const juce::String& id)
{
    for (const auto& m : generationChoices())
        if (id == juce::String (m.id)) return m;
    for (const auto& m : speechChoices())
        if (id == juce::String (m.id)) return m;
    return std::nullopt;
}

std::vector<GenModelSpec> customGenerationModels(bool speech, const juce::File& d)
{
    std::vector<GenModelSpec> v;
    const juce::File root = (d.getFullPathName().isEmpty() ? dir() : d);
    const juce::File folder = modelFolder (speech ? "speechcustom" : "gencustom", root);
    // A voice beside the model, as PocketTTS lays them out.
    juce::File voice;
    if (speech)
        for (const auto& f : folder.getChildFile ("embeddings").findChildFiles (juce::File::findFiles, false, "*.safetensors"))
            if (voice == juce::File() || f.getFileName().compareIgnoreCase (voice.getFileName()) < 0) voice = f;
    for (const auto& f : listGgufIn (root, folder.getFileName()))
    {
        GenModelSpec m;
        m.id = ("custom/" + f.getFileName()).toStdString();
        m.label = f.getFileName();
        m.family = sc::custom::ggufFamily (f).toStdString();
        m.file = f.getRelativePathFrom (root).replaceCharacter ('\\', '/').toStdString();
        m.sizeBytes = f.getSize();
        m.maxSeconds = 600.0;   // the tool knows the model's own limit
        m.channels = 0;         // unknown until it ran
        if (speech)
        {
            m.task = "tts";
            if (voice != juce::File())
            {
                m.voiceId = voice.getFileNameWithoutExtension().toStdString();
                m.voiceFile = voice.getRelativePathFrom (root).replaceCharacter ('\\', '/').toStdString();
            }
        }
        v.push_back (m);
    }
    return v;
}

std::vector<ModelOption> modelOptions(const juce::String& family, const juce::File& d)
{
    const juce::File root = (d.getFullPathName().isEmpty() ? dir() : d);
    std::vector<ModelOption> out;
    std::vector<juce::File> installed;
    auto addCatalogue = [&] (const juce::String& relPath, const juce::String& url, int64_t size)
    {
        ModelOption o;
        o.dest = root.getChildFile (relPath);
        o.name = o.dest.getFileName();
        o.url = url;
        o.sizeBytes = size;
        for (const auto& f : installed)
            if (f.getFileName().equalsIgnoreCase (o.name)) o.file = f;
        out.push_back (o);
    };
    auto addRest = [&]
    {
        for (const auto& f : installed)
        {
            bool known = false;
            for (const auto& o : out)
                if (o.name.equalsIgnoreCase (f.getFileName())) known = true;
            if (!known)
            {
                ModelOption o;
                o.name = f.getFileName();
                o.file = f;
                o.dest = f;
                out.push_back (o);
            }
        }
    };

    if (family == "sam")
    {
        installed = listModels (root);
        for (const auto& m : modelChoices())
            addCatalogue (m.file, modelUrl (m.file), m.sizeBytes);
    }
    else if (family == "whinehiss" || family == "whinehissclickbump"
             || family == "whinehissv2" || family == "clicksspeech")
    {
        const int mode = family == "whinehiss" ? 4
                         : family == "whinehissclickbump" ? 5
                         : family == "whinehissv2" ? 6 : 7;
        installed = mode == 4 ? listWhineHissModels (root)
                  : mode == 5 ? listWhineHissClickBumpModels (root)
                  : mode == 6 ? listWhineHissV2Models (root)
                              : listClicksSpeechModels (root);
        const juce::String folder = mode == 4 ? "HTDemucs-WhineHiss-v1-GGUF"
                                 : mode == 5 ? "HTDemucs-WhineHiss-ClickBump-v1-GGUF"
                                 : mode == 6 ? "HTDemucs-WhineHiss-v2-GGUF"
                                             : "HTDemucs-ClicksSpeech-v1-GGUF";
        for (const auto& m : demucsEngineChoices())
            if (m.mode == mode)
                addCatalogue (folder + "/" + juce::String (m.file), demucsEngineUrl (m.file), m.sizeBytes);
    }
    else if (family == "flashsr")
    {
        installed = listGgufIn (root, "flashsr", "safetensors");   // the user's own too (issue #321)
        for (const auto& m : flashSrChoices())
            addCatalogue (m.file, flashSrUrl (m.file), m.sizeBytes);
    }
    else if (family == "audiosr")
    {
        installed = listAudioSRModels (root);
        for (const auto& m : audioSRChoices())
            addCatalogue (m.file, audioSRUrl (m.file), m.sizeBytes);
    }
    else if (const auto gen = generationSpec (family))
    {
        // One version per generation model: the file where the download
        // puts it, or nothing.
        const juce::File f = root.getChildFile (juce::String (gen->file));
        if (f.existsAsFile()) installed.push_back (f);
        addCatalogue (gen->file, gen->url, gen->sizeBytes);
        // A speech model's voice (issue #238): downloaded with it, needed to run.
        if (gen->speech() && ! out.empty())
        {
            auto& o = out.back();
            const juce::File voice = root.getChildFile (juce::String (gen->voiceFile));
            o.extras.push_back ({ juce::String (gen->voiceUrl), voice, gen->voiceSizeBytes });
            o.sizeBytes += gen->voiceSizeBytes;
            if (! voice.existsAsFile()) o.file = juce::File();
        }
        return out;
    }
    else if (family == "demucs6")
        installed = listDemucs6Models (root);
    else if (family == "stemcustom" || family == "srcustom")   // issue #321
        installed = listGgufIn (root, modelFolder (family, root).getFileName(), "gguf;safetensors");
    else if (family == "demucsft")
    {
        if (const juce::File ft = demucsFtModelDir (root); ft != juce::File())
        {
            ModelOption o;
            o.name = "htdemucs_ft";
            o.file = ft;
            o.dest = ft;
            out.push_back (o);
        }
        return out;
    }
    addRest();
    return out;
}

int binaryChoiceForBackend(const juce::String& backendCli)
{
    const auto choices = binaryChoices();
    for (size_t i = 0; i < choices.size(); ++i)
        if (juce::String (choices[i].id).startsWithIgnoreCase (backendCli))
            return (int) i;
    return 0;
}

juce::String releaseTag()
{
    return "v0.9.7";
}

std::vector<BinarySpec> binaryChoices()
{
    // v0.9.7 (2026-11-30): the first release this app pins that runs the
    // generation models of Effects > Generate AI (MOSS-SoundEffect v2 came in
    // v0.9.5, Magenta RealTime 2 in v0.9.4). Archive SHA-256 = the "digest"
    // GitHub publishes for each asset, confirmed by downloading and hashing
    // every archive (2026-12-04); exeSha256 / exeSizeBytes = the CLI
    // executable extracted from it.
    const char* base = "https://github.com/0xShug0/audio.cpp/releases/download/v0.9.7/";
    std::vector<BinarySpec> v;
#if JUCE_WINDOWS
    // Windows x64. Since v0.9.4 the executable imports ggml.dll and
    // ggml-base.dll and loads the ggml-cpu-*.dll / ggml-vulkan.dll /
    // ggml-cuda.dll backend next to it: the installer extracts every
    // top-level DLL of the zip with it. The CUDA builds also need the CUDA
    // runtime (cudart64_12.dll, cublas64_12.dll, cufft64_11.dll), which the
    // zips do not ship.
    const std::string cudaBlocker =
        "this build also needs the CUDA 12 runtime (cudart64_12.dll, cublas64_12.dll, cufft64_11.dll), "
        "which its zip does not include: install the NVIDIA CUDA Toolkit, then use the setup dialog";
    BinarySpec e1 { "cpu",      juce::String ("CPU (portable)"),
                    std::string (base) + "audio-v0.9.7-bin-windows-x64-cpu-portable.zip", 38205663,
                    "d6eb194ad9e009d962ac0274825bb042e12d9db82976ca992d6c27cbc6bd078f",
                    "8009397cbbda2106832ed67769fa308e8fb1b106fbeb913375bd50a11e6ec913", 33833472, {} };
    BinarySpec e2 { "cuda12.4", juce::String ("CUDA 12.4"),
                    std::string (base) + "audio-v0.9.7-bin-windows-x64-cuda12.4.zip", 473504040,
                    "441597172ea58ce1ff8d0b78e30e65dbc71897cb8d2abd6df0bc717e64120cce",
                    "32d6f2185795c5393f8760a054bf228a8938e9121364aacf032d684e4b251e91", 34445824, cudaBlocker };
    BinarySpec e3 { "cuda13.3", juce::String ("CUDA 13.3"),
                    std::string (base) + "audio-v0.9.7-bin-windows-x64-cuda13.3.zip", 284446511,
                    "151c940ec23a0cfa1b6daba554f086bc4e232762095350c6f519c104b30125c7",
                    "fe501e2ec99c51cf0fee56e342cd055e4c86655c49e79312e0c36421fd9fd117", 34431488, cudaBlocker };
    BinarySpec e4 { "vulkan",   juce::String ("Vulkan (portable)"),
                    std::string (base) + "audio-v0.9.7-bin-windows-x64-vulkan-portable.zip", 55515226,
                    "8adbafdc9156f6ed5b5e2d15c9e4ece773f5b21a532ff3e28f106b5e5222ae36",
                    "c5a5cde61cf4df6755c66e2c171eb9e656172a118bb936ce8b4af492fa9fbd8e", 33833472, {} };
    v.push_back (e1); v.push_back (e2); v.push_back (e3); v.push_back (e4);
#elif JUCE_MAC
    // macOS (.tar.gz). The executable is self-contained (system frameworks
    // only, ad-hoc signed) and has the cpu and metal backends.
#  if defined(__aarch64__) || defined(__arm64__)
    v.push_back ({ "metal", juce::String ("Metal (Apple silicon)"),
                   std::string (base) + "audio-v0.9.7-bin-macos-arm64-metal.tar.gz", 42090031,
                   "10a56675e169c68a3c61fbf87d9243e3cb549352e74babc919cdf93ab86f215f",
                   "5d3c3d6c5af54d4fd1048110128b9a9bbeaf41aa58d2bcacf1366f914ebb2a48", 44407824, {} });
#  else
    v.push_back ({ "metal", juce::String ("Metal (Intel Mac)"),
                   std::string (base) + "audio-v0.9.7-bin-macos-x64-metal.tar.gz", 44567786,
                   "0f9a802e43ac100f62704e50858c2d1373b4e7d4803c0f1f7cbdc3485ae3779c",
                   "e3063a5596eeffa1aa74b280658f7b6c78d91889b4b4b5998b7fb80f0792bed3", 49944584, {} });
#  endif
#elif defined(__x86_64__)
    // Linux x64 (.tar.gz). audiocpp_cli loads libggml*.so from its own
    // folder (RUNPATH $ORIGIN): the installer extracts them next to it. It
    // needs libgomp.so.1 (GCC's OpenMP runtime) and, for vulkan, the system
    // Vulkan loader.
    v.push_back ({ "cpu", juce::String ("CPU (portable)"),
                   std::string (base) + "audio-v0.9.7-bin-ubuntu-x64-cpu-portable.tar.gz", 73750946,
                   "32b0e038296de3ebc4aff83d8b24d8cea4f620c9a7420cfacf1914895d7027f5",
                   "2bec35802bfb08ed2e116a40c71ce61710b6c5abdaf1dea87a625bebf0dac6c3", 59875304, {} });
    v.push_back ({ "vulkan", juce::String ("Vulkan (portable)"),
                   std::string (base) + "audio-v0.9.7-bin-ubuntu-x64-vulkan-portable.tar.gz", 87567326,
                   "31b238ae41289fd72829fd0bf83c0813eef9e4ba99dcb407baf64161875eb91a",
                   "49dd1bb57ec24c7f54dbb8362c85faca54b67ddce6147d34c4be0753567e5f6a", 59875304, {} });
#else
    juce::ignoreUnused (base);   // no CLI build for this platform (e.g. Linux arm64)
#endif
    return v;
}

juce::String archiveFileName()
{
#if JUCE_WINDOWS
    return "audiocpp_bin.zip";
#else
    return "audiocpp_bin.tar.gz";
#endif
}

std::vector<BackendChoice> backendChoices()
{
    std::vector<BackendChoice> v { { "Cpu", "cpu" }, { "Cuda", "cuda" }, { "Vulkan", "vulkan" } };
#if JUCE_MAC
    v.push_back ({ "Metal", "metal" });   // appended: ids 1-3 keep their meaning
#endif
    return v;
}

juce::String backendForChoiceId(int id)
{
    const auto v = backendChoices ();
    return (id >= 1 && id <= (int) v.size ()) ? v[(size_t) id - 1].cli : juce::String ("cpu");
}

bool variantSupportsBackend(const juce::String& variant, const juce::String& backend)
{
    if (variant == "cpu")                          return backend == "cpu";
    if (variant.startsWith ("cuda"))               return backend == "cuda";
    if (variant == "vulkan")                       return backend == "vulkan";
    if (variant == "metal")                        return backend == "metal" || backend == "cpu";
    return true;   // hand-placed binary: unknown build
}

bool isKnownBackend(const juce::String& backend)
{
    return backend == "cpu" || backend == "cuda" || backend == "vulkan" || backend == "metal";
}

std::vector<ModelSpec> modelChoices()
{
    // audio-cpp/SAM-Audio-GGUF on Hugging Face. SHA-256 = the Git LFS object
    // id published by Hugging Face, confirmed by downloading and hashing each
    // file (2026-11-05).
    std::vector<ModelSpec> v;
    ModelSpec m1 { "sam-audio-small-q8_0.gguf", 2379290272,
                   "82e7aaf7b8c458f67183a4924950dbb10ad1979a9c057f1a906c79752a4ba243" };
    ModelSpec m2 { "sam-audio-small-bf16.gguf", 2824105568,
                   "48e51ad99e08eb976cbcbf65e1dd725b0e76b00618fd857a05dc7b7dadceb46b" };
    ModelSpec m3 { "sam-audio-small-f32.gguf", 5640890208,
                   "ec80610e076c7408dcc14ba8c7bc6c321f8d691bcf093e94882898a9dbaf34f1" };
    ModelSpec m4 { "sam-audio-base-q8_0.gguf", 3095951072,
                   "e5529e940218981b67be2c58904ffca7b7eecba20b65e2e99e7d23eb5eb7bd9b" };
    ModelSpec m5 { "sam-audio-base-bf16.gguf", 4136791712,
                   "90f658f0043859e195ef08a298dd61d1747bc65245c0768f2d0863f3e42849b2" };
    ModelSpec m6 { "sam-audio-base-f32.gguf", 8265738720,
                   "34b1fec64c1e07027e7b30feb744f59cd00bc10a02daa8f86140f0fe054242cc" };
    ModelSpec m7 { "sam-audio-large-q8_0.gguf", 5029984064,
                   "2ff2d4599da19353105156582f995aa433899450c27e0274f0e45cc51369abf3" };
    ModelSpec m8 { "sam-audio-large-bf16.gguf", 7705276160,
                   "d3582311e5a43ae1e067b3a36c2c85a5dea946757114c611892a0fdb3e67b3ee" };
    ModelSpec m9 { "sam-audio-large-f32.gguf", 15401675328,
                   "bdfe2614aca0a85eebf2304959f9783125655ecb9475e56cd180f4551d32043a" };
    v.push_back (m1); v.push_back (m2); v.push_back (m3);
    v.push_back (m4); v.push_back (m5); v.push_back (m6);
    v.push_back (m7); v.push_back (m8); v.push_back (m9);
    return v;
}

juce::String modelUrl(const juce::String& fileName)
{
    return "https://huggingface.co/audio-cpp/SAM-Audio-GGUF/resolve/main/" + fileName;
}

std::vector<DemucsEngineSpec> demucsEngineChoices()
{
    // Super3dMax htdemucs engine models on Hugging Face. SHA-256 = the Git LFS
    // object id published by Hugging Face (queried 2026-11-27).
    std::vector<DemucsEngineSpec> v;
    DemucsEngineSpec m1 { 4, "htdemucs-whine-hiss_v1_f16.gguf", 84049984,
                          "af739e14eecf0903a684d95fe5e868d3bbd3d774ec9f26dbeaa8ad8210eedfa4" };
    DemucsEngineSpec m2 { 4, "htdemucs-whine-hiss_v1_q8_0.gguf", 98655680,
                          "59031888e16fd282fc25f510dc0a5b299dba625d31cf9ca9ddfdb77a72f4a3e7" };
    DemucsEngineSpec m3 { 5, "htdemucs-whine-hiss-click-bump_v1-q8_0.gguf", 61940768,
                          "b0f532ac6e5f373aeb11fa0df73253251e133832d9c8b9942dc58f50bc5b4388" };
    DemucsEngineSpec m4 { 5, "htdemucs-whine-hiss-click-bump_v1_f16.gguf", 84059264,
                          "773560cfafd273fcb5590626e2220f521bb0fc1cbd0d18b5296061de21bdfcae" };
    DemucsEngineSpec m5 { 6, "htdemucs-whine-hiss_v2_f16.gguf", 220318496,
                          "9de33649ebda15cbc0f17c6a37a5d1332a070e4b2681f27586ad9d5f4c8b6ca2" };
    DemucsEngineSpec m6 { 6, "htdemucs-whine-hiss_v2_q8_0.gguf", 222177440,
                          "5f35830faf5426fdcca12a23172d680b00751a7160a1e1b9b2193ba65cc11191" };
    DemucsEngineSpec m7 { 7, "htdemucs-whine-hiss_clicks_speech_v1_f16.gguf", 84059328,
                          "89c73a4fee954a032a81c03618f751df9382384256f99af6d379e7f9d5a643a7" };
    DemucsEngineSpec m8 { 7, "htdemucs-whine-hiss_clicks_speech_v1_q8_0.gguf", 98674272,
                          "b8b347a25cd7bdfb81c9326c4b5f5e3bdb63b38d03b86d871c4abd61b0ed5a52" };
    v.push_back (m1); v.push_back (m2);
    v.push_back (m3); v.push_back (m4);
    v.push_back (m5); v.push_back (m6);
    v.push_back (m7); v.push_back (m8);
    return v;
}

juce::String demucsEngineUrl(const juce::String& fileName)
{
    // Each family lives in its own repo, named after the model.
    const juce::String repo = fileName.startsWith ("htdemucs-whine-hiss_v1")
                                  ? "htdemucs-whine-hiss_v1"
                                  : fileName.startsWith ("htdemucs-whine-hiss_v2")
                                    ? "htdemucs-whine-hiss_v2"
                                    : fileName.startsWith ("htdemucs-whine-hiss_clicks_speech_v1")
                                      ? "htdemucs-whine-hiss_clicks_speech_v1"
                                      : "htdemucs-whine-hiss-click-bump_v1";
    return "https://huggingface.co/Super3dMax/" + repo + "/resolve/main/" + fileName;
}

namespace {
struct KnownAsset { std::string url, sha256; int64_t sizeBytes = 0; };

std::vector<KnownAsset> knownAssets()
{
    std::vector<KnownAsset> v;
    for (const auto& b : binaryChoices ())
        v.push_back ({ b.url, b.sha256, b.sizeBytes });
    for (const auto& m : modelChoices ())
        v.push_back ({ modelUrl (m.file).toStdString (), m.sha256, m.sizeBytes });
    for (const auto& m : flashSrChoices ())
        v.push_back ({ flashSrUrl (m.file).toStdString (), m.sha256, m.sizeBytes });
    for (const auto& m : audioSRChoices ())
        v.push_back ({ audioSRUrl (m.file).toStdString (), m.sha256, m.sizeBytes });
    for (const auto& m : demucsEngineChoices ())
        v.push_back ({ demucsEngineUrl (m.file).toStdString (), m.sha256, m.sizeBytes });
    for (const auto& m : generationChoices ())
        v.push_back ({ m.url, m.sha256, m.sizeBytes });
    for (const auto& m : speechChoices ())
    {
        v.push_back ({ m.url, m.sha256, m.sizeBytes });
        v.push_back ({ m.voiceUrl, m.voiceSha256, m.voiceSizeBytes });
    }
    return v;
}
} // namespace

std::string knownSha256ForUrl(const std::string& url)
{
    for (const auto& a : knownAssets ())
        if (a.url == url) return a.sha256;
    return {};
}

int64_t knownSizeForUrl(const std::string& url)
{
    for (const auto& a : knownAssets ())
        if (a.url == url) return a.sizeBytes;
    return 0;
}

static const juce::File variantMarkerFile(const juce::File& d)
{
    return (d.getFullPathName().isEmpty() ? dir() : d).getChildFile ("variant.txt");
}

juce::String installedVariant(const juce::File& d)
{
    const juce::File f = variantMarkerFile (d);
    if (!f.existsAsFile()) return {};
    return f.loadFileAsString().trim();
}

void setInstalledVariant(const juce::String& variantId, const juce::File& d)
{
    variantMarkerFile (d).replaceWithText (variantId);
}

static const juce::File releaseMarkerFile(const juce::File& d)
{
    return (d.getFullPathName().isEmpty() ? dir() : d).getChildFile ("release.txt");
}

juce::String installedRelease(const juce::File& d)
{
    const juce::File f = releaseMarkerFile (d);
    if (!f.existsAsFile()) return {};
    return f.loadFileAsString().trim();
}

bool releaseAtLeast(const juce::String& tag, int major, int minor, int patch)
{
    // "v0.9.7", "v0.9.2-drama3-base-small": the numbers before any suffix.
    juce::StringArray parts;
    parts.addTokens (tag.trim().trimCharactersAtStart ("vV").upToFirstOccurrenceOf ("-", false, false), ".", {});
    if (parts.size() < 3 || ! parts[0].containsOnly ("0123456789") || parts[0].isEmpty()) return false;
    const int have[3] = { parts[0].getIntValue(), parts[1].getIntValue(), parts[2].getIntValue() };
    const int want[3] = { major, minor, patch };
    for (int i = 0; i < 3; ++i)
        if (have[i] != want[i]) return have[i] > want[i];
    return true;
}

bool binaryCanGenerate(const juce::File& d)
{
    // An install without release.txt predates the marker: v0.9.2, which
    // has none of the generation families.
    return hasBinary (d) && releaseAtLeast (installedRelease (d), 0, 9, 5);
}

// ---------------------------------------------------------------------------
// Downloads.
// ---------------------------------------------------------------------------

// Split an http(s) URL into host / port / path for the ranged-resume request
// (InternetOpenUrlA cannot carry a Range header). False on anything that is
// not a plain absolute URL.
bool parseHttpUrl(const std::string& url, ParsedUrl& out)
{
    const char* sep = strstr (url.c_str (), "://");
    if (sep == nullptr) return false;
    const char* rest = sep + 3;
    const char* slash = strchr (rest, '/');
    std::string authority (slash != nullptr ? std::string (rest, slash) : rest);
    out.path = slash != nullptr ? std::string (slash) : "/";
    // No user:pass in the catalogue URLs; drop it if one ever appears.
    const size_t at = authority.rfind ('@');
    if (at != std::string::npos) authority.erase (0, at + 1);
    out.port = url.rfind ("https://", 0) == 0 ? 443 : 80;
    const size_t colon = authority.rfind (':');
    if (colon != std::string::npos && colon > 0)
    {
        int p = 0;
        bool digits = false;
        for (const char c : authority.substr ((size_t) colon + 1))
            if (c >= '0' && c <= '9')
                { p = p * 10 + (c - '0'); digits = true; }
        if (!digits || p <= 0 || p > 65535) return false;
        out.port = p;
        authority.erase (colon);   // keep the host without its port
    }
    out.host = authority;
    return !out.host.empty ();
}

// Resume support (#98): an interrupted attempt leaves a .part file behind.
// Continue from where it stopped instead of re-downloading the whole model -
// that is what makes multi-GB files survivable on slow or flaky connections.
int64_t prepareResume(const juce::File& dest, int64_t expectedBytes)
{
    const juce::File part = dest.getSiblingFile (dest.getFileName () + ".part");
    const int64_t existing = part.existsAsFile () ? part.getSize() : 0;
    if (existing > 0 && (expectedBytes <= 0 || existing < expectedBytes))
        return existing;
    part.deleteFile ();   // stale or already complete: start over
    return 0;
}

int64_t parseContentLength(const char* text)
{
    if (text == nullptr) return 0;
    while (*text == ' ' || *text == '\t') ++text;
    int64_t v = 0;
    bool any = false;
    for (; *text >= '0' && *text <= '9'; ++text)
    {
        if (v > (INT64_MAX - 9) / 10) return 0;   // absurd value: treat as unknown
        v = v * 10 + (int64_t) (*text - '0');
        any = true;
    }
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') ++text;
    return (any && *text == '\0') ? v : 0;
}

juce::String validateDownload(int httpStatus, int64_t contentLength, int64_t expectedBytes,
                              int64_t received, bool transferError)
{
    if (httpStatus != 0 && (httpStatus < 200 || httpStatus > 299))
        return "download failed: HTTP " + juce::String (httpStatus)
               + " (no internet access, a proxy or a captive portal?). Install the file manually.";
    if (transferError)
        return "The network transfer was interrupted after " + juce::String (received)
               + " bytes. Retry the download - it resumes from where it stopped.";
    if (received <= 0)
        return "The server returned an empty file.";
    if (contentLength > 0 && received != contentLength)
        return "Incomplete download (" + juce::String (received) + " of "
               + juce::String (contentLength) + " bytes). Retry the download - it resumes from where it stopped.";
    if (expectedBytes > 0 && received != expectedBytes)
        return "Unexpected download size (" + juce::String (received) + " bytes instead of "
               + juce::String (expectedBytes) + "): the server probably returned an error page "
               "(proxy / captive portal) instead of the file. Install the file manually.";
    return {};
}

juce::String validateSha256(const std::string& expectedSha256, const std::string& actualSha256)
{
    if (expectedSha256.empty ())
        return {};
    if (juce::String (actualSha256).equalsIgnoreCase (juce::String (expectedSha256)))
        return {};
    return "SHA-256 mismatch: the downloaded file does not match the published checksum "
           "(corrupted transfer, or the file changed on the server). It was not installed.";
}

std::string sha256OfFile(const juce::File& f, const std::function<bool(float)>& onProgress)
{
    juce::FileInputStream in (f);
    if (in.failedToOpen ())
        return {};
    const int64_t total = in.getTotalLength ();
    sc::ai::Sha256 digest;
    // On the heap: worker threads may have small stacks (macOS).
    constexpr int bufSize = 1 << 18;
    std::unique_ptr<char[]> buf (new char[(size_t) bufSize]);
    int64_t done = 0;
    for (;;)
    {
        const int n = in.read (buf.get (), bufSize);
        if (n <= 0) break;
        digest.update ((const uint8_t*) buf.get (), (size_t) n);
        done += n;
        if (onProgress && !onProgress (total > 0 ? (float) ((double) done / (double) total) : 1.0f))
            return {};
    }
    if (total >= 0 && done != total)
        return {};   // read error part-way
    return digest.hexDigest ();
}

bool commitDownload(const juce::File& part, const juce::File& dest,
                    int httpStatus, int64_t contentLength, int64_t expectedBytes,
                    int64_t received, bool transferError, std::string* errOut,
                    const std::string& expectedSha256, const std::string& actualSha256)
{
    juce::String problem = validateDownload (httpStatus, contentLength, expectedBytes,
                                             received, transferError);
    if (problem.isEmpty ())
        problem = validateSha256 (expectedSha256, actualSha256);
    // The bytes that actually reached the disk must match what was received
    // (a full disk makes buffered writes fail silently).
    if (problem.isEmpty () && part.getSize () != received)
        problem = "Could not write the whole file to the models folder (disk full?).";

    if (problem.isNotEmpty ())
    {
        // An interrupted transfer leaves a valid prefix on disk: keep it so the
        // next attempt resumes instead of re-downloading from zero (#98). Any
        // other failure deletes the partial file.
        const int64_t fullSize = contentLength > 0 ? contentLength : expectedBytes;
        const bool interrupted = (httpStatus == 0 || (httpStatus >= 200 && httpStatus <= 299))
                                 && received > 0
                                 && (transferError || (fullSize > 0 && received < fullSize));
        if (!interrupted) part.deleteFile ();
        if (errOut) *errOut = problem.toStdString ();
        return false;
    }

    // The stream is closed by now, so renaming cannot hit a sharing violation.
    dest.deleteFile ();
    if (!part.moveFileTo (dest))
    {
        part.deleteFile ();
        if (errOut) *errOut = "Could not move the downloaded file into place.";
        return false;
    }
    // The rename succeeded, but something (an antivirus quarantine, a sync
    // folder) may have taken the file away right after: report it instead of
    // letting the next Run silently re-download forever (#98).
    if (!dest.existsAsFile () || dest.getSize() <= 0)
    {
        if (errOut) *errOut = "The downloaded file is not on disk after installation "
                             "(antivirus quarantine or a sync folder?).";
        return false;
    }
    return true;
}

#if JUCE_WINDOWS

bool downloadFile(const std::string& url, const juce::File& dest,
                  const std::function<bool(float)>& onProgress,
                  std::string* errOut, int64_t expectedBytes,
                  const std::string& expectedSha256In)
{
    // Every catalogue URL has a published SHA-256: verify it even when the
    // caller (the setup dialogs) passes none.
    const std::string expectedSha256 = expectedSha256In.empty () ? knownSha256ForUrl (url)
                                                                 : expectedSha256In;
    HINTERNET hInternet = InternetOpenA ("SpectroCraft", INTERNET_OPEN_TYPE_PRECONFIG,
                                         nullptr, 0, 0);
    if (!hInternet)
    {
        if (errOut) *errOut = "Could not initialise the network stack.";
        return false;
    }

    // A stalled connection must end the transfer (as a failure) instead of
    // blocking InternetReadFile - and the Cancel button - forever.
    {
        DWORD timeoutMs = 60000;
        InternetSetOptionA (hInternet, INTERNET_OPTION_CONNECT_TIMEOUT, &timeoutMs, sizeof (timeoutMs));
        InternetSetOptionA (hInternet, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeoutMs, sizeof (timeoutMs));
    }

    DWORD flags = (url.rfind ("https://", 0) == 0 ? INTERNET_FLAG_SECURE : 0);
    // Multi-GB files: never serve them from / copy them into the WinINet cache.
#ifdef INTERNET_FLAG_RELOAD
    flags |= INTERNET_FLAG_RELOAD;
#endif
#ifdef INTERNET_FLAG_NO_CACHE_WRITE
    flags |= INTERNET_FLAG_NO_CACHE_WRITE;
#endif
    // Resume (#98): an interrupted attempt leaves a .part file behind. Continue
    // from where it stopped instead of re-downloading the whole model - that is
    // what makes multi-GB files survivable on slow or flaky connections.
    const juce::File part = dest.getSiblingFile (dest.getFileName () + ".part");
    int64_t resumedFrom = prepareResume (dest, expectedBytes);

    HINTERNET hConnect = nullptr, hRequest = nullptr;
    if (resumedFrom > 0)
    {
        // InternetOpenUrlA cannot carry request headers, so the ranged attempt
        // goes through HttpOpenRequest with the URL split by hand.
        ParsedUrl pu;
        if (parseHttpUrl (url, pu))
        {
            hConnect = InternetConnectA (hInternet, pu.host.c_str (), (INTERNET_PORT) pu.port,
                                         nullptr, nullptr, INTERNET_SERVICE_HTTP, flags, 0);
            if (hConnect != nullptr)
                hRequest = HttpOpenRequestA (hConnect, "GET", pu.path.c_str (), nullptr,
                                             nullptr, nullptr, flags, 0);
            if (hRequest == nullptr)
            {
                InternetCloseHandle (hConnect);
                hConnect = nullptr;
            }
        }
        if (hRequest != nullptr)
        {
            const juce::String headers = "Range: bytes=" + juce::String (resumedFrom) + "-\r\n";
            if (!HttpSendRequestA (hRequest, headers.toRawUTF8 (),
                                   (DWORD) headers.getNumBytesAsUTF8 (), nullptr, 0))
            {
                InternetCloseHandle (hRequest);
                hRequest = nullptr;
            }
        }
    }
    if (hRequest == nullptr)
    {
        if (resumedFrom > 0)
        {
            part.deleteFile ();   // cannot resume: start over from scratch
            resumedFrom = 0;
        }
        hRequest = InternetOpenUrlA (hInternet, url.c_str (), nullptr, 0, flags, 0);
    }
    if (!hRequest)
    {
        const DWORD e = GetLastError ();
        if (errOut) *errOut = "HTTP request failed (error " + std::to_string ((int) e) + ").";
        InternetCloseHandle (hInternet);
        return false;
    }

    // Final status code and Content-Length. The numeric length form is a 32-bit
    // DWORD and the model files exceed 4 GB, so it is read as text. For a 206
    // response the length covers the remaining bytes only. 0 = unknown
    // (chunked responses). Redirects are followed by WinINet.
    auto queryResponse = [&] (HINTERNET req, DWORD& stOut, int64_t& clOut)
    {
        DWORD stSize = sizeof (stOut);
        if (!HttpQueryInfoA (req, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &stOut, &stSize, nullptr))
            stOut = 0;
        char lenText[64] = {};
        DWORD lenSize = sizeof (lenText) - 1;
        clOut = 0;
        if (HttpQueryInfoA (req, HTTP_QUERY_CONTENT_LENGTH, lenText, &lenSize, nullptr))
            clOut = parseContentLength (lenText);
    };

    DWORD status = 0;
    int64_t contentLength = 0;
    queryResponse (hRequest, status, contentLength);
    if (resumedFrom > 0 && status >= 200 && status <= 299 && status != 206)
    {
        // The server ignored the Range request and sent the whole file again:
        // write this body fresh instead of appending it to the old prefix.
        part.deleteFile ();
        resumedFrom = 0;
    }

    const int64_t totalBytes = resumedFrom > 0 && contentLength > 0 ? resumedFrom + contentLength
                                               : (contentLength > 0 ? contentLength : expectedBytes);

    dest.getParentDirectory ().createDirectory ();   // e.g. models/audiocpp/flashsr
    bool ok = false, cancelled = false, openFailed = false, transferError = false;
    int64_t got = 0;   // bytes received in this attempt (resumedFrom is separate)
    sc::ai::Sha256 digest;
    if (resumedFrom > 0)
    {
        // Hash the prefix already on disk so the final SHA covers the whole file.
        juce::FileInputStream pin (part);
        if (!pin.failedToOpen ())
        {
            char pbuf[1 << 18];
            for (;;)
            {
                const int n = pin.read (pbuf, sizeof (pbuf));
                if (n <= 0) break;
                digest.update ((const uint8_t*) pbuf, (size_t) n);
            }
        }
        else
        {
            InternetCloseHandle (hRequest);
            if (hConnect != nullptr) InternetCloseHandle (hConnect);
            InternetCloseHandle (hInternet);
            if (errOut) *errOut = "Could not read the partial file to resume it; delete "
                                 + part.getFileName ().toStdString () + " and retry.";
            return false;
        }
    }
    if (status != 0 && (status < 200 || status > 299))
    {
        // Error page: do not save its body, commitDownload reports the code.
    }
    else
    {
        juce::FileOutputStream out (part);   // appends to the resumed prefix
        if (!out.failedToOpen ())
        {
            char buf[1 << 18];
            while (!cancelled)
            {
                DWORD nRead = 0;
                // InternetReadFile returns TRUE with nRead == 0 at the end of
                // the stream; FALSE is a network error (reset, timeout...).
                if (!InternetReadFile (hRequest, buf, sizeof (buf), &nRead))
                {
                    transferError = true;
                    break;
                }
                if (nRead == 0)
                    break;
                if (!out.write ((const unsigned char*) buf, nRead))
                    break;   // the on-disk size check in commitDownload reports it
                digest.update ((const uint8_t*) buf, (size_t) nRead);
                got += (int64_t) nRead;
                const int64_t done = resumedFrom + got;
                float frac = totalBytes > 0 ? (float) ((double) done / (double) totalBytes) : 1.0f;
                if (frac > 1.0f) frac = 1.0f;
                if (onProgress && !onProgress (frac))
                    cancelled = true;
            }
            out.flush ();
        }
        else openFailed = true;
    }

    if (openFailed)
    {
        if (errOut) *errOut = "Could not write to the models folder.";
    }
    else if (!cancelled)
    {
        ok = commitDownload (part, dest, (int) status, totalBytes, expectedBytes,
                             resumedFrom + got, transferError, errOut, expectedSha256,
                             expectedSha256.empty () ? std::string () : digest.hexDigest ());
    }

    // An interrupted attempt keeps its .part for the next resume (#98); every
    // other failure deletes it inside commitDownload.
    InternetCloseHandle (hRequest);
    if (hConnect != nullptr) InternetCloseHandle (hConnect);
    InternetCloseHandle (hInternet);
    return ok;
}

#else   // macOS / Linux: juce::WebInputStream (NSURLSession / libcurl)

bool downloadFile(const std::string& url, const juce::File& dest,
                  const std::function<bool(float)>& onProgress,
                  std::string* errOut, int64_t expectedBytes,
                  const std::string& expectedSha256In)
{
    // Same contract as the WinINet version above (and as
    // sc::ai::ModelManager's downloader on these platforms).
    const std::string expectedSha256 = expectedSha256In.empty () ? knownSha256ForUrl (url)
                                                                 : expectedSha256In;
    // Resume (#98): same .part logic as the WinINet version above.
    dest.getParentDirectory ().createDirectory ();
    const juce::File part = dest.getSiblingFile (dest.getFileName () + ".part");
    int64_t resumedFrom = prepareResume (dest, expectedBytes);

    juce::WebInputStream in (juce::URL (juce::String (url)), false);
    // GitHub release assets and Hugging Face "resolve" URLs redirect to a
    // CDN. The timeout covers the connection and, through libcurl's
    // low-speed limit / NSURLSession's idle timeout, a stalled transfer.
    in.withConnectionTimeout (60000)
      .withNumRedirectsToFollow (10)
      .withExtraHeaders ("User-Agent: SpectroCraft"
                         + (resumedFrom > 0 ? "\r\nRange: bytes=" + juce::String (resumedFrom) + "-" : ""));
    if (!in.connect (nullptr))
    {
        if (errOut) *errOut = "HTTP request failed (no network connection?).";
        return false;
    }

    const int status = in.getStatusCode ();   // final status, after the redirects
    int64_t contentLength = (int64_t) in.getTotalLength ();
    if (contentLength < 0) contentLength = 0;   // unknown (chunked); for a 206: remaining bytes only
    if (resumedFrom > 0 && status != 206)
    {
        part.deleteFile ();   // the server ignored the range and sent the full body
        resumedFrom = 0;
    }
    const int64_t totalBytes = resumedFrom > 0 && contentLength > 0 ? resumedFrom + contentLength
                                               : (contentLength > 0 ? contentLength : expectedBytes);

    bool ok = false, cancelled = false, openFailed = false, transferError = false;
    int64_t got = 0;   // bytes received in this attempt (resumedFrom is separate)
    sc::ai::Sha256 digest;
    if (resumedFrom > 0)
    {
        // Hash the prefix already on disk so the final SHA covers the whole file.
        juce::FileInputStream pin (part);
        if (!pin.failedToOpen ())
        {
            // On the heap: macOS worker threads have small stacks.
            constexpr int pbufSize = 1 << 18;
            std::unique_ptr<char[]> pbuf (new char[(size_t) pbufSize]);
            for (;;)
            {
                const int n = pin.read (pbuf.get (), pbufSize);
                if (n <= 0) break;
                digest.update ((const uint8_t*) pbuf.get (), (size_t) n);
            }
        }
        else
        {
            if (errOut) *errOut = "Could not read the partial file to resume it; delete "
                                 + part.getFileName ().toStdString () + " and retry.";
            return false;
        }
    }
    if (status != 0 && (status < 200 || status > 299))
    {
        // Error page: do not save its body, commitDownload reports the code.
    }
    else
    {
        juce::FileOutputStream out (part);   // appends to the resumed prefix
        if (!out.failedToOpen ())
        {
            // On the heap: macOS worker threads have small stacks.
            constexpr int bufSize = 1 << 18;
            std::unique_ptr<char[]> buf (new char[(size_t) bufSize]);
            while (!cancelled)
            {
                const int nRead = in.read (buf.get (), bufSize);
                if (nRead < 0) { transferError = true; break; }
                if (nRead == 0)
                {
                    // End of the body, or a network error (libcurl reports it
                    // here; NSURLSession ends the stream early, which the
                    // size checks of commitDownload catch).
                    if (in.isError ()) transferError = true;
                    break;
                }
                if (!out.write (buf.get (), (size_t) nRead))
                    break;   // the on-disk size check in commitDownload reports it
                digest.update ((const uint8_t*) buf.get (), (size_t) nRead);
                got += (int64_t) nRead;
                const int64_t done = resumedFrom + got;
                float frac = totalBytes > 0 ? (float) ((double) done / (double) totalBytes) : 1.0f;
                if (frac > 1.0f) frac = 1.0f;
                if (onProgress && !onProgress (frac))
                    cancelled = true;
            }
            out.flush ();   // closed when this block ends, before the rename
        }
        else openFailed = true;
    }

    if (openFailed)
    {
        if (errOut) *errOut = "Could not write to the models folder.";
    }
    else if (!cancelled)
    {
        ok = commitDownload (part, dest, status, totalBytes, expectedBytes,
                             resumedFrom + got, transferError, errOut, expectedSha256,
                             expectedSha256.empty () ? std::string () : digest.hexDigest ());
    }

    // An interrupted attempt keeps its .part for the next resume (#98); every
    // other failure deletes it inside commitDownload.
    return ok;
}

#endif

namespace {

constexpr const char* kRuntimeManifest = "runtime-files.txt";

juce::File rootOr(const juce::File& d)
{
    return d.getFullPathName ().isEmpty () ? dir () : d;
}

// Libraries installed next to the executable by a .tar.gz install, as
// recorded in runtime-files.txt. Plain names only: a damaged manifest must
// never make removal delete anything outside the folder.
juce::StringArray installedRuntimeFiles(const juce::File& root)
{
    juce::StringArray names;
    const juce::File f = root.getChildFile (kRuntimeManifest);
    if (f.existsAsFile ())
        names.addLines (f.loadFileAsString ());
    names.trim ();
    names.removeEmptyStrings ();
    for (int i = names.size (); --i >= 0;)
        if (names[i].containsAnyOf ("/\\:") || names[i] == "." || names[i] == ".."
            || names[i] == binaryFileName ())
            names.remove (i);
    return names;
}

void deleteRuntimeFiles(const juce::File& root)
{
    for (const auto& n : installedRuntimeFiles (root))
        root.getChildFile (n).deleteFile ();
    root.getChildFile (kRuntimeManifest).deleteFile ();
}

bool isRuntimeLibraryName(const juce::String& n)
{
    return (n.startsWith ("lib") && n.contains (".so")) || n.endsWithIgnoreCase (".dylib");
}

// --- Minimal streaming tar reader (ustar, GNU and pax headers) --------------

// Octal ASCII field, or GNU base-256 when the high bit of the first byte is set.
uint64_t tarNumber(const unsigned char* p, size_t len, bool* ok)
{
    uint64_t v = 0;
    if (len > 0 && (p[0] & 0x80) != 0)
    {
        v = p[0] & 0x7f;
        for (size_t i = 1; i < len; ++i)
        {
            if (v > (UINT64_MAX >> 8)) { *ok = false; return 0; }
            v = (v << 8) | p[i];
        }
        return v;
    }
    size_t i = 0;
    while (i < len && p[i] == ' ') ++i;
    for (; i < len && p[i] >= '0' && p[i] <= '7'; ++i)
    {
        if (v > (UINT64_MAX >> 3)) { *ok = false; return 0; }
        v = (v << 3) | (uint64_t) (p[i] - '0');
    }
    if (i < len && p[i] != '\0' && p[i] != ' ')
        *ok = false;
    return v;
}

juce::String tarString(const unsigned char* p, size_t len)
{
    size_t n = 0;
    while (n < len && p[n] != 0) ++n;
    return juce::String::fromUTF8 ((const char*) p, (int) n);
}

// The header checksum (computed with the checksum field read as spaces):
// tells a tar archive from any other gzip content.
bool tarChecksumOk(const unsigned char* h)
{
    bool ok = true;
    const uint64_t stored = tarNumber (h + 148, 8, &ok);
    if (!ok) return false;
    uint64_t sum = 0;
    for (int i = 0; i < 512; ++i)
        sum += (i >= 148 && i < 156) ? (uint64_t) ' ' : (uint64_t) h[i];
    return sum == stored;
}

bool readFully(juce::InputStream& in, void* dst, size_t n)
{
    auto* p = (char*) dst;
    while (n > 0)
    {
        const int got = in.read (p, (int) std::min<size_t> (n, (size_t) 1 << 20));
        if (got <= 0) return false;
        p += got;
        n -= (size_t) got;
    }
    return true;
}

// Copies n bytes to out, or discards them when out is null.
bool copyBytes(juce::InputStream& in, juce::OutputStream* out, uint64_t n)
{
    constexpr int bufSize = 1 << 18;   // on the heap: small worker-thread stacks
    std::unique_ptr<char[]> buf (new char[(size_t) bufSize]);
    while (n > 0)
    {
        const int want = (int) std::min<uint64_t> (n, (uint64_t) bufSize);
        if (!readFully (in, buf.get (), (size_t) want)) return false;
        if (out != nullptr && !out->write (buf.get (), (size_t) want)) return false;
        n -= (uint64_t) want;
    }
    return true;
}

juce::String normaliseTarName(juce::String n)
{
    while (n.startsWith ("./")) n = n.substring (2);
    return n;
}

// "path" record of a pax extended header ("<len> key=value\n" records).
juce::String paxPath(const std::string& data)
{
    juce::String path;
    size_t pos = 0;
    while (pos < data.size ())
    {
        const size_t sp = data.find (' ', pos);
        if (sp == std::string::npos) break;
        const long len = std::strtol (data.c_str () + pos, nullptr, 10);
        if (len <= 0 || pos + (size_t) len > data.size () || sp >= pos + (size_t) len) break;
        std::string rec = data.substr (sp + 1, pos + (size_t) len - sp - 1);   // key=value\n
        if (!rec.empty () && rec.back () == '\n') rec.pop_back ();
        const size_t eq = rec.find ('=');
        if (eq != std::string::npos && rec.compare (0, eq, "path") == 0)
            path = juce::String::fromUTF8 (rec.data () + eq + 1, (int) (rec.size () - eq - 1));
        pos += (size_t) len;
    }
    return path;
}

} // namespace

std::vector<juce::String> extractRuntimeFromTarGz(const juce::File& archive, const juce::File& destDir,
                                                  std::string* errOut)
{
    auto fail = [errOut] (const juce::String& m)
    {
        if (errOut) *errOut = m.toStdString ();
        return std::vector<juce::String> {};
    };
    const juce::String truncated ("The downloaded archive is truncated or damaged. Please retry the download.");

    {
        juce::FileInputStream probe (archive);
        unsigned char m[2] = {};
        if (probe.failedToOpen () || probe.read (m, 2) != 2 || m[0] != 0x1f || m[1] != 0x8b)
            return fail ("The downloaded archive is not a .tar.gz file.");
    }
    juce::GZIPDecompressorInputStream in (new juce::FileInputStream (archive), true,
                                          juce::GZIPDecompressorInputStream::gzipFormat);
    if (!destDir.createDirectory ())
        return fail ("Could not create the extraction folder.");

    const juce::String exeName = binaryFileName ();
    juce::StringArray extracted;
    std::map<juce::String, juce::String> links;   // top-level symlink name -> target
    juce::String longName;                        // from a GNU 'L' or pax 'x' entry
    bool sawEnd = false;
    unsigned char h[512];
    while (readFully (in, h, sizeof (h)))
    {
        bool allZero = true;
        for (unsigned char c : h)
            if (c != 0) { allZero = false; break; }
        if (allZero) { sawEnd = true; break; }
        if (!tarChecksumOk (h))
            return fail (extracted.isEmpty () ? juce::String ("The downloaded archive is not a tar archive.")
                                              : truncated);

        bool ok = true;
        const uint64_t size = tarNumber (h + 124, 12, &ok);
        if (!ok) return fail (truncated);
        const uint64_t padding = ((size + 511) & ~(uint64_t) 511) - size;
        const char type = (char) h[156];

        if (type == 'L' || type == 'x')   // the next entry's name
        {
            if (size > ((uint64_t) 1 << 20)) return fail (truncated);
            std::string data ((size_t) size, '\0');
            if (!readFully (in, data.data (), data.size ()) || !copyBytes (in, nullptr, padding))
                return fail (truncated);
            if (type == 'L')
                longName = juce::String::fromUTF8 (data.c_str (), (int) std::strlen (data.c_str ()));
            else if (const juce::String p = paxPath (data); p.isNotEmpty ())
                longName = p;
            continue;
        }

        juce::String name;
        if (longName.isNotEmpty ())
            name = longName;
        else
        {
            name = tarString (h, 100);
            if (std::memcmp (h + 257, "ustar\0", 6) == 0)   // POSIX ustar: name prefix
                if (const juce::String prefix = tarString (h + 345, 155); prefix.isNotEmpty ())
                    name = prefix + "/" + name;
        }
        longName.clear ();
        name = normaliseTarName (name);
        const bool topLevel = name.isNotEmpty () && !name.containsAnyOf ("/\\:")
                              && name != "." && name != "..";
        const bool wanted = topLevel && (name == exeName || isRuntimeLibraryName (name));

        if (wanted && (type == '0' || type == '\0' || type == '7'))
        {
            const juce::File out = destDir.getChildFile (name);
            out.deleteFile ();
            bool wrote = false;
            {
                juce::FileOutputStream os (out);
                if (os.failedToOpen ())
                    return fail ("Could not write " + name + " to the models folder.");
                wrote = copyBytes (in, &os, size);
                os.flush ();
                wrote = wrote && os.getStatus ().wasOk ();
            }
            if (!wrote || out.getSize () != (juce::int64) size || !copyBytes (in, nullptr, padding))
                return fail (truncated + " (Or the disk is full.)");
            extracted.addIfNotAlreadyThere (name);
            continue;
        }
        if (wanted && type == '2')   // e.g. libggml.so.0 -> libggml.so.0.12.0
            links[name] = normaliseTarName (tarString (h + 157, 100));
        if (!copyBytes (in, nullptr, size + padding))
            return fail (truncated);
    }
    if (!sawEnd)
        return fail (truncated);

    // Symbolic links between extracted files become copies (the folder may
    // be on a file system without links; ld.so / dyld only need the names).
    for (bool progress = true; progress && !links.empty ();)
    {
        progress = false;
        for (auto it = links.begin (); it != links.end ();)
        {
            const juce::String& target = it->second;
            const juce::File src = destDir.getChildFile (target);
            if (target.isNotEmpty () && !target.containsAnyOf ("/\\:") && extracted.contains (target)
                && src.existsAsFile ())
            {
                const juce::File dst = destDir.getChildFile (it->first);
                dst.deleteFile ();
                if (!src.copyFileTo (dst))
                    return fail ("Could not write " + it->first + " to the models folder.");
                extracted.addIfNotAlreadyThere (it->first);
                it = links.erase (it);
                progress = true;
            }
            else
                ++it;
        }
    }

    if (!extracted.contains (exeName))
        return fail (exeName + " was not found inside the downloaded archive.");
    return std::vector<juce::String> (extracted.begin (), extracted.end ());
}

bool installBinaryFromArchive(const juce::File& archivePath, const juce::String& variantId,
                              const juce::File& d, std::string* errOut)
{
    const juce::File root = rootOr (d);
    const juce::String exeName = binaryFileName ();
    auto fail = [errOut] (const juce::String& m)
    {
        if (errOut) *errOut = m.toStdString ();
        return false;
    };
    if (!archivePath.existsAsFile ())
        return fail ("The downloaded archive is missing.");

    unsigned char magic[2] = {};
    {
        juce::FileInputStream probe (archivePath);
        if (!probe.failedToOpen ())
            probe.read (magic, 2);
    }
    const bool isZip = magic[0] == 'P' && magic[1] == 'K';
    const bool isTarGz = magic[0] == 0x1f && magic[1] == 0x8b;
    if (!isZip && !isTarGz)
        return fail ("The downloaded archive is neither a .zip nor a .tar.gz file.");

    // Extracted into a scratch folder first, so a bad archive never replaces
    // a working binary.
    const juce::File scratch = root.getChildFile ("audiocpp_extract.tmp");
    scratch.deleteRecursively ();
    scratch.createDirectory ();
    auto failClean = [&] (const juce::String& m)
    {
        scratch.deleteRecursively ();
        return fail (m);
    };

    juce::StringArray names;
    if (isZip)
    {
        // Windows builds: the executable sits at the archive root, with the
        // DLLs it imports (ggml.dll, ggml-base.dll, the C++ runtime) and the
        // ggml backends it loads (ggml-cpu-*.dll, ggml-vulkan.dll, ...).
        // Extract those too; the tools, model specs and other executables
        // are skipped.
        juce::ZipFile zip (archivePath);
        const int idx = zip.getIndexOfFileName (exeName);
        if (idx < 0)
            return failClean (exeName + " was not found inside the downloaded archive.");
        for (int i = 0; i < zip.getNumEntries (); ++i)
        {
            const juce::String n = zip.getEntry (i)->filename;
            const bool isExe = (i == idx);
            if (! isExe && (n.containsAnyOf ("/\\:") || ! n.endsWithIgnoreCase (".dll")))
                continue;
            const juce::Result r = zip.uncompressEntry (i, scratch);
            if (!r.wasOk () || !scratch.getChildFile (n).existsAsFile ())
                return failClean ("Could not extract " + n + ": "
                                  + (r.wasOk () ? juce::String ("the file is missing after extraction")
                                                : r.getErrorMessage ()));
            names.add (n);
        }
    }
    else
    {
        std::string err;
        for (const auto& n : extractRuntimeFromTarGz (archivePath, scratch, &err))
            names.add (n);
        if (names.isEmpty ())
            return failClean (juce::String (err));
    }
    const juce::File extracted = scratch.getChildFile (exeName);

    // The archive was verified when downloaded; check the extracted
    // executable too (an archive placed by hand, or a mismatching variant id).
    for (const auto& b : binaryChoices ())
    {
        if (b.id != variantId.toStdString () || b.exeSha256.empty ())
            continue;
        if (! juce::String (sha256OfFile (extracted)).equalsIgnoreCase (juce::String (b.exeSha256)))
            return failClean ("The extracted " + exeName + " does not match the published checksum "
                              "for the " + juce::String (b.id) + " variant; the installed binary was left unchanged.");
    }

    // Replace the previous runtime: its libraries first, the executable last.
    juce::StringArray libs;
    for (const auto& n : names)
        if (n != exeName) libs.add (n);
    deleteRuntimeFiles (root);
    if (libs.size () > 0)
        root.getChildFile (kRuntimeManifest).replaceWithText (libs.joinIntoString ("\n") + "\n");
    for (const auto& n : libs)
    {
        const juce::File dst = root.getChildFile (n);
        dst.deleteFile ();
        if (!scratch.getChildFile (n).moveFileTo (dst))
            return failClean ("Could not move " + n + " into place.");
    }

    const juce::File exe = binaryPath (root);
    exe.deleteFile ();
    const bool moved = extracted.moveFileTo (exe);
    scratch.deleteRecursively ();
    if (!moved)
        return fail ("Could not move " + exeName + " into place (is it running?).");
#if !JUCE_WINDOWS
    if (!exe.setExecutePermission (true))
        return fail ("Could not make " + exeName + " executable.");
#endif

    setInstalledVariant (variantId, root);
    releaseMarkerFile (root).replaceWithText (releaseTag ());
    archivePath.deleteFile ();   // the archive is only needed once
    return hasBinary (root);
}

bool removeInstalledBinary(const juce::File& d)
{
    const juce::File root = rootOr (d);
    const juce::File exe = binaryPath (root);
    if (exe.exists () && !exe.deleteFile ())
        return false;
    deleteRuntimeFiles (root);
    variantMarkerFile (root).deleteFile ();
    releaseMarkerFile (root).deleteFile ();
    return true;
}

juce::StringArray installedRuntimeLibraries(const juce::File& d)
{
    return installedRuntimeFiles (rootOr (d));
}

// ---------------------------------------------------------------------------
// CLI invocation.
// ---------------------------------------------------------------------------

juce::String formatAnchorTime(double secs)
{
    if (!std::isfinite (secs)) secs = 0.0;
    juce::String s = juce::String (secs, 4);   // up to 4 decimals
    while (s.endsWith ("0")) s = s.dropLastCharacters (1);
    if (s.endsWith (".")) s = s.dropLastCharacters (1);
    return s;
}

juce::String buildAnchorsOption(const std::vector<Anchor>& anchors)
{
    juce::String s = "anchors=[";
    for (size_t i = 0; i < anchors.size (); ++i)
    {
        if (i > 0) s += ",";
        const Anchor& a = anchors[i];
        s += "[\"" + juce::String (a.include ? "+" : "-") + "\","
             + formatAnchorTime (a.startSecs) + ","
             + formatAnchorTime (a.stopSecs) + "]";
    }
    return s + "]";
}

std::vector<float> downmixToMono(const std::vector<std::vector<float>>& in)
{
    // Plain comparison: this file includes <windows.h> without NOMINATE,
    // where `max` is a macro and would break std::max.
    int64_t len = 0;
    for (const auto& c : in)
        if ((int64_t) c.size () > len) len = (int64_t) c.size ();
    if (in.empty () || len <= 0) return {};

    std::vector<float> out ((size_t) len, 0.0f);
    const double invN = 1.0 / (double) in.size ();
    for (const auto& c : in)
        for (int64_t i = 0; i < (int64_t) c.size (); ++i)
            out[(size_t) i] += (float) ((double) c[(size_t) i] * invN);
    return out;
}

namespace {

// What every run fills in; the callers add their own.
ArgumentValues commonValues(const juce::File& model, const juce::String& backend, const juce::File& out)
{
    return { { "model", model.getFullPathName() }, { "backend", backend }, { "out", out.getFullPathName() } };
}

ArgumentValues samValues(const juce::File& model, const juce::String& backend, const juce::File& audioIn,
                         const juce::String& text, const std::vector<Anchor>& anchors, const juce::File& outDir)
{
    auto v = commonValues (model, backend, outDir);
    v["audio"] = audioIn.getFullPathName();
    v["text"] = text;
    if (! anchors.empty())
        v["anchors"] = buildAnchorsOption (anchors).fromFirstOccurrenceOf ("=", false, false);
    return v;
}

ArgumentValues audioValues(const juce::File& model, const juce::String& backend, const juce::File& audioIn,
                           const juce::File& out)
{
    auto v = commonValues (model, backend, out);
    v["audio"] = audioIn.getFullPathName();
    return v;
}

ArgumentValues generateValues(const juce::File& model, const juce::String& backend, const juce::String& prompt,
                              double seconds, int64_t seed, const juce::File& outWav)
{
    auto v = commonValues (model, backend, outWav);
    v["text"] = prompt;
    v["seconds"] = formatGenSeconds (seconds);
    if (seed >= 0) v["seed"] = juce::String (seed);
    return v;
}

ArgumentValues speechValues(const GenModelSpec& spec, const juce::File& model, const juce::String& backend,
                            const juce::String& text, const juce::File& outWav)
{
    auto v = commonValues (model, backend, outWav);
    v["text"] = text;
    v["voice"] = juce::String (spec.voiceId);
    return v;
}

juce::String superResTemplate(int mode, const juce::File& model)
{
    return mode == 1 ? enhanceArguments ("builtin_audio_utils", "flashsr")
         : mode == 2 ? enhanceArguments ("audiosr")
                     : defaultArguments ("srcustom", model);
}

juce::String orDefault(const juce::String& arguments, const juce::String& fallback)
{
    return arguments.isNotEmpty() ? arguments : fallback;
}

} // namespace

juce::StringArray buildCliArgs(const juce::File& model, const juce::String& backend,
                               const juce::File& audioIn, const juce::String& text,
                               const std::vector<Anchor>& anchors,
                               const juce::File& outDir)
{
    return expandArguments (samArguments (), samValues (model, backend, audioIn, text, anchors, outDir));
}

juce::StringArray buildSepCliArgs(const juce::String& family, const juce::File& model,
                                  const juce::String& backend, const juce::File& audioIn,
                                  const juce::File& outDir)
{
    return expandArguments (separationArguments (family), audioValues (model, backend, audioIn, outDir));
}

#if JUCE_WINDOWS

// Quote one argument for a CreateProcessW command line. Backslashes are only
// special immediately before a quote, so runs of backslashes preceding a
// quote must be doubled and the quote escaped with a single backslash - this
// is what makes "anchors=[[\"-\",0.1,0.5]]" reach the tool intact.
static std::wstring acppQuote(const juce::String& arg)
{
    const std::wstring w = arg.toWideCharPointer ();
    bool needsQuotes = false;
    for (wchar_t c : w)
        if (c == L' ' || c == L'\t' || c == L'"') { needsQuotes = true; break; }
    if (!w.empty () && !needsQuotes) return w;

    std::wstring q = L"\"";
    size_t i = 0;
    while (i < w.size ())
    {
        size_t nBack = 0;
        while (i + nBack < w.size () && w[i + nBack] == L'\\') ++nBack;
        if (i + nBack < w.size () && w[i + nBack] == L'"')
        {
            q.append (nBack * 2 + 1, L'\\');   // double each backslash...
            q += L'"';                        // ...and escape the quote
        }
        else
        {
            q.append (nBack, L'\\');          // literal backslashes pass through
            if (i + nBack < w.size ()) q += w[i + nBack];
        }
        i += nBack + 1;
    }
    return q + L"\"";
}

// Creates and polls one audiocpp_cli.exe process with piped stdout/stderr.
static bool runProcessWithPipes(const juce::File& binary, const juce::StringArray& args,
                                const juce::File& outDirToCreate,
                                const std::function<bool()>& shouldContinue,
                                const std::function<void(const juce::String&)>& onLogLine,
                                RunResult* resOut, std::string* errOut)
{
    if (!binary.existsAsFile ())
    {
        if (errOut) *errOut = "The audiocpp_cli.exe binary is missing.";
        return false;
    }

    outDirToCreate.createDirectory ();

    juce::String cmdLine (acppQuote (binary.getFullPathName()).c_str ());
    for (const auto& a : args)
        cmdLine << ' ' << acppQuote (a).c_str ();

    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof (sa);
    sa.lpSecurityDescriptor = nullptr;
    sa.bInheritHandle = TRUE;

    HANDLE outR = INVALID_HANDLE_VALUE, outW = INVALID_HANDLE_VALUE;
    HANDLE errR = INVALID_HANDLE_VALUE, errW = INVALID_HANDLE_VALUE;
    if (!CreatePipe (&outR, &outW, &sa, 1 << 20) || !CreatePipe (&errR, &errW, &sa, 1 << 20))
    {
        if (errOut) *errOut = "Could not create the process pipes.";
        return false;
    }

    // Only the write ends belong to the child; our read ends must not be inherited.
    SetHandleInformation (outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation (errR, HANDLE_FLAG_INHERIT, 0);

    // stdin = NUL (closed for the child): the CLI never waits on, or
    // consumes, whatever stdin SpectroCraft itself was started with.
    HANDLE nulIn = CreateFileW (L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si {};
    si.cb = sizeof (si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outW;
    si.hStdError  = errW;
    si.hStdInput  = nulIn != INVALID_HANDLE_VALUE ? nulIn : nullptr;

    PROCESS_INFORMATION pi {};
    // CreateProcessW may modify the command line buffer, so it needs a mutable copy.
    std::wstring cmdW = cmdLine.toWideCharPointer ();
    // CREATE_NO_WINDOW: the CLI is a console app; without this flag Windows
    // pops up a black console window over the UI for every run. All output
    // is captured through the pipes above, so nothing is lost.
    const BOOL created = CreateProcessW (nullptr, cmdW.data (), nullptr, nullptr,
                                         TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle (outW);
    CloseHandle (errW);
    if (nulIn != INVALID_HANDLE_VALUE)
        CloseHandle (nulIn);
    if (!created)
    {
        CloseHandle (outR);
        CloseHandle (errR);
        if (errOut) *errOut = "Could not start audiocpp_cli.exe.";
        return false;
    }

    // Non-blocking drain: PeekNamedPipe tells us how much is available without
    // stalling the poll loop, so log lines reach the UI while it runs.
    auto drainLines = [&] (HANDLE h, std::string& buf,
                           const std::function<void(const juce::String&)>& cb) {
        char tmp[1 << 16];
        for (;;)
        {
            DWORD avail = 0;
            if (!PeekNamedPipe (h, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
            DWORD got = 0;
            if (!ReadFile (h, tmp, sizeof (tmp), &got, nullptr) || got == 0) break;
            buf.append (tmp, got);
            size_t pos;
            while ((pos = buf.find ('\n')) != std::string::npos)
            {
                const juce::String line = juce::String (buf.substr (0, pos)).trimCharactersAtEnd ("\r");
                if (!line.isEmpty () && cb) cb (line);
                buf.erase (0, pos + 1);
            }
        }
    };

    std::string outBuf, errBuf;
    bool killed = false;
    for (;;)
    {
        const DWORD w = WaitForSingleObject (pi.hProcess, 200);
        if (w == WAIT_OBJECT_0) break;
        drainLines (outR, outBuf, onLogLine);
        drainLines (errR, errBuf, nullptr);
        if (shouldContinue != nullptr && !shouldContinue ())
        {
            TerminateProcess (pi.hProcess, 1);
            killed = true;
            WaitForSingleObject (pi.hProcess, 5000);
            break;
        }
    }

    // Final drain after the write ends close.
    drainLines (outR, outBuf, onLogLine);
    drainLines (errR, errBuf, nullptr);

    int rc = -1;
    if (!killed) GetExitCodeProcess (pi.hProcess, (DWORD*) &rc);

    CloseHandle (outR);
    CloseHandle (errR);
    CloseHandle (pi.hProcess);
    CloseHandle (pi.hThread);

    if (resOut != nullptr)
    {
        resOut->exitCode = rc;
        resOut->stdoutText = juce::String (outBuf);
        resOut->stderrText = juce::String (errBuf);
        resOut->cancelled = killed;
    }
    if (killed)
    {
        if (errOut) *errOut = "Cancelled.";
        return false;
    }
    return rc == 0;
}

#else   // macOS / Linux

// One CLI run through sc::py::runProcessEx: own process group (cancellation
// kills the whole tree; prctl PDEATHSIG on Linux), stdin = /dev/null, stdout
// lines streamed to onLogLine while it runs.
static bool runProcessWithPipes(const juce::File& binary, const juce::StringArray& args,
                                const juce::File& outDirToCreate,
                                const std::function<bool()>& shouldContinue,
                                const std::function<void(const juce::String&)>& onLogLine,
                                RunResult* resOut, std::string* errOut)
{
    if (!binary.existsAsFile ())
    {
        if (errOut) *errOut = "The " + binaryFileName ().toStdString () + " binary is missing.";
        return false;
    }
    // A binary copied in by hand may have lost its execute bit (no-op otherwise).
    binary.setExecutePermission (true);

    outDirToCreate.createDirectory ();

    sc::py::RunOptions opts;
    opts.pythonUtf8 = false;      // not a Python child
    opts.killTreeOnExit = true;   // nothing may outlive the run
    opts.onStdoutLine = onLogLine;
    const sc::py::ProcessResult r = sc::py::runProcessEx (binary.getFullPathName ().toStdString (),
                                                          args, opts, shouldContinue);
    if (resOut != nullptr)
    {
        resOut->exitCode = r.exitCode;
        resOut->stdoutText = r.stdoutText;
        resOut->stderrText = r.stderrText;
        resOut->cancelled = r.cancelled;
    }
    if (!r.started)
    {
        if (errOut) *errOut = "Could not start " + binaryFileName ().toStdString () + ".";
        return false;
    }
    if (r.cancelled)
    {
        if (errOut) *errOut = "Cancelled.";
        return false;
    }
    return r.exitCode == 0;
}

#endif

bool runStemSeparation(const juce::File& binary, const juce::File& model,
                       const juce::String& backend, const juce::File& audioIn,
                       const juce::String& text, const std::vector<Anchor>& anchors,
                       const juce::File& outDir,
                       const std::function<bool()>& shouldContinue,
                       const std::function<void(const juce::String&)>& onLogLine,
                       RunResult* resOut, std::string* errOut, const juce::String& arguments)
{
    return runProcessWithPipes (binary,
                                expandArguments (orDefault (arguments, samArguments ()),
                                                 samValues (model, backend, audioIn, text, anchors, outDir)),
                                outDir, shouldContinue, onLogLine, resOut, errOut);
}

bool runSepTask(const juce::File& binary, const juce::String& family, const juce::File& model,
                const juce::String& backend, const juce::File& audioIn, const juce::File& outDir,
                const std::function<bool()>& shouldContinue,
                const std::function<void(const juce::String&)>& onLogLine,
                RunResult* resOut, std::string* errOut, const juce::String& arguments)
{
    return runProcessWithPipes (binary,
                                expandArguments (orDefault (arguments, separationArguments (family)),
                                                 audioValues (model, backend, audioIn, outDir)),
                                outDir, shouldContinue, onLogLine, resOut, errOut);
}

juce::StringArray buildSuperResCliArgs(int mode, const juce::File& model,
                                       const juce::String& backend,
                                       const juce::File& audioIn, const juce::File& outWav)
{
    return expandArguments (superResTemplate (mode, model), audioValues (model, backend, audioIn, outWav));
}

bool runSuperResTask(const juce::File& binary, int mode, const juce::File& model,
                     const juce::String& backend, const juce::File& audioIn,
                     const juce::File& outWav,
                     const std::function<bool()>& shouldContinue,
                     const std::function<void(const juce::String&)>& onLogLine,
                     RunResult* resOut, std::string* errOut, const juce::String& arguments)
{
    // The tool writes the result straight to --out (no output directory), so
    // hand it the existing parent folder as the "directory to ensure".
    return runProcessWithPipes (binary,
                                expandArguments (orDefault (arguments, superResTemplate (mode, model)),
                                                 audioValues (model, backend, audioIn, outWav)),
                                outWav.getParentDirectory (), shouldContinue, onLogLine,
                                resOut, errOut);
}

juce::String formatGenSeconds(double secs)
{
    // One decimal: MOSS-SoundEffect rounds to it, and "10.0" reads plainly.
    return juce::String (std::round (secs * 10.0) / 10.0, 1);
}

juce::StringArray buildGenerateCliArgs(const GenModelSpec& spec, const juce::File& model,
                                       const juce::String& backend, const juce::String& prompt,
                                       double seconds, int64_t seed, const juce::File& outWav)
{
    return expandArguments (generateArguments (juce::String (spec.family)),
                            generateValues (model, backend, prompt, seconds, seed, outWav));
}

juce::StringArray buildSpeechCliArgs(const GenModelSpec& spec, const juce::File& model,
                                     const juce::String& backend, const juce::String& text, const juce::File& outWav)
{
    return expandArguments (speechArguments (juce::String (spec.family)),
                            speechValues (spec, model, backend, text, outWav));
}

bool runSpeechTask(const juce::File& binary, const GenModelSpec& spec, const juce::File& model,
                   const juce::String& backend, const juce::String& text, const juce::File& outWav,
                   const std::function<bool()>& shouldContinue,
                   const std::function<void(const juce::String&)>& onLogLine,
                   RunResult* resOut, std::string* errOut, const juce::String& arguments)
{
    return runProcessWithPipes (binary,
                                expandArguments (orDefault (arguments, speechArguments (juce::String (spec.family))),
                                                 speechValues (spec, model, backend, text, outWav)),
                                outWav.getParentDirectory (), shouldContinue, onLogLine, resOut, errOut);
}

bool runGenerateTask(const juce::File& binary, const GenModelSpec& spec, const juce::File& model,
                     const juce::String& backend, const juce::String& prompt, double seconds,
                     int64_t seed, const juce::File& outWav,
                     const std::function<bool()>& shouldContinue,
                     const std::function<void(const juce::String&)>& onLogLine,
                     RunResult* resOut, std::string* errOut, const juce::String& arguments)
{
    return runProcessWithPipes (binary,
                                expandArguments (orDefault (arguments, generateArguments (juce::String (spec.family))),
                                                 generateValues (model, backend, prompt, seconds, seed, outWav)),
                                outWav.getParentDirectory (), shouldContinue, onLogLine,
                                resOut, errOut);
}

}} // namespace sc::acpp
