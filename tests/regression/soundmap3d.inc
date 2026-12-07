// File > Open Sound Map...: a phone's sound map in 3D (include/SoundMapWindow.h).
// The map is written here by the phone's own code (scm::smap::SoundMapProject: save,
// stampDocument, exportPlan, writeExportZip), so the window opens what the phone
// exports: the ZIP and what it holds, the views' geometry, the values and the
// colours, picking a take, opening it, and analysing a reverberation take.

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

    // ---- in the app: the menu, the window, a dropped ZIP, the take opened and analysed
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
        win->filesDropped ({ zip.getFullPathName() }, 10, 10);
        auto* w = win->soundMapWindow();
        CHECK (w != nullptr, "soundmap3d: a dropped map's ZIP opens the window");
        if (w != nullptr)
        {
            auto& viewer = w->viewer();
            CHECK (scPumpUntil ([&viewer] { return viewer.project() != nullptr && ! viewer.isUnpacking(); }, 20000),
                   "soundmap3d: the ZIP is unpacked in the background: " + viewer.statusText());
            CHECK (w->getName() == "Sound Map - hall-map", "soundmap3d: the window says which map: " + w->getName());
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
        }
        win.reset();
    }
    CHECK (scAssertCounter().count.load() == assertsBefore, "soundmap3d: no JUCE assertion");
    if (! scKeepTestArtifacts()) root.deleteRecursively();
}
