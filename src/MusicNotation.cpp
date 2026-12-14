/*
 * MusicNotation.cpp - draws the Music Sheet (issue #225): the panel's page,
 * its PNG and printed pages, the dedicated track and the spectrogram's
 * overlay. See include/MusicNotation.h.
 */
#include "MusicNotation.h"
#include "Appearance.h"   // the overlay's note colours (issue #234)

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace sc::music::draw
{
Style Style::page()
{
    return Style();
}

Style Style::track()
{
    Style s;
    s.background = juce::Colour::fromRGB (30, 30, 30);
    s.ink = juce::Colour (0xffd8dce4);
    s.faint = juce::Colour (0xff8a93a3);
    s.selected = juce::Colour (0xffffb020);
    s.barHighlight = juce::Colour (0x3040a0ff);
    return s;
}

int StaffGeom::staffAtY (float y) const
{
    if (! grand) return 0;
    return y < (bottomLineOf (0) + top1) * 0.5f ? 0 : 1;
}

int StaffGeom::stepAtY (int staff, float y) const
{
    return bottomStepOf (staff) + (int) std::lround ((bottomLineOf (staff) - y) / (sp * 0.5f));
}

int Hits::noteAt (juce::Point<float> p, float slack) const
{
    int best = 0;
    float bestD = std::numeric_limits<float>::max();
    for (const auto& h : notes)
        if (h.box.expanded (slack).contains (p))
        {
            const float d = h.box.getCentre().getDistanceFrom (p);
            if (d < bestD) { bestD = d; best = h.noteId; }
        }
    return best;
}

const BarHit* Hits::barAt (juce::Point<float> p) const
{
    for (const auto& b : bars)
        if (b.box.contains (p)) return &b;
    return nullptr;
}

double BarHit::posAt (float x) const
{
    if (posX.empty()) return 0.0;
    if (x <= posX.front().second) return posX.front().first;
    for (size_t i = 1; i < posX.size(); ++i)
        if (x <= posX[i].second)
        {
            const auto& a = posX[i - 1];
            const auto& b = posX[i];
            const double f = (b.second - a.second) > 1e-6f ? (double) (x - a.second) / (double) (b.second - a.second) : 0.0;
            return a.first + f * (b.first - a.first);
        }
    return posX.back().first;
}

float BarHit::xAt (double pos) const
{
    if (posX.empty()) return box.getX();
    if (pos <= posX.front().first) return posX.front().second;
    for (size_t k = 1; k < posX.size(); ++k)
        if (pos <= posX[k].first)
        {
            const auto& a = posX[k - 1];
            const auto& b = posX[k];
            const double f = b.first > a.first ? (pos - a.first) / (b.first - a.first) : 0.0;
            return a.second + (float) f * (b.second - a.second);
        }
    return posX.back().second;
}

const TextHit* Hits::textAt (juce::Point<float> p) const
{
    for (const auto& t : texts)
        if (t.box.expanded (2.0f).contains (p)) return &t;
    return nullptr;
}

std::vector<juce::Line<float>> Hits::timeLines (double t, const BarMap& map) const
{
    std::vector<juce::Line<float>> out;
    const double qpb = map.quartersPerBar();
    for (const auto& b : bars)
    {
        if (! (t >= b.t0 && t < b.t1) || b.system < 0 || b.system >= (int) systems.size()) continue;
        const double pos = std::clamp (map.quarterAt (t) - (double) b.bar * qpb, 0.0, qpb);
        const float x = b.xAt (pos);
        const auto& g = systems[(size_t) b.system];
        out.emplace_back (x, g.top0 - 1.5f * g.sp, x, g.bottomLineOf (g.staves() - 1) + 1.5f * g.sp);
    }
    return out;
}

float BarPlace::xOf (double pos) const
{
    if (posX.empty()) return x0;
    if (posX.size() == 1 || pos <= posX.front().first) return posX.front().second;
    for (size_t i = 1; i < posX.size(); ++i)
        if (pos <= posX[i].first)
        {
            const auto& a = posX[i - 1];
            const auto& b = posX[i];
            const double f = (b.first - a.first) > 1e-12 ? (pos - a.first) / (b.first - a.first) : 0.0;
            return (float) (a.second + f * (b.second - a.second));
        }
    return posX.back().second;
}

namespace
{
float headW (float sp) { return sp * 1.25f; }

/** Room a value takes on the page, before any stretching. */
float valueWidth (int value, float sp)
{
    switch (value)
    {
        case 1: return 4.6f * sp;
        case 2: return 3.7f * sp;
        case 4: return 3.0f * sp;
        case 8: return 2.6f * sp;
        case 16: return 2.3f * sp;
        default: return 2.1f * sp;
    }
}

void drawHead (juce::Graphics& g, float x, float y, float sp, int value)
{
    juce::Path p;
    if (value == 1)
    {
        p.addEllipse (0.0f, -0.45f * sp, 1.45f * sp, 0.9f * sp);
        juce::Path hole;
        hole.addEllipse (-0.28f * sp, -0.36f * sp, 0.56f * sp, 0.72f * sp);
        hole.applyTransform (juce::AffineTransform::rotation (0.5f).translated (0.72f * sp, 0.0f));
        p.addPath (hole);
        p.setUsingNonZeroWinding (false);
        g.fillPath (p, juce::AffineTransform::translation (x - 0.1f * sp, y));
        return;
    }
    p.addEllipse (-0.62f * sp, -0.4f * sp, 1.24f * sp, 0.8f * sp);
    if (value == 2)
    {
        juce::Path hole;
        hole.addEllipse (-0.5f * sp, -0.17f * sp, 1.0f * sp, 0.34f * sp);
        p.addPath (hole);
        p.setUsingNonZeroWinding (false);
    }
    p.applyTransform (juce::AffineTransform::rotation (-0.35f).translated (x + 0.62f * sp, y));
    g.fillPath (p);
}

void drawSharp (juce::Graphics& g, float x, float y, float sp)
{
    const float t = std::max (1.0f, 0.12f * sp);
    g.drawLine (x + 0.3f * sp, y - 1.2f * sp, x + 0.3f * sp, y + 1.35f * sp, t);
    g.drawLine (x + 0.7f * sp, y - 1.35f * sp, x + 0.7f * sp, y + 1.2f * sp, t);
    for (float dy : { -0.42f, 0.48f })
    {
        juce::Path bar;
        bar.startNewSubPath (x, y + (dy + 0.14f) * sp);
        bar.lineTo (x + 1.0f * sp, y + (dy - 0.14f) * sp);
        g.strokePath (bar, juce::PathStrokeType (std::max (1.2f, 0.3f * sp)));
    }
}

void drawFlat (juce::Graphics& g, float x, float y, float sp)
{
    const float t = std::max (1.0f, 0.13f * sp);
    g.drawLine (x + 0.2f * sp, y - 1.7f * sp, x + 0.2f * sp, y + 0.5f * sp, t);
    juce::Path bowl;
    bowl.startNewSubPath (x + 0.2f * sp, y + 0.5f * sp);
    bowl.cubicTo (x + 0.75f * sp, y + 0.1f * sp, x + 1.05f * sp, y - 0.55f * sp, x + 0.55f * sp, y - 0.5f * sp);
    bowl.cubicTo (x + 0.4f * sp, y - 0.48f * sp, x + 0.28f * sp, y - 0.35f * sp, x + 0.2f * sp, y - 0.2f * sp);
    g.strokePath (bowl, juce::PathStrokeType (std::max (1.2f, 0.22f * sp)));
}

void drawNatural (juce::Graphics& g, float x, float y, float sp)
{
    const float t = std::max (1.0f, 0.12f * sp);
    g.drawLine (x + 0.2f * sp, y - 1.35f * sp, x + 0.2f * sp, y + 0.55f * sp, t);
    g.drawLine (x + 0.8f * sp, y - 0.55f * sp, x + 0.8f * sp, y + 1.35f * sp, t);
    for (float dy : { -0.4f, 0.42f })
    {
        juce::Path bar;
        bar.startNewSubPath (x + 0.2f * sp, y + (dy + 0.12f) * sp);
        bar.lineTo (x + 0.8f * sp, y + (dy - 0.12f) * sp);
        g.strokePath (bar, juce::PathStrokeType (std::max (1.2f, 0.28f * sp)));
    }
}

void drawFlags (juce::Graphics& g, float sx, float sy, float sp, int count, bool up)
{
    for (int i = 0; i < count; ++i)
    {
        const float d = up ? 1.0f : -1.0f;
        const float y0 = sy + d * (float) i * 0.85f * sp;
        juce::Path f;
        f.startNewSubPath (sx, y0);
        f.cubicTo (sx + 0.15f * sp, y0 + d * 0.9f * sp, sx + 1.25f * sp, y0 + d * 1.1f * sp,
                   sx + 0.85f * sp, y0 + d * 2.4f * sp);
        g.strokePath (f, juce::PathStrokeType (std::max (1.2f, 0.24f * sp)));
    }
}

void drawRest (juce::Graphics& g, const ScoreEvent& e, float x, const StaffGeom& geom, float sp)
{
    const float top = geom.topOf (e.staff);
    const float mid = top + 2.0f * sp;
    if (e.value == 1)
    {
        g.fillRect (x, top + sp, 1.25f * sp, 0.5f * sp);
    }
    else if (e.value == 2)
    {
        g.fillRect (x, mid - 0.5f * sp, 1.25f * sp, 0.5f * sp);
    }
    else if (e.value == 4)
    {
        juce::Path z;
        z.startNewSubPath (x + 0.35f * sp, mid - 1.5f * sp);
        z.lineTo (x + 0.95f * sp, mid - 0.75f * sp);
        z.lineTo (x + 0.4f * sp, mid - 0.1f * sp);
        z.lineTo (x + 0.95f * sp, mid + 0.6f * sp);
        z.cubicTo (x + 0.35f * sp, mid + 0.35f * sp, x + 0.15f * sp, mid + 0.95f * sp, x + 0.6f * sp, mid + 1.4f * sp);
        g.strokePath (z, juce::PathStrokeType (std::max (1.4f, 0.32f * sp), juce::PathStrokeType::mitered));
    }
    else
    {
        const int flags = e.value == 8 ? 1 : e.value == 16 ? 2 : 3;
        const float sx0 = x + 1.15f * sp, sy0 = mid - 1.0f * sp;
        const float len = (1.8f + 0.9f * (float) (flags - 1)) * sp;
        g.drawLine (sx0, sy0, sx0 - 0.45f * sp, sy0 + len, std::max (1.0f, 0.14f * sp));
        for (int i = 0; i < flags; ++i)
        {
            const float yy = sy0 + (float) i * 0.95f * sp;
            const float xx = sx0 - 0.2f * sp * (float) i;
            g.fillEllipse (xx - 0.95f * sp, yy - 0.3f * sp, 0.55f * sp, 0.55f * sp);
            juce::Path c;
            c.startNewSubPath (xx - 0.75f * sp, yy + 0.2f * sp);
            c.quadraticTo (xx - 0.3f * sp, yy + 0.35f * sp, xx, yy);
            g.strokePath (c, juce::PathStrokeType (std::max (1.0f, 0.14f * sp)));
        }
    }
    if (e.dotted)
        g.fillEllipse (x + 1.6f * sp, mid - 0.7f * sp, 0.36f * sp, 0.36f * sp);
}

struct TiePoint { float x, y; bool below; };
} // namespace

float clefWidth (float sp) { return 3.6f * sp; }
float timeSignatureWidth (float sp) { return 2.4f * sp; }

void drawClef (juce::Graphics& g, Clef clef, float x, const StaffGeom& geom, int staff, juce::Colour ink)
{
    const float u = geom.sp;
    const float top = geom.topOf (staff);
    g.setColour (ink);
    if (clef == Clef::bass)
    {
        // The F clef: a ball on the F line, a curve around it, two dots.
        const float yF = top + u;
        const float cx = x + 0.4f * u;
        g.fillEllipse (cx - 0.05f * u, yF - 0.3f * u, 0.6f * u, 0.6f * u);
        juce::Path p;
        p.startNewSubPath (cx + 0.1f * u, yF);
        p.cubicTo (cx + 0.0f * u, yF - 0.7f * u, cx + 0.6f * u, yF - 1.0f * u, cx + 1.1f * u, yF - 0.95f * u);
        p.cubicTo (cx + 1.7f * u, yF - 0.9f * u, cx + 2.05f * u, yF - 0.45f * u, cx + 2.0f * u, yF + 0.2f * u);
        p.cubicTo (cx + 1.95f * u, yF + 1.3f * u, cx + 1.1f * u, yF + 2.2f * u, cx + 0.1f * u, yF + 2.7f * u);
        g.strokePath (p, juce::PathStrokeType (std::max (1.4f, 0.26f * u), juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));
        g.fillEllipse (cx + 2.35f * u, yF - 0.62f * u, 0.32f * u, 0.32f * u);
        g.fillEllipse (cx + 2.35f * u, yF + 0.3f * u, 0.32f * u, 0.32f * u);
        return;
    }
    // The G clef: a spiral round the G line, a loop above the staff, a
    // stem down to a hook below it.
    const float yG = top + 3.0f * u;
    const float cx = x + 1.35f * u;
    auto P = [&] (float px, float py) { return juce::Point<float> (cx + px * u, yG + py * u); };
    juce::Path p;
    p.startNewSubPath (P (0.2f, -0.05f));
    p.cubicTo (P (0.25f, 0.45f), P (-0.25f, 0.65f), P (-0.5f, 0.45f));
    p.cubicTo (P (-0.95f, 0.15f), P (-0.85f, -0.75f), P (-0.1f, -1.05f));
    p.cubicTo (P (0.55f, -1.25f), P (1.1f, -0.75f), P (1.0f, -0.05f));
    p.cubicTo (P (0.95f, 0.65f), P (0.4f, 1.0f), P (-0.15f, 0.95f));
    p.cubicTo (P (-0.85f, 0.9f), P (-1.3f, 0.3f), P (-1.15f, -0.45f));
    p.cubicTo (P (-1.0f, -1.4f), P (0.1f, -2.2f), P (0.45f, -3.1f));
    p.cubicTo (P (0.75f, -3.9f), P (0.65f, -4.75f), P (0.3f, -4.75f));
    p.cubicTo (P (-0.15f, -4.75f), P (-0.35f, -3.9f), P (-0.2f, -3.2f));
    p.cubicTo (P (-0.05f, -2.0f), P (0.2f, 0.6f), P (0.3f, 1.9f));
    p.cubicTo (P (0.38f, 2.55f), P (0.0f, 2.85f), P (-0.4f, 2.6f));
    g.strokePath (p, juce::PathStrokeType (std::max (1.3f, 0.2f * u), juce::PathStrokeType::curved,
                                           juce::PathStrokeType::rounded));
    const auto ball = P (-0.35f, 2.3f);
    g.fillEllipse (ball.x - 0.33f * u, ball.y - 0.33f * u, 0.66f * u, 0.66f * u);
}

void drawSystem (juce::Graphics& g, const Score& score, const StaffGeom& geom, const std::vector<BarPlace>& bars,
                 float left, float right, bool clef, bool timeSignature, const Style& st, Hits* hits,
                 int systemIndex, bool finalBarLine, const std::vector<juce::Range<float>>& gaps)
{
    const float sp = geom.sp;
    const float lineT = std::max (1.0f, 0.1f * sp);
    if (hits != nullptr)
    {
        if ((int) hits->systems.size() <= systemIndex) hits->systems.resize ((size_t) systemIndex + 1);
        hits->systems[(size_t) systemIndex] = geom;
    }

    // Bar highlight under everything.
    for (const auto& bp : bars)
        if (bp.scoreBar >= 0 && bp.scoreBar < (int) score.bars.size()
            && score.bars[(size_t) bp.scoreBar].bar == st.selectedBar)
        {
            g.setColour (st.barHighlight);
            g.fillRect (juce::Rectangle<float> (bp.x0, geom.top0 - 2.5f * sp, bp.x1 - bp.x0,
                                                geom.bottomLineOf (geom.staves() - 1) + 2.5f * sp - (geom.top0 - 2.5f * sp)));
        }

    g.setColour (st.ink);
    for (int s = 0; s < geom.staves(); ++s)
        for (int l = 0; l < 5; ++l)
        {
            const float y = geom.topOf (s) + (float) l * sp;
            float a = left;   // the lines break in the gaps (the track's left-out bars)
            for (const auto& gp : gaps)
            {
                if (gp.getEnd() <= a) continue;
                if (gp.getStart() >= right) break;
                if (gp.getStart() > a) g.drawLine (a, y, gp.getStart(), y, lineT);
                a = gp.getEnd();
            }
            if (a < right) g.drawLine (a, y, right, y, lineT);
        }
    const float blockTopLine = geom.top0, blockBottomLine = geom.bottomLineOf (geom.staves() - 1);
    // A gap's "...": three dots on each staff's middle line.
    for (const auto& gp : gaps)
    {
        const auto shown = gp.getIntersectionWith ({ left, right });
        if (shown.getLength() < 2.4f * sp) continue;
        const float cx = shown.getStart() + 0.5f * shown.getLength();
        const float r = std::max (1.2f, 0.22f * sp);
        for (int s = 0; s < geom.staves(); ++s)
            for (int k = -1; k <= 1; ++k)
                g.fillEllipse (cx + (float) k * 0.8f * sp - r, geom.topOf (s) + 2.0f * sp - r, 2.0f * r, 2.0f * r);
    }
    if (std::none_of (gaps.begin(), gaps.end(), [left] (const juce::Range<float>& gp) { return gp.getStart() < left && left < gp.getEnd(); }))
        g.drawLine (left, blockTopLine, left, blockBottomLine, lineT);
    if (geom.grand)
    {
        // The brace's place: a heavy line joining the two staves.
        g.fillRect (left - 0.55f * sp, blockTopLine, 0.3f * sp, blockBottomLine - blockTopLine);
    }

    float x = left + 0.4f * sp;
    if (clef)
    {
        for (int s = 0; s < geom.staves(); ++s)
            drawClef (g, geom.clefOf (s), x, geom, s, st.ink);
        x += clefWidth (sp);
    }
    if (timeSignature)
    {
        g.setColour (st.ink);
        g.setFont (juce::Font (juce::FontOptions (2.3f * sp, juce::Font::bold)));
        for (int s = 0; s < geom.staves(); ++s)
        {
            const float top = geom.topOf (s);
            g.drawText (juce::String (score.beatsPerBar), juce::Rectangle<float> (x, top - 0.15f * sp, 1.8f * sp, 2.2f * sp),
                        juce::Justification::centred, false);
            g.drawText (juce::String (score.beatUnit), juce::Rectangle<float> (x, top + 1.95f * sp, 1.8f * sp, 2.2f * sp),
                        juce::Justification::centred, false);
        }
    }

    const float hw = headW (sp);
    std::map<int, TiePoint> pendingTies[2];
    struct Lyric { float x; juce::String text; bool selected; int noteId; };
    std::vector<Lyric> lyrics;   // drawn last, over the staff (Max's comment on PR #227)
    for (size_t bi = 0; bi < bars.size(); ++bi)
    {
        const auto& bp = bars[bi];
        if (bp.scoreBar < 0 || bp.scoreBar >= (int) score.bars.size()) continue;
        const auto& bar = score.bars[(size_t) bp.scoreBar];
        // After a gap: the bar's own opening line.
        if (std::any_of (gaps.begin(), gaps.end(), [&bp] (const juce::Range<float>& gp) { return std::abs (gp.getEnd() - bp.x0) < 0.5f; }))
        {
            g.setColour (st.ink);
            g.drawLine (bp.x0, blockTopLine, bp.x0, blockBottomLine, lineT);
        }
        if (st.barNumbers)
        {
            g.setColour (st.faint);
            g.setFont (juce::Font (juce::FontOptions (std::max (8.0f, 1.25f * sp))));
            g.drawText (juce::String (bar.bar + 1), juce::Rectangle<float> (bp.x0 + 2.0f, geom.top0 - 2.4f * sp, 4.0f * sp, 1.6f * sp),
                        juce::Justification::centredLeft, false);
        }
        for (const auto& e : bar.events)
        {
            const int staff = std::clamp (e.staff, 0, geom.staves() - 1);
            const float ex = e.wholeBarRest ? (bp.x0 + bp.x1) * 0.5f - 0.6f * sp : bp.xOf (e.pos);
            g.setColour (st.ink);
            if (e.rest)
            {
                drawRest (g, e, ex, geom, sp);
                continue;
            }
            if (e.notes.empty()) continue;
            if (geom.lyricY && e.text.isNotEmpty())
                lyrics.push_back ({ ex + 0.5f * hw, e.text,
                                    std::any_of (e.notes.begin(), e.notes.end(), [&st] (const ScoreNote& n) { return st.isSelected (n.noteId); }),
                                    e.notes.front().noteId });
            const int bottomStep = geom.bottomStepOf (staff);
            const int middle = bottomStep + 4;
            double avg = 0.0;
            for (const auto& n : e.notes) avg += n.step;
            avg /= (double) e.notes.size();
            const bool up = avg < (double) middle;
            // Heads a step apart sit on either side of the stem.
            std::vector<float> dx (e.notes.size(), 0.0f);
            for (size_t k = 1; k < e.notes.size(); ++k)
                if (e.notes[k].step - e.notes[k - 1].step == 1 && dx[k - 1] == 0.0f)
                    dx[k] = up ? hw - 0.1f * sp : -(hw - 0.1f * sp);
            if (! up)   // stem down: the lower of a pair moves instead
                for (size_t k = 0; k < e.notes.size(); ++k)
                    if (dx[k] != 0.0f) { dx[k] = 0.0f; dx[k - 1] = -(hw - 0.1f * sp); }

            // Ledger lines.
            const int topStep = bottomStep + 8;
            int lowest = e.notes.front().step, highest = e.notes.back().step;
            g.setColour (st.ink);
            for (int s = bottomStep - 2; s >= lowest; s -= 2)
                g.drawLine (ex - 0.45f * sp, geom.yOfStep (staff, s), ex + hw + 0.45f * sp, geom.yOfStep (staff, s), lineT);
            for (int s = topStep + 2; s <= highest; s += 2)
                g.drawLine (ex - 0.45f * sp, geom.yOfStep (staff, s), ex + hw + 0.45f * sp, geom.yOfStep (staff, s), lineT);

            int accSlot = 0;
            for (size_t k = 0; k < e.notes.size(); ++k)
            {
                const auto& n = e.notes[k];
                const float y = geom.yOfStep (staff, n.step);
                const float hx = ex + dx[k];
                const bool sel = st.isSelected (n.noteId);
                g.setColour (sel ? st.selected : st.ink);
                drawHead (g, hx, y, sp, e.value);
                if (n.accidental != 0)
                {
                    const float ax = ex - 1.25f * sp - (float) (accSlot % 2) * 1.1f * sp
                                     + std::min (0.0f, dx[k]);
                    ++accSlot;
                    if (n.accidental == 1) drawSharp (g, ax, y, sp);
                    else if (n.accidental == -1) drawFlat (g, ax, y, sp);
                    else drawNatural (g, ax, y, sp);
                }
                if (e.dotted)
                {
                    float dy = 0.0f;
                    if (((n.step - bottomStep) % 2 + 2) % 2 == 0) dy = -0.5f * sp;
                    g.fillEllipse (ex + std::max (0.0f, dx[k]) + hw + 0.35f * sp, y + dy - 0.19f * sp, 0.38f * sp, 0.38f * sp);
                }
                if (hits != nullptr)
                    hits->notes.push_back ({ juce::Rectangle<float> (hx - 0.1f * sp, y - 0.55f * sp, hw + 0.2f * sp, 1.1f * sp),
                                             n.noteId, staff });
                // Ties: from the head that started one to this one.
                auto& pend = pendingTies[staff];
                if (const auto it = pend.find (n.noteId); it != pend.end())
                {
                    const auto& tp = it->second;
                    juce::Path tie;
                    const float d = tp.below ? 1.0f : -1.0f;
                    const float ty = tp.y + d * 0.55f * sp;
                    tie.startNewSubPath (tp.x, ty);
                    tie.quadraticTo ((tp.x + hx) * 0.5f, ty + d * 0.9f * sp, hx, ty);
                    g.setColour (st.ink);
                    g.strokePath (tie, juce::PathStrokeType (std::max (1.0f, 0.16f * sp)));
                    pend.erase (it);
                }
                if (n.tieToNext)
                    pend[n.noteId] = { hx + hw, y, up };
            }
            g.setColour (st.ink);
            if (e.value >= 2)
            {
                const float yLow = geom.yOfStep (staff, lowest), yHigh = geom.yOfStep (staff, highest);
                const float stemLen = (3.4f + (e.value >= 16 ? 0.6f * (e.value == 16 ? 1.0f : 2.0f) : 0.0f)) * sp;
                const float sx = up ? ex + hw - 0.06f * sp : ex + 0.06f * sp;
                const float sy0 = up ? yLow : yHigh;
                // Reaches the middle line at least, as engravers do for notes far off the staff.
                float sy1 = up ? yHigh - stemLen : yLow + stemLen;
                const float midY = geom.yOfStep (staff, middle);
                sy1 = up ? std::min (sy1, midY) : std::max (sy1, midY);
                g.drawLine (sx, sy0, sx, sy1, std::max (1.0f, 0.12f * sp));
                const int flags = e.value == 8 ? 1 : e.value == 16 ? 2 : e.value >= 32 ? 3 : 0;
                if (flags > 0) drawFlags (g, sx, sy1, sp, flags, up);
            }
        }
        g.setColour (st.ink);
        const bool last = finalBarLine && bi + 1 == bars.size();
        if (last)
        {
            g.drawLine (bp.x1 - 0.7f * sp, blockTopLine, bp.x1 - 0.7f * sp, blockBottomLine, lineT);
            g.fillRect (bp.x1 - 0.4f * sp, blockTopLine, 0.4f * sp, blockBottomLine - blockTopLine);
        }
        else
            g.drawLine (bp.x1, blockTopLine, bp.x1, blockBottomLine, lineT);
        if (hits != nullptr)
            hits->bars.push_back ({ juce::Rectangle<float> (bp.x0, geom.blockTop(), bp.x1 - bp.x0,
                                                            geom.blockBottom() - geom.blockTop()),
                                    bar.bar, bar.t0, bar.t1, systemIndex, score.part, bp.posX });
    }
    // The lyrics, centred on their notes; neighbours at the same place (the two
    // staves of a grand staff) share one text, and each keeps to its share of the line.
    if (! lyrics.empty() && geom.lyricY)
    {
        std::stable_sort (lyrics.begin(), lyrics.end(), [] (const Lyric& a, const Lyric& b) { return a.x < b.x; });
        std::vector<Lyric> merged;
        for (auto& l : lyrics)
        {
            if (! merged.empty() && std::abs (merged.back().x - l.x) < 1.0f)
            {
                merged.back().text << " " << l.text;
                merged.back().selected = merged.back().selected || l.selected;
            }
            else
                merged.push_back (l);
        }
        const float fh = std::max (8.0f, 1.35f * sp);
        g.setFont (juce::Font (juce::FontOptions (fh, juce::Font::italic)));
        for (size_t k = 0; k < merged.size(); ++k)
        {
            const float before = k > 0 ? merged[k].x - merged[k - 1].x : 12.0f * sp;
            const float after = k + 1 < merged.size() ? merged[k + 1].x - merged[k].x : 12.0f * sp;
            const float w = std::max (2.0f * sp, std::min ({ before, after, 12.0f * sp }) * 0.96f);
            g.setColour (merged[k].selected ? st.selected : st.ink);
            const juce::Rectangle<float> box (merged[k].x - 0.5f * w, *geom.lyricY - 0.6f * fh, w, 1.2f * fh);
            g.drawFittedText (merged[k].text, box.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            if (hits != nullptr)   // a slow second click edits it in place (Max's comment on PR #227)
            {
                const float tw = std::min (w, juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), merged[k].text) + 4.0f);
                hits->texts.push_back ({ TextHit::Kind::lyric, merged[k].noteId,
                                         box.withSizeKeepingCentre (std::max (tw, 1.0f * sp), box.getHeight()), fh });
            }
        }
    }

    // Ties that go on in the next line.
    g.setColour (st.ink);
    for (auto& pend : pendingTies)
        for (const auto& [id, tp] : pend)
        {
            juce::Path tie;
            const float d = tp.below ? 1.0f : -1.0f;
            const float ty = tp.y + d * 0.55f * sp;
            const float x1 = std::min (right, tp.x + 2.5f * sp);
            tie.startNewSubPath (tp.x, ty);
            tie.quadraticTo ((tp.x + x1) * 0.5f, ty + d * 0.8f * sp, x1, ty + d * 0.3f * sp);
            g.strokePath (tie, juce::PathStrokeType (std::max (1.0f, 0.16f * sp)));
        }
}

// ----------------------------------------------------------------- page ----
namespace
{
StaffGeom geomAt (const Score& score, float blockTop, float sp)
{
    StaffGeom geo;
    geo.sp = sp;
    geo.grand = score.grand;
    geo.clef = score.clef;
    if (score.hasLyrics())   // a line for the lyrics above the block (Max's comment on PR #227)
    {
        geo.lyricRoom = 2.2f * sp;
        geo.lyricY = blockTop + 1.1f * sp;
    }
    geo.top0 = blockTop + geo.lyricRoom + 5.0f * sp;
    geo.top1 = geo.top0 + 11.0f * sp;
    return geo;
}

/** A bar's slots on the page: (position, accidental room, width), and its natural width. */
struct Slots { std::vector<std::tuple<double, float, float>> slots; float width = 0.0f; bool onlyRest = true; };

Slots barSlots (const ScoreBar& bar, float sp)
{
    std::map<double, std::pair<float, float>> m;   // pos -> (acc room, width)
    Slots s;
    for (const auto& e : bar.events)
    {
        if (e.wholeBarRest) continue;
        s.onlyRest = false;
        int accs = 0;
        for (const auto& n : e.notes) if (n.accidental != 0) ++accs;
        const float acc = accs == 0 ? 0.0f : (accs == 1 ? 1.4f : 2.5f) * sp;
        bool second = false;
        for (size_t k = 1; k < e.notes.size(); ++k)
            if (e.notes[k].step - e.notes[k - 1].step == 1) second = true;
        const float w = valueWidth (e.value, sp) + (e.dotted ? 0.6f * sp : 0.0f) + (second ? headW (sp) : 0.0f)
                      + (e.value >= 8 && ! e.rest ? 0.6f * sp : 0.0f);
        auto& slot = m[std::round (e.pos * 1e6) / 1e6];
        slot.first = std::max (slot.first, acc);
        slot.second = std::max (slot.second, w);
    }
    s.width = 1.0f * sp;
    for (const auto& [pos, aw] : m)
    {
        s.slots.emplace_back (pos, aw.first, aw.second);
        s.width += aw.first + aw.second;
    }
    s.width += 0.6f * sp;
    if (s.onlyRest) s.width = 6.0f * sp;
    return s;
}
} // namespace

float labelWidth (const std::vector<Score>& parts, float sp)
{
    float w = 0.0f;
    const juce::Font f (juce::FontOptions (1.5f * sp));
    for (const auto& p : parts)
        if (p.label.isNotEmpty())
            w = std::max (w, juce::GlyphArrangement::getStringWidth (f, p.label));
    return w > 0.0f ? std::min (w + 2.2f * sp, 25.0f * sp) : 0.0f;   // the name, then 1.4 sp before the staff
}

PageLayout layoutPage (const Score& score, float width, float sp, float top, float margin)
{
    return layoutPage (std::vector<Score> { score }, width, sp, top, margin, 0.0f);
}

PageLayout layoutPage (const std::vector<Score>& parts, float width, float sp, float top, float margin, float labelW)
{
    PageLayout L;
    if (parts.empty()) return L;
    const auto& lead = parts.front();
    // A bar's room: every track's events together, so their notes line up.
    std::vector<Slots> slots;
    slots.reserve (lead.bars.size());
    for (size_t b = 0; b < lead.bars.size(); ++b)
    {
        ScoreBar merged = lead.bars[b];
        for (size_t p = 1; p < parts.size(); ++p)
            if (b < parts[p].bars.size())
                merged.events.insert (merged.events.end(), parts[p].bars[b].events.begin(), parts[p].bars[b].events.end());
        slots.push_back (barSlots (merged, sp));
    }

    float y = top;
    size_t i = 0;
    bool first = true;
    while (i < lead.bars.size())
    {
        PageSystem sys;
        float py = y;
        for (const auto& part : parts)
        {
            sys.parts.push_back (geomAt (part, py, sp));
            py = sys.parts.back().blockBottom() - (parts.size() > 1 ? 2.0f * sp : 0.0f);
        }
        sys.geom = sys.parts.front();
        sys.labels = first && labelW > 0.0f;
        sys.left = margin + (sys.labels ? labelW : 0.0f) + (parts.size() > 1 ? 0.8f * sp : 0.0f);
        sys.right = width - margin;
        sys.timeSignature = first;
        const float start = sys.left + 0.4f * sp + clefWidth (sp) + (first ? timeSignatureWidth (sp) : 0.0f) + 0.3f * sp;
        const float avail = std::max (10.0f * sp, sys.right - start);
        size_t j = i;
        float sum = 0.0f;
        while (j < lead.bars.size() && (j == i || sum + slots[j].width <= avail))
            sum += slots[j++].width;
        const bool lastLine = j >= lead.bars.size();
        const float scale = (lastLine && sum < avail * 0.75f) ? 1.0f : avail / std::max (1.0f, sum);
        float x = start;
        for (size_t k = i; k < j; ++k)
        {
            BarPlace bp;
            bp.scoreBar = (int) k;
            bp.x0 = x;
            bp.x1 = x + slots[k].width * scale;
            float cx = x + 1.0f * sp * scale;
            for (const auto& [pos, acc, w] : slots[k].slots)
            {
                bp.posX.emplace_back (pos, cx + acc * scale);
                cx += (acc + w) * scale;
            }
            bp.posX.emplace_back (lead.quartersPerBar, bp.x1);
            x = bp.x1;
            sys.bars.push_back (std::move (bp));
        }
        if (lastLine && scale == 1.0f) sys.right = x;
        y = sys.bottom() + 1.0f * sp;
        L.systems.push_back (std::move (sys));
        i = j;
        first = false;
    }
    L.height = y;
    return L;
}

namespace
{
juce::StringArray textLines (const juce::String& text)
{
    juce::StringArray lines;
    lines.addLines (text.trimEnd());
    while (lines.size() > 40) lines.remove (lines.size() - 1);
    return lines;
}
} // namespace

float titleHeight (const Header& h, float sp)
{
    if (h.empty()) return 0.0f;
    float y = 0.0f;
    if (h.title.isNotEmpty()) y += 3.4f * sp;
    if (h.subtitle.isNotEmpty() || h.artist.isNotEmpty()) y += 2.2f * sp;
    if (h.text.trim().isNotEmpty()) y += (float) textLines (h.text).size() * 1.9f * sp + 0.4f * sp;
    return y + 1.0f * sp;
}

float titleHeight (const juce::String& title, const juce::String& subtitle, float sp)
{
    return titleHeight (Header { title, subtitle, {}, {} }, sp);
}

namespace
{
void drawTitle (juce::Graphics& g, float width, float sp, const Header& h, const Style& st, float margin,
                Hits* hits = nullptr)
{
    float y = 1.0f * sp;
    g.setColour (st.ink);
    // Where each text lands, for its slow second click (Max's comment on PR #227).
    auto addHit = [hits] (TextHit::Kind kind, juce::Rectangle<float> box, float fh)
    {
        if (hits != nullptr) hits->texts.push_back ({ kind, 0, box, fh });
    };
    auto textW = [&g] (const juce::String& t) { return juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), t); };
    if (h.title.isNotEmpty())
    {
        g.setFont (juce::Font (juce::FontOptions (2.4f * sp, juce::Font::bold)));
        g.drawText (h.title, juce::Rectangle<float> (0.0f, y, width, 3.0f * sp), juce::Justification::centred, true);
        const float w = std::min (width, textW (h.title) + 8.0f);
        addHit (TextHit::Kind::title, juce::Rectangle<float> ((width - w) * 0.5f, y, w, 3.0f * sp), 2.4f * sp);
        y += 3.4f * sp;
    }
    if (h.subtitle.isNotEmpty() || h.artist.isNotEmpty())
    {
        const juce::Rectangle<float> line (margin, y, width - 2.0f * margin, 1.8f * sp);
        g.setFont (juce::Font (juce::FontOptions (1.4f * sp)));
        if (h.subtitle.isNotEmpty())
            g.drawText (h.subtitle, line.withTrimmedRight (h.artist.isNotEmpty() ? line.getWidth() * 0.45f : 0.0f),
                        juce::Justification::centredLeft, true);
        if (h.artist.isNotEmpty())
        {
            g.setFont (juce::Font (juce::FontOptions (1.5f * sp, juce::Font::italic)));
            const auto box = line.withTrimmedLeft (h.subtitle.isNotEmpty() ? line.getWidth() * 0.55f : 0.0f);
            g.drawText (h.artist, box, juce::Justification::centredRight, true);
            const float w = std::min (box.getWidth(), textW (h.artist) + 6.0f);
            addHit (TextHit::Kind::artist, box.withLeft (box.getRight() - w), 1.5f * sp);
        }
        y += 2.2f * sp;
    }
    if (h.text.trim().isNotEmpty())
    {
        y += 0.4f * sp;
        g.setFont (juce::Font (juce::FontOptions (1.35f * sp)));
        const float top = y;
        float widest = 0.0f;
        for (const auto& line : textLines (h.text))
        {
            g.drawText (line, juce::Rectangle<float> (margin, y, width - 2.0f * margin, 1.8f * sp),
                        juce::Justification::centredLeft, true);
            widest = std::max (widest, textW (line));
            y += 1.9f * sp;
        }
        addHit (TextHit::Kind::text, juce::Rectangle<float> (margin, top, std::min (width - 2.0f * margin, widest + 8.0f), y - top),
                1.35f * sp);
    }
}

void drawSystems (juce::Graphics& g, const std::vector<Score>& parts, const PageSystem& sys, size_t index, bool last,
                  const Style& st, Hits* hits, float margin)
{
    const float sp = sys.geom.sp;
    if (parts.size() > 1)
    {
        // The bracket that joins the tracks of a line.
        g.setColour (st.ink);
        const float top = sys.parts.front().top0, bottom = sys.parts.back().bottomLineOf (sys.parts.back().staves() - 1);
        const float x = sys.left - 0.8f * sp;
        g.fillRect (x, top - 0.5f * sp, 0.35f * sp, bottom - top + 1.0f * sp);
        g.fillRect (x, top - 0.5f * sp, 1.0f * sp, 0.2f * sp);
        g.fillRect (x, bottom + 0.3f * sp, 1.0f * sp, 0.2f * sp);
    }
    for (size_t p = 0; p < parts.size() && p < sys.parts.size(); ++p)
    {
        const auto& geo = sys.parts[p];
        drawSystem (g, parts[p], geo, sys.bars, sys.left, sys.right, true, sys.timeSignature, st, hits,
                    (int) (index * parts.size() + p), last);
        if (sys.labels && parts[p].label.isNotEmpty())
        {
            g.setColour (st.ink);
            g.setFont (juce::Font (juce::FontOptions (1.5f * sp)));
            const float cy = (geo.top0 + geo.bottomLineOf (geo.staves() - 1)) * 0.5f;
            const juce::Rectangle<float> box (margin, cy - sp, sys.left - margin - 1.4f * sp, 2.0f * sp);
            g.drawText (parts[p].label, box, juce::Justification::centredRight, true);
            if (hits != nullptr)
            {
                const float w = std::min (box.getWidth(), juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), parts[p].label) + 6.0f);
                hits->texts.push_back ({ TextHit::Kind::trackName, parts[p].part, box.withLeft (box.getRight() - w), 1.5f * sp });
            }
        }
    }
}
} // namespace

PageLayout drawPage (juce::Graphics& g, const Score& score, float width, float sp, const juce::String& title,
                     const juce::String& subtitle, const Style& st, Hits* hits)
{
    return drawPage (g, std::vector<Score> { score }, width, sp, Header { title, subtitle, {}, {} }, st, hits);
}

PageLayout drawPage (juce::Graphics& g, const std::vector<Score>& parts, float width, float sp, const Header& header,
                     const Style& st, Hits* hits)
{
    const float th = titleHeight (header, sp);
    const float margin = 2.0f * sp;
    if (hits != nullptr) hits->clear();
    drawTitle (g, width, sp, header, st, margin, hits);
    auto L = layoutPage (parts, width, sp, th, margin, labelWidth (parts, sp));
    const auto clip = g.getClipBounds().toFloat();
    for (size_t s = 0; s < L.systems.size(); ++s)
    {
        const auto& sys = L.systems[s];
        const bool last = s + 1 == L.systems.size();
        if (sys.bottom() < clip.getY() || sys.top() > clip.getBottom())
        {
            // Off screen: only its places, for the clicks.
            if (hits != nullptr)
            {
                juce::Image none (juce::Image::ARGB, 1, 1, true);
                juce::Graphics dummy (none);
                dummy.reduceClipRegion (0, 0, 0, 0);
                drawSystems (dummy, parts, sys, s, last, st, hits, margin);
            }
            continue;
        }
        drawSystems (g, parts, sys, s, last, st, hits, margin);
    }
    return L;
}

juce::Image renderImage (const std::vector<Score>& parts, int width, const Header& header)
{
    width = std::clamp (width, 200, 8000);
    const float sp = (float) width / 140.0f;
    const float th = titleHeight (header, sp);
    const auto L = layoutPage (parts, (float) width, sp, th, 2.0f * sp, labelWidth (parts, sp));
    const int height = std::clamp ((int) std::ceil (L.height + 2.0f * sp), 50, 30000);
    juce::Image img (juce::Image::RGB, width, height, true);
    juce::Graphics g (img);
    g.fillAll (juce::Colours::white);
    drawPage (g, parts, (float) width, sp, header, Style::page(), nullptr);
    return img;
}

juce::Image renderImage (const Score& score, int width, const juce::String& title, const juce::String& subtitle)
{
    return renderImage (std::vector<Score> { score }, width, Header { title, subtitle, {}, {} });
}

std::vector<juce::Image> renderPages (const Score& score, int pageW, int pageH, const juce::String& title,
                                      const juce::String& subtitle)
{
    return renderPages (std::vector<Score> { score }, pageW, pageH, Header { title, subtitle, {}, {} });
}

std::vector<juce::Image> renderPages (const std::vector<Score>& parts, int pageW, int pageH, const Header& header)
{
    pageW = std::clamp (pageW, 200, 8000);
    pageH = std::clamp (pageH, 200, 12000);
    const float sp = (float) pageW / 140.0f;
    const float margin = 4.0f * sp;
    const float th = titleHeight (header, sp);
    const auto L = layoutPage (parts, (float) pageW, sp, 0.0f, margin, labelWidth (parts, sp));

    // Systems on pages: never cut, the header on the first one.
    std::vector<std::vector<std::pair<size_t, float>>> pages (1);   // (system, dy)
    float y = margin + th;
    for (size_t s = 0; s < L.systems.size(); ++s)
    {
        const auto& sys = L.systems[s];
        const float h = sys.bottom() - sys.top();
        if (y + h > (float) pageH - margin - 2.0f * sp && ! pages.back().empty())
        {
            pages.emplace_back();
            y = margin;
        }
        pages.back().emplace_back (s, y - sys.top());
        y += h + 1.0f * sp;
    }
    std::vector<juce::Image> out;
    const auto st = Style::page();
    for (size_t p = 0; p < pages.size(); ++p)
    {
        juce::Image img (juce::Image::RGB, pageW, pageH, true);
        juce::Graphics g (img);
        g.fillAll (juce::Colours::white);
        if (p == 0)
        {
            juce::Graphics::ScopedSaveState save (g);
            g.addTransform (juce::AffineTransform::translation (0.0f, margin - 1.0f * sp));
            drawTitle (g, (float) pageW, sp, header, st, margin);
        }
        for (const auto& [s, dy] : pages[p])
        {
            auto sys = L.systems[s];
            for (auto* geo : { &sys.geom })
            {
                geo->top0 += dy;
                geo->top1 += dy;
            }
            for (auto& geo : sys.parts)
            {
                geo.top0 += dy;
                geo.top1 += dy;
            }
            drawSystems (g, parts, sys, s, s + 1 == L.systems.size(), st, nullptr, margin);
        }
        if (pages.size() > 1)
        {
            g.setColour (st.faint);
            g.setFont (juce::Font (juce::FontOptions (1.3f * sp)));
            g.drawText (juce::String ((int) p + 1) + " / " + juce::String ((int) pages.size()),
                        juce::Rectangle<float> (0.0f, (float) pageH - margin, (float) pageW, 1.6f * sp),
                        juce::Justification::centred, false);
        }
        out.push_back (img);
    }
    return out;
}

// ---------------------------------------------------------------- track ----
StaffGeom trackGeom (const Score& score, juce::Rectangle<float> area)
{
    StaffGeom geo;
    geo.grand = score.grand;
    geo.clef = score.clef;
    geo.sp = std::clamp (area.getHeight() / (score.grand ? 20.0f : 10.0f), 3.0f, 9.0f);
    const float block = score.grand ? 15.0f * geo.sp : 4.0f * geo.sp;
    geo.top0 = area.getCentreY() - block * 0.5f + (score.grand ? 0.0f : 0.5f * geo.sp);
    geo.top1 = geo.top0 + 11.0f * geo.sp;
    if (score.hasLyrics())   // at the strip's top, over the staff
        geo.lyricY = area.getY() + std::max (5.0f, 0.75f * std::max (8.0f, 1.35f * geo.sp));
    return geo;
}

namespace
{
/** One position of a bar in the dedicated track: the room its glyphs need at
    the least (minAcc before the head: the accidentals; minRoom from the head
    on: the head or a second's two, the dot, the flag, a margin), and the room
    it gets when the bar is spaced as on the page (acc, room: three quarters of
    the page's, never under the least). */
struct TrackSlot { double pos = 0.0; float minAcc = 0.0f, minRoom = 0.0f, acc = 0.0f, room = 0.0f; };
struct TrackSlots
{
    std::vector<TrackSlot> slots;
    float width = 0.0f;     // spaced as on the page (tighter), bar line to bar line
    bool onlyRest = true;   // a whole-bar rest (or nothing)
};

constexpr float kTrackLead = 0.6f, kTrackTail = 0.3f, kTrackPack = 0.75f;

/** Bar `index` of every track together (their notes line up). */
TrackSlots trackSlots (const std::vector<Score>& parts, size_t index, float sp)
{
    std::map<double, TrackSlot> m;
    TrackSlots s;
    for (const auto& part : parts)
    {
        if (index >= part.bars.size()) continue;
        for (const auto& e : part.bars[index].events)
        {
            if (e.wholeBarRest) continue;
            s.onlyRest = false;
            int accs = 0;
            for (const auto& n : e.notes) if (n.accidental != 0) ++accs;
            bool second = false;
            for (size_t k = 1; k < e.notes.size(); ++k)
                if (e.notes[k].step - e.notes[k - 1].step == 1) second = true;
            const bool flag = e.value >= 8 && ! e.rest;
            const float minAcc = accs == 0 ? 0.0f : (accs == 1 ? 1.35f : 2.45f) * sp;
            const float minRoom = (e.rest ? 1.2f * sp : headW (sp) * (second ? 2.0f : 1.0f))
                                  + (e.dotted ? 0.75f * sp : 0.0f) + (flag ? 0.7f * sp : 0.0f) + 0.45f * sp;
            const float pageAcc = accs == 0 ? 0.0f : (accs == 1 ? 1.4f : 2.5f) * sp;
            const float pageRoom = valueWidth (e.value, sp) + (e.dotted ? 0.6f * sp : 0.0f)
                                   + (second ? headW (sp) : 0.0f) + (flag ? 0.6f * sp : 0.0f);
            auto& t = m[std::round (e.pos * 1e6) / 1e6];
            t.minAcc = std::max (t.minAcc, minAcc);
            t.minRoom = std::max (t.minRoom, minRoom);
            t.acc = std::max (t.acc, std::max (minAcc, kTrackPack * pageAcc));
            t.room = std::max (t.room, std::max (minRoom, kTrackPack * pageRoom));
        }
    }
    s.width = kTrackLead * sp;
    for (auto& [pos, t] : m)
    {
        t.pos = pos;
        s.width += t.acc + t.room;
        s.slots.push_back (t);
    }
    s.width += kTrackTail * sp;
    if (s.onlyRest) s.width = 4.0f * sp;
    return s;
}

/** Whether the bar's notes, each at its time in a bar `width` wide, keep
    clear of each other (the first one's accidentals may lean over the bar
    line, as they did before). */
bool fitsInTime (const TrackSlots& s, float width, double quartersPerBar, float sp)
{
    if (s.onlyRest) return width >= 1.6f * sp;   // the whole rest alone
    float end = -std::numeric_limits<float>::max();
    for (const auto& t : s.slots)
    {
        const float x = (float) (t.pos / quartersPerBar) * width;
        if (x - t.minAcc < end - 1e-3f) return false;
        end = x + t.minRoom;
    }
    return end <= width + 0.2f * sp;
}
} // namespace

TrackLayout trackLayout (const std::vector<Score>& parts, const std::function<float (double)>& timeToX,
                         double t0, double t1, float sp)
{
    TrackLayout L;
    if (parts.empty() || ! (sp > 0.0f)) return L;
    const auto& lead = parts.front();
    const double qpb = lead.quartersPerBar > 0.0 ? lead.quartersPerBar : 4.0;
    const float xl = timeToX (t0), xr = timeToX (t1);
    const float gapW = std::max (4.0f * sp, 24.0f);
    float cursor = -std::numeric_limits<float>::max();   // no bar starts left of it
    float prevEnd = 0.0f;
    bool drawn = false, skipping = false;
    auto addGap = [&] (float a, float b)
    {
        if (b > xl && a < xr) L.gaps.emplace_back (a, b);
    };
    // From the first bar, even far left of the view, so panning keeps the same bars.
    for (size_t i = 0; i < lead.bars.size(); ++i)
    {
        const auto& b = lead.bars[i];
        const float x0 = timeToX (b.t0), x1 = timeToX (b.t1);
        if (drawn && x0 < cursor - 0.01f)   // under the crowded bar before it, or in its gap
        {
            skipping = true;
            if (x1 >= xl && x0 <= xr) ++L.skipped;
            continue;
        }
        if (skipping) addGap (prevEnd, x0);
        skipping = false;
        if (x0 > xr) break;
        const auto slots = trackSlots (parts, i, sp);
        const float natural = std::max (0.0f, x1 - x0);
        BarPlace bp;
        bp.scoreBar = (int) i;
        bp.x0 = x0;
        if (fitsInTime (slots, natural, qpb, sp))
        {
            // Inside a bar the time is even (anchors sit on bar lines).
            bp.x1 = x1;
            bp.posX = { { 0.0, x0 }, { qpb, x1 } };
            cursor = x1;
        }
        else
        {
            // Spaced as on the page: stretched over its time, or wider than it.
            const float w = std::max (natural, slots.width);
            const float scale = w / std::max (1e-3f, slots.width);
            bp.x1 = x0 + w;
            float cx = x0 + kTrackLead * sp * scale;
            for (const auto& t : slots.slots)
            {
                bp.posX.emplace_back (t.pos, cx + t.acc * scale);
                cx += (t.acc + t.room) * scale;
            }
            bp.posX.emplace_back (qpb, bp.x1);
            cursor = w > natural + 0.5f ? bp.x1 + gapW : x1;
        }
        prevEnd = bp.x1;
        drawn = true;
        if (bp.x1 >= xl) L.bars.push_back (std::move (bp));
    }
    if (skipping) addGap (prevEnd, prevEnd + gapW);   // the score ends under the last bar's gap
    return L;
}

namespace
{
void drawTrackWith (juce::Graphics& g, const Score& score, const TrackLayout& layout, juce::Rectangle<float> area,
                    const Style& stIn, Hits* hits)
{
    if (hits != nullptr) hits->clear();
    const auto geo = trackGeom (score, area);
    auto st = stIn;
    // Bar numbers only where there is room for them.
    if (! layout.bars.empty())
    {
        const float w = (layout.bars.front().x1 - layout.bars.front().x0);
        st.barNumbers = w > 3.0f * geo.sp;
    }
    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (area.toNearestInt());
    drawSystem (g, score, geo, layout.bars, area.getX(), area.getRight(), false, false, st, hits, 0, false, layout.gaps);
}
} // namespace

void drawTrack (juce::Graphics& g, const Score& score, const BarMap& map, juce::Rectangle<float> area,
                const std::function<float (double)>& timeToX, double t0, double t1, const Style& st, Hits* hits)
{
    juce::ignoreUnused (map);
    const std::vector<Score> one { score };
    drawTrackWith (g, score, trackLayout (one, timeToX, t0, t1, trackGeom (score, area).sp), area, st, hits);
}

std::vector<juce::Rectangle<float>> trackAreas (const std::vector<Score>& parts, juce::Rectangle<float> area)
{
    std::vector<juce::Rectangle<float>> out;
    float total = 0.0f;
    for (const auto& p : parts) total += p.grand ? 2.0f : 1.0f;
    if (total <= 0.0f) return out;
    float y = area.getY();
    for (const auto& p : parts)
    {
        const float h = area.getHeight() * (p.grand ? 2.0f : 1.0f) / total;
        out.push_back ({ area.getX(), y, area.getWidth(), h });
        y += h;
    }
    return out;
}

void drawTracks (juce::Graphics& g, const std::vector<Score>& parts, const BarMap& map, juce::Rectangle<float> area,
                 const std::function<float (double)>& timeToX, double t0, double t1, const Style& st, Hits* hits)
{
    if (hits != nullptr) hits->clear();
    juce::ignoreUnused (map);
    const auto areas = trackAreas (parts, area);
    // One layout for every track, so their bars line up (the largest staff's room).
    float sp = 0.0f;
    for (size_t p = 0; p < parts.size() && p < areas.size(); ++p)
        sp = std::max (sp, trackGeom (parts[p], areas[p]).sp);
    const auto layout = trackLayout (parts, timeToX, t0, t1, sp);
    for (size_t p = 0; p < parts.size() && p < areas.size(); ++p)
    {
        Hits mine;
        drawTrackWith (g, parts[p], layout, areas[p], st, hits != nullptr ? &mine : nullptr);
        if (hits == nullptr) continue;
        const int base = (int) hits->systems.size();
        for (auto b : mine.bars)
        {
            b.system += base;
            hits->bars.push_back (std::move (b));
        }
        hits->notes.insert (hits->notes.end(), mine.notes.begin(), mine.notes.end());
        hits->systems.insert (hits->systems.end(), mine.systems.begin(), mine.systems.end());
    }
}

void drawPlayButton (juce::Graphics& g, juce::Rectangle<float> box, bool playing, bool hover, const Style& st)
{
    const auto r = box.reduced (0.5f);
    g.setColour (st.background.interpolatedWith (st.ink, hover ? 0.25f : 0.12f).withAlpha (0.92f));
    g.fillEllipse (r);
    g.setColour ((playing ? st.selected : st.ink).withAlpha (hover ? 1.0f : 0.8f));
    g.drawEllipse (r, 1.0f);
    const auto c = r.getCentre();
    const float s = r.getWidth() * 0.22f;
    if (playing)
        g.fillRect (juce::Rectangle<float> (c.x - s, c.y - s, 2.0f * s, 2.0f * s));
    else
    {
        juce::Path tri;
        tri.addTriangle (c.x - 0.8f * s, c.y - 1.15f * s, c.x - 0.8f * s, c.y + 1.15f * s, c.x + 1.3f * s, c.y);
        g.fillPath (tri);
    }
}

// ---------------------------------------------------------- spectrogram ----
bool noteInRow (const Sheet& sheet, const Note& n, int rowChannel)
{
    if (rowChannel < 0 || n.part < 0 || n.part >= (int) sheet.parts.size()) return true;
    const int ch = sheet.parts[(size_t) n.part].channel;
    return ch < 0 || ch == rowChannel;
}

juce::Rectangle<float> overlayNoteBox (const Note& n, const juce::Rectangle<int>& row,
                                       const std::function<float (double)>& timeToX,
                                       const std::function<float (double hz, const juce::Rectangle<int>& row)>& freqToY)
{
    const double q = std::pow (2.0, 1.0 / 24.0);
    const double f = n.frequency();
    const float x0 = timeToX (n.start), x1 = std::max (x0 + 2.0f, timeToX (n.end));
    float yTop = freqToY (f * q, row), yBot = freqToY (f / q, row);
    if (yBot - yTop < 4.0f)
    {
        const float c = (yTop + yBot) * 0.5f;
        yTop = c - 2.0f;
        yBot = c + 2.0f;
    }
    return { x0, yTop, x1 - x0, yBot - yTop };
}

void drawOverlay (juce::Graphics& g, const Sheet& sheet, juce::Rectangle<int> plot,
                  const std::vector<juce::Rectangle<int>>& rows, const std::function<float (double)>& timeToX,
                  const std::function<float (double hz, const juce::Rectangle<int>& row)>& freqToY,
                  double t0, double t1, int selectedNote, int selectedBar, const std::vector<int>& rowChannels,
                  const std::vector<int>& alsoSelected)
{
    const BarMap map (sheet.tempo);
    const double b0 = std::floor (map.barAt (t0)), b1 = std::ceil (map.barAt (t1));
    const bool barsFit = (b1 - b0) < (double) plot.getWidth() / 6.0;
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    for (size_t ri = 0; ri < rows.size(); ++ri)
    {
        const auto& rowIn = rows[ri];
        const int rowChannel = ri < rowChannels.size() ? rowChannels[ri] : -1;
        const auto row = rowIn.getIntersection (plot);
        if (row.isEmpty()) continue;
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (row);
        if (selectedBar != INT_MIN)
        {
            const float x0 = timeToX (map.timeOfBar (selectedBar)), x1 = timeToX (map.timeOfBar (selectedBar + 1));
            g.setColour (juce::Colour (0x3340a0ff));
            g.fillRect (juce::Rectangle<float> (x0, (float) row.getY(), x1 - x0, (float) row.getHeight()));
        }
        if (barsFit)
        {
            const bool labels = (b1 - b0) < (double) plot.getWidth() / 28.0;
            for (double b = b0; b <= b1; b += 1.0)
            {
                const float x = timeToX (map.timeOfBar (b));
                g.setColour (juce::Colours::white.withAlpha (0.28f));
                g.drawVerticalLine ((int) std::lround (x), (float) row.getY(), (float) row.getBottom());
                if (labels)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.6f));
                    g.drawText (juce::String ((int) b + 1), juce::Rectangle<float> (x + 2.0f, (float) row.getY() + 1.0f, 30.0f, 12.0f),
                                juce::Justification::centredLeft, false);
                }
            }
        }
        for (const auto& n : sheet.notes)
        {
            if (n.end < t0 || n.start > t1 || ! noteInRow (sheet, n, rowChannel)) continue;
            const double f = n.frequency();
            const juce::Rectangle<float> r = overlayNoteBox (n, rowIn, timeToX, freqToY);
            const float x0 = r.getX(), x1 = r.getRight(), yTop = r.getY();
            const bool sel = n.id == selectedNote
                             || std::find (alsoSelected.begin(), alsoSelected.end(), n.id) != alsoSelected.end();
            // Window > Configuration (issue #234): the notes' and the picked notes' colours.
            const auto& look = sc::look::get();
            g.setColour (sel ? look.selectedNote.withAlpha ((juce::uint8) 0x80) : look.notes.withAlpha ((juce::uint8) 0x55));
            g.fillRect (r);
            g.setColour (sel ? look.selectedNote : look.notes.withAlpha ((juce::uint8) 0xc0));
            g.drawRect (r, sel ? 2.0f : 1.0f);
            if (x1 - x0 >= 16.0f || sel)
            {
                g.setColour (sel ? look.selectedNote.interpolatedWith (juce::Colours::white, 0.5f) : juce::Colours::white.withAlpha (0.85f));
                // The picked note also says its frequency.
                const auto label = sel ? noteName (n.midi, sheet.display.spelling) + "  " + juce::String (f, 1) + " Hz"
                                       : noteName (n.midi, sheet.display.spelling);
                g.drawText (label, juce::Rectangle<float> (x0 + 1.0f, yTop - 13.0f, sel ? 120.0f : 60.0f, 12.0f),
                            juce::Justification::centredLeft, false);
            }
        }
    }
}
} // namespace sc::music::draw
