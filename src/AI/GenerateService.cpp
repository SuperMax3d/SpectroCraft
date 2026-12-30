// SpectroCraft - headless audio generation (audio.cpp CLI orchestration),
// issue #131. See include/AI/GenerateService.h.
#include "AI/GenerateService.h"
#include "PythonScripts.h"   // sc::py::readFloatWav

#include <chrono>
#include <cmath>

namespace sc {

namespace {

struct WorkDir
{
    juce::File dir;
    bool temporary = false;
    ~WorkDir() { if (temporary && dir.getFullPathName ().isNotEmpty ()) dir.deleteRecursively (); }
};

juce::String logTail (const juce::String& s, int maxChars = 2000)
{
    if (s.length () <= maxChars) return s;
    return "..." + s.substring (s.length () - maxChars, s.length ());
}

juce::File modelFileFor (const GenerateService::Request& req, const sc::acpp::GenModelSpec& spec)
{
    return req.model != juce::File () ? req.model
                                      : sc::acpp::dir ().getChildFile (juce::String (spec.file));
}

std::optional<sc::acpp::GenModelSpec> specOf (const GenerateService::Request& req)
{
    return req.spec ? req.spec : sc::acpp::generationSpec (req.modelId);
}

juce::String argumentsOf (const GenerateService::Request& req, const sc::acpp::GenModelSpec& spec)
{
    if (req.arguments.trim ().isNotEmpty ()) return req.arguments;
    const juce::String family = req.spec ? juce::String (spec.speech () ? "speechcustom" : "gencustom")
                                         : juce::String (spec.id);
    return sc::acpp::defaultArguments (family, modelFileFor (req, spec));
}

} // namespace

bool GenerateService::supported()
{
    return sc::acpp::platformSupported ();
}

juce::String GenerateService::validate (const Request& req, juce::String* codeOut)
{
    auto bad = [codeOut] (const char* code, const juce::String& msg)
    {
        if (codeOut != nullptr) *codeOut = code;
        return msg;
    };
    if (codeOut != nullptr) codeOut->clear ();

    const auto spec = specOf (req);
    if (! spec)
        return bad ("invalid_model", "Unknown generation model '" + req.modelId + "'.");
    if (! sc::acpp::isKnownBackend (req.backend))
        return bad ("invalid_backend", "Unknown backend '" + req.backend + "' (expected cpu, cuda, vulkan or metal).");
    if (req.prompt.trim ().isEmpty ())
        return bad ("empty_prompt", spec->speech () ? "Type the text to speak." : "Describe the sound to generate.");
    // A speech model's length comes from its text (issue #238).
    if (! spec->speech ()
        && (! std::isfinite (req.seconds) || req.seconds < kMinSeconds - 1e-9 || req.seconds > spec->maxSeconds + 1e-9))
        return bad ("invalid_duration", "The length must be between " + juce::String (kMinSeconds, 1) + " and "
                                            + juce::String (spec->maxSeconds, 0) + " seconds for "
                                            + spec->label + ".");

    const juce::File bin = req.binary == juce::File () ? sc::acpp::binaryPath () : req.binary;
    if (! bin.existsAsFile ())
        return bad ("binary_missing", "The " + sc::acpp::binaryFileName () + " binary is missing.");
    if (! sc::acpp::binaryCanGenerate (bin.getParentDirectory ()))
        return bad ("binary_outdated", "The installed audio.cpp tool is older than " + sc::acpp::releaseTag ()
                                           + " and cannot generate audio: download it again.");
    if (! modelFileFor (req, *spec).existsAsFile ())
        return bad ("model_missing", "The " + spec->label + " model file is missing.");
    if (spec->speech () && ! spec->voiceId.empty () && ! modelFileFor (req, *spec).getParentDirectory ().getChildFile ("embeddings")
                                 .getChildFile (juce::String (spec->voiceId) + ".safetensors").existsAsFile ())
        return bad ("model_missing", "The voice of " + spec->label + " is missing.");
    if (const juce::String problem = sc::acpp::checkArguments (argumentsOf (req, *spec)); problem.isNotEmpty ())
        return bad ("invalid_arguments", problem);
    return {};
}

GenerateService::Result GenerateService::run (const Request& req, const Progress& progress,
                                              const Cancel& cancel)
{
    Result res;
    auto fail = [&res] (const char* code, const juce::String& msg, const juce::String& detail = {})
    {
        res.ok = false;
        res.cancelled = juce::String (code) == "cancelled";
        res.errorCode = code;
        res.error = msg;
        res.detail = detail;
        return res;
    };
    auto report = [&progress] (double fraction, const juce::String& status)
    {
        if (progress) progress (fraction, status);
    };

    juce::String code;
    const juce::String invalid = validate (req, &code);
    if (invalid.isNotEmpty ())
        return fail (code.toRawUTF8 (), invalid);
    if (! supported ())
        return fail ("unsupported_platform", "Generation failed.",
                     "audio.cpp publishes no CLI build for this platform ("
                     + juce::String (sc::acpp::platformTag ()) + ").");

    const auto spec = *specOf (req);
    const juce::String arguments = argumentsOf (req, spec);
    const juce::File binary = req.binary == juce::File () ? sc::acpp::binaryPath () : req.binary;

    WorkDir work;
    if (req.workDir == juce::File ())
    {
        work.dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("SpectroCraft_generate_"
                           + juce::String (juce::Random::getSystemRandom ().nextInt (999998) + 1));
        work.temporary = true;
    }
    else
        work.dir = req.workDir;
    if (! work.dir.createDirectory ())
        return fail ("io_error", "Could not create the temporary working folder.");

    const juce::File outWav = work.dir.getChildFile ("generated.wav");
    if (outWav.existsAsFile ()) outWav.deleteFile ();   // leftover from an earlier run

    const juce::String label ((spec.speech () ? "Speaking with " : "Generating with ") + spec.label);
    report (0.0, label + "...");

    sc::acpp::RunResult rr;
    std::string err;
    auto lastUi = std::chrono::steady_clock::now () - std::chrono::milliseconds (500);
    auto keepGoing = [&cancel] { return cancel == nullptr || ! cancel (); };
    auto onLine = [&] (const juce::String& line) {
        const auto now = std::chrono::steady_clock::now ();
        if (now - lastUi < std::chrono::milliseconds (300)) return;
        lastUi = now;
        report (-1.0, label + "  |  " + line);
    };
    const bool ok = spec.speech ()
        ? sc::acpp::runSpeechTask (binary, spec, modelFileFor (req, spec), req.backend, req.prompt.trim (), outWav,
                                   keepGoing, onLine, &rr, &err, arguments)
        : sc::acpp::runGenerateTask (binary, spec, modelFileFor (req, spec), req.backend, req.prompt.trim (),
                                     req.seconds, req.seed, outWav, keepGoing, onLine, &rr, &err, arguments);

    if (! ok)
    {
        if (rr.cancelled)
            return fail ("cancelled", "Run cancelled.");
        const juce::String detail = rr.stderrText.isNotEmpty () ? logTail (rr.stderrText)
                                  : rr.stdoutText.isNotEmpty () ? logTail (rr.stdoutText)
                                                                : juce::String (err);
        return fail ("tool_failed", "Generation failed.", detail);
    }
    if (! outWav.existsAsFile ())
        return fail ("no_output", "The tool did not produce " + outWav.getFullPathName () + ".");

    double rate = 0.0;
    int nch = 0;
    std::vector<std::vector<float>> tracks;
    if (! sc::py::readFloatWav (outWav, &rate, &nch, tracks) || tracks.empty () || tracks[0].empty () || rate <= 0.0)
        return fail ("io_error", "Could not read the tool's output file.");

    report (1.0, {});
    res.outputFile      = work.temporary ? juce::File () : outWav;
    res.merged.rate     = rate;
    res.merged.channels = (int) tracks.size ();
    res.merged.data     = std::move (tracks);
    res.ok = true;
    return res;
}

} // namespace sc
