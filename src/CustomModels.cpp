// SpectroCraft - AI models the user adds (issue #321). See
// include/CustomModels.h.
#include "CustomModels.h"
#include "AudioCpp.h"

#include <cstring>
#include <memory>

namespace sc { namespace custom {

namespace {

// GGUF metadata value types (ggml's gguf.h).
enum GgufType { kU8, kI8, kU16, kI16, kU32, kI32, kF32, kBool, kString, kArray, kU64, kI64, kF64 };

int64_t scalarSize (juce::uint32 type)
{
    switch (type)
    {
        case kU8: case kI8: case kBool:   return 1;
        case kU16: case kI16:             return 2;
        case kU32: case kI32: case kF32:  return 4;
        case kU64: case kI64: case kF64:  return 8;
        default:                          return 0;
    }
}

// The reads below never trust a length: each is checked against what is left
// of the file (a truncated or crafted file ends the search, nothing else).
struct GgufReader
{
    juce::BufferedInputStream in;   // many small reads
    bool ok = true;

    explicit GgufReader (const juce::File& f) : in (new juce::FileInputStream (f), 1 << 16, true)
    {
        ok = in.getTotalLength() > 0;
    }

    int64_t left()                    { return in.getTotalLength() - in.getPosition(); }
    bool need (int64_t n)             { ok = ok && n >= 0 && n <= left(); return ok; }
    juce::uint32 u32()                { return need (4) ? (juce::uint32) in.readInt() : 0; }
    juce::uint64 u64()                { return need (8) ? (juce::uint64) in.readInt64() : 0; }
    void skip (int64_t n)             { if (need (n)) in.setPosition (in.getPosition() + n); }

    juce::String string (int64_t maxBytes)
    {
        const auto n = (int64_t) u64();
        if (! need (n)) return {};
        if (n > maxBytes) { skip (n); return {}; }
        juce::MemoryBlock b;
        in.readIntoMemoryBlock (b, (juce::pointer_sized_int) n);
        const auto* text = static_cast<const char*> (b.getData());
        if (n == 0 || ! juce::CharPointer_UTF8::isValidString (text, (int) b.getSize())) return {};
        return juce::String::fromUTF8 (text, (int) b.getSize());
    }

    void skipValue (juce::uint32 type)
    {
        if (type == kString) { skip ((int64_t) u64()); return; }
        if (type == kArray)
        {
            const auto item = u32();
            const auto count = u64();
            if (item == kString)
                for (juce::uint64 i = 0; ok && i < count; ++i) skip ((int64_t) u64());
            else if (const auto size = scalarSize (item); size > 0 && count <= (juce::uint64) (left() / size))
                skip ((int64_t) count * size);
            else
                ok = false;
            return;
        }
        if (const auto size = scalarSize (type); size > 0) skip (size);
        else ok = false;
    }
};

bool startsWithBytes (const juce::File& f, const char* four)
{
    juce::FileInputStream in (f);
    char b[4] = {};
    return in.openedOk() && in.read (b, 4) == 4 && std::memcmp (b, four, 4) == 0;
}

// The family of `families` that downloads a file of that name ("" = none).
juce::String catalogueFamilyFor (const juce::String& fileName, const juce::StringArray& families)
{
    for (const auto& fam : families)
        for (const auto& o : sc::acpp::modelOptions (fam))
            if (o.url.isNotEmpty() && o.name.equalsIgnoreCase (fileName))
                return fam;
    return {};
}

} // namespace

juce::String ggufFamily (const juce::File& f)
{
    if (! f.existsAsFile() || ! startsWithBytes (f, "GGUF")) return {};
    GgufReader r (f);
    r.skip (4);
    const auto version = r.u32();
    if (! r.ok || version < 2 || version > 64) return {};   // version 1 had 32-bit lengths
    r.u64();                                                 // tensor count
    const auto count = r.u64();
    for (juce::uint64 i = 0; r.ok && i < count; ++i)
    {
        const auto key = r.string (256);
        const auto type = r.u32();
        if (! r.ok) break;
        if (key == "audiocpp.model_spec.family" && type == kString)
        {
            // It goes on a command line and into the arguments' text.
            const auto family = r.string (128);
            return family.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") ? family
                                                                                                          : juce::String();
        }
        r.skipValue (type);
    }
    return {};
}

juce::String whyNotWhisperModel (const juce::File& f)
{
    if (! f.existsAsFile() || f.getSize() <= 0)
        return f.getFileName() + " is missing or empty.";
    if (! f.hasFileExtension ("bin") || ! startsWithBytes (f, "lmgg"))   // ggml's magic, 0x67676d6c
        return f.getFileName() + " is not a whisper.cpp model: transcription takes the ggml .bin files "
                                 "whisper.cpp uses (its models/convert scripts make them from other formats).";
    return {};
}

juce::String whyNotAudioCppModel (const juce::File& f)
{
    if (! f.existsAsFile() || f.getSize() <= 0)
        return f.getFileName() + " is missing or empty.";
    if (f.hasFileExtension ("safetensors") || (f.hasFileExtension ("gguf") && startsWithBytes (f, "GGUF")))
        return {};
    return f.getFileName() + " is not an audio.cpp model: it takes .gguf files (and .safetensors for a few families).";
}

juce::String stemFamilyForFile (const juce::String& current, const juce::File& file)
{
    const auto known = catalogueFamilyFor (file.getFileName(), { "sam", "whinehiss", "whinehissclickbump",
                                                                 "whinehissv2", "clicksspeech" });
    if (known.isNotEmpty()) return known;
    if (! file.hasFileExtension ("gguf")) return "stemcustom";   // the other modes list .gguf files
    const auto family = ggufFamily (file);
    if (family == "sam_audio") return "sam";                     // the only one that takes descriptions
    if (current == "stemcustom" || family.isEmpty() || family == sc::acpp::cliFamilyFor (current)) return current;
    return family == "htdemucs_6stems" ? "demucs6" : "stemcustom";
}

juce::String superResFamilyForFile (const juce::String& current, const juce::File& file)
{
    const auto known = catalogueFamilyFor (file.getFileName(), { "flashsr", "audiosr" });
    if (known.isNotEmpty()) return known;
    if (! file.hasFileExtension ("gguf")) return current == "flashsr" ? "flashsr" : "srcustom";
    const auto family = ggufFamily (file);
    if (current == "srcustom") return current;
    if (family == "audiosr" || (family.isEmpty() && current == "audiosr")) return "audiosr";
    return "srcustom";
}

NoiseModelFiles noiseModelFor (const juce::File& picked, const juce::String& selectedKind)
{
    NoiseModelFiles m;
    if (! picked.existsAsFile())
    {
        m.problem = picked.getFileName() + " is missing.";
        return m;
    }
    const juce::File dir = picked.getParentDirectory();
    const juce::StringArray parts { "enc", "erb_dec", "df_dec" };
    const juce::String stem = picked.getFileNameWithoutExtension();

    if (parts.contains (stem))
    {
        juce::StringArray missing;
        for (const auto& p : parts)
            for (const char* ext : { ".xml", ".bin" })
            {
                m.files.push_back (dir.getChildFile (p + ext));
                if (! m.files.back().existsAsFile()) missing.add (p + ext);
            }
        if (! missing.isEmpty())
            m.problem = "A DeepFilterNet model is six files in one folder; missing here: " + missing.joinIntoString (", ") + ".";
        else if (! selectedKind.startsWith ("deepfilternet"))
            m.problem = "This is a DeepFilterNet model. Pick DeepFilterNet2 or DeepFilterNet3 in the Model list first, "
                        "the one yours was made from, then add it again.";
        else
        {
            m.kind = selectedKind;
            m.name = dir.getFileName();
        }
    }
    else if (const juce::File xml = picked.withFileExtension ("xml"), bin = picked.withFileExtension ("bin");
             xml.existsAsFile() && bin.existsAsFile())
    {
        m.files = { xml, bin };
        m.kind = "denseunet";
        m.name = stem;
    }
    else
        m.problem = "An OpenVINO model is an .xml file with its .bin file beside it (same name). "
                    + (xml.existsAsFile() ? bin : xml).getFileName() + " is missing.";

    m.name = juce::File::createLegalFileName (m.name).trim();
    if (m.name.endsWithIgnoreCase (".xml")) m.name = m.name.dropLastCharacters (4);   // see ModelManager::dirFor
    if (m.problem.isEmpty() && (m.name.isEmpty() || m.name.containsOnly (".")))
        m.name = "model";
    return m;
}

bool copyInto (const std::vector<CopyJob>& jobs, const std::function<bool (double)>& progress, juce::String* errOut)
{
    auto fail = [errOut] (const juce::String& msg) { if (errOut != nullptr) *errOut = msg; return false; };
    int64_t total = 0, done = 0;
    for (const auto& j : jobs)
        if (j.from != j.to) total += j.from.getSize();

    // On the heap: macOS worker threads have small stacks.
    constexpr int kBuf = 1 << 20;
    std::unique_ptr<char[]> buf (new char[(size_t) kBuf]);
    for (const auto& j : jobs)
    {
        if (j.from == j.to) continue;
        const juce::File folder = j.to.getParentDirectory();
        if (! folder.isDirectory() && ! folder.createDirectory())
            return fail ("Could not create the folder " + folder.getFullPathName() + ".");
        const int64_t size = j.from.getSize();
        if (const int64_t avail = folder.getBytesFreeOnVolume(); avail > 0 && avail < size)
            return fail ("Not enough disk space for " + j.from.getFileName() + " in " + folder.getFullPathName() + ".");

        const juce::File part = j.to.getSiblingFile (j.to.getFileName() + ".part");
        part.deleteFile();   // FileOutputStream appends
        bool cancelled = false, written = true;
        int64_t copied = 0;
        {
            juce::FileInputStream in (j.from);
            juce::FileOutputStream out (part);
            if (! in.openedOk())  return fail ("Could not read " + j.from.getFullPathName() + ".");
            if (! out.openedOk()) return fail ("Could not write to " + folder.getFullPathName() + ".");
            for (;;)
            {
                const int n = in.read (buf.get(), kBuf);
                if (n <= 0) break;
                if (! out.write (buf.get(), (size_t) n)) { written = false; break; }
                copied += n;
                done += n;
                if (progress && ! progress (total > 0 ? (double) done / (double) total : 1.0)) { cancelled = true; break; }
            }
            out.flush();
            written = written && out.getStatus().wasOk();
        }
        if (cancelled || ! written || copied != size)
        {
            part.deleteFile();
            return cancelled ? false : fail ("Could not copy the whole of " + j.from.getFileName() + " (disk full?).");
        }
        if (! part.moveFileTo (j.to))   // replaces an older one
        {
            part.deleteFile();
            return fail ("Could not put " + j.to.getFileName() + " in place (is it in use?).");
        }
    }
    return true;
}

}} // namespace sc::custom
