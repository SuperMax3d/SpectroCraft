// SpectroCraft Mobile - the Stereo Pan display of stereo files (issue #313):
// the picture (the desktop's Stereo Pan maps through SpectroRequest), which
// files get it, its controls in the Edit tab, the settings it is kept in, and
// which newer requests stop the picture being drawn.
#include <JuceHeader.h>
#include "MobileDocument.h"
#include "SpectroRequest.h"
#include "StereoPan.h"
#include "StereoPanControls.h"
#include <cmath>

namespace
{
using scm::spectro::Request;

/** A 1 kHz tone in the left channel for 2 s, then in the right one for 2 s (8 kHz). */
bool openLeftThenRight (scm::MobileDocument& doc)
{
    if (! doc.startNew (2, 8000.0)) return false;
    std::vector<float> lr ((size_t) 32000 * 2, 0.0f);
    for (int f = 0; f < 32000; ++f)
        lr[(size_t) f * 2 + (f < 16000 ? 0 : 1)] = 0.7f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1000.0 * f / 8000.0);
    return doc.doc()->engine.appendSamples (lr.data(), 32000);
}

/** An omnidirectional pair, the sound on the left: the same noise, 4 samples late in the right channel (16 kHz, 3 s). */
bool openSpacedPair (scm::MobileDocument& doc)
{
    if (! doc.startNew (2, 16000.0)) return false;
    juce::Random rnd (3);
    std::vector<float> mono (48000 + 4), lr ((size_t) 48000 * 2);
    for (auto& v : mono) v = 0.3f * (rnd.nextFloat() * 2.0f - 1.0f);
    for (size_t f = 0; f < 48000; ++f)
    {
        lr[f * 2] = mono[f + 4];
        lr[f * 2 + 1] = mono[f];
    }
    return doc.doc()->engine.appendSamples (lr.data(), 48000);
}

/** As SpectrogramPane::requestRender makes it. */
Request requestFor (scm::MobileDocument& doc, int w = 80, int h = 200)
{
    Request r;
    r.settings = doc.settings();
    r.settings.fftAuto = false;
    r.settings.fftSize = 256;
    r.settings.hopSize = 128;
    r.settings.logFrequency = false;
    r.settings.minFrequency = 20.0f;
    r.settings.maxFrequency = 4000.0f;
    r.w = w;
    r.h = h;
    r.t1 = doc.duration();
    r.stereoPan = doc.shownStereoPan();
    return r;
}

juce::Colour brightest (const std::vector<uint8_t>& rgba, int w, int h, int x0, int x1)
{
    int best = -1;
    juce::Colour c;
    for (int y = 0; y < h; ++y)
        for (int x = x0; x < x1; ++x)
        {
            const auto* p = rgba.data() + ((size_t) y * (size_t) w + (size_t) x) * 4;
            if (const int lum = p[0] + p[1] + p[2]; lum > best) { best = lum; c = juce::Colour (p[0], p[1], p[2]); }
        }
    return c;
}

/** The mean pan the hues of a PanRGB picture's coloured pixels say, between two frequencies (linear axis). */
double meanPan (const std::vector<uint8_t>& rgba, const Request& r, double loHz, double hiHz)
{
    double sum = 0.0;
    int n = 0;
    for (int y = 0; y < r.h; ++y)
    {
        const double hz = r.settings.maxFrequency - (r.settings.maxFrequency - r.settings.minFrequency) * (double) y / (r.h - 1);
        if (hz < loHz || hz > hiHz) continue;
        for (int x = 0; x < r.w; ++x)
        {
            const auto* p = rgba.data() + ((size_t) y * (size_t) r.w + (size_t) x) * 4;
            const juce::Colour c (p[0], p[1], p[2]);
            if (c.getSaturation() < 0.25f || c.getBrightness() < 0.1f) continue;   // grey: no pan shown
            sum += 1.0 - 3.0 * (double) c.getHue();
            ++n;
        }
    }
    return n > 0 ? sum / n : 0.0;
}

class StereoPanTests : public juce::UnitTest
{
public:
    StereoPanTests() : juce::UnitTest ("Stereo Pan (#313)", "SpectroCraftMobile") {}

    void runTest() override
    {
        beginTest ("off by default; the two desktop maps colour the left and the right channel");
        {
            scm::MobileDocument doc;
            expect (openLeftThenRight (doc));
            expect (! doc.shownStereoPan().has_value(), "off until chosen");
            std::vector<uint8_t> plain, rgb, palette, again;
            auto r = requestFor (doc);
            expect (scm::spectro::render (doc.spectral(), doc.doc()->engine, r, plain));

            scm::StereoPan p;
            p.map = ColourMap::PanRGB;
            doc.setStereoPan (p);
            r = requestFor (doc);
            expect (r.stereoPan == ColourMap::PanRGB);
            expect (scm::spectro::render (doc.spectral(), doc.doc()->engine, r, rgb));
            const auto left = brightest (rgb, r.w, r.h, 5, r.w / 2 - 5), right = brightest (rgb, r.w, r.h, r.w / 2 + 5, r.w - 5);
            expect (left.getBlue() > left.getRed() + 60 && left.getBlue() > left.getGreen() + 60, "left is blue: " + left.toDisplayString (false));
            expect (right.getRed() > right.getBlue() + 60 && right.getRed() > right.getGreen() + 60, "right is red: " + right.toDisplayString (false));

            p.map = ColourMap::PanPalette;
            doc.setStereoPan (p);
            r = requestFor (doc);
            expect (scm::spectro::render (doc.spectral(), doc.doc()->engine, r, palette));
            const auto pl = brightest (palette, r.w, r.h, 5, r.w / 2 - 5), pr = brightest (palette, r.w, r.h, r.w / 2 + 5, r.w - 5);
            expect (pl.getBlue() > pl.getGreen() + 60, "left is the Classic map's purple: " + pl.toDisplayString (false));
            expect (pr.getRed() > pr.getBlue() + 60 && pr.getGreen() > pr.getBlue() + 60, "right is its yellow: " + pr.toDisplayString (false));

            // Off again: the picture of before (the Classic map of one channel)
            p.map.reset();
            doc.setStereoPan (p);
            r = requestFor (doc);
            expect (scm::spectro::render (doc.spectral(), doc.doc()->engine, r, again));
            expect (again == plain, "Off draws one channel as before");
        }

        beginTest ("only files of two channels are drawn with it; the choice is kept for the next stereo file");
        {
            scm::MobileDocument doc;
            scm::StereoPan p;
            p.map = ColourMap::PanRGB;
            doc.setStereoPan (p);
            expect (! doc.shownStereoPan().has_value(), "no file");
            for (int channels : { 1, 3 })
            {
                expect (doc.startNew (channels, 8000.0));
                std::vector<float> x ((size_t) 8000 * (size_t) channels, 0.1f);
                expect (doc.doc()->engine.appendSamples (x.data(), 8000));
                expect (! doc.shownStereoPan().has_value(), juce::String (channels) + " channels");
                // asked by mistake (the file changed under a pending request): one channel, no crash
                auto r = requestFor (doc);
                r.stereoPan = ColourMap::PanRGB;
                std::vector<uint8_t> asked, plain;
                expect (scm::spectro::render (doc.spectral(), doc.doc()->engine, r, asked));
                r.stereoPan.reset();
                expect (scm::spectro::render (doc.spectral(), doc.doc()->engine, r, plain));
                expect (asked == plain);
            }
            expect (openLeftThenRight (doc));
            expect (doc.shownStereoPan() == ColourMap::PanRGB, "a stereo file again");
        }

        beginTest ("the adjustments change the picture: Pan Sens, Time Diff., Mic Spacing");
        {
            scm::MobileDocument doc;
            expect (openSpacedPair (doc));
            scm::StereoPan p;
            p.map = ColourMap::PanRGB;
            const auto draw = [&]
            {
                doc.setStereoPan (p);
                auto r = requestFor (doc, 120, 200);
                r.settings.fftSize = 1024;
                r.settings.hopSize = 256;
                std::vector<uint8_t> rgba;
                expect (scm::spectro::render (doc.spectral(), doc.doc()->engine, r, rgba));
                return std::pair (rgba, meanPan (rgba, r, 100.0, 600.0));
            };
            // the sound arrives 0.25 ms earlier on the left: -c tau / d = -0.43 at 20 cm
            const auto level = draw();
            p.timeDiff = true;
            const auto time20 = draw();
            p.spacingCm = 40.0f;
            const auto time40 = draw();
            expect (std::abs (level.second) < 0.1, "levels alone: the centre (" + juce::String (level.second, 2) + ")");
            expect (std::abs (time20.second + 0.43) < 0.12, "with the time difference: on the left (" + juce::String (time20.second, 2) + ")");
            expect (time40.second > time20.second + 0.05 && time40.second < -0.05,
                    "read as 40 cm apart: closer to the centre (" + juce::String (time40.second, 2) + ")");
            const auto coloured = [] (const std::vector<uint8_t>& px)
            {
                int n = 0;
                for (size_t i = 0; i + 3 < px.size(); i += 4)
                    if (std::max ({ px[i], px[i + 1], px[i + 2] }) - std::min ({ px[i], px[i + 1], px[i + 2] }) > 8) ++n;
                return n;
            };
            p.sens = 0.2f;
            const int low = coloured (draw().first);
            p.sens = 4.0f;
            const int high = coloured (draw().first);
            expect (high > low, "a higher Pan Sens colours more of the picture (" + juce::String (low) + " -> " + juce::String (high) + ")");
        }

        beginTest ("the controls: a map shows the adjustments, they reach the document and the settings");
        {
            scm::MobileDocument doc;
            expect (openLeftThenRight (doc));
            juce::PropertySet props;
            scm::StereoPanControls c (doc, props);
            int redraws = 0, heights = 0;
            c.onChanged = [&] { ++redraws; };
            c.onHeightChanged = [&] { ++heights; };
            expectEquals (c.mapBox.getSelectedId(), 1);
            expect (! c.sens.isVisible() && ! c.timeDiff.isVisible() && ! c.spacing.isVisible(), "Off: the box alone");
            const int offHeight = c.wantedHeight();

            c.choose (ColourMap::PanRGB);
            expect (doc.stereoPan().map == ColourMap::PanRGB && redraws == 1 && heights == 1);
            expect (c.sens.isVisible() && c.timeDiff.isVisible() && c.spacing.isVisible());
            expect (c.wantedHeight() > offHeight);
            c.setSize (360, c.wantedHeight());
            for (auto* child : c.getChildren())
                expect (! child->getBounds().isEmpty() && c.getLocalBounds().contains (child->getBounds()), "every control has its place");

            c.choose (ColourMap::PanPalette);
            expect (doc.stereoPan().map == ColourMap::PanPalette && redraws == 2 && heights == 1, "the other map: same height");
            c.choose (ColourMap::PanPalette);
            expectEquals (redraws, 2);   // nothing changed

            expect (! c.spacing.isEnabled(), "the spacing is for Time Diff.");
            c.sens.setValue (2.5, juce::sendNotificationSync);
            c.timeDiff.setToggleState (true, juce::sendNotificationSync);
            expect (c.spacing.isEnabled());
            c.spacing.setValue (35.5, juce::sendNotificationSync);
            expectEquals (redraws, 5);
            expectWithinAbsoluteError (doc.settings().panSens, 2.5f, 1e-5f);
            expect (doc.settings().panTimeDiff);
            expectWithinAbsoluteError (doc.settings().micSpacingCm, 35.5f, 1e-5f);

            // the next launch
            scm::MobileDocument doc2;
            scm::StereoPanControls c2 (doc2, props);
            expect (doc2.stereoPan() == doc.stereoPan(), "kept in the settings");
            expectEquals (c2.mapBox.getSelectedId(), 2);
            expectWithinAbsoluteError (c2.spacing.getValue(), 35.5, 1e-6);

            // Off is kept too, with the adjustments for the next time
            c2.choose ({});
            expect (! c2.sens.isVisible());
            const auto kept = scm::StereoPan::load (props);
            expect (! kept.map && std::abs (kept.sens - 2.5f) < 1e-5f && kept.timeDiff);
        }

        beginTest ("damaged settings give the defaults or the nearest value in range");
        {
            juce::PropertySet props;
            props.setValue ("stereoPanMap", "viridis");   // a map, but not a Stereo Pan one
            props.setValue ("panSens", "abc");
            props.setValue ("micSpacingCm", 5000.0);
            const auto p = scm::StereoPan::load (props);
            expect (! p.map && p.sens == 1.0f && ! p.timeDiff && p.spacingCm == 100.0f);
        }

        beginTest ("a new look or a running take lets the picture being drawn finish; a new view stops it");
        {
            Request a;
            a.w = 800; a.h = 600; a.t0 = 2.0; a.t1 = 12.0;
            auto b = a;
            expect (! scm::spectro::supersedes (b, a), "new audio in the same view (issue #86)");
            b.stereoPan = ColourMap::PanRGB;
            b.settings.panSens = 3.0f;
            b.settings.micSpacingCm = 50.0f;
            expect (! scm::spectro::supersedes (b, a), "a slider being dragged shows each picture it can");
            b = a;
            b.t0 = 2.03; b.t1 = 12.03;
            expect (scm::spectro::supersedes (b, a), "the view was moved by hand");
            a.takeRunning = b.takeRunning = true;
            expect (! scm::spectro::supersedes (b, a), "the view follows the take");
            b.t1 = 20.0;
            expect (scm::spectro::supersedes (b, a), "zoomed during the take");
            b = a;
            b.settings.dbMinDb = -90.0f;
            expect (scm::spectro::supersedes (b, a), "another level range");
        }
    }
};

static StereoPanTests stereoPanTests;
} // namespace
