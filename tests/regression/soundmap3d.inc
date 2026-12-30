// The Sound Map panel: a phone's sound map in 3D (include/SoundMapPanel.h).
// The map is written here by the phone's own code (scm::smap::SoundMapProject: save,
// stampDocument, exportPlan, writeExportZip), so the panel opens what the phone
// exports: the ZIP and what it holds, the views' geometry, the values and the
// colours, picking a take, opening it, and analysing a reverberation take; then
// issue #146: a dock panel, the list's menu, its separator, the Surface and the
// choices' tooltips.

namespace soundmap3d_tests
{
/** A sound map as the phone writes it, under `dir`: 8 tags on a 3 m circle 1.5 m up (the tag
    centres' height set: z = 0 at the floor), facing its centre; takes P1-P4 (map points),
    P5 (background), P6 (reverberation: a 3 s sweep heard in a room of T = 0.6 s with one
    reflection 12.5 ms after the direct sound), P7 (no position), P8 (pending, no WAV). P2's
    WAV is kept outside the map's folder (the ZIP puts it in points/). */
static scm::smap::SoundMapProject makeProject (const juce::File& dir, const juce::String& name, double rate, double t60)
{
    using namespace scm::smap;
    SoundMapProject p;
    p.folder = dir.getChildFile (name);
    p.folder.deleteRecursively();
    p.folder.getChildFile ("points").createDirectory();
    p.name = name;
    p.settings.tagCentreHeightCm = 150.0;
    p.settings.sweepSeconds = 3.0;
    p.settings.sweepSilenceSeconds = 3.0;
    p.map.built = true;
    p.map.radius = 3.0;
    for (int i = 0; i < 8; ++i)
    {
        const double a = juce::MathConstants<double>::twoPi * i / 8.0;
        const Vec3 z { -std::cos (a), -std::sin (a), 0.0 }, y { 0.0, 0.0, 1.0 }, x = y.cross (z);
        p.map.tags[i] = Pose { Mat3::fromColumns (x, y, z), Vec3 { 3.0 * std::cos (a), 3.0 * std::sin (a), 1.5 } };
    }

    const auto levels = [] (double base)
    {
        BandLevels l;
        l.centresHz = { 501.187, 1000.0, 1995.26 };
        l.db = { base + 2.0, base, base - 3.0 };
        l.unit = "dB-SPL";
        l.lzeq = base + 5.0;
        l.laeq = base + 1.0;
        l.seconds = 10.0;
        l.calibrated = true;
        l.sampleRate = 48000.0;
        return l;
    };
    const auto add = [&p] (int n, PointKind k, Vec3 at, bool located)
    {
        MapPoint q;
        q.number = n;
        q.kind = k;
        q.pending = false;
        q.wav = "points/P" + juce::String (n).paddedLeft ('0', 3) + ".wav";
        q.located = located;
        q.position = located ? at : Vec3 {};
        q.before.ok = q.after.ok = located;   // both pictures gave its position: checked
        q.before.mic = q.after.mic = q.position;
        q.sigmaM = 0.004;
        q.time = juce::Time (2026, 11, 7, 10, n, 0);
        p.points.push_back (q);
        return &p.points.back();
    };
    add (1, PointKind::Point, { 0.0, 0.0, 1.2 }, true)->levels = levels (70.0);
    add (2, PointKind::Point, { 1.0, 0.0, 1.2 }, true)->levels = levels (74.0);
    add (3, PointKind::Point, { 0.0, 1.0, 1.2 }, true)->levels = levels (66.0);
    add (4, PointKind::Point, { -1.0, -1.0, 1.6 }, true)->levels = levels (72.0);
    add (5, PointKind::Background, { 0.5, 0.5, 1.2 }, true)->levels = levels (40.0);
    add (6, PointKind::Reverb, { 1.5, 0.5, 1.2 }, true);
    add (7, PointKind::Point, {}, false)->levels = levels (71.0);
    auto* pending = add (8, PointKind::Point, {}, false);
    pending->pending = true;
    pending->wav = {};

    // the reverberation take: the sweep played in the room, the take started 1 s before it
    std::vector<float> room ((size_t) (1.2 * rate));
    juce::Random rng (2026);
    for (size_t i = 0; i < room.size(); ++i)
        room[i] = (float) (0.05 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-6.9078 * (double) i / rate / t60));
    room[0] = 1.0f;
    room[(size_t) (0.0125 * rate)] += 0.6f;
    const auto sweep = sc::room::makeSweep (p.settings.sweep(), rate);
    int order = 1;
    while (((size_t) 1 << order) < sweep.size() + room.size()) ++order;
    const size_t m = (size_t) 1 << order;
    std::vector<float> a (2 * m, 0.0f), b (2 * m, 0.0f);
    std::copy (sweep.begin(), sweep.end(), a.begin());
    std::copy (room.begin(), room.end(), b.begin());
    {
        juce::dsp::FFT fft (order);
        fft.performRealOnlyForwardTransform (a.data(), false);
        fft.performRealOnlyForwardTransform (b.data(), false);
        for (size_t k = 0; k < m; ++k)
        {
            const float re = a[2 * k] * b[2 * k] - a[2 * k + 1] * b[2 * k + 1], im = a[2 * k] * b[2 * k + 1] + a[2 * k + 1] * b[2 * k];
            a[2 * k] = re;
            a[2 * k + 1] = im;
        }
        fft.performRealOnlyInverseTransform (a.data());
    }

    for (auto& q : p.points)
    {
        if (q.pending) continue;
        std::vector<std::vector<float>> take (1);
        if (q.kind == PointKind::Reverb)
        {
            take[0].assign ((size_t) (1.0 * rate), 0.0f);
            take[0].insert (take[0].end(), a.begin(), a.begin() + (std::ptrdiff_t) (6.5 * rate));
        }
        else
        {
            take[0].resize ((size_t) (0.25 * rate));
            for (size_t i = 0; i < take[0].size(); ++i) take[0][i] = (float) (0.1 * std::sin (0.13 * (double) i));
        }
        auto wav = p.file (q.wav);
        if (q.number == 2)   // kept outside the map on the phone: an absolute path
        {
            wav = dir.getChildFile ("elsewhere").getChildFile ("P002.wav");
            wav.getParentDirectory().createDirectory();
            q.wav = wav.getFullPathName();
        }
        FileDoc d;
        d.engine.initNew (1, rate, &take);
        p.stampDocument (d, q);
        d.engine.saveFileAs (wav);
        if (q.kind == PointKind::Reverb)
        {
            juce::String err;
            q.reverb = SoundMapProject::measureReverb (wav, p.settings.sweep(), err);
        }
    }
    juce::String err;
    p.save (err);
    return p;
}

static juce::File exportZip (const scm::smap::SoundMapProject& p, const juce::File& zip)
{
    juce::String err;
    scm::smap::SoundMapProject::writeExportZip (p.exportPlan(), false, false, zip, err);
    return zip;
}

static bool closeColour (juce::Colour a, juce::Colour b, int tolerance)
{
    return std::abs ((int) a.getRed() - (int) b.getRed()) <= tolerance && std::abs ((int) a.getGreen() - (int) b.getGreen()) <= tolerance
        && std::abs ((int) a.getBlue() - (int) b.getBlue()) <= tolerance;
}
} // namespace soundmap3d_tests

static void testSoundMap3D()
{
    using namespace soundmap3d_tests;
    using scm::smap::PointKind;
    using Q = sc::soundmap::Quantity;
    const int assertsBefore = scAssertCounter().count.load();
    const double rate = 48000.0, t60 = 0.6;

    const juce::File root = makeTempFile ("soundmap3d");
    root.deleteRecursively();
    root.createDirectory();
    auto project = makeProject (root.getChildFile ("phone"), "hall-map", rate, t60);
    const auto* reverbPoint = project.point (6);
    CHECK (reverbPoint != nullptr && ! reverbPoint->reverb.empty(), "soundmap3d: the phone's code measured the reverberation take");

    const juce::File downloads = root.getChildFile ("downloads");
    downloads.createDirectory();
    const juce::File zip = exportZip (project, downloads.getChildFile ("hall-map.zip"));
    CHECK (zip.existsAsFile(), "soundmap3d: the phone's export wrote the ZIP");

    // ---- the ZIP
    CHECK (sc::soundmap::isSoundMapZip (zip), "soundmap3d: the export is recognised as a sound map");
    {
        const juce::File other = downloads.getChildFile ("other.zip");
        juce::ZipFile::Builder b;
        const juce::String text ("not a map");
        b.addEntry (std::make_unique<juce::MemoryInputStream> (text.toRawUTF8(), text.getNumBytesAsUTF8(), true), 9, "notes/readme.txt", juce::Time());
        {
            juce::FileOutputStream out (other);
            b.writeToStream (out, nullptr);
        }
        CHECK (! sc::soundmap::isSoundMapZip (other), "soundmap3d: a ZIP without project.json is not a map");
        juce::String err;
        CHECK (sc::soundmap::mapFolderFor (other, err) == juce::File() && err.contains ("no sound map"),
               "soundmap3d: and opening it says so: " + err);
        CHECK (! sc::soundmap::isSoundMapZip (root.getChildFile ("phone").getChildFile ("hall-map").getChildFile ("project.json")),
               "soundmap3d: a project.json is not a ZIP");
    }

    // ---- the viewer on the ZIP
    SoundMapViewer v;
    v.setSize (1240, 800);
    CHECK (v.openMap (zip), "soundmap3d: the ZIP opens: " + v.statusText());
    const auto* pr = v.project();
    CHECK (pr != nullptr && pr->name == "hall-map" && pr->map.tags.size() == 8, "soundmap3d: the map and its 8 tags are read");
    const juce::File unpacked = downloads.getChildFile ("hall-map").getChildFile ("hall-map");
    CHECK (v.mapFolder() == unpacked && unpacked.getChildFile ("project.json").existsAsFile(),
           "soundmap3d: unpacked beside the ZIP, in a folder named after it: " + v.mapFolder().getFullPathName());
    CHECK (v.numRows() == 7, "soundmap3d: the list holds every finished take, pending ones left out (" + juce::String (v.numRows()) + ")");
    CHECK (v.statusText().contains ("8 tags") && v.statusText().contains ("1 take has no position") && v.statusText().contains ("1 reverberation"),
           "soundmap3d: the status counts the tags and the takes: " + v.statusText());
    if (pr != nullptr)
    {
        const auto* p2 = v.project()->points.data() + 1;
        CHECK (p2->number == 2 && sc::soundmap::takeFile (*pr, *p2) == unpacked.getChildFile ("points").getChildFile ("P002.wav"),
               "soundmap3d: a take kept outside the map on the phone is found in points/");
        CHECK (sc::soundmap::takeFile (*pr, pr->points[0]) == unpacked.getChildFile ("points").getChildFile ("P001.wav"),
               "soundmap3d: the takes' WAVs are where project.json says");
    }
    // the same ZIP again: the same folder; another map under the same ZIP name: a new folder
    {
        SoundMapViewer again;
        CHECK (again.openMap (zip) && again.mapFolder() == unpacked, "soundmap3d: the same ZIP opens the folder unpacked before");
        // the phone's map with one take less (its folder copied: no new recordings)
        const auto copy = root.getChildFile ("phone2").getChildFile ("hall-map");
        root.getChildFile ("phone").getChildFile ("hall-map").copyDirectoryTo (copy);
        juce::String err;
        auto changed = scm::smap::SoundMapProject::load (copy, err);
        CHECK (changed.has_value(), "soundmap3d: the phone's map reads back: " + err);
        if (! changed) return;
        changed->points.pop_back();
        changed->save (err);
        exportZip (*changed, zip);
        CHECK (again.openMap (zip) && again.mapFolder() == downloads.getChildFile ("hall-map (2)").getChildFile ("hall-map"),
               "soundmap3d: a different map under that name unpacks beside it: " + again.mapFolder().getFullPathName());
        juce::String err2;
        CHECK (sc::soundmap::mapFolderFor (unpacked.getChildFile ("project.json"), err2) == unpacked
                   && sc::soundmap::mapFolderFor (downloads.getChildFile ("hall-map"), err2) == unpacked,
               "soundmap3d: a map's project.json or folder opens it too");
    }

    // ---- the floor when the tag centres' height is not set (z = 0 at their centres then)
    {
        using namespace scm::smap;
        juce::String err;
        auto bare = SoundMapProject::load (root.getChildFile ("phone").getChildFile ("hall-map"), err);
        CHECK (bare.has_value(), "soundmap3d: the phone's map reads back for the floor: " + err);
        if (! bare) return;
        bare->settings.tagCentreHeightCm = 0.0;
        const auto upright = bare->map.tags;
        const double boardHalf = 0.625 * bare->settings.tagSizeMm / 1000.0;
        const auto floorOf = [&root, &bare] (const juce::String& name)
        {
            bare->folder = root.getChildFile ("floors").getChildFile (name);
            bare->folder.createDirectory();
            juce::String e;
            bare->save (e);
            SoundMapViewer f;
            f.setSize (800, 600);
            return f.openMap (bare->folder) ? f.view().scene().floorZ : 1e9;
        };
        // every tag face up on the floor, on the 3 m circle (the takes stay 1.2-1.6 m above them)
        const auto lay = [&bare] (int id)
        {
            const double a = juce::MathConstants<double>::twoPi * id / 8.0;
            bare->map.tags[id] = Pose { Mat3::fromColumns ({ std::cos (a), std::sin (a), 0.0 }, { -std::sin (a), std::cos (a), 0.0 }, { 0.0, 0.0, 1.0 }),
                                        Vec3 { 3.0 * std::cos (a), 3.0 * std::sin (a), 0.0 } };
        };
        for (int id = 0; id < 8; ++id) lay (id);
        const double flat = floorOf ("flat");
        CHECK (flat == 0.0, "soundmap3d: tags lying face up are on the grid, as in the phone's Side view (floor " + juce::String (flat, 3) + ")");
        // one of them upright, its centre on the circle at the same height: the floor is not known
        bare->map.tags[3] = Pose { Mat3::fromColumns ({ 0.0, 1.0, 0.0 }, { 0.0, 0.0, 1.0 }, { 1.0, 0.0, 0.0 }), bare->map.tags[3].t };
        const double mixed = floorOf ("mixed");
        CHECK (std::abs (mixed - (-boardHalf - 0.1)) < 1e-9,
               "soundmap3d: with an upright tag the grid goes 10 cm under its board's lowest corner (" + juce::String (mixed, 3) + ")");
        // all upright (the test map's tags, their centres at z = 0): the same
        for (const auto& [id, pose] : upright) bare->map.tags[id] = Pose { pose.R, Vec3 { pose.t.x, pose.t.y, 0.0 } };
        const double standing = floorOf ("upright");
        CHECK (std::abs (standing - (-boardHalf - 0.1)) < 1e-9,
               "soundmap3d: upright tags: the grid 10 cm under their boards (" + juce::String (standing, 3) + ")");
    }

    // ---- what colours the points
    CHECK (v.quantity() == Q::T20 && v.band() == 1000.0, "soundmap3d: a map with reverberation takes opens on their T20 at 1 kHz");
    CHECK (v.bands() == std::vector<double> ({ 0.0, 63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0 })
               || (v.bands().size() >= 4 && v.bands().front() == 0.0),
           "soundmap3d: the reverberation bands: the whole response and the octaves (" + juce::String ((int) v.bands().size()) + ")");
    const auto row = [&v] (int number)
    {
        for (int r = 0; r < v.numRows(); ++r)
            if (v.cellText (r, 1) == "P" + juce::String (number).paddedLeft ('0', 3)) return r;
        return -1;
    };
    const auto* k1 = scm::smap::SoundMapProject::reverbBandFor (*reverbPoint, 1000.0);
    CHECK (k1 != nullptr && std::abs (k1->t20 - t60) < 0.06, "soundmap3d: the room's T20 at 1 kHz is 0.6 s");
    if (k1 != nullptr)
        CHECK (v.cellText (row (6), 7) == juce::String (k1->t20, 2) + (k1->t20Ok ? "" : " ?"),
               "soundmap3d: the list shows the take's T20: " + v.cellText (row (6), 7));
    CHECK (v.cellText (row (1), 7) == "-" && v.cellText (row (7), 3) == "-", "soundmap3d: no T20 for a map point, no position for P7");
    CHECK (v.cellText (row (2), 3) == "1.00" && v.cellText (row (4), 5) == "1.60" && v.cellText (row (1), 6) == "4",
           "soundmap3d: positions in metres, uncertainty in mm");

    v.setQuantity (Q::Level);
    CHECK (v.band() == 1000.0 && v.bands().front() == -1.0 && v.bands()[1] == 0.0,
           "soundmap3d: levels keep the 1 kHz band and offer LAeq and LZeq first");
    CHECK (v.cellText (row (2), 7) == "74.0" && v.cellText (row (6), 7) == "-",
           "soundmap3d: a map point's level in the band; none for the reverberation take: " + v.cellText (row (2), 7));
    v.setBand (-1.0);
    CHECK (v.cellText (row (2), 7) == "75.0", "soundmap3d: LAeq: " + v.cellText (row (2), 7));
    {
        const auto& s = v.view().scene();
        CHECK (s.lo == 67.0 && s.hi == 75.0, "soundmap3d: the colour scale spans the map points, not the background ("
                                                 + juce::String (s.lo) + " .. " + juce::String (s.hi) + ")");
        CHECK (s.unit == "dB-SPL" && s.floorZ == 0.0 && s.points.size() == 6 && s.tags.size() == 8,
               "soundmap3d: the scene: unit, floor at z = 0, six takes with a position, eight tags");
    }
    v.setQuantity (Q::Reflection);
    const auto* whole = scm::smap::SoundMapProject::reverbBandFor (*reverbPoint, 0.0);
    CHECK (whole != nullptr && whole->hasReflection && std::abs (whole->reflectionMs - 12.5) < 0.2,
           "soundmap3d: the phone found the reflection 12.5 ms after the direct sound");
    if (whole != nullptr)
        CHECK (v.cellText (row (6), 7) == juce::String (whole->reflectionDb, 1) && v.bands().size() == 1,
               "soundmap3d: the strongest reflection, whatever the band: " + v.cellText (row (6), 7));
    v.select (6);
    CHECK (v.infoText().contains ("P006 (reverb)") && v.infoText().contains ("12.") && v.infoText().contains ("m more path")
               && v.infoText().contains ("points/P006.wav"),
           "soundmap3d: the chosen take's values in words: " + v.infoText());
    v.setQuantity (Q::T20);

    // ---- the 3D view: where things are drawn
    auto& view = v.view();
    CHECK (view.getWidth() > 300 && view.getHeight() > 300, "soundmap3d: the view has room");
    const auto at = [&view] (int n) { return view.screenPositionOf (n).value_or (juce::Point<float> (-1.0f, -1.0f)); };
    view.showPreset (SoundMap3DView::Preset::Top);
    CHECK (at (2).x > at (1).x + 20.0f && std::abs (at (2).y - at (1).y) < 1.0f && at (3).y < at (1).y - 20.0f,
           "soundmap3d: seen from above, x goes right and y up");
    view.showPreset (SoundMap3DView::Preset::Front);
    CHECK (at (2).x > at (1).x + 20.0f && at (4).y < at (1).y - 10.0f, "soundmap3d: from the front, x goes right and z up");
    view.showPreset (SoundMap3DView::Preset::Side);
    CHECK (at (3).x > at (1).x + 20.0f, "soundmap3d: from the side, y goes right");
    view.showPreset (SoundMap3DView::Preset::Perspective);
    for (int n : { 1, 2, 3, 4, 5, 6 })
        CHECK (view.getLocalBounds().toFloat().contains (at (n)), "soundmap3d: the whole map is in view: P" + juce::String (n));
    CHECK (! view.screenPositionOf (7).has_value(), "soundmap3d: a take without a position is not drawn");
    CHECK (view.pointAt (at (2)) == 2 && view.pointAt ({ 3.0f, 3.0f }) == -1, "soundmap3d: picking finds the point under the mouse");
    view.setPerspective (false);
    CHECK (view.pointAt (at (4)) == 4, "soundmap3d: and without perspective");
    view.setPerspective (true);
    view.onPointPicked (4);
    CHECK (v.selected() == 4 && view.selected() == 4 && v.infoText().startsWith ("P004"), "soundmap3d: a picked point is the chosen take");
    {
        sc::soundmap::Camera c;
        c.azimuthDeg = -90.0;
        c.elevationDeg = 90.0;
        c.distance = 10.0;
        CHECK (! c.project ({ 0.0, 0.0, 20.0 }, 400.0f, 400.0f).has_value(), "soundmap3d: a point behind the eye is not drawn");
        double depth = 0.0;
        const auto centre = c.project ({ 0.0, 0.0, 0.0 }, 400.0f, 400.0f, &depth);
        CHECK (centre && std::abs (centre->x - 200.0f) < 0.01f && std::abs (centre->y - 200.0f) < 0.01f && std::abs (depth - 10.0) < 1e-9,
               "soundmap3d: the target is at the centre, at the camera's distance");
    }
    v.setKindShown (PointKind::Reverb, false);
    CHECK (! view.screenPositionOf (6).has_value() && v.numRows() == 7, "soundmap3d: a hidden kind leaves the view, not the list");
    v.setKindShown (PointKind::Reverb, true);

    // not a check: SC_SOUNDMAP3D_SNAPSHOT=<folder> writes the window's content as PNGs (perspective, top)
    if (const auto out = juce::SystemStats::getEnvironmentVariable ("SC_SOUNDMAP3D_SNAPSHOT", {}); out.isNotEmpty())
    {
        juce::File (out).createDirectory();
        for (auto preset : { SoundMap3DView::Preset::Perspective, SoundMap3DView::Preset::Top })
        {
            view.showPreset (preset);
            juce::PNGImageFormat png;
            juce::FileOutputStream os (juce::File (out).getChildFile (preset == SoundMap3DView::Preset::Top ? "top.png" : "perspective.png"));
            if (os.openedOk()) { os.setPosition (0); os.truncate(); png.writeImageToStream (v.createComponentSnapshot (v.getLocalBounds()), os); }
        }
        // the Surface (issue #146): levels, horizontal from above and in perspective, then tilted
        v.setQuantity (Q::Level);
        v.setDisplay (sc::soundmap::Display::Surface);
        const auto write = [&v, &out] (const char* name)
        {
            juce::PNGImageFormat png;
            juce::FileOutputStream os (juce::File (out).getChildFile (name));
            if (os.openedOk()) { os.setPosition (0); os.truncate(); png.writeImageToStream (v.createComponentSnapshot (v.getLocalBounds()), os); }
        };
        v.showPreset (SoundMap3DView::Preset::Top);
        write ("surface-top.png");
        v.showPreset (SoundMap3DView::Preset::Perspective);
        write ("surface-perspective.png");
        v.setPlane ({ v.plane().centre, 60.0, 30.0, 0.3 });
        write ("surface-tilted.png");
        v.setPlane ({ v.plane().centre });   // horizontal and centred again
        v.setDisplay (sc::soundmap::Display::Points);
        v.setQuantity (Q::T20);
        view.showPreset (SoundMap3DView::Preset::Perspective);
    }

    // ---- drawn: the reverberation take in its colour (alone with a value: the middle of the scale)
    {
        view.showPreset (SoundMap3DView::Preset::Top);
        const auto img = v.createComponentSnapshot (v.getLocalBounds());
        const auto p6 = at (6) + view.getPosition().toFloat();
        const auto c = img.getPixelAt (juce::roundToInt (p6.x), juce::roundToInt (p6.y));
        // filled when its T20 is reliable (this room's is), hollow otherwise
        CHECK (k1 != nullptr && k1->t20Ok && closeColour (c, SoundMap3DView::colourFor (0.5), 30),
               "soundmap3d: the reverberation take is drawn in its colour (" + c.toDisplayString (false) + ")");
        const auto p1 = at (1) + view.getPosition().toFloat();
        const auto c1 = img.getPixelAt (juce::roundToInt (p1.x), juce::roundToInt (p1.y));
        CHECK (! closeColour (c1, SoundMap3DView::colourFor (0.5), 30), "soundmap3d: a point without a T20 is not");
    }


    // ---- issue #146: the list's right-click menu (Open Take and Show Folder are no buttons now)
    {
        using M = SoundMapViewer::TakeMenuItem;
        juce::Array<juce::File> revealed;
        juce::File opened, analysed;
        v.onReveal = [&revealed] (const juce::File& f) { revealed.add (f); };
        v.onOpenTake = [&opened] (const juce::File& f) { opened = f; };
        v.onAnalyseReverb = [&analysed] (const juce::File& f) { analysed = f; };
        const auto items = [] (const juce::PopupMenu& m)
        {
            std::map<int, bool> r;
            for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();)
                if (it.getItem().itemID != 0) r[it.getItem().itemID] = it.getItem().isEnabled;
            return r;
        };
        auto m6 = items (v.takeMenu (6));
        CHECK (m6.size() == 5 && m6[M::menuOpenTake] && m6[M::menuAnalyse] && m6[M::menuRevealTake] && m6[M::menuCopyTakeName] && m6[M::menuRevealMap],
               "soundmap3d #146: a reverberation take's menu: Open Take, Reverberation Analysis..., Open Containing Folder, Copy Full Filename, Show Map Folder");
        auto m1 = items (v.takeMenu (1));
        CHECK (m1[M::menuOpenTake] && ! m1[M::menuAnalyse] && m1[M::menuRevealTake], "soundmap3d #146: no reverberation analysis for a map point");
        auto bg = items (v.takeMenu (-1));
        CHECK (bg.size() == 1 && bg[M::menuRevealMap], "soundmap3d #146: the list's background: Show Map Folder");
        CHECK (v.runTakeMenu (M::menuOpenTake, 1) && opened == unpacked.getChildFile ("points").getChildFile ("P001.wav") && v.selected() == 1,
               "soundmap3d #146: Open Take picks the take and opens its WAV");
        CHECK (v.runTakeMenu (M::menuAnalyse, 6) && analysed == unpacked.getChildFile ("points").getChildFile ("P006.wav") && v.selected() == 6,
               "soundmap3d #146: Reverberation Analysis... on the reverberation take");
        CHECK (! v.runTakeMenu (M::menuAnalyse, 1), "soundmap3d #146: and not on a map point");
        CHECK (v.runTakeMenu (M::menuRevealTake, 2) && revealed.getLast() == unpacked.getChildFile ("points").getChildFile ("P002.wav"),
               "soundmap3d #146: Open Containing Folder shows the take's WAV");
        CHECK (v.runTakeMenu (M::menuRevealMap, -1) && revealed.getLast() == unpacked.getChildFile ("project.json"),
               "soundmap3d #146: Show Map Folder shows the map's project.json");
        CHECK (v.pointOfRow (row (6)) == 6 && v.pointOfRow (99) == -1, "soundmap3d #146: a list row's take");
        bool gone = true;
        for (auto* c : v.getChildren())
            if (auto* b = dynamic_cast<juce::Button*> (c))
                gone = gone && b->getButtonText() != "Open Take" && b->getButtonText() != "Show Folder" && b->getButtonText() != "Close";
        CHECK (gone, "soundmap3d #146: no Open Take, Show Folder or Close button");
        v.onReveal = nullptr;
        v.onOpenTake = nullptr;
        v.onAnalyseReverb = nullptr;
    }

    // ---- issue #146: the separator between the view and the list
    {
        auto& sep = v.listSeparator();
        CHECK (sep.isVisible() && sep.getX() >= v.view().getRight() && sep.getWidth() == sc::ui::kSplitterH,
               "soundmap3d #146: a separator right of the view");
        const int list0 = v.listWidth(), view0 = v.view().getWidth();
        const auto drag = [&sep] (int x, int downX)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { (float) x, 3.0f }, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &sep, &sep, juce::Time(), { (float) downX, 3.0f }, juce::Time(), 1, false);
        };
        sep.mouseDown (drag (3, 3));
        sep.mouseDrag (drag (-97, 3));
        CHECK (v.listWidth() == list0 + 100 && v.view().getWidth() == view0 - 100,
               "soundmap3d #146: dragging it 100 px left widens the list by 100 px (" + juce::String (v.listWidth()) + ")");
        sep.mouseDrag (drag (203, 3));
        CHECK (v.listWidth() == list0 - 200 && v.view().getWidth() == view0 + 200, "soundmap3d #146: and right narrows it");
        v.setListWidth (100000);
        CHECK (v.view().getWidth() >= 160, "soundmap3d #146: the view keeps some room");
        v.setListWidth (list0);
    }

    // ---- issue #146: the choices explain themselves (tooltips on the boxes and on their open lists' items)
    {
        const auto tips = [] (TipComboBox& box)
        {
            std::map<juce::String, juce::String> r;
            const auto menu = box.buildPopup();
            for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                if (auto* tc = dynamic_cast<juce::SettableTooltipClient*> (it.getItem().customComponent.get()))
                    r[it.getItem().text] = tc->getTooltip();
            return r;
        };
        v.setQuantity (Q::Level);
        v.setBand (1000.0);
        CHECK (v.quantityBox().getTooltip().contains ("What colours the takes") && v.quantityBox().getTooltip().contains ("sound level"),
               "soundmap3d #146: Show's tooltip says what it chooses and what the current choice means");
        CHECK (v.bandBox().getTooltip().contains ("frequency band") && v.bandBox().getTooltip().contains ("891 Hz to 1.12 kHz"),
               "soundmap3d #146: Band's tooltip too: " + v.bandBox().getTooltip());
        auto q = tips (v.quantityBox());
        CHECK (q.size() == 5 && q["T20"].contains ("reverberation time") && q["EDT"].contains ("first 10 dB") && q["C50"].contains ("50 ms")
                   && q["Strongest reflection"].contains ("direct sound") && q["Level"].contains ("sound level"),
               "soundmap3d #146: every Show choice has its explanation (" + juce::String ((int) q.size()) + ")");
        auto b = tips (v.bandBox());
        CHECK (b["LAeq"].contains ("A-weighted") && b["LZeq"].contains ("unweighted") && b["1 kHz"].contains ("1/3-octave band centred on 1 kHz"),
               "soundmap3d #146: every Band choice too: " + b["1 kHz"]);
        v.setQuantity (Q::T20);
        b = tips (v.bandBox());
        CHECK (b["1 kHz octave"].contains ("707 Hz to 1.41 kHz") && b["whole response"].contains ("every frequency"),
               "soundmap3d #146: the reverberation bands are octaves: " + b["1 kHz octave"]);
        auto d = tips (v.displayBox());
        CHECK (d["3D"].isNotEmpty() && d["Surface"].contains ("interpolated"), "soundmap3d #146: Display's choices too");
        {
            const auto menu = v.quantityBox().buildPopup();
            int ticked = 0;
            for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                if (it.getItem().isTicked) ticked = it.getItem().itemID;
            CHECK (ticked == (int) Q::T20 + 1, "soundmap3d #146: the open list ticks the current choice");
        }
    }

    // ---- issue #146: Display > Surface, interpolated as on the phone's map
    {
        using sc::soundmap::Display;
        v.setQuantity (Q::Level);
        v.setBand (1000.0);
        CHECK (v.display() == Display::Points && ! v.view().scene().surface.has_value() && ! v.tiltSlider().isVisible(),
               "soundmap3d #146: 3D first: no surface, no plane controls");
        v.setDisplay (Display::Surface);
        const auto pl = v.plane();
        CHECK (pl.tiltDeg == 0.0 && pl.offset == 0.0 && std::abs (pl.normal().z - 1.0) < 1e-12,
               "soundmap3d #146: the surface starts horizontal");
        CHECK (std::abs (pl.centre.x - 0.25) < 1e-9 && std::abs (pl.centre.y) < 1e-9 && std::abs (pl.centre.z - 1.4) < 1e-9,
               "soundmap3d #146: and centred on the takes with a position");
        CHECK (v.tiltSlider().isVisible() && v.turnSlider().isVisible() && v.offsetSlider().isVisible()
                   && v.tiltSlider().getBottom() < v.view().getY(),
               "soundmap3d #146: Tilt, Turn and Offset shown above the view");
        const auto& sf0 = v.view().scene().surface;
        CHECK (sf0.has_value() && v.surfaceSources() == 4,
               "soundmap3d #146: from the four map points (not the background, not the reverberation take): " + juce::String (v.surfaceSources()));
        if (sf0)
        {
            int filled = 0;
            bool inRange = true;
            for (size_t i = 0; i < sf0->values.size(); ++i)
                if (sf0->valid[i])
                {
                    ++filled;
                    inRange = inRange && sf0->values[i] >= 66.0f - 1e-3f && sf0->values[i] <= 74.0f + 1e-3f;
                }
            CHECK (filled > 0 && inRange, "soundmap3d #146: its values stay between the takes' levels (" + juce::String (filled) + " cells)");
            // the phone's interpolation on these four takes, at a cell of the plane
            const scm::smap::SpaceInterpolator expect ({ { 0.0, 0.0, 1.2 }, { 1.0, 0.0, 1.2 }, { 0.0, 1.0, 1.2 }, { -1.0, -1.0, 1.6 } },
                                                       { 70.0, 74.0, 66.0, 72.0 }, true);
            const int iu = sf0->nu / 2, iv = sf0->nv / 3;
            const auto c = sf0->cellCentre (iu, iv);
            double want = 0.0;
            CHECK (std::abs (c.z - 1.4) < 1e-9 && expect.valueAt ({ c.x, c.y, c.z }, want)
                       && sf0->valid[(size_t) (iv * sf0->nu + iu)] && std::abs (sf0->values[(size_t) (iv * sf0->nu + iu)] - want) < 1e-3,
                   "soundmap3d #146: a cell holds the interpolated level at its place (" + juce::String (want, 2) + " dB)");
        }

        // drawn: a part of the plane away from every take shows its colour
        {
            auto& view3 = v.view();
            v.showPreset (SoundMap3DView::Preset::Top);
            const auto& sf = *view3.scene().surface;
            const auto c = sf.cellCentre (sf.nu / 2 + 4, sf.nv / 2 - 8);
            const size_t ci = (size_t) ((sf.nv / 2 - 8) * sf.nu + sf.nu / 2 + 4);
            const auto at3 = view3.camera().project (c, (float) view3.getWidth(), (float) view3.getHeight());
            CHECK (at3.has_value() && sf.valid[ci], "soundmap3d #146: the cell is in view and has a value");
            if (at3 && sf.valid[ci])
            {
                const auto img = v.createComponentSnapshot (v.getLocalBounds());
                const auto px = *at3 + view3.getPosition().toFloat();
                const auto got = img.getPixelAt (juce::roundToInt (px.x), juce::roundToInt (px.y));
                const auto& sc3 = view3.scene();
                const auto want = juce::Colour (24, 24, 27).overlaidWith (
                    SoundMap3DView::colourFor (((double) sf.values[ci] - sc3.lo) / (sc3.hi - sc3.lo)).withAlpha (0.85f));
                CHECK (closeColour (got, want, 40), "soundmap3d #146: the surface is drawn in its colour (" + got.toDisplayString (false)
                                                        + ", wanted " + want.toDisplayString (false) + ")");
            }
        }

        // Top, Front, Side put the plane across their axis, centred
        v.setPlane ({ pl.centre, 20.0, 45.0, 0.7 });
        v.showPreset (SoundMap3DView::Preset::Front);
        CHECK (std::abs (v.plane().normal().y - 1.0) < 1e-9 && v.plane().offset == 0.0 && std::abs (v.view().camera().elevationDeg) < 1e-9,
               "soundmap3d #146: Front: an upright plane facing y, centred, seen from the front");
        if (const auto& sf = v.view().scene().surface)
            CHECK (std::abs (std::abs (sf->u.x) - 1.0) < 1e-9 && std::abs (std::abs (sf->v.z) - 1.0) < 1e-9,
                   "soundmap3d #146: it spans x and z");
        v.showPreset (SoundMap3DView::Preset::Side);
        CHECK (std::abs (v.plane().normal().x - 1.0) < 1e-9 && v.plane().offset == 0.0, "soundmap3d #146: Side: facing x");
        v.showPreset (SoundMap3DView::Preset::Top);
        CHECK (std::abs (v.plane().normal().z - 1.0) < 1e-9 && v.view().camera().elevationDeg == 90.0, "soundmap3d #146: Top: horizontal again");
        v.showPreset (SoundMap3DView::Preset::Perspective);
        CHECK (std::abs (v.plane().normal().z - 1.0) < 1e-9, "soundmap3d #146: 3D turns the view only");

        // Tilt, Turn and Offset
        v.tiltSlider().setValue (30.0, juce::sendNotificationSync);
        v.turnSlider().setValue (90.0, juce::sendNotificationSync);
        CHECK (std::abs (v.plane().normal().z - std::cos (juce::degreesToRadians (30.0))) < 1e-9 && std::abs (v.plane().normal().x) < 1e-9
                   && v.plane().normal().y > 0.49,
               "soundmap3d #146: Tilt leans the plane, Turn says toward where");
        v.offsetSlider().setValue (0.5, juce::sendNotificationSync);
        if (const auto& sf = v.view().scene().surface)
            CHECK ((sf->origin - (v.plane().centre + v.plane().normal() * 0.5)).norm() < 1e-9, "soundmap3d #146: Offset moves it along its normal");
        CHECK (std::abs (v.offsetSlider().getMaximum() - 2.2) < 1e-9 && std::abs (v.offsetSlider().getMinimum() + 2.2) < 1e-9,
               "soundmap3d #146: Offset reaches past the takes (" + juce::String (v.offsetSlider().getMaximum()) + " m)");

        // no surface from one reverberation take: says why
        v.setQuantity (Q::T20);
        CHECK (! v.view().scene().surface.has_value() && v.view().scene().note.contains ("3 reverberation takes"),
               "soundmap3d #146: no T20 surface from a single take: " + v.view().scene().note);
        v.setQuantity (Q::Level);
        v.setDisplay (Display::Points);
        CHECK (! v.view().scene().surface.has_value() && ! v.offsetSlider().isVisible(), "soundmap3d #146: back to 3D");
        v.setQuantity (Q::T20);
    }

    // ---- issue #146: a narrow panel: the controls wrap, nothing past its edge
    {
        v.setSize (520, 700);
        bool inside = true;
        juce::String outside;
        for (auto* c : v.getChildren())
            if (c->isVisible() && (c->getRight() > v.getWidth() || c->getX() < 0))
            {
                inside = false;
                outside << " " << c->getName() << c->getBounds().toString();
            }
        CHECK (inside && v.view().getHeight() > 150 && v.view().getWidth() >= 160,
               "soundmap3d #146: on 520 px the controls wrap and the view keeps room (view " + v.view().getBounds().toString() + outside + ")");
        v.setSize (1240, 800);
    }

    // ---- the phone's interpolation, in space: the same values as on the phone for takes at one height
    {
        std::vector<std::array<double, 2>> xy { { 0.0, 0.0 }, { 1.2, 0.1 }, { 0.3, 1.1 }, { -0.8, -0.6 }, { 1.0, 1.4 } };
        std::vector<double> db { 70.0, 75.0, 64.0, 68.0, 72.0 };
        scm::smap::Grid g;
        g.cell = 0.1;
        g.nx = g.ny = 30;
        g.x0 = g.y0 = -1.45;
        scm::smap::interpolate (g, xy, db, scm::smap::adaptiveWidths (xy, 3, 0.15), 1.5);
        std::vector<scm::smap::SpaceInterpolator::P3> xyz;
        for (const auto& p : xy) xyz.push_back ({ p[0], p[1], 1.3 });
        const scm::smap::SpaceInterpolator space (xyz, db, true);
        int same = 0, cells = 0;
        for (int iy = 0; iy < g.ny; ++iy)
            for (int ix = 0; ix < g.nx; ++ix)
            {
                double vv = 0.0;
                const bool has = space.valueAt ({ g.xAt (ix), g.yAt (iy), 1.3 }, vv);
                const size_t i = (size_t) (iy * g.nx + ix);
                ++cells;
                if (has == (g.valid[i] != 0) && (! has || std::abs (vv - g.values[i]) < 1e-3)) ++same;
            }
        CHECK (same == cells, "soundmap3d #146: in a plane at the takes' height, the phone's map values (" + juce::String (same) + "/" + juce::String (cells) + ")");
        // a value that is not an energy: a plain weighted mean (halfway between two takes: their mean)
        const scm::smap::SpaceInterpolator times ({ { 0.0, 0.0, 1.0 }, { 2.0, 0.0, 1.0 } }, { 0.4, 0.8 }, false, 1, 0.15, 1.5);
        double mid = 0.0, away = 0.0;   // (not "far": a macro on Windows)
        CHECK (times.valueAt ({ 1.0, 0.0, 1.0 }, mid) && std::abs (mid - 0.6) < 1e-9 && ! times.valueAt ({ 1.0, 0.0, 5.0 }, away),
               "soundmap3d #146: times are averaged as such, and nothing far from the takes");
    }

    // ---- in the app: the menu, the panel (issue #146), a dropped ZIP, the take opened and analysed
    const juce::File store = makeTempFile ("soundmap3d.recent");
    store.deleteFile();
    {
        Application app (store);
        std::unique_ptr<MainWindow> win (new MainWindow (app, "soundmap3d"));
        bool listed = false, enabled = false;
        {
            const int idx = win->getMenuBarNames().indexOf ("File");
            const auto menu = win->getMenuForIndex (idx, "File");
            for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                if (it.getItem().itemID == MainWindow::FileOpenSoundMap)
                {
                    listed = true;
                    enabled = it.getItem().isEnabled;
                }
        }
        CHECK (listed && enabled, "soundmap3d: File > Open Sound Map... is there, without a file open");
        CHECK (win->isInterestedInFileDrag ({ zip.getFullPathName() }) && ! win->isInterestedInFileDrag ({ downloads.getChildFile ("other.zip").getFullPathName() }),
               "soundmap3d: a map's ZIP can be dropped on the window, another ZIP cannot");
        CHECK (! win->isPanelOpen ("soundmap"), "soundmap3d #146: the Sound Map panel is closed by default");
        {
            const int idx = win->getMenuBarNames().indexOf ("Window");
            const auto menu = win->getMenuForIndex (idx, "Window");
            bool inWindowMenu = false;
            for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                inWindowMenu = inWindowMenu || (it.getItem().text == "Sound Map" && ! it.getItem().isTicked);
            CHECK (inWindowMenu, "soundmap3d #146: Window > Sound Map, unchecked");
        }
        win->filesDropped ({ zip.getFullPathName() }, 10, 10);
        auto* w = win->soundMapPanel();
        CHECK (w != nullptr && win->isPanelOpen ("soundmap"), "soundmap3d #146: a dropped map's ZIP opens the Sound Map panel");
        CHECK (win->dockManager().isFloating ("soundmap"), "soundmap3d #146: the first time it floats (no group of its own yet)");
        if (w != nullptr)
        {
            auto& viewer = *w;
            CHECK (scPumpUntil ([&viewer] { return viewer.project() != nullptr && ! viewer.isUnpacking(); }, 20000),
                   "soundmap3d: the ZIP is unpacked in the background: " + viewer.statusText());
            const auto* desc = win->dockManager().panel ("soundmap");
            CHECK (desc != nullptr && desc->title == "Sound Map - hall-map", "soundmap3d #146: its tab says which map: "
                                                                                 + (desc != nullptr ? desc->title : juce::String()));
            viewer.select (1);
            CHECK (viewer.openSelectedTake() && app.doc() != nullptr && app.doc()->file.getFileName() == "P001.wav",
                   "soundmap3d: Open Take opens the chosen take in the main window");
            viewer.select (6);
            CHECK (viewer.analyseSelectedTake(), "soundmap3d: Reverberation Analysis on the reverberation take");
            CHECK (scPumpUntil ([&win] { return win->reverbWindow() != nullptr && ! win->reverbWindow()->view().results().empty(); }),
                   "soundmap3d: the take is opened and analysed with the sweep its metadata names");
            if (auto* rw = win->reverbWindow())
            {
                double t20 = 0.0;
                for (const auto& band : rw->view().results())
                    if (std::abs (band.nominalHz - 1000.0) < 1e-6) t20 = band.t20.seconds;
                CHECK (std::abs (t20 - t60) < 0.06, "soundmap3d: the analysis finds the room's 0.6 s at 1 kHz (" + juce::String (t20, 3) + ")");
            }
            viewer.select (5);
            CHECK (! viewer.analyseSelectedTake(), "soundmap3d: no reverberation analysis for a background take");

            // closed, opened again from the Window menu: the map is still there; docked like the others
            win->setPanelVisible ("soundmap", false);
            CHECK (! win->isPanelOpen ("soundmap"), "soundmap3d #146: the panel closes");
            win->setPanelVisible ("soundmap", true);
            CHECK (win->isPanelOpen ("soundmap") && viewer.project() != nullptr && viewer.project()->name == "hall-map",
                   "soundmap3d #146: and opens again with its map");
            auto& dock = win->dockManager();
            const auto ed = dock.locate ("editor");
            CHECK (ed.area != nullptr && dock.movePanel ("soundmap", *ed.area, ed.group->uid, sc::dock::Zone::right)
                       && win->isPanelOpen ("soundmap") && ! dock.isFloating ("soundmap"),
                   "soundmap3d #146: it docks beside the Editor");
            win->showSoundMapPanel();
            CHECK (win->isPanelOpen ("soundmap") && ! dock.isFloating ("soundmap"), "soundmap3d #146: File > Open Sound Map... shows it where it is");

            // a 3D model dropped on the window goes into the open map, in its Models tab
            // (tests/regression/soundmap_models.inc)
            const auto part = root.getChildFile ("part.stl");
            part.replaceWithText ("solid p\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1000 0 0\nvertex 0 500 0\nendloop\nendfacet\nendsolid p\n");
            CHECK (win->isInterestedInFileDrag ({ part.getFullPathName() }), "soundmap3d: a 3D model can be dropped on the window");
            win->filesDropped ({ part.getFullPathName() }, 10, 10);
            CHECK (viewer.modelsTabShown() && viewer.modelsPane().numModels() == 1
                       && viewer.project()->folder.getChildFile ("models/part.stl").existsAsFile(),
                   "soundmap3d: dropped on the window, it goes into the open map's Models tab");
            CHECK (scPumpUntil ([&viewer] { return ! viewer.modelsPane().anyLoading(); }) && viewer.modelsPane().isLoaded (0),
                   "soundmap3d: and is read");
        }
        win.reset();
    }
    // ---- issue #149: a map measured on a grid (no tags' map): its takes are where the grid puts them
    {
        using namespace scm::smap;
        SoundMapProject g;
        g.folder = root.getChildFile ("grid-map");
        g.folder.createDirectory();
        g.name = "grid-map";
        g.settings.placement = Placement::Grid;
        g.settings.gridSteps[0] = 2; g.settings.gridSteps[1] = 2; g.settings.gridSteps[2] = 1;
        g.settings.gridSpacingM = { 1.0, 1.0, 0.5 };
        g.settings.gridFirstHeightM = 1.5;
        for (int i = 0; i < 4; ++i)
        {
            auto q = g.gridPoint (i + 1, PointKind::Point, i);
            q.pending = false;
            q.levels.centresHz = { 1000.0 };
            q.levels.db = { 60.0 + 2.0 * i };
            q.levels.unit = "dB-SPL";
            q.levels.lzeq = q.levels.laeq = 62.0 + 2.0 * i;
            q.levels.seconds = 10.0;
            q.levels.sampleRate = 48000.0;
            g.points.push_back (q);
        }
        juce::String err;
        CHECK (g.save (err), "soundmap3d #149: the grid map is written: " + err);
        SoundMapViewer gv;
        gv.setSize (1000, 700);
        CHECK (gv.openMap (g.folder.getChildFile ("project.json")), "soundmap3d #149: the grid map opens: " + gv.statusText());
        const auto& gs = gv.view().scene();
        CHECK (gs.points.size() == 4 && gs.tags.empty() && gs.floorZ == 0.0,
               "soundmap3d #149: its four takes are drawn without a tags' map, the floor at z = 0 (" + juce::String ((int) gs.points.size()) + ")");
        CHECK (! gv.statusText().contains ("not built") && gv.statusText().contains ("grid spots"),
               "soundmap3d #149: the status says where the positions come from: " + gv.statusText());
        // walking order on 2 x 2: X1 Y1, X2 Y1, then back along Y2: X2 Y2 (P003), X1 Y2 (P004)
        CHECK (gv.cellText (2, 3) == "0.50" && gv.cellText (2, 4) == "0.50" && gv.cellText (2, 5) == "1.50" && gv.cellText (3, 3) == "-0.50"
                   && gv.cellText (2, 6) == "-",
               "soundmap3d #149: a grid spot's position, no uncertainty: " + gv.cellText (2, 3) + " " + gv.cellText (3, 3) + " " + gv.cellText (2, 6));
        gv.setDisplay (sc::soundmap::Display::Surface);
        CHECK (gv.surfaceSources() == 4 && gv.view().scene().surface.has_value(), "soundmap3d #149: and its Surface");
    }

    CHECK (scAssertCounter().count.load() == assertsBefore, "soundmap3d: no JUCE assertion");
    if (! scKeepTestArtifacts()) root.deleteRecursively();
}
