#pragma once
// SpectroCraft - AI models the user adds (issue #321), the part without UI:
// what an audio.cpp GGUF file says it is, which mode of an effect takes a
// file, and copying it into that mode's folder. The folder is the only record
// of an added model: a file put there by hand is listed the same way.
//   audio.cpp models:   sc::acpp::modelFolder / modelOptions (include/AudioCpp.h)
//   whisper, OpenVINO:  sc::ai::ModelManager::customModels
// The buttons and dialogs: include/CustomModelsUi.h.
#include <juce_core/juce_core.h>

#include <functional>
#include <vector>

namespace sc { namespace custom {

/** The audio.cpp family a GGUF file was packaged for ("htdemucs",
    "bs_roformer", ...), read from its "audiocpp.model_spec.family" metadata;
    "" when the file is not a GGUF or does not say. Reads the header only. */
juce::String ggufFamily (const juce::File& f);

/** The kinds of file an effect's Add Model... takes ("" = it can be used, else
    why not). whisper: a whisper.cpp ggml .bin; audio.cpp: .gguf (its magic
    number checked) or .safetensors. */
juce::String whyNotWhisperModel (const juce::File& f);
juce::String whyNotAudioCppModel (const juce::File& f);

/** The model family (sc::acpp::modelOptions name) that takes `file` when the
    window shows `current`: a file named as a downloadable version goes where
    the download would put it, one whose GGUF says another family of the same
    window goes there, anything the window has no mode for goes to its custom
    family ("stemcustom" / "srcustom"). */
juce::String stemFamilyForFile (const juce::String& current, const juce::File& file);
juce::String superResFamilyForFile (const juce::String& current, const juce::File& file);

/** An OpenVINO noise-suppression model picked by one of its files. */
struct NoiseModelFiles
{
    juce::String kind;               // "denseunet", "deepfilternet2", "deepfilternet3" ("" = problem)
    juce::String name;               // its folder's name under the kind's custom folder
    std::vector<juce::File> files;
    juce::String problem;            // what is missing, for the user
};

/** picked: the .xml of a DenseUNet, or any .xml of a DeepFilterNet (enc,
    erb_dec and df_dec, each with its .bin). DeepFilterNet 2 and 3 have the
    same files and do not run the same way, so the kind selected in the dialog
    decides; with DenseUNet selected the user is asked to pick one first. */
NoiseModelFiles noiseModelFor (const juce::File& picked, const juce::String& selectedKind);

/** One file to put in place. */
struct CopyJob { juce::File from, to; };

/** Copies every file (dest.part, then renamed over an older one). A file
    already at its place is left alone. False with *errOut when one fails, or
    when progress (0..1) returns false (*errOut stays empty then); files
    already copied stay. */
bool copyInto (const std::vector<CopyJob>& jobs, const std::function<bool (double)>& progress,
               juce::String* errOut);

}} // namespace sc::custom
