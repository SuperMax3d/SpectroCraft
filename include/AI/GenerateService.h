// SpectroCraft - headless audio generation (audio.cpp CLI: MOSS-SoundEffect
// v2, Magenta RealTime 2), issue #131.
//
// Everything Effects > Generate AI runs off the message thread: run the CLI
// on a description, read the generated WAV back. No component, dialog or
// MessageManager call is made, so run() can be called from any worker thread.
// Putting the result in a document stays with the caller
// (Application::applyGeneratedAudio).
#pragma once

#include <JuceHeader.h>

#include <functional>
#include <optional>

#include "AudioCpp.h"
#include "MergeFiles.h"   // sc::MergeResult

namespace sc {

struct GenerateService
{
    struct Request
    {
        juce::String modelId;                    // sc::acpp::GenModelSpec id
        // A model the user added (sc::acpp::customGenerationModels, issue
        // #321): `modelId` is not looked up, `model` is needed.
        std::optional<sc::acpp::GenModelSpec> spec;
        juce::String arguments;                  // the user's own command line (AcppArguments.h, issue #321);
                                                 // empty = sc::acpp::defaultArguments
        juce::File binary;                       // empty = sc::acpp::binaryPath()
        juce::File model;                        // empty = the spec's file in sc::acpp::dir()
        juce::String backend = "cpu";            // "cpu" | "cuda" | "vulkan" | "metal"
        juce::String prompt;                     // what to generate (English; MOSS also reads Chinese);
                                                 // a speech model's text to speak (issue #238)
        double seconds = 10.0;                   // 0.5 .. the model's maxSeconds (not used by speech models)
        int64_t seed = -1;                       // < 0: the tool picks one
        // Working folder. Empty: a fresh temp folder deleted when run() returns
        // (Result::outputFile is then empty). Non-empty: created and KEPT.
        juce::File workDir;
    };

    struct Result
    {
        bool ok = false;
        bool cancelled = false;
        juce::String errorCode;   // "" on success; validate() codes + "cancelled", "io_error",
                                  // "tool_failed", "no_output", "unsupported_platform"
        juce::String error;       // user-facing message (the window shows it verbatim)
        juce::String detail;      // tail of the CLI log when the tool failed
        juce::File outputFile;    // the tool's WAV (empty when the folder was temporary)
        sc::MergeResult merged;   // the generated track(s) at the tool's rate (48 kHz)
    };

    using Progress = std::function<void (double fraction, const juce::String& status)>;
    using Cancel   = std::function<bool ()>;

    /** Shortest request the window and the service accept, in seconds. */
    static constexpr double kMinSeconds = 0.5;

    /** True where audio.cpp publishes a CLI build (Windows x64, macOS, Linux x64). */
    static bool supported();

    /** Empty when the request can run; otherwise a user-facing reason and a
        stable *codeOut: invalid_model, invalid_backend, empty_prompt,
        invalid_duration, binary_missing, binary_outdated, model_missing,
        invalid_arguments. */
    static juce::String validate (const Request& req, juce::String* codeOut = nullptr);

    /** BLOCKING - call from a worker thread. Never touches the UI. */
    static Result run (const Request& req, const Progress& progress = nullptr,
                       const Cancel& cancel = nullptr);
};

} // namespace sc
