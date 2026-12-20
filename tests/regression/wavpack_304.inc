// Issue #304 (Max, PR #306): "Yes add wavpack save with metadata similar to wav".
// A .wv holds the WAV the app would have saved: its 32-bit float samples bit
// for bit, its header and its metadata chunks.
// SC_WAVPACK304_KEEP=<folder> keeps the files, to check them with other tools
// (wvunpack -v, wvunpack -o, ffmpeg).
// Included by tests/UnitTests.cpp after flac_304.inc (uses CHECK, makeTempFile,
// writeWav, flac304::sampleOf / worstError / tagBlock).

namespace wavpack304
{
// Made with the official tools, 5.9.0: 16-bit stereo with a LIST/INFO and a
// JUNK before the samples and a cue after; 24-bit mono, an odd number of bytes,
// a bext after, an APEv2 tag; a hybrid pair (lossy + correction); from an AIFF;
// by ffmpeg, without any WAV header. Each is under 1.1 KB.
struct Official
{
    const char* name;
    int channels, frames;
    uint64_t hash;   // FNV-1a of the samples as left-justified 32-bit integers, from the WAV
    const char* base64;
};
const Official kOfficial[] = {
    { "i16", 2, 160, 0x74f0ea2c53bd10ebull,
        "d3Zwa3YCAAAQBAAAoAAAAAAAAACgAAAAMRi8FOjL4DpoAndhdgAhNFJJRkYEAwAAV0FWRUxJU1QmAAAASU5GT0lBUlQJAAAAU29tZWJvZHkAAElOQU0IAAAAQSB0aXRsZQBKVU5LBQAA"
        "ADEyMzQ1AGZtdCAQAAAAAQACAESsAAAQsQIABAAQAGRhdGGAAgAAQgNXV0dWSAADBX17EBFJRvn2OUQEBE366AaQ9Qf1BQZBDo0NywxKDeAM6AxlAgAAAAAqAIrYAAAJygm/v2KOtdv6"
        "nxwp1LcaYkRrBLMR208w0tcHi7j0fm1UGm4qDIKuUmKD7YPEP6Yg6HPxdFJbTXooOcUaTPUA2iiIoxw9xRD9ZAe0mjMgGtMw2R9Mk6ZY7TpfkRU+oztD+zw6s3NQ+t0meL+y0ZxuqODl"
        "2+GGUYd+4XDPwep+uxVHnwjayc4+ZFFA1+tUVAz7PCI4hbabDoAPNVWtGBj+fx4Y3BaNxaOrtU+aZkpteOSK3N6USGQuz5FjZEYUOFj7rn4XpDouFXrwfG00rKY6VJokM2bcx1eq5fgK"
        "+YJmeSi6KYXNKyvOKHVaqT5F2URAbJfYCO1Guzz+Mx15wUgV8U16ROKDWg6KWZoIKo1MVpIucBjRe3OABBU9aZbx7thgVU6L+X4CQdjXeHPMxS7Gy1xjjWAx2wGKoSp13e1+fKAXfvIZ"
        "gEVIo3nUV8sqIPrNA0PDL3M78CrZcTTkYeZtDDx9SP2EI9q6lA0oC/xBIkj4TMClyyRGl9xg1pWJOrO5H/ghzLUXUj2vT3aoOqyM5LJzg1bgeE1Oy62J3sDNpwt6P1vrYDMQd4iBkiuA"
        "s/8vAowKOzJ3dnBrRAAAABAEAACgAAAAAAAAAAAAAAAAAAAQAAAAACISY3VlIBwAAAABAAAAAQAAACgAAABkYXRhAAAAAAAAAAAoAAAALwKq9oH9" },
    { "i24", 1, 161, 0x7a46498fa3eb969aull,
        "d3Zwa/QBAAAQBAAAoQAAAAAAAAChAAAABhhcFYR+udpoAndhdgAhFlJJRkYmAgAAV0FWRWZtdCAQAAAAAQABAIC7AACAMgIAAwAYAGRhdGHjAQAAQgNXV0dWSABDA3sGP/kxAAQCJO87"
        "7gUD9xVqFFIUZQIAAAAAKgCKvAAAYXJSmhyt3u6a3pUEMUG7tNTI3mAcFkhDB185J1i97/o6LwtYfQ4yCQpFnPVUspFWTjGr6wWTdWKXtpVw8Hz8mHY07KrslIJ38BklBoqP2Zphwhu6"
        "8Jb62YMnvtO4fKa1y2gwLmXbm9GhfHBVS3UqAn6ehlJ6+M+zm7Xrz40p8XQHnExqEhMe9poLHS7A3DoSr7fkPw6dFUXv9dsr5UpS9ee38fF/aUumi6PiUwBMSCtaNwggd8O0WjwQLfHD"
        "Fbzb54kq49aiODjARHKQ2sx81uTJNv51RnqIHZdYWA00S5+eQNprAUO6n+HFEFliXEWr1N7wcPDXZIO1t3DR3KeAEPZPkAQasq8mORgUn7yMkDUTF5f1jWn8xTnnB6ACES3OFJuzEeYY"
        "IbN9SFzi0DM/99nF9hyuQGsvBmeEEM8okkgUpcdcLYeJcvAFLS3L7giyP+AvII+UhWHCrKtPp1dvG4mhSEImWXWE12LK4og3HTinZBSOEF+f8S8CS+kUdHd2cGs+AAAAEAQAAKEAAAAA"
        "AAAAAAAAAAAAABAAAAAAIg9iZXh0FQAAAHh4eHh4eHh4eHh4eHh4eHh4eHh4eAAvAga8lypBUEVUQUdFWNAHAABLAAAAAgAAAAAAAKAAAAAAAAAAAAYAAAAAAAAAVGl0bGUAQSBzb25n"
        "CAAAAAAAAABBcnRpc3QAU29tZWJvZHlBUEVUQUdFWNAHAABLAAAAAgAAAAAAAIAAAAAAAAAAAA==" },
    { "hyb", 2, 600, 0x7495a6ba331f0426ull,
        "d3Zwa/QCAAAQBAAAWAIAAAAAAABYAgAAWR48NbW1EYtoAndhdgAhFlJJRkaECQAAV0FWRWZtdCAQAAAAAQACAIC7AAAA7gIABAAQAGRhdGFgCQAAQgNXV0dWSAADBXx7EAlDSff1QjgE"
        "BPX3wfll9rb1BQblDTMN+gwxDT0MSQwGBDEUDhTIAQABZQJACgAAKgCKMQEAGf3FX4ZlERN5xo85I8z2yArDXwsmoGWKq6esOQUfeiBfVz2q1/h1ThKwoJ7jblpEnnWa9gg+zboZcqIB"
        "nRA+DUoe+vjngQ/PcZQtG0jTY+e+WfqjExNH+i+0ujfNYB9AYX0LMyIoQ9gGHcPCLqLPh+p4Kzsg99oUQJhGH4MXnHma8SlatdY4YAeyVHHXMjRiBuW5PgA1Dh5eGhc0rzGHTSS8KPqz"
        "iScMheXwhrQuZgYnzPuEhxuNqFjzlONvLZ6cRhsYyXVG7lm3mSkcqkn/LWj+8b5yofdBHdbPu8O7WHJBFD/THIH8C01ko8NKXO1WxefwAm+12JI+b2RBN4sQcQlwbujFiV4xZuJrxbJ4"
        "5oehDAvBnRZjQMAsqrByF6qE7q9B5JNgGv0nSExohNTwzIwS6fcHnyVzIpid/z/ZWv9bo423LH4vseFtzvSMZubD4VtSNgOynvJPGFbXxf8edeD0kWQCDJoIoOPH1DXQr0DeDWmgGllk"
        "SNr5QZQ1qMlf5qkMkyNIJm1vAJ4T9hPKR+KjI8UDXAsaD+4J0eohAreCVbAUBzqd3Lb45CXZPcDrH/rmBhDPR9yN1GQcGF4ToA4WAj+hUxjVs8+8kOn96Yc/whMjtwvOK7MZSJwlMK9x"
        "ycDFpY0HWSOBx0BmY1LayDGQAhJQRumVmBsHsI3N5CFs0i4QvhdzrQrfmh+oksk2dzEuF8CMyjjSwHxj/n+o/+0moa3tSHMkrkRY1ePYaMPIqlqegUeaY+SwsUx8v0D2/7TMQn3mJ9sT"
        "i9sp+OdCN6Ozd5uTx6qVNranhh6oHHjmoS8Byuw=" },
    { "aif", 2, 160, 0x74f0ea2c53bd10ebull,
        "d3Zwa0YCAAAQBAAAoAAAAAAAAACgAAAAMRi8FOjL4DpoAmFpZgAjG0ZPUk0AAAK8QUlGRkNPTU0AAAASAAIAAACgABBADqxEAAAAAAAAU1NORAAAAogAAAAAAAAAAEIDV1dHVkgAAwV9"
        "exARSUb59jlEBARN+ugGkPUH9QUGQQ6NDcsMSg3gDOgMZQIAAAAAKgEFAYrYAAAJygm/v2KOtdv6nxwp1LcaYkRrBLMR208w0tcHi7j0fm1UGm4qDIKuUmKD7YPEP6Yg6HPxdFJbTXoo"
        "OcUaTPUA2iiIoxw9xRD9ZAe0mjMgGtMw2R9Mk6ZY7TpfkRU+oztD+zw6s3NQ+t0meL+y0ZxuqODl2+GGUYd+4XDPwep+uxVHnwjayc4+ZFFA1+tUVAz7PCI4hbabDoAPNVWtGBj+fx4Y"
        "3BaNxaOrtU+aZkpteOSK3N6USGQuz5FjZEYUOFj7rn4XpDouFXrwfG00rKY6VJokM2bcx1eq5fgK+YJmeSi6KYXNKyvOKHVaqT5F2URAbJfYCO1Guzz+Mx15wUgV8U16ROKDWg6KWZoI"
        "Ko1MVpIucBjRe3OABBU9aZbx7thgVU6L+X4CQdjXeHPMxS7Gy1xjjWAx2wGKoSp13e1+fKAXfvIZgEVIo3nUV8sqIPrNA0PDL3M78CrZcTTkYeZtDDx9SP2EI9q6lA0oC/xBIkj4TMCl"
        "yyRGl9xg1pWJOrO5H/ghzLUXUj2vT3aoOqyM5LJzg1bgeE1Oy62J3sDNpwt6P1vrYDMQd4iBkiuAs/8vAhvM9YR3dnBrLgAAABAEAACgAAAAAAAAAAAAAAAAAAAQAAAAACQHTkFNRQAA"
        "AAV0aXRsZQAvAjzDwPM=" },
    { "ff", 2, 160, 0x74f0ea2c53bd10ebull,
        "d3Zwa3ACAAAQBAAAoAAAAAAAAACgAAAAMRi8BOjL4DoCAVdWAwImJSQkBARN+ugGkPUH9QUGGg8gEGQQpw8sEY4PihkBAGJZBWa9FxE4uaNRt0EGNyrCQHkm/wdniP/WSMIahekLGzK1"
        "sLcTd55rKmKgL568rSu7bziV8rYUbV89OuXg8eeX9FXkmB++Pobp7tydMn1AsOp+HfHu6OPo9L0EjOjDkxU5ejjKpzmw7djm8luayKQlpSBSECp19W4JqlOV1ka+0pW6SpMiLA3cvhdS"
        "KN8DGlrvVQlh85hnnHsgg889bWFcfktGtp4r5tJvIkroOYyLeSOxSZ7T3I6njqXwoAwWTL+BxxeXm7l1h1tu2Om9E2hOdSrtMa/vmOMxkTK9QqPfh0AM/DgJ/x2/qO9nLz1qBZHx23ME"
        "6KQzErxwJpb6DfT/W60QlZpxZoYS8gKZBaabkvPLgrlgZ/HsR0HHL/1k8GpAGv9Q1v7fV1Z+BTfuSm7Jb453tYv/5l60y8pXgfJ6J/bOj2Q7+qJ6UX/2Jak7Tv356nxSx7qr+xmac06O"
        "E/BN/p856xqyp+p3dLb1Xi/jn+CweConxCi4Rf8B3L02MR0+kq2lWRDrw8nktXUI8E1GjlddmPgTG1z+TyDpGAazvijO91THhLYRl/e7k5lvj08UsdzppUTGLC4JOK35N3UDJql3INkV"
        "BDrKEWa6i8wBfJIzSAgGkBSj1sAgukrCtaVjZLOe0JnNmaBtIhQymsF7WxCATgKJOaQ2wDCi2Ia/Zi2mxPjEyPRjDSMjDiwg+EH3SeLwTAkLx0tIeQNe4bAZAEbCK5yZmHCAAOurI66H"
        "iQBBUEVUQUdFWNAHAABnAAAAAwAAAAAAAKAAAAAAAAAAAAgAAAAAAAAAYXJ0aXN0AFNvbWVib2R5BgAAAAAAAAB0aXRsZQBBIHNvbmcMAAAAAAAAAGVuY29kZXIATGF2ZjYzLjEuMTAy"
        "QVBFVEFHRVjQBwAAZwAAAAMAAAAAAACAAAAAAAAAAAA=" },
};
const char* const kHybridCorrection =
        "d3ZwayAEAAAQBAAAWAIAAAAAAABYAgAAWR48NUlStQUHBgAAauUAAGrlmgiaCIv5AQCRGlTXO+HfVrs5iOQEJ/tGM9OzncTO/EIWTc6fLJv2ut8CsMhCiQ+dABday+/kCtg9ZyUXF5tq"
        "X1d1shdWo60auctZdc8W7eNEipWxwWSXUfzm6J4MaHm89qk5jqCxysYS8c0jIjG5qc7DQwuc74+1Gt73IWJEV846I9bZn9zVKDPaq9ND/fCvr4mnskvytFwX3RksSq2TJMKbYyf/zJ+v"
        "jcAIjTVG9mHl/cLk3+zPOY71vfe79hWvcq3O+mx3Z61NcfHyJDML3Kl9uOO+mjHuyomft36vz5MZdSF0SbcUfgFADjI89fol/JIOGKiSprrdwHL/V37JIhV+QVwnuiKwIRuS2OaAlnOW"
        "dfNqyWDxKnqasBz7uRvEeLSRyCf6TNdFSq+wRXRVwTNwKd/zV+chlLPTspvlw/BVzNNlg/4LF/AVNfUex0obd89QweyIj8CriDylSqTJwT91Avfr86E+BxYOeB1ewhXkxeYDPbLLT9Yj"
        "cPUxlvhEIp13cd30LLi2KIr0lY29KI53ft1lUelfBfvd+IOGlttb/RmQmBnwbOzU3U6LtPxm93F95+EcmjPhQ6WfLnnrULRctKb8KF5ekoMcbXuCW1N2//Ywjkf6FLV49wx40e0t8nS0"
        "/YYhZj9Fzb5MyCYjzwqjfxwXiP0oksfc58X2qK9wG4HL/3grbSFXJsBN4ndXNmnWcZJpeDp/uBxSMttTlBvqJg1heBJcJKZTiq1Bj8wcFJILmgHrf0u6K5RyvY8JjihyhZcMCUpo+z0j"
        "ZleN1vnWK4m671H9hdwPyVfQpmbLyA2Mi71XFvD5Go0UupTl3/Sly0ivMzhjnihKEsGvzj9zxx8IziWJbG3FMGm+2rl1i4ffW2kkZcZ2+Ml+Ugan1JkGW7UD0UFh+/kut1tIdKIc6/EB"
        "LH/9RJcimWiYxGpgzmzfDAvMFi1+rW+rDr1ror/J7XcCJpk1VzDlw63H4T6aaJ72cfM1VKRkxhO73fcu6O4CqO45VUQ3dIx5Q++QXufwRyUrYrfrLSmaJeNYWt5ahy8pek67S3h5dnV1"
        "mDmcUcqNA3K3bI3N55e6W//R/eWn6/dSxt6xl/IZMC3dGJsuAlGsJ/qwJ3i6rlsNYPNHTC7kKOnY88CtRVc+Q95Ph6cdP51lLdBSZ/hHsarsV4PYaoXn2w6CSoD+bPXmb22W7XzdL1yx"
        "H0tXo3QykMpjZIHk3j2Iw14K7kpMSUm7Pg+2Jbkq6WUQv1eFViT5rx8P3bZT1/n76DfanJrXI0pF31bbzm9HzQhvd/wCmyRvaaX2wtd5/8df5xeJUWrkdPjO8zf7ozXfvjhJAUyk9j01"
        "rKV6H6fev24N7y8B2l8=";

inline void fromBase64 (const juce::File& f, const char* text)
{
    f.deleteFile();
    juce::FileOutputStream out (f);
    juce::Base64::convertFromBase64 (out, text);
}

inline std::string bytesOf (const juce::File& f)
{
    juce::MemoryBlock b;
    f.loadFileAsData (b);
    return { static_cast<const char*> (b.getData()), b.getSize() };
}

/** The samples as their 32 bits (integers left-justified, floats as they
    are), interleaved, read in uneven parts; "" when the file does not open. */
inline std::string samplesOf (const juce::File& f)
{
    juce::AudioFormatManager fm;
    sc::registerAudioFormats (fm);
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return {};
    const int chans = (int) r->numChannels, len = (int) r->lengthInSamples;
    std::vector<std::vector<int>> rows ((size_t) chans, std::vector<int> ((size_t) len));
    for (int at = 0, n = 7; at < len; at += n, n = n * 3 + 1)
    {
        n = std::min (n, len - at);
        std::vector<int*> dest;
        for (auto& row : rows) dest.push_back (row.data() + at);
        if (! r->read (dest.data(), chans, at, n, false)) return {};
    }
    std::string s;
    s.reserve ((size_t) len * (size_t) chans * 4);
    for (int i = 0; i < len; ++i)
        for (const auto& row : rows) sc::riff::put (s, (uint32_t) row[(size_t) i], 4);
    return s;
}

inline uint64_t hashOf (const std::string& s)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (const char c : s) h = (h ^ (uint8_t) c) * 0x100000001b3ull;
    return h;
}

/** The size the header gives for the WAV, and the size it really has. */
inline bool wrapperFits (const juce::File& f, size_t dataBytes)
{
    std::string head, tail;
    if (! sc::wavpack::readWrapper (f, head, tail) || head.size() < 44) return false;
    return head.compare (0, 4, "RIFF") == 0 && sc::riff::getU32 (head, 4) + 8 == head.size() + dataBytes + tail.size()
           && head.compare (head.size() - 8, 4, "data") == 0 && sc::riff::getU32 (head, head.size() - 4) == dataBytes;
}

inline void keep (const juce::File& f, const juce::String& as = {})
{
    const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_WAVPACK304_KEEP", {});
    if (dir.isEmpty()) return;
    juce::File (dir).createDirectory();
    f.copyFileTo (juce::File (dir).getChildFile (as.isNotEmpty() ? as : f.getFileName().fromFirstOccurrenceOf ("wavpack304", true, false)));
}

/** An APEv2 tag of one text item. */
inline std::string apeTag (const std::string& key, const std::string& value)
{
    std::string item, tag;
    sc::riff::put (item, value.size(), 4);
    sc::riff::put (item, 0, 4);
    item += key + std::string (1, '\0') + value;
    for (const uint32_t flags : { 0xa0000000u, 0x80000000u })   // the header, then the footer
    {
        std::string f = "APETAGEX";
        for (const uint32_t v : { 2000u, (uint32_t) item.size() + 32u, 1u, flags, 0u, 0u }) sc::riff::put (f, v, 4);
        tag += flags == 0xa0000000u ? f + item : f;
    }
    return tag;
}

inline RiffPatchEntry entry (const char* id, std::string payload, bool present = true, const char* listType = nullptr)
{
    RiffPatchEntry e;
    std::memcpy (e.fourcc, id, 4);
    if (listType != nullptr) std::memcpy (e.listType, listType, 4);
    e.payload = std::move (payload);
    e.present = present;
    return e;
}
} // namespace wavpack304

// The samples: the bits of the float WAV, whatever they are.
static void testWavpackSamples304()
{
    using namespace wavpack304;
    progress ("regression #304: the samples of a WavPack file");
    // Above 0 dBFS, and the values a float can hold that a signal never should.
    const float odd[] = { 1.0f, -1.0f, -0.0f, 1e-42f, -3e-39f, 3.4e38f, std::numeric_limits<float>::infinity(),
                          -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), 1e-20f };
    auto valueAt = [&odd] (int ch, int64_t n, double) -> float
    {
        return n >= 1000 && n < 1010 ? odd[(size_t) ((n + ch) % 10)] : flac304::sampleOf (ch % 2, n + 37 * ch);
    };
    for (const int chans : { 1, 2, 3, 9 })
    {
        const juce::String name = "wavpack304_" + juce::String (chans) + "ch";
        const juce::File wav = makeTempFile (name + ".wav"), wv = makeTempFile (name + ".wv");
        const int64_t len = chans == 2 ? 300001 : 20001;   // more than one part of the save
        writeWav (wav, chans, 48000.0, len, valueAt);
        AudioEngine e, back;
        CHECK (e.loadFile (wav) && e.saveFileAs (wv) && e.getFile() == wv, "#304: " + name + " saved as WavPack");
        CHECK (samplesOf (wav).size() == (size_t) len * (size_t) chans * 4 && samplesOf (wv) == samplesOf (wav),
               "#304: " + name + ": every bit comes back, NaN and infinity included");
        CHECK (back.loadFile (wv) && back.numChannels() == chans && back.numSamples() == len && back.sampleRate() == 48000.0,
               "#304: " + name + " reopened");
        keep (wav);
        keep (wv);
        if (chans == 2)
        {
            // streamed instead of in memory, read from the middle, backwards and past the end
            AudioEngine streamed;
            streamed.setMaxInMemorySampleChannels (1000);
            CHECK (streamed.loadFile (wv) && ! streamed.fullyInMemory(), "#304: a WavPack file streamed");
            std::vector<float> some (5000);
            bool same = true;
            for (const int64_t at : { (int64_t) 200000, (int64_t) 201000, (int64_t) 200500, (int64_t) 1234, (int64_t) 295001 })
            {
                same = same && streamed.readSamples (1, at, 5000, some.data());
                for (int i = 0; i < 5000; ++i) same = same && some[(size_t) i] == valueAt (1, at + i, 0.0);
            }
            CHECK (same, "#304: ... the same samples from anywhere");
            const juce::File again = makeTempFile ("wavpack304_again.wv");
            CHECK (streamed.saveFileAs (again) && bytesOf (again) == bytesOf (wv), "#304: saved again while streamed: the same file");
            CHECK (streamed.saveFile (again) && bytesOf (again) == bytesOf (wv), "#304: saved over itself while streamed");
            sc::MergeSource m;
            CHECK (sc::readMergeSource (wv, 0.0, m) && m.data.size() == 2 && m.data[0][50] == valueAt (0, 50, 0.0), "#304: a WavPack file merged");
            again.deleteFile();
        }
        wav.deleteFile();
        wv.deleteFile();
    }

    {
        // A 16-bit recording opened in the app is stored as floats, yet packed as 16 bits are.
        const juce::File wav = makeTempFile ("wavpack304_16bit.wav"), wv = makeTempFile ("wavpack304_16bit.wv");
        writeWav (wav, 2, 48000.0, 96000, [] (int ch, int64_t n, double)
                  { return (float) std::lround (9000.0 * std::sin ((double) n * (0.02 + 0.01 * ch)) + (double) ((n * 7919) % 41)) / 32768.0f; });
        AudioEngine e;
        CHECK (e.loadFile (wav) && e.saveFileAs (wv) && samplesOf (wv) == samplesOf (wav) && wv.getSize() * 3 < wav.getSize(),
               "#304: a 16-bit signal takes under a third of the WAV: " + juce::String (wv.getSize()) + " / " + juce::String (wav.getSize()));
        wav.deleteFile();
        wv.deleteFile();
    }

    // What it cannot hold is refused with the reason, the target left alone.
    CHECK (sc::wavpack::limitNote (64, 44100.5, 1).isEmpty() && sc::wavpack::limitNote (5000, 48000.0, 1).contains ("channels")
               && sc::wavpack::limitNote (1, 0.2, 1).contains ("sample rate") && sc::wavpack::limitNote (1, 48000.0, 0).contains ("empty"),
           "#304: WavPack's limits");
    const juce::File none = makeTempFile ("wavpack304_empty.wv"), store = makeTempFile ("wavpack304.recent");
    store.deleteFile();
    none.replaceWithText ("untouched");
    {
        Application app (store);
        CHECK (app.newFile (1, 48000.0) && app.audioEngine().numSamples() == 0, "#304: a new document, empty");
        std::string why;
        CHECK (! app.saveDocument (*app.doc(), none, true, &why) && juce::String (why).contains ("empty") && none.loadFileAsString() == "untouched",
               "#304: no WavPack file without samples, the message says so: " + juce::String (why));
    }
    none.deleteFile();
    store.deleteFile();
}

// The metadata: what the WAV has, read, switched and patched the same way.
static void testWavpackMetadata304()
{
    using namespace wavpack304;
    progress ("regression #304: the metadata inside a WavPack file");
    const juce::File wav = makeTempFile ("wavpack304_meta.wav"), wv = makeTempFile ("wavpack304_meta.wv"), twin = makeTempFile ("wavpack304_twin.wav");
    const juce::File sidecar = sc::fileMetaSidecarPath (wv), store = makeTempFile ("wavpack304m.recent");
    store.deleteFile();
    writeWav (wav, 2, 48000.0, 48000, [] (int ch, int64_t n, double) { return flac304::sampleOf (ch, n); });
    sidecar.replaceWithText ("{\"version\":1,\"markers\":[{\"id\":1,\"name\":\"stale\",\"start\":0.1}]}");   // must not win
    const std::string samples = samplesOf (wav);
    {
        Application app (store);
        CHECK (app.openFile (wav), "#304: open the WAV");
        FileDoc& d = *app.doc();
        Marker m;
        m.id = 1; m.name = juce::String::fromUTF8 ("R\xc3\xa9gion"); m.comment = "a note"; m.start = 0.25; m.end = 0.5;
        d.markers.restore ({ m });
        d.setTranscription ({ { 0.1, 0.4, "hello" } });
        d.riffInfo["IART"] = "Somebody";
        d.riffInfo["DISP"] = "Shown title";
        d.scale.unit = ScaleCalibration::Unit::Pascal;
        d.scale.fullScaleValue = 20.0;
        std::string err;
        CHECK (app.saveDocument (d, twin, true, &err) && app.saveDocument (d, wv, true, &err), "#304: Save As WavPack: " + juce::String (err));
        CHECK (d.metaMode == sc::MetaMode::Embedded && ! sidecar.existsAsFile(), "#304: the metadata is in the .wv, the old sidecar is gone");

        // The file is the WAV, packed: `wvunpack` writes these bytes.
        std::string head, tail;
        CHECK (sc::wavpack::readWrapper (wv, head, tail) && tail.size() > 100 && head + samples + tail == bytesOf (twin),
               "#304: its header, samples and chunks are the WAV's, byte for byte");
        keep (twin);
        keep (wv);

        // Past 4 GB the WAV it stands for is an RF64, as the app's own.
        d.engine.setForceRf64ForSave (true);
        const juce::File rf = makeTempFile ("wavpack304_rf64.wv"), rfTwin = makeTempFile ("wavpack304_rf64.wav");
        CHECK (d.engine.saveFile (rfTwin) && d.engine.saveFile (rf) && sc::wavpack::readWrapper (rf, head, tail) && head.compare (0, 4, "RF64") == 0
                   && head + samples + tail == bytesOf (rfTwin) && sc::readFileMarkers (rf).size() == 1,
               "#304: ... an RF64's too");
        d.engine.setForceRf64ForSave (false);
        rf.deleteFile();
        rfTwin.deleteFile();
    }
    CHECK (sc::wavHasMetadataChunks (wv) && sc::readFileMarkers (wv).size() == 1 && sc::readFileTranscription (wv).segments.size() == 1,
           "#304: the file's markers and transcription are found without opening it");
    {
        Application app (store);
        CHECK (app.openFile (wv), "#304: reopen the .wv");
        FileDoc& d = *app.doc();
        const auto& ms = d.markers.markers();
        CHECK (d.metaMode == sc::MetaMode::Embedded && ms.size() == 1 && ms[0].name == juce::String::fromUTF8 ("R\xc3\xa9gion")
                   && ms[0].comment == "a note" && std::abs (ms[0].start - 0.25) < 1e-9 && std::abs (ms[0].end - 0.5) < 1e-9,
               "#304: the marker came back");
        CHECK (d.sctt.segments.size() == 1 && d.sctt.segments[0].text == "hello" && d.riffInfo["IART"] == "Somebody"
                   && d.riffInfo["DISP"] == "Shown title" && d.scale.unit == ScaleCalibration::Unit::Pascal
                   && std::abs (d.scale.fullScaleValue - 20.0) < 1e-9,
               "#304: so did the transcription, File Info and the calibration");
        {
            FileInfoPanel panel (app);
            CHECK (panel.isEditable() && panel.noteText().contains ("inside the WavPack file"), "#304: File Info edits a .wv: " + panel.noteText());
        }
        {
            MainWindow win (app, "wavpack304");
            const auto menu = win.getMenuForIndex (win.getMenuBarNames().indexOf ("File"), "File");
            juce::String label;
            bool usable = false;
            for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                if (it.getItem().itemID == MainWindow::MetaEmbedded)
                {
                    label = it.getItem().text;
                    usable = it.getItem().isEnabled && it.getItem().isTicked;
                }
            CHECK (label == "Embedded into WavPack" && usable, "#304: File > Metadata: " + label);
            const auto types = juce::StringArray::fromTokens (MainWindow::openAudioWildcard(), ";", "");
            CHECK (win.isInterestedInFileDrag ({ "/x/a.WV" }) && std::count (types.begin(), types.end(), "*.wv") == 1, "#304: a .wv can be dropped and opened");
        }

        // Save Metadata: the samples are not touched.
        d.markers.restore ({});
        d.riffInfo["IART"] = "Somebody else";
        d.metaDirty = true;
        std::string err;
        CHECK (app.saveActiveDocMeta (&err) && ! sidecar.existsAsFile(), "#304: Save Metadata: " + juce::String (err));
        CHECK (samplesOf (wv) == samples && wrapperFits (wv, samples.size()), "#304: ... the samples are the same, the WAV's sizes right");
        CHECK (sc::readFileMarkers (wv).empty() && sc::riffinfo::readFromWav (wv)["IART"] == "Somebody else", "#304: ... the new metadata");
        keep (wv, "wavpack304_meta_saved.wv");

        // File > Metadata: outside, and back inside.
        CHECK (app.setActiveDocMetaMode (sc::MetaMode::External) && sidecar.existsAsFile() && ! sc::wavHasMetadataChunks (wv)
                   && sc::riffinfo::readFromWav (wv)["IART"] == "Somebody else",
               "#304: External Json file: out of the .wv (File Info stays)");
        CHECK (app.setActiveDocMetaMode (sc::MetaMode::Embedded) && ! sidecar.existsAsFile() && sc::wavHasMetadataChunks (wv)
                   && samplesOf (wv) == samples && wrapperFits (wv, samples.size()),
               "#304: and back inside");
    }
    std::string err;
    CHECK (sc::migrateFileMetadata (wv, sc::MetaSaveTarget::External, &err) && sidecar.existsAsFile() && ! sc::wavHasMetadataChunks (wv)
               && sc::migrateFileMetadata (wv, sc::MetaSaveTarget::Embedded, &err) && ! sidecar.existsAsFile(),
           "#304: the command line's --meta-mode too: " + juce::String (err));
    CHECK (sc::canEmbedMetadata (juce::File ("/x/a.WV")) && ! sc::canEmbedMetadata (juce::File ("/x/a.wvc")) && sc::session::canWriteBack (wv),
           "#304: a .wv holds its metadata, and is written back in a session");
    for (const auto& f : { wav, wv, twin, sidecar, store }) f.deleteFile();
}

// Files other programs made: read, and their metadata changed in place.
static void testWavpackOfficialFiles304()
{
    using namespace wavpack304;
    progress ("regression #304: WavPack files of other programs");
    std::string err;
    for (const auto& o : kOfficial)
    {
        const juce::String name (o.name);
        const juce::File wv = makeTempFile ("wavpack304_" + name + ".wv"), wvc = wv.withFileExtension ("wvc");
        fromBase64 (wv, o.base64);
        if (name == "hyb")
        {
            wvc.deleteFile();
            const auto lossy = samplesOf (wv);
            CHECK (lossy.size() == (size_t) (o.channels * o.frames * 4) && hashOf (lossy) != o.hash, "#304: a hybrid file alone is read, lossy");
            fromBase64 (wvc, kOfficial[0].base64);
            CHECK (samplesOf (wv) == lossy, "#304: ... beside a .wvc that is not its own too");
            fromBase64 (wvc, kHybridCorrection);
        }
        const auto samples = samplesOf (wv);
        const size_t dataBytes = samples.size() / 4 * (name == "i24" ? 3 : 2);
        CHECK (samples.size() == (size_t) (o.channels * o.frames * 4) && hashOf (samples) == o.hash, "#304: " + name + ": the samples");
        if (name == "i16")
            CHECK (sc::riffinfo::readFromWav (wv)["IART"] == "Somebody" && sc::riffinfo::readFromWav (wv)["INAM"] == "A title"
                       && sc::readFileMarkers (wv).size() == 1,
                   "#304: the text and the cue of the WAV it was made from");

        const std::string tag = sc::wavpack::readTag (wv);
        CHECK (juce::String (tag).startsWith ("APETAGEX") == (name == "i24" || name == "ff"), "#304: " + name + ": its tag");
        sc::riffinfo::Values info;
        info["IART"] = "Another";
        CHECK (patchRiffChunks (wv, { entry ("LIST", sc::riffinfo::buildInfoListPayload (info), true, "INFO"), entry ("SCMD", "{\"a\":1}") }, &err),
               "#304: " + name + ": metadata written: " + juce::String (err));
        std::string got, gone;
        CHECK (readRiffChunkPayload (wv, "SCMD", got) && got == "{\"a\":1}" && sc::riffinfo::readFromWav (wv)["IART"] == "Another"
                   && sc::riffinfo::readFromWav (wv).count ("INAM") == 0,
               "#304: " + name + ": ... and read back, the old text gone");
        CHECK (samplesOf (wv) == samples && sc::wavpack::readTag (wv) == tag, "#304: " + name + ": the samples and the tag are the same");
        if (name == "i16")
            CHECK (readRiffChunkPayload (wv, "JUNK", got) && got == "12345" && readRiffChunkPayload (wv, "cue ", got, false, true) && got.size() == 28,
                   "#304: the other chunks stay, before and after the samples");
        if (name == "i24")
            CHECK (readRiffChunkPayload (wv, "bext", got) && got == std::string (21, 'x'), "#304: ... after the pad byte of an odd length");
        if (name != "aif")
            CHECK (wrapperFits (wv, dataBytes), "#304: " + name + ": the WAV's sizes follow");
        keep (wv);
        if (name == "hyb") keep (wvc);
        CHECK (patchRiffChunks (wv, { entry ("LIST", {}, false, "INFO"), entry ("SCMD", {}, false) }, &err) && ! readRiffChunkPayload (wv, "SCMD", gone)
                   && sc::riffinfo::readFromWav (wv).empty() && samplesOf (wv) == samples,
               "#304: " + name + ": removed again: " + juce::String (err));

        // Opened and saved: 32-bit float from then on, the tag kept.
        AudioEngine e;
        CHECK (e.loadFile (wv) && e.numChannels() == o.channels && e.numSamples() == o.frames && e.saveFile (wv), "#304: " + name + ": saved by the app");
        CHECK (sc::wavpack::readTag (wv) == tag && wrapperFits (wv, samples.size()), "#304: " + name + ": ... with its tag");
        AudioEngine back;
        bool same = back.loadFile (wv) && back.numSamples() == o.frames;
        std::vector<float> a ((size_t) o.frames), b ((size_t) o.frames);
        for (int ch = 0; ch < o.channels; ++ch)
            same = same && e.readSamples (ch, 0, o.frames, a.data()) && back.readSamples (ch, 0, o.frames, b.data()) && a == b;
        CHECK (same, "#304: " + name + ": ... the same signal (an old .wvc does not disturb it)");
        wv.deleteFile();
        wvc.deleteFile();
    }
}

// Large chunks, tags, broken files; the Media panel's scan.
static void testWavpackBlocks304()
{
    using namespace wavpack304;
    progress ("regression #304: a WavPack file's blocks");
    const juce::File wav = makeTempFile ("wavpack304_b.wav"), wv = makeTempFile ("wavpack304_b.wv"), out = makeTempFile ("wavpack304_c.wv");
    writeWav (wav, 1, 48000.0, 96000, [] (int, int64_t n, double) { return 0.5f * std::sin ((float) n * 0.05f); });
    AudioEngine e;
    CHECK (e.loadFile (wav) && e.saveFileAs (wv), "#304: wavpack blocks: save");
    const auto samples = samplesOf (wv);
    const auto plain = bytesOf (wv);

    // An APEv2 tag and an ID3v1 one behind it follow a Save and a Save As.
    const std::string tag = apeTag ("Title", "A song") + "TAG" + std::string (125, ' ');
    const std::string tagged = plain + tag;
    wv.replaceWithData (tagged.data(), tagged.size());
    CHECK (sc::wavpack::readTag (wv) == tag, "#304: wavpack blocks: the tag");
    AudioEngine t;
    CHECK (t.loadFile (wv) && t.saveFileAs (out) && sc::wavpack::readTag (out) == tag && t.saveFile (out) && bytesOf (out) == tagged,
           "#304: wavpack blocks: kept once by Save As and Save");

    // Chunks larger than a block (1 MB), an odd one, and their removal.
    std::string big ((size_t) 35 * 1000 * 1000 + 1, '\0');
    for (size_t i = 0; i < big.size(); ++i) big[i] = (char) ('a' + (i * 31 + i / 977) % 26);
    const std::string odd ("abc\0\0", 5);
    std::string err, got;
    CHECK (patchRiffChunks (out, { entry ("SCMD", big), entry ("bkdk", odd) }, &err), "#304: a 35 MB chunk in a .wv: " + juce::String (err));
    CHECK (readRiffChunkPayload (out, "SCMD", got) && got == big && readRiffChunkPayload (out, "bkdk", got, false, true) && got == odd
               && samplesOf (out) == samples && sc::wavpack::readTag (out) == tag && wrapperFits (out, samples.size()),
           "#304: ... reads back the same, with its neighbour and the tag");
    keep (out, "wavpack304_big.wv");
    CHECK (patchRiffChunks (out, { entry ("SCMD", {}, false), entry ("bkdk", {}, false) }, &err) && ! readRiffChunkPayload (out, "SCMD", got)
               && out.getSize() < (int64_t) tagged.size() + 200 && samplesOf (out) == samples && wrapperFits (out, samples.size()),
           "#304: ... and goes");

    // A WAV with more than 16 KB before its samples: the official tool puts that
    // in a block of its own, and the library then misses the end of a small file.
    {
        const juce::File f = makeTempFile ("wavpack304_lead.wv");
        fromBase64 (f, kOfficial[0].base64);
        const std::string whole = bytesOf (f);
        const auto o = samplesOf (f);
        const std::string large (20000, 'j');
        std::string head = "RIFF", lead = whole.substr (0, 20);   // the file after such a block
        sc::riff::put (head, 0, 4);
        head += "WAVE" + sc::riff::toBytes ({ "JUNK", large })
                + sc::riff::toBytes ({ "fmt ", sc::riff::fmtPayload (false, 2, 44100, 16) }) + "data";
        sc::riff::put (head, 640, 4);
        sc::riff::put (lead, 0, 4);   // no samples
        sc::riff::put (lead, 0, 8);
        lead.push_back ((char) (0x21 | 0x80));   // a WAV header, its size in three bytes
        sc::riff::put (lead, head.size() / 2, 3);
        lead += head;
        for (int i = 0; i < 4; ++i) lead[(size_t) (4 + i)] = (char) (((lead.size() - 8) >> (8 * i)) & 0xff);
        const std::string both = lead + whole;
        f.replaceWithData (both.data(), both.size());
        CHECK (samplesOf (f) == o && readRiffChunkPayload (f, "JUNK", got) && got == large && readRiffChunkPayload (f, "cue ", got, false, true)
                   && got.size() == 28,
               "#304: a file that starts without audio: what is before and after its samples");
        CHECK (patchRiffChunks (f, { entry ("SCMD", "x") }, &err) && samplesOf (f) == o && wrapperFits (f, 640)
                   && readRiffChunkPayload (f, "JUNK", got) && got == large && readRiffChunkPayload (f, "cue ", got, false, true) && got.size() == 28
                   && readRiffChunkPayload (f, "SCMD", got) && got == "x",
               "#304: ... is kept when the metadata changes: " + juce::String (err));
        keep (f);
        f.deleteFile();
    }

    // Cut short, damaged or not a WavPack file: left as it is, nothing crashes.
    const juce::File broken = makeTempFile ("wavpack304_broken.wv");
    for (const size_t size : { (size_t) 0, (size_t) 3, (size_t) 31, (size_t) 40, (size_t) 2000, plain.size() - 100 })
    {
        broken.replaceWithData (plain.data(), size);
        samplesOf (broken);
        AudioEngine b;
        b.loadFile (broken);
        CHECK (! patchRiffChunks (broken, { entry ("SCMD", "x") }, &err) && bytesOf (broken) == plain.substr (0, size) && sc::readFileMarkers (broken).empty()
                   && ! sc::wavHasMetadataChunks (broken),
               "#304: a .wv cut at " + juce::String (size) + " bytes: " + juce::String (err));
    }
    {
        std::string holed = plain;   // 400 bytes lost in the middle: the rest must not be cut off
        holed.replace (plain.size() / 2, 400, std::string (400, '\x55'));
        broken.replaceWithData (holed.data(), holed.size());
        CHECK (samplesOf (broken).size() == samples.size(), "#304: a damaged block is silent, the file keeps its length");
        holed = plain;
        holed.erase (plain.size() / 2, 400);
        broken.replaceWithData (holed.data(), holed.size());
        CHECK (! patchRiffChunks (broken, { entry ("SCMD", "x") }, &err) && juce::String (err).contains ("damaged") && bytesOf (broken) == holed,
               "#304: a file with missing bytes is not rewritten: " + juce::String (err));
    }
    broken.deleteFile();
    wav.copyFileTo (broken);   // a WAV under a .wv's name
    CHECK (! patchRiffChunks (broken, { entry ("SCMD", "x") }, &err) && juce::String (err).contains ("WavPack"), "#304: not a WavPack file: " + juce::String (err));

    // The Media panel lists the files that hold their metadata.
    const juce::File dir = scTestTempDir().getChildFile ("sc_test_media_304"), store = makeTempFile ("media304.recent");
    dir.deleteRecursively();
    dir.createDirectory();
    store.deleteFile();
    {
        Application app (store);
        CHECK (app.openFile (wav), "#304: media: open");
        app.markers().addPointMarker (0.3, "door slam");
        std::string why;
        for (const char* name : { "a.wav", "b.flac", "c.wv", "d.aiff" })
            CHECK (app.saveDocument (*app.doc(), dir.getChildFile (name), true, &why), "#304: media: " + juce::String (name) + " " + juce::String (why));
        MarkerFolderPanel panel (app);
        panel.setSize (780, 460);
        panel.setFolder (dir);
        panel.scanNow();
        panel.setQueryText ("door");
        juce::StringArray names;
        for (int i = 0; i < panel.numResultRows(); ++i) names.add (panel.resultRow (i).file.getFileName());
        names.sort (true);
        CHECK (names.joinIntoString (" ") == "a.wav b.flac c.wv", "#304: the Media panel finds the marker in each: " + names.joinIntoString (" "));
    }
    dir.deleteRecursively();
    for (const auto& f : { wav, wv, out, broken, store }) f.deleteFile();
}
