// Issue #252: a Line selection that goes on past the view's start (or a bar
// close to it) was painted over the frequency axis: the bars, their handles
// and the line were clipped to the channel row, which spans the axis strip.
// They are now clipped to the plot, like the rest of the selection.

namespace line252
{
    /** SC_LINE252_SNAPSHOT=<folder>: the spectrogram's pictures are written there. */
    static juce::Image render (SpectralView& v, const juce::String& name)
    {
        juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
        {
            juce::Graphics g (img);
            v.paint (g);
        }
        const auto dir = juce::SystemStats::getEnvironmentVariable ("SC_LINE252_SNAPSHOT", {});
        if (dir.isNotEmpty())
        {
            juce::File (dir).createDirectory();
            juce::FileOutputStream out (juce::File (dir).getChildFile (name + ".png"));
            if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
        }
        return img;
    }

    /** The pixels of `area` that differ between two pictures. */
    static int differingPixels (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
    {
        int n = 0;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) ++n;
        return n;
    }
}

static void testLineSelectionOverAxis252()
{
    using namespace line252;
    // Silence: the spectrogram is one colour, so anything drawn over it shows.
    const juce::File wav = makeTempFile ("line252.wav");
    writeWav (wav, 1, 8000.0, 40000, [] (int, int64_t, double) { return 0.0f; });
    Application app;
    CHECK (app.openFile (wav), "#252: wav opened");
    auto* d = app.doc();
    if (d == nullptr) { wav.deleteFile(); return; }
    const bool axisRightBefore = app.settings.trackAxisOnRight;

    SpectralView view (app);
    view.setSize (600, 300);
    view.setVisibleChannels ({ 0 });
    view.setSettings (app.settings);
    view.setViewRange (1.0, 4.0);

    // A line from before the view's start (0.2 s) into it, and a point just
    // inside the start (its caps and its point reach a few pixels left of it).
    const std::vector<SpectralShape::LineBar> bars {
        SpectralShape::lineBarFor (0.2, 600.0, 0.30), SpectralShape::lineBarFor (1.01, 1500.0, 0.30),
        SpectralShape::lineBarFor (2.0, 2500.0, 0.30), SpectralShape::lineBarFor (3.0, 1200.0, 0.30) };
    auto setLine = [&] (bool on)
    {
        d->spectralSel.clear();
        if (on) d->spectralSel.addLine (bars, false);
        app.refreshSpectralSelectionUI();
        view.setSelection (app.selection);
    };

    for (const bool axisRight : { false, true })
    {
        app.settings.trackAxisOnRight = axisRight;
        view.setSettings (app.settings);
        view.resized();
        const auto pr = view.plotRect();
        const auto axis = axisRight ? juce::Rectangle<int> (pr.getRight(), 0, view.getWidth() - pr.getRight(), view.getHeight())
                                    : juce::Rectangle<int> (0, 0, pr.getX(), view.getHeight());
        CHECK (axis.getWidth() > 10, juce::String ("#252: the axis strip is on the ") + (axisRight ? "right" : "left"));
        const juce::String side = axisRight ? "right" : "left";
        if (axisRight)
            view.setViewRange (0.0, 2.9);   // the line goes on past the view's end (3 s)

        // Line tool: the bars, their handles and the line through the points.
        app.setSelectionTool (SpectralSelMode::Line);
        setLine (false);
        const auto none = render (view, "line-none-" + side);
        setLine (true);
        const auto line = render (view, "line-tool-" + side);
        CHECK (differingPixels (none, line, pr) > 200, "#252: the line shows in the plot (" + side + " axis)");
        CHECK (differingPixels (none, line, axis) == 0, "#252: nothing of the line is painted over the axis (" + side + ")");

        // Another tool: the line's area and its border only.
        app.setSelectionTool (SpectralSelMode::Marquee);
        setLine (false);
        const auto none2 = render (view, "marquee-none-" + side);
        setLine (true);
        const auto area = render (view, "marquee-line-" + side);
        CHECK (differingPixels (none2, area, pr) > 200, "#252: the selected area shows in the plot (" + side + " axis)");
        CHECK (differingPixels (none2, area, axis) == 0, "#252: its border is not painted over the axis (" + side + ")");

        view.setViewRange (1.0, 4.0);
    }

    app.settings.trackAxisOnRight = axisRightBefore;
    setLine (false);
    wav.deleteFile();
}
