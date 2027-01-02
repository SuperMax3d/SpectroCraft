# Sound map (mobile): where each recording was made, and a map of the levels

Goal: record at many points of a space with the phone, know the position
(x, y, z) of each point to about a centimetre, then look at a map of the levels
per frequency band. Positions come from the phone's camera: printed markers
stand around the space; each take comes with a picture before and after it, in
which the app finds the markers and works out where the phone was.

## 1. Feasibility

Feasible with the phone alone and printed markers, and implemented (Map tab).
The parts are standard computer vision (fiducial markers, camera resection,
bundle adjustment) and the app's recording and 1/3-octave analysis.

| Question | Answer |
|---|---|
| Position | About a centimetre (1 sigma) with 24 tags; measured on a synthetic site (section 4). |
| Is that enough? | Yes. Wavelengths are 5.4 m at 63 Hz, 34 cm at 1 kHz, 8.6 cm at 4 kHz. The spacing between points (0.25-0.75 m) limits the detail long before the position does. |
| Field time | About 25 s per point (countdown, picture, 10 s take, picture, move): 60-80 points in 30-40 min, plus 10 min to set the tags and survey them. |
| The weak point | Acoustics, not geometry: the source's steadiness, the operator's body, the phone's microphone. Section 5 lists the checks the app and the procedure provide. |

## 2. Markers

### Pattern: AprilTag 36h11, not QR codes

| | AprilTag 36h11 | QR code | ArUco 4x4 |
|---|---|---|---|
| Designed for | Pose (corners to a fraction of a pixel) | Data | Pose |
| Cells across | 8 (6x6 data + black border) | 21+ (version 1) | 6 |
| Range at equal printed size | 1x | about 0.35x (cells 2.6x smaller) | 1.3x |
| False detections | Practically none (Hamming distance 11) | None | More, few ids |
| Ids | 587 | Any | 50-1000 |

A QR code carries data we do not need, and its modules are so small that it
stops being readable well before an AprilTag of the same size. The detector is
AprilRobotics' `apriltag` (BSD-2, vendored in `extern/apriltag`), small plain C.

### Size

| Black square | Pixels across at 3 m / 5 m / 7.5 m (1080p / 4K stills) | Paper |
|---|---|---|
| 160 mm (default) | 77 / 46 / 31 px (1080p), about 2x on 4K | Letter |
| 200 mm | 97 / 58 / 39 px (1080p) | Tabloid |
| 230 mm | 111 / 67 / 44 px (1080p) | 12 x 16 in |

- iOS: the app takes the largest still the camera's 1080p video format offers
  (about 4K at the same field of view; a SPECTROCRAFT PATCH in the vendored
  JUCE, which by default took 1080p and re-encoded it at JPEG quality 0).
- Android: 1080p stills (the camera is shared with the 1080p video).

Menu > Tag sheets (PDF) prints one tag per page at the exact size, with its id,
the edge that goes up, and a 100 mm bar: print at 100 % ("actual size") and
check the bar. Keep the white border around the black square.

Mounting: glue each sheet flat on rigid board (foam board, corrugated plastic);
matte paper (gloss reflects the sun into the lens). A bowed board moves its
corners and the whole map.

### Number and layout

**24 tags in a circle around the measured area** (16 at least), ids 0 to 23
counter-clockwise seen from above, at equal spacing (about 1 m apart for an
area 6-8 m across):

```
                      6
                 8         4
              10              2
            12        (+)       0   ---> x
              14              22
                 16        20
                      18
```

- Put each board on a stand or a wall, **upright, printed side toward the
  centre**, somewhat above the phone's height (2 m for example), leaning the
  top 10-15 deg toward the centre. The solver relies on the boards standing
  upright to choose between the two poses a single square allows.
- Keep each tag in clear view from the whole area: nothing in front of it, its
  bottom edge not hidden by an obstacle.
- Fix the boards: a board that moves after the survey shifts every point
  measured after it (the localisation drops a tag that disagrees with the
  others, but not a slow drift of several).
- Nothing on the floor of the measured area: the points need it, and tags seen
  at grazing angles are poor.

Why 24: the precision study (section 4) gives about 1.5x better positions than
16 tags, because every picture holds more tags at more different distances.

### The map's frame

Built from the tags, no tape measure needed:

- origin: the centre of the circle through the tag centres, at their height
  minus the "height of the tag centres" setting (z = 0 at the floor once it is
  set);
- z up (normal to the plane of the tag centres, signed by the tags' upright
  direction), x toward tag 0, y counter-clockwise.

Measuring one distance (tag 0 to tag 12 across, centre to centre) with a tape
checks the scale: the map's scale comes only from the printed tag size.

## 3. Method

### Survey (about 5 minutes)

Map tab > Survey: the app switches to landscape and shows the camera. Take
40 pictures or more, each showing two tags or more:

- from the centre, turning around (a picture every 30 deg);
- from near the edge of the area, looking **diagonally across it** so that near
  and far tags share the picture;
- a few closer pictures of tags seen at 30-50 deg (they pin the lens).

Keep the tags inside the picture's height: in landscape the picture spans only
about +/-20 deg vertically.

Build map solves every tag's position and orientation, the camera of every
picture and the lens (focal length, radial distortion, principal point) at once
(bundle adjustment). It reports the error in pixels, the tags seen in a single
picture and the tags not linked to the others; take more pictures of those. The
points' own pictures join the next Build map, so the map gets better as points
are measured; Build map locates every point again.

### Measuring a point

Map tab > Measure, choose the kind of take, tap Measure (takes are 3 s or
longer: the analysis needs one 1.4 s period of the source after the trimmed
ends):

1. a countdown (3 s by default: step away from the phone on its pole or
   tripod, let the tap noise pass);
2. a picture: the app finds the tags and the phone's position. It refuses a
   point seen with fewer than two mapped tags (one square has two mirror-image
   poses that a distant view cannot tell apart) or more uncertain than 5 cm
   ("aim at more tags");
3. the take (10 s by default), into the map's folder;
4. a second picture: if the two positions differ by more than 5 cm the point
   is flagged "moved"; if the second picture gives no position the point is
   "not checked". Both are left off the surface, as are points more uncertain
   than 2 cm;
5. the levels.

The pictures are taken before and after the take, never during it (the
shutter sound).

Start (issue #149, under the kind of take): **auto after the countdown** (the
countdown above, shown large in place of the details, then the picture and the
take) or **Record button** (the button reads Record: the picture and the take
start at once, no countdown). Both are kept with the map.

### Measuring on a grid (no tags)

Positions (issue #149, beside Start): **tags** (the pictures above) or **grid**:
the takes sit on the spots of a grid the phone is carried to by hand, one after
the other. A grid needs no tags, no Survey and no camera. In the camera
preview's place, the grid's fields (typed on the number pad): the number of
spots along X, Y and Z, their spacing (m), the height of Z1 above the floor and
the countdown to reach each spot with the auto start (up to 60 s); they are kept
with the map. X and Y are centred on the grid's middle (the map's origin), z is
up from the floor. Start grid then names each spot in turn - "Move the phone to X1, Y1, Z1",
its x, y, z, the countdown, and the current layer seen from above with the spots
done - and the take starts by itself when the countdown ends, or on Record. The
walk is one step at a time: along X back and forth on each row, the rows along Y
back and forth on each layer, then up the layers. Cancel stops the series; Start
grid goes on at the first spot without a take of that kind (a deleted take's
spot is measured again; once every spot has one, a new pass starts at X1, Y1,
Z1). A grid take is a trusted position (no picture to check it): it joins the
surface like a checked point; its WAV says "grid X2, Y1, Z1" in the INFO comment
and `soundMapPoint` has `grid` {x, y, z} (1-based). Build map and Locate the
points again leave grid takes where they are. How exact the spots are is up to
the operator (a tape, marks on the floor, a tripod).

### Measuring with the phone's own tracking (AR, no tags)

The third choice of Positions (issue #149), **AR (the phone tracks itself)**, is
offered only on phones that can: ARKit world tracking on iOS, ARCore on Android
(the app does not require it: phones without it simply do not show the
choice). No tags, no Survey, no pictures: the camera is the tracking's own while
it runs (the app takes no pictures and films nothing then). Since issue #291 a
new map starts with this method on such phones (tags elsewhere); a map keeps
the method it was given.

- Hold the phone at the map's starting point and tap **Start AR**: that spot is
  **0, 0, 0** (z up from gravity; x and y follow the way the phone faces). The
  status line then shows the phone's position live, or why tracking is limited
  (moving too fast, too dark, a blank wall...).
- Walk to a spot and tap **Measure** (the countdown) or **Record** (at once), as
  with the other methods. The microphone's position is read when the take
  starts and again when it ends: the take's position is their mean, and a take
  whose two positions are more than 5 cm apart is flagged **moved** (measure
  again). There is no uncertainty estimate (ARKit and ARCore give none):
  expect a few centimetres over a room, drifting with the distance walked and
  jumping when the view is poor.
- Leaving the tab (or the app) stops the tracking and its origin is lost: to go
  on with the same map, Start AR again from the same starting point, facing the
  same way.
- The Microphone offset (Settings) is applied with the phone's tracked
  orientation. The ARKit / ARCore camera frame is taken with the phone on its
  side, its top to the left (`scm::smap::arMicPosition`).

After a take (any method, issue #291) the take is still the open document: its
final position is written into it and its file is saved again whole from
memory, and its levels (or reverberation) are measured on a copy of its samples,
not on the file read back. On Android the read back of a WAV just saved in the
shared Documents folder failed for two AR takes out of three ("The take could
not be read"); a take read from its file later (the desktop, a new position for
every take) is tried again for about a second before it is given up, and the
point's note says when the file saved does not open again.

An AR take's `soundMapPoint` says `frame` "the phone's own tracking (AR)", its
INFO line ends with "AR", and project.json keeps its two tracked positions in
`before` / `after`. The desktop's Sound Map panel shows AR maps like grid maps
(no tags; the summary counts the takes placed by the tracking).

Kinds of take:

| Kind | Use |
|---|---|
| Point | A map point. |
| Background | The source off: the background per band (at a known position, like every take). Bands of the points less than 10 dB above it are drawn hollow; less than 3 dB, left off the surface. |
| Reference | The same fixed spot again and again (a marked tripod spot): the source's drift. The View summary gives it for the 250 Hz-2 kHz bands. |
| Reverberation | While the sweep file (Menu > Sweep signal for reverberation) plays in a loop: T20, EDT and C50 per octave and the strongest reflection (delay, dB re the direct sound) at this point, shown in View with the Level / T20 / EDT / C50 / Refl. button. Not a level of the map. See `docs/reverberation.md`. |

The microphone is not at the camera. Settings > Microphone offset (from the
back camera to the microphone in use, cm, phone seen from the screen: x right,
y up, z out of the screen) is applied with the way the phone was held. Measure
it once with a ruler on the phone used. iOS normally records from the bottom
microphone in measurement mode; the app does not pin the microphone.

**Vibration maps (issue #229).** When the Input tab's input is *Accelerometer
(3 axes)*, the map's Point, Background and Reference takes record the
accelerometer instead of the microphone (the point keeps "Accelerometer" as
its input); Reverberation takes keep the microphone (a sweep from the
loudspeaker). Such a take's levels are a vibration's, in **dB re 1 g**
(`dB/g`): each axis's mean (gravity) is taken out and the three axes' powers
are added (the vector's total), in base-10 1/3-octave bands from 1 Hz up to
half the take's sample rate (Hann frames of up to about 10 s, half
overlapping, `scm::smap::analyseTake`). LZeq is the total's RMS; there is no
LAeq (the slider and the desktop's Band list leave it out when no take has
one). A map keeps the unit most of its points have, so sound and vibration
takes are not mixed on one surface. The Microphone offset then stands for the
accelerometer's place in the phone (near its centre on most phones).

### Map

View: the top view (x, y) with the points coloured by level over an
interpolated surface, the tags and their circle; or the side view (distance
from the centre, height), from the floor up (from just under the lowest point
or tag when the height of the tag centres is not set). Choose the band on the slider under the map: the 1/3
octaves from low to high, then LAeq (A) and LZeq (Z) a little apart. A tap or a
drag puts it on the band under the finger, and a bubble above the finger names
that band and its neighbours. Hold the finger still for half a second and the
slider moves four times slower than the finger, one band at a time (the bubble
gets a blue border). The < and > buttons move one band. Then choose absolute
or relative levels. Tap a point for its position, uncertainty, level and
background margin, to open its take in the main views, or to delete it. Menu >
Export CSV writes every take for other tools.

Menu > Export map (ZIP) puts the map in one ZIP and opens the share sheet
(AirDrop, Mail, Files...). It always holds the takes and the data: README.txt
(the files and the map's frame), export.csv, project.json and every take's WAV
(with its .meta.json sidecar if it has one), under a folder named after the map.
The pictures are options, each with its size in the menu: the points' pictures
(before and after each take), the survey pictures, or both. WAVs and pictures
are stored as they are, so the ZIP is about the size shown. It is written to
the app's temporary folder (the previous export is deleted then) and needs that
much free space; JUCE's ZIP writer has no ZIP64, so one ZIP stops at about 4 GB.
On a computer, the Sound Map panel (File > Open Sound Map...) opens the ZIP in 3D (section 6, "On the
desktop: the map in 3D").

The surface averages mean-square pressure (energy) with Gaussian weights, each
point with its own width (the distance to its third nearest neighbour), and
stops 1.5 widths from the nearest point: it never extends the data. The legend
says "trend only" for bands above c / (4 x spacing), whose interference
patterns the points cannot resolve. Relative levels are re the surface's
energy mean.

## 4. Precision (measured on a synthetic model)

`mobile/tests/SoundMapTests.cpp` builds a synthetic site: tags on stands in a
circle 6 m across, their centres 2 m up, leaning 15 deg, cameras held 1.0-1.4 m
above the floor, a lens with distortion and an off-centre principal point. Two
kinds of runs:

- **rendered pictures** (perspective, distortion, blur, noise) through the real
  detector, survey and localisation: corners within 0.02 px, tags 0.9 mm RMS,
  microphone 3.3 mm median, 6.6 mm worst over 20 points. Rendered pictures are
  cleaner than photographs: an optimistic bound;
- **corners with 0.3 px of noise** (a realistic value for photographs): the
  tables below.

Camera position error with the true map (60 points over the area, aimed
diagonally across it; `SC_SOUNDMAP_STUDY=1`):

| Tags | Stills | 1 picture: median / 90 % | 2 pictures averaged |
|---|---|---|---|
| 16 | 1080p | 7 / 14 mm | 5 / 11 mm |
| 16 | 4K | 3 / 9 mm | 2 / 6 mm |
| 24 | 1080p | 5 / 12 mm | 4 / 10 mm |
| 24 | 4K | 3 / 6 mm | 2 / 4 mm |

Aiming straight across instead mostly hurts the worst points: with 16 tags at
1080p the 90 % value goes from 14 to 35 mm. The 200 mm tags change little at
these distances.

The uncertainty the app reports for each position (from the fit) matches
these errors: over 400 simulated pictures, RMS error / RMS reported sigma =
1.05.

The marker map with 0.3 px noise: 16 mm RMS on the tag centres from 28
pictures, 8 mm from 56, 4 mm once 40 points' pictures join the survey. Most of
it is a slight change of scale (the scale comes only from the tag's printed
size). Take 40 pictures or more.

Not modelled: boards that are not flat (a 5 mm bow over 20 cm moves a tag's
pose by about 1 cm), autofocus changing the focal length by 0.1-0.5 % between
pictures, and the microphone offset's own error. Expect 1-2 cm in the field.

## 5. Acoustic protocol

- **Source signal**: Menu > Source signal writes a periodic pink noise (a
  multisine of period 2^16 samples at 48 kHz, 20 Hz-20 kHz, equal level per
  1/3 octave). Play it in a loop from another device into a loudspeaker that
  stays in place. Random noise varies from take to take by 4.34 / sqrt(B T) dB
  (0.4 dB at 50 Hz for 10 s); the periodic pink, analysed by frames of one
  period, gives the same band levels in every 10 s take (the test measures
  0.00 dB between two windows). The phone's own generator is switched off
  during takes: the source must not move with the phone.
- **Source placement**: for a first map, the loudspeaker at the centre of the
  area, facing up, low (0.3 m above the floor): the field is then nearly
  symmetric around the centre, the side view shows level against distance from
  the centre, and points at the same distance give a direct estimate of the
  measurement's spread (expect about 1 dB). Then other positions.
- **Heights**: a horizontal slice at one height (floor + 1.2 m, for example).
  Points at other heights are a separate set.
- **Points**: rings around the centre every 0.5 m with 8-12 points each (about
  60 for an area 6 m across), and a finer line (0.1 m steps, on a tripod) where
  the field changes fast. The map resolves patterns down to twice the spacing:
  c / (4 x spacing) is 114 Hz at 0.75 m, 340 Hz at 0.25 m, 860 Hz at 0.1 m.
- **The phone**: on a light pole or tripod, the operator 1.5-2 m away and not
  between the source and the phone (the countdown gives the time), same
  orientation rule at every point (camera toward the tags, the screen toward
  the source for example), not turned between the pictures.
- **Background and drift**: a Background take at the start, every 15-20
  points and at the end; a Reference take at a marked tripod spot at the same
  times. With the periodic pink, the reference should agree within 0.2-0.3 dB.
- **Calibration**: the 94 dB calibrator cannot seal over a phone's built-in
  microphone, and a one-frequency calibration leaves the phone's response in
  every other band. For dB-SPL use an external measurement microphone that the
  calibrator fits; with the built-in microphone treat the map as relative
  (patterns, differences between points), its LZeq and LAeq as band-limited.
- **Wind** outdoors: a foam windscreen; check the low bands against the
  background takes.

## 6. In the app

The Map tab (after Edit) takes the screen below the top bar:

- the map's list, View / Survey / Measure, and a menu: New map, Settings (tag
  size, number of tags, take length, countdown, microphone offset, height of
  the tag centres), Tag sheets (PDF), Source signal (WAV), Export CSV, Export
  map (ZIP), Locate the points again, Delete this map;
- Survey and Measure show the camera preview (Android needs it on screen to
  take a picture), keep the screen on and hold the UI in landscape; the
  regular REC never films while the Map tab uses the camera. Measure on a grid
  uses no camera: the preview's place shows where to carry the phone next. AR
  leaves the camera to the tracking (`mobile/src/ArTracker.h`).

### Files

```
<recordings>/SoundMaps/<map name>/
    project.json        settings (with placement, autoStart and the grid),
                        lens, tags (pose in the map's frame), survey pictures and
                        point pictures (their detected tags), points (kind,
                        position, uncertainty, checks, input, levels; a grid
                        take: placement "grid" and its spot; an AR take:
                        placement "ar", its two positions in before / after)
    survey/S001.jpg ... the survey pictures
    points/P001.wav     the takes (calibration in their metadata, like any take)
    points/P001a.jpg    picture before the take, P001b.jpg after
    export.csv          written by Export CSV
```

A point is written to project.json ("pending") before its take starts, so a
crash leaves a trace rather than an unknown file.

Every take has its position (a take without one is refused, background and
reference takes included), and its WAV carries it, so a WAV alone says where
it was recorded:

- metadata key `soundMapPoint` (JSON in the WAV's SpectroCraft metadata, or
  in its `.meta.json` sidecar when the file keeps its metadata there; kept by
  the desktop through its saves): `map`, `point`, `kind`, `located`, `x`, `y`,
  `z` (metres, the map's frame), `sigma` (m), `checked`, `moved` (m), `unit`,
  `frame` (how the frame was built), `updated`. A take that a rebuilt map can
  no longer locate gets `located: false` and no numbers;
- the first line of the WAV's INFO comment (the desktop's File Info panel,
  other audio tools): `Sound map <map>, P012 (point): x 1.234 m, y -0.456 m,
  z -1.800 m, +/- 6 mm`. The rest of the comment is kept.

The take is saved with the position of its first picture; the position of
both pictures replaces it once the second picture is in, and every take's
position is rewritten in place (metadata chunks only) when Build map, Locate
the points again or a new microphone offset moves the points. The take open in
the app gets it at once in memory too; if it has unsaved edits, its next save
writes the position with them.

### On the desktop: the map in 3D

The Sound Map panel shows a map on the computer (macOS, Windows, Linux). It is a
panel like the others (issue #146): closed at first, opened by Window > Sound Map,
by File > Open Sound Map... or by dropping a map's ZIP on the main window or on a
floating panel. The first time it floats, centred on the main window; drag its tab
to dock it anywhere, resize it, close it from its tab or the Window menu: it comes
back where it was, with its map. Its tab says which map it shows ("Sound Map -
<name>").

File > Open Sound Map... and Open Map... in the panel open the ZIP from Menu >
Export map (sent by AirDrop, Mail, Files...), or a map's folder through its
project.json. The ZIP is unpacked beside it, into a folder named after it. Opening
the same ZIP again uses that folder: what it lacks is unpacked again, and a file
already there is kept as it is. A different map under the same name goes into
"<name> (2)". A ZIP in a folder that cannot be written is unpacked under
Documents/SpectroCraft/Sound Maps. The map is read by the phone's own code
(`SmProject.cpp`): nothing is converted.

The view shows:

- the floor (z = 0 once the height of the tag centres is set, and when every tag
  lies face up: the tags are then on the floor, as in the phone's Side view; else
  just under the lowest tag or point), its 1 m grid (0.5 m on a small map), the tags'
  circle and the axes at the origin (x red, y green, z blue, 1 m long);
- every tag where the survey put it: its printed face white (grey seen from
  behind), T<id> above it and a line down to the floor;
- every take with a position, with a line down to the floor: a disc for a map
  point or a reverberation take (ringed), a square for a background take, a
  diamond for a reference take.

Show chooses the colour, the values of the phone's View: Level (the band: LAeq,
LZeq or a 1/3 octave), T20, EDT or C50 (the octave that holds the band, or the
whole response), or the strongest reflection (dB re the direct sound, whatever
the band). The palette is the phone's (viridis). Hollow: the value is not
reliable. Grey: this take has none (a map point has no T20, a reverberation take
no level of the map). The level scale spans the map points: the background's
levels would squeeze it. A map with reverberation takes opens on their T20 at
1 kHz, any other map on LAeq. Hovering Show or Band gives what the setting is and
what the current choice means; hovering a choice in their open lists (T20, 1 kHz
octave, LAeq...) explains that choice (the 1/3-octave and octave bands with their
edges).

Display chooses how the values are drawn:

- 3D: the takes alone, as above.
- Surface: a plane coloured by the values interpolated between the takes too, as
  the phone's map does (`SmInterp`: Gaussian weights, each take with its own
  width - the distance to its third nearest neighbour - and nothing farther than
  1.5 widths from every take). On the computer the distance is taken in space, so
  the plane can lie at any angle; on a plane at the takes' height it gives the
  phone's values. Levels come from the map points the phone trusts (a checked
  position, the map's unit, 3 dB or more above the background) and are averaged
  as energy; T20, EDT, C50 and the strongest reflection come from the
  reverberation takes with a value and are averaged as they are (a time is not an
  energy; the phone draws no surface for them). It needs 3 takes or more: else
  the view says why. The plane starts horizontal through the middle of the takes
  with a position and spans them, 0.4 m beyond. Tilt leans it from horizontal (0
  to 90 degrees), Turn says toward where (seen from above, from +x toward +y), and
  Offset moves it along its normal (metres from the middle; a double-click on a
  slider puts it back to 0). Top, Front and Side put the plane across that axis -
  horizontal, upright facing y, upright facing x - centred, and turn the view to
  it; 3D turns the view only. The plane's edge is drawn, so it shows where it
  holds no value.

Drag to turn the view, Shift+drag or the right button to move it, the wheel or
a pinch to zoom, double-click to fit the map. 3D, Top, Front and Side turn it:
Top looks straight down (x right, y up, as the phone's top view), Front along +y,
Side along -x. Without Perspective, distances on screen are true at any depth.
Map points, Reverberation, Background and Reference show or hide the kinds (the
list keeps them all); Labels shows the P and T labels. On a narrow panel the
controls wrap onto more rows.

The list beside the view (the Takes tab; the Models tab beside it is described
below) holds every finished take: its position, its uncertainty and the value
shown (a ? when it is not reliable, - when there is none). The bar between the
view and the list moves: drag it to give one of them more room. Pick a take in
the view or the list for its position, its levels or its reverberation (T20, EDT
and C50 in the chosen octave; the strongest reflection, its delay, its level and
the extra path it travelled, delay x 343 m/s) and its WAV. A take the phone kept
outside the map's folder is in points/ in the ZIP, and is found there.
Right-click a take in the list for:

- Open Take: the WAV in the main window (a double-click does the same);
- Reverberation Analysis... (a reverberation take; also the button under the
  view): opens it and runs Effects > Reverberation Analysis with the sweep its
  metadata names (docs/reverberation.md);
- Open Containing Folder: the take's WAV in the file browser;
- Copy Full Filename: the take's WAV, its full path on the clipboard;
- Show Map Folder: the unpacked map in the file browser (also on the list's
  empty part).

The panel changes nothing the phone wrote: the 3D models placed in the map (below)
are kept in files of their own. It does not show the loudspeaker (its position is
not in the map) or the room's walls (only the tags, or a model of the room).

### On the desktop: 3D models in the map

The Models tab (beside Takes, above the list) places 3D models in the map with
the takes: a machine, a loudspeaker or a whole room from CAD, so the levels can be
read against what made them or what holds them.

Files: STEP (.stp, .step: AP203, AP214, AP242), STL (binary or text) and OBJ
(with the colours of its .mtl). SpectroCraft reads STEP itself (no CAD kernel):
the B-rep faces - planes, cylinders, cones, spheres, tori, B-splines (rational
too), surfaces of revolution and extrusion, offset and trimmed surfaces - are cut
into triangles within 0.1 % of the model's size (its box's diagonal); faceted
shapes and AP242 triangles are taken as they are; assemblies are placed by their
transforms (a part used several times is cut once), each part in its own unit,
with its faces' colours. A face that cannot be cut is left out and the tab says
how many; a model is cut at 8 million triangles (with a warning).

Add Model... (or a file dropped on the panel or on the main window) copies the
file into the map's `models` folder (a file with the same content there is used
again; another one of the same name becomes "<name> (2)"; an OBJ comes with its
.mtl), then reads it in the background. Dropped while no map is open, it waits:
the panel asks for a map and the model goes in once it is open (a map's ZIP or
project.json dropped with it is opened first). A new model stands in the middle
of the takes (else of the tags), its lowest point on the floor, at its file's
unit: a STEP file gives its own; STL and OBJ files give none, so the unit is a
guess from the size (millimetres when the model spans more than 50 of its units,
else metres) that Unit corrects. An OBJ file is turned from y up to z up
(Rotation x 90).

The chosen model (in the list, or a click on it in the view: it is ringed in
orange):

- Unit (mm, cm, m, in, ft) and Scale give its size; Centre (m) is where the
  middle of its box is; Rotation (deg) turns it about the map's x, then y, then z
  axes. Turns and sizes are about its middle, and a model standing on the floor
  stays on it. In these boxes, the wheel or the up and down keys step the value
  (1 cm, 1 degree, 0.01; Shift: ten times more).
- On Floor puts its lowest point on the floor, Centre puts it in the middle of the
  takes, Turn 90 turns it a quarter about the vertical; Undo goes back change by
  change.
- Ctrl+drag on it in the view (Cmd+drag on a Mac) moves it across the floor; with
  Shift, up and down.
- Colour paints its faces that have no colour of their own (a STEP file's colours
  stay); below 100 %, Opacity makes it see-through: the takes and tags inside show
  through it. An opaque model dims the takes and tags it hides. Visible hides it.

Align by points places a model from pairs of points: a point of the model and
where it is in the map. Add Pair, click the point on the model (a corner snaps
within 10 pixels, else the point of the face), then where it is in the map: a
take, a tag's centre or a spot of the floor. Pick on Model and Pick in Map pick
one point of the chosen pair again; a right-click cancels. Both points can be
typed too (x y z: on the model in its file's units, in the map in metres). Each
complete pair places the model again, by least squares: one pair moves it, two
pairs move it and turn it about the vertical, three or more turn it freely -
unless Upright (on at first) keeps it upright: then it only turns about the
vertical, the usual case for a machine on the floor. Scale too fits its size as
well (two pairs or more), for a file whose unit or scale is not known. Each pair's
row gives the distance left between its two points, and the line under Fit the
RMS over all of them: a large one points at a wrong pair. The view marks the pairs:
an orange square on the model, a cyan ring in the map, a dashed line between them.

The models, their placements and their pairs are written to the map folder's
`models.json` as they change, so they come back with the map (also when its ZIP
is opened again: the files already unpacked are kept):

```json
{ "format": "spectrocraft-sound-map-models", "version": 1,
  "models": [ { "name": "machine", "file": "models/machine.stp",
                "position": [0.5, 0.5, 0.0], "rotation": [0.0, 0.0, 90.0], "scale": 1.0, "unit": 0.001,
                "colour": "B4B9C2", "opacity": 1.0, "visible": true,
                "pairs": [ { "model": [0, 0, 0], "map": [2.0, 1.0, 0.0] } ] } ] }
```

A model's point p (in its file's units) is at position + R (scale x unit x p) in
the map (metres), R turning about x, then y, then z by `rotation` (degrees).
`fitScale: true` and `upright: false` appear when they are set. `file` is under
the map's folder, or a full path when the file could not be copied. Remove takes a
model out of the map; its file stays in `models`.

The models are drawn on the processor with a depth buffer (no graphics card
needed), lit from the eye, both sides of a face alike (a room is seen from
inside). On a high-density screen they are drawn at its full density once the
view stops moving.

## 7. Code

Headless parts (no UI, unit tested) in `mobile/src/soundmap/`:

| File | Role |
|---|---|
| `SmMath.h` | vectors, rotations, poses, symmetric eigen, Cholesky, Horn's nearest rotation |
| `SmCamera.h` | lens (focal, distortion, principal point), projection, the phone's holds |
| `SmTagDetector` | AprilTag 36h11 detection (`extern/apriltag`), pixel centres on integers |
| `SmPose` | homography, single-tag pose (both planar solutions), multi-tag resection with its uncertainty |
| `SmSurvey` | the marker map: initialisation, bundle adjustment, the map's frame |
| `SmLevels` | band levels of a take, A weighting, the periodic pink source |
| `SmInterp` | energy-domain interpolation with per-point widths and a mask |
| `SmProject` | the map's files (JSON, CSV), localisation, background margin, drift |
| `SmMapsFolder.cpp` | the phone's maps folder (`rootFolder`, `listMaps`, `create`): the mobile app only |
| `SmMarkersPdf` | printable tag sheets (PDF, exact scale) |

AR tracking (issue #149): `mobile/src/ArTracker.h` with `ArTracker_ios.mm` (ARKit, an `ARSession`
with no view), `ArTracker_android.cpp` + `mobile/android/.../ArTracker.java` (ARCore on its own thread
with an off-screen GL context; `com.google.ar:core`, optional in the manifest) and
`ArTracker_none.cpp` elsewhere; the pose to the map's frame is `scm::smap::arMicPosition` (tested).

UI: `mobile/src/SoundMapPane.*` (the tab), `mobile/src/SoundMapView.*` (the
drawing), `mobile/src/StepSlider.*` (the band slider; its finger logic in
`StepDrag.h`, tested in `mobile/tests/TouchTests.cpp`); MainScreen owns the camera and the takes. Tests:
`mobile/tests/SoundMapTests.cpp` (the study and a demo map behind
`SC_SOUNDMAP_STUDY=1` / `SC_SOUNDMAP_DEMO=<folder>`). Desktop development hooks:
`SC_MOBILE_SOUNDMAP=<map folder>` and `SC_MOBILE_SOUNDMAP_MODE`; `SC_MOBILE_BAND=<step>[,<ms>]` leaves
a finger on the band slider (for screenshots of its bubble).

Desktop: the desktop compiles `SmPose`, `SmSurvey`, `SmLevels`, `SmProject` and `SmInterp` (not the
detector, the maps folder or the PDF) for the Sound Map panel: `include/SoundMapPanel.h` and
`src/SoundMapPanel.cpp` (the ZIP, the orbit camera `sc::soundmap::Camera`, the Surface's
`sc::soundmap::Plane`, the drawing `SoundMap3DView`, the panel's content `SoundMapViewer`, the
`TipComboBox` whose choices carry tooltips), registered as the dock panel `soundmap` and opened by
`MainWindow::showSoundMapPanel`. The interpolation in space is `scm::smap::SpaceInterpolator`
(`SmInterp.h`). Tests: `tests/regression/soundmap3d.inc`, on a map written and exported by the
phone's code (`SC_SOUNDMAP3D_SNAPSHOT=<folder>` writes pictures of the panel, the Surface's too).

The 3D models: the Models tab is `include/SoundMapModels.h` + `src/SoundMapModels.cpp`; the files
are read by `include/Model3D.h` (STL, OBJ, the placement, `fitPlacement`, models.json) and
`include/StepReader.h` (STEP: the parser `StepFile.h`, the surfaces `StepGeometry.h`, the faces'
triangles `Triangulate2D.h`), the triangles drawn by `include/MeshRaster.h` (CPU, depth buffer, the
model at each pixel for picking). Tests: `tests/regression/soundmap_models.inc` (STEP files built
entity by entity: inward planes, closed seams, inches and degrees, assemblies, AP242 triangles,
mapped items, a torus and a rational B-spline; the panel on a map;
`SC_SOUNDMAP_MODELS_SNAPSHOT=<folder>` writes pictures).

## 8. Not done yet

- The AR method (issue #149) was tried on an Android phone (issue #291: takes
  and the moved check work; two takes out of three could not be read back,
  see above). Still to check on a device: a take at a measured spot 2 m away (the
  readout against a tape), the axes' directions, and the camera frame's
  convention on Android (`arMicPosition` assumes the phone on its side, top to
  the left, for ARCore as for ARKit).

- Not tried on a phone: the iOS camera patch and the Android picture path are
  only compiled (CI). First check on a device: a picture of a tag at 7 m, the
  still's size, the position of one spot in both landscape holds (they must
  agree within about 1 cm).
- Focus lock for the map's pictures (autofocus breathing), a live tag overlay
  in the preview (not possible through JUCE on iOS without shutter sounds).
- Android's input preset: JUCE's Oboe device records with the VoiceRecognition
  preset, not Unprocessed; bands above 4 kHz are device-specific.
- A per-band comparison calibration against a sound level meter.
- Continuous scans with ARKit / ARCore anchored on the same tags; an echo map
  (the phone plays a sweep at every point); several phones recording at once.
