# Changelog

## 2.6.0 (2027-01-01)

Version 2.6 adds a border round the print, polygon masks with as many points as
a subject needs, and sub-folders for exports, puts exporting behind one button,
and deletes a folder's rejects, on the Mac and on Windows.

### New
- **A border round the print,** in a section of its own near the end of the
  Stills inspector. The canvas is as wide on every side, one of seven
  proportions, or any you type, so that the border can be wider on two sides
  than on the others. White, black or a colour of your own, and up to half the
  picture's short edge wide, with most of the slider for the thin ones. The
  picture is never cut, and the film, the meters, the grain and the histogram
  are as without one. Copy and Paste Settings and presets carry it.
- **More points for a polygon mask.** Drag a small dot on its outline to add
  one there; double-click a point, or right-click it, to remove it, down to
  three. A handle in the middle moves the whole mask. Each is one step to undo.
- **Exports into a sub-folder of their own,** made as you export. Settings has an
  Export tab, where its name is put together from parts in any order: the date
  of the folder's first and last shot, the source folder, the date of export,
  the camera's brand and model, the film, and words of your own. A date is
  written in one of eight formats. By camera or film, several exported at once
  are sorted into one for each.
- **Delete Rejected,** for pictures and clips, in the sidebar and the grid. It
  says how many, asks first, and moves them with their settings files to the
  Trash or the Recycle Bin. Nothing is deleted outright: what cannot be moved
  there stays, and is named.
- **1:1 in the crop menu.**

### Changed
- **One Export button,** in the toolbar, writes the picture or clip on screen, or
  those selected, and asks which is meant where both are possible. Command-E on
  the Mac and Ctrl+E on Windows write the one on screen whatever is selected.
- **Long exports:** a ring round the button fills as the export goes, and a click
  on it shows how far it is, the time left, and Stop. The computer stays awake
  until it is over, and quitting meanwhile asks first.

### Fixed
- **A polygon mask's outline is where the mask is.** The mask is filled along a
  curve through its points, but straight lines were drawn between them. Prints
  and exports are as before.
- **Culling under a filter:** after a picture is rejected under No Rejects, or
  unpicked under Picks, the arrow keys go on from where it was instead of from
  the folder's first picture.
- **A slider's digits no longer overlap** as its value changes, on the Mac.
- **Export stays in the toolbar** in the smallest window, on the Mac.
- **Dodge & Burn's buttons** no longer push the inspector's right edge out of view
  once there is a mask, on Windows.
- **A duplicate of a clip** plays with its sound, on Windows.

## 2.5.1 (2026-12-24)

Version 2.5.1 fixes two faults of the Mac app: a hang as it opened a folder,
and colour smeared in some pictures taken at a high ISO. The Windows app has
neither, and is 2.5.0 under a new number.

### Fixed
- **The Mac app could hang as it opened a folder sorted by date shot,** since
  2.2.0, and mostly did where that folder was the first thing opened.
- **Colour smeared across edges in some high-ISO pictures on the Mac,** where two
  things are about as light as each other: a wall into the edge of a head in
  front of it, skin into an iris. Apple's RAW decoder reduces colour noise as
  much for every camera, more than some need: a Lumix S9 or a Nikon Z 7 showed
  it, others little or not at all. From ISO 800 each picture now gets the least
  that takes its colour noise away, never more than before, and pictures below
  ISO 800 stay as they were. Pictures already exported keep the smear until
  exported again; the sidebar's and the grid's prints are made again once.

## 2.5.0 (2026-12-23)

Version 2.5 adds Leica Monopan 50, and a setting for the folder exports start
in, on the Mac and on Windows.

### New
- **Leica Monopan 50,** a black-and-white film for ISO 50 that sees red out to
  780 nm: skin and red things come out lighter than on most other
  black-and-white films, and a red filter costs only about 1.3 stops. Built
  from Leica's own sheet and, for the curve Leica does not plot, from ADOX's
  sheet for HR-50, the same emulsion. Neither maker publishes its grain or its
  sharpness curve: the grain is what Rollei measures for RPX 25, its base film,
  and the sharpness T-Max 100's, moved up by the two films' resolving power.
  With the camera filters, in Stills and in Motion.
- **Choose the folder exports start in,** in Settings: the same folder as the
  picture or clip, as before, or a folder of your own. Export and Export
  Selected open there, in Stills and in Motion, and still let you pick another
  for one export. While a folder of your own is not there, on a drive taken
  away, the picture's or clip's is offered.

### Fixed
- **A rare crash as the Mac app opened,** possible since 2.1.0 when several
  pictures were prepared at the same moment.

## 2.4.0 (2026-12-10)

Version 2.4 makes the sidebar's and the grid's prints faster and keeps them
through updates, makes exports lighter, and gives the Windows app noise
reduction and sharpening like the Mac's.

### Faster
- **Prints for the sidebar and the grid** are decoded at about four times
  their size instead of at full size: 2.3 to 2.7 times quicker on the Mac,
  with the same exposure and colour, and 0.35 s instead of 0.92 s for a 45 MP
  RAW on Windows. They wait while the picture being edited opens or renders,
  so a folder's first picture opens in 0.65 s instead of 1.0 s.
- **Prints are kept through updates.** An update makes them again only when it
  changes how they are made, not every time; until a new one is made, the one
  before stays on screen.
- **Exports use less time and memory** on the Mac: a 45 MP JPEG takes 1.1 s
  instead of 1.5 s, and about 4 GB is given back after each one. The files are
  the same to the byte.

### Changed
- **Credits:** the film profiles built for FLX Film Lab are credited to Felix
  Jablonka, author of FLX Film Lab, in spektrafilm's profile format and for
  its film model. `NOTICE.md` now says which film data is spektrafilm's, that
  every stock's grain comes from its datasheet, and that each profile's
  `datasource` names the values it takes from spektrafilm's profiles.

### Fixed
- **No lighter patch on the prints of some old iPhone DNGs,** on the Mac.

### FLX Film Lab for Windows: detail like the Mac's
- **Noise reduction keeps colour.** It now works in linear light; before, it
  lowered the blue of textured areas by up to 6% and of the darkest areas by
  8%. At low ISO a picture's colour detail stays as it was, and at high ISO
  the colour blotches are at the Mac's level.
- **Sharpening matches the Mac's:** measured on Apple's decode, within a few
  percent of it at ISO 100 and at 3200, with under half its overshoot.
- **Camera noise profiles** from darktable, for some 400 cameras, keep a
  picture full of fine texture, such as foliage, from being taken for noise
  and losing its colour detail and sharpness.
- **Sharper lens correction:** the corrected frame is resampled with
  Lanczos-3 instead of a bicubic, as sharp as Apple's decode, without dark
  rings round lights.

## 2.3.0 (2026-12-09)

Version 2.3 adds a grid for culling, duplicates for a second edit of the
same picture or clip, and a weekly check for updates, on the Mac and on
Windows.

### New
- **Check for updates,** once a week and from Check for Updates… in the app
  menu (the Help menu on Windows): a newer version's release notes and a
  button to download it. The app sends GitHub nothing but its version number
  and installs nothing itself; Settings turns the weekly check off.
- **The grid:** the folder's pictures or clips filling the window to cull them
  (⌘G, or the grid button beside the folder's name), larger, sized with a
  slider, selected and flagged as in the sidebar; Return or a double-click
  opens one in the editor. Selecting decodes nothing, and the grid's pictures
  come as fast as the sidebar's.
- **Duplicates:** a second edit of a picture or a clip, with settings, a flag
  and an undo history of its own, listed right after it as *DSC_0871.NEF 2*
  (⌘D, or the sidebar's right-click menu). No second file is made; a
  duplicate's export is named apart (*DSC_0871-2_Portra400.jpg*) and its
  sidecar, with Save settings beside images on, is `DSC_0871.NEF.2.flx`.

## 2.2.0 (2026-11-24)

Version 2.2 adds grain and compression options for clips, new films and
papers, and sorting by date, on the Mac and on Windows.

### New
- **Grain on clips,** in the Motion mode: the film's own grain on every
  frame, each frame with its own, after the look and the effects. As strong
  as the Stills mode's at the same size on the film, from the shadows to the
  highlights, and sized by the gauge the clip is taken to be shot on: 16 mm,
  35 mm or 70 mm. With Amount and Size, as in Stills. In both apps.
- **Compression for clips:** ProRes 422 Proxy, LT, 422 or HQ, and HEVC 10-bit
  at four levels or a data rate of your own, chosen beside the codec in the
  toolbar, each shown with the Mbit/s it comes to for the clip on screen. The
  HEVC levels are HEVC's own limits for the clip's size and frame rate:
  Standard is the most the clip's HEVC level allows (100 Mbit/s for 4K up to
  30 fps, 160 up to 60, 30 for HD at 30), High and Maximum the next two
  levels', Smaller half of Standard, the same steps cameras' own HEVC is on.
  At 4K 30 fps they keep about 50%, 60%, 70% and 75% of the film's grain
  (ProRes 422 HQ keeps it all). The status line says the rate the file came
  out at. In both apps.
- **Kodak T-Max P3200 and Ilford Delta 3200,** black-and-white films for EI
  3200, each built from its maker's own sheet and metered at EI 3200, as
  they are shot. T-Max P3200 is Kodak's T-MAX Developer curve for EI 3200,
  with its own spectral sensitivity, sharpness and grain. Delta 3200 is
  Ilford's MICROPHEN curve for EI 3200 and its spectrogram; Ilford publishes
  no sharpness or grain, so it takes P3200's.
- **Ilford Multigrade FB Classic,** the fibre-based Multigrade, from HARMAN's
  own sheet: its seven filter grades, grade 1 its own curve as on RC Deluxe.
- **Fujifilm Crystal Archive Type CA, DP II and Maxima,** three colour papers,
  each with its own dyes and spectral sensitivity from Fujifilm's bulletins.
  DP II's curves are Fujifilm's own; Type CA and Maxima take their shape at
  their own D-max: Type CA the softest black, Maxima the deepest.
- **Sort a folder by the date shot,** or by file name as before, from the
  sidebar's ••• menu or View > Sort Folder By: the camera's own date and time
  to the hundredth, a clip's creation time. Kept between launches, the same in
  Stills and Motion.
- **Choose what an export's comment says,** in Settings: *Edited with FLX
  Film Lab.*, the film profile, the paper or print film and the camera filter,
  or nothing at all.

### Changed
- **The comment in an exported picture or clip reads as a sentence:** *Edited
  with FLX Film Lab. Film profile: Kodak Portra 400; paper: Kodak Professional
  Portra Endura*. A print on a motion picture print film names its print film.
- **HEVC files say the level they need,** the lowest HEVC level and tier
  that hold the clip, as cameras label theirs. VideoToolbox labels Main tier
  only and climbs levels with the data rate, so a 4K file at 100 Mbit/s said
  level 6.1, an 8K level, and one above 240 Mbit/s level 7, which few
  players know. On Windows the encoders are told the level and tier.

### Fixed
- **Windows: folders with letters such as ü or é in their name.** Their
  pictures lost what the camera recorded (ISO, orientation, lens and date),
  and Apple Log clips in them were not recognised as log footage.

## 2.1.0 (2026-11-18)

Version 2.1 adds a default film and paper, a choice of export size and a
faster preview, on the Mac and on Windows.

### New
- **Settings: Film & Paper,** a new tab:
  - **A default film and paper** for new pictures, in place of Portra 400
    always.
  - **What a new picture opens with:** the look of the picture before, as
    until now, or the default film and paper.
  - **How the paper follows the film:** each film bringing its own paper, or
    the paper staying while the film changes within its kind (colour, motion
    picture, black and white) and coming back when you return to that kind.
    In Stills and Motion.
- **Export size:** Full Size, or a long edge in pixels, chosen beside the
  format in the toolbar, for Export and Export Selected. A smaller file is
  made from the full-size print and keeps its brightness, detail and grain,
  with clean hard edges. A picture is never enlarged.

### Faster
- **The preview follows a slider faster.** A print control such as
  Brightness or Contrast redraws in about 45% less time on the Mac and in
  about half the time on Windows; Exposure in 16% and 23% less. The larger
  preview sizes gain as much.
- **Opening a picture** takes about 15% less time on the Mac, and the loupe
  follows the pointer in about 30% less.
- **Stepping through a folder** at a quick pace: a picture still being
  decoded ahead is shown when that decode is done, instead of being decoded a
  second time beside it. Clicking on every half second or so takes about half
  the time on the Mac.
- **Sliders stay smooth** right after a picture opens, on the Mac: the picture
  beside it is decoded ahead in four bands, which wait while a slider moves.
- **The first launch after an install or an update** no longer compiles the
  shaders, on the Mac.

### Changed
- **The folder sidebar lists RAW files only.** JPEG and TIFF files beside
  them, often exports or edits of the same RAWs, are left out; a JPEG or TIFF
  still opens on its own.
- **A Liquid Glass icon** on macOS 26, with dark, clear and tinted forms.

### Fixed
- **No black specks in the preview beside bright lights,** such as lamps at
  night or the sun through branches. Exports at full size never had them.
- **No magenta specks round bright lights on Windows,** in the preview and in
  exports.

## 2.0.0 (2026-11-14)

Version 2.0 adds a multi-image workflow: a folder sidebar to cull, edit and
batch-export pictures and clips, on the Mac and on Windows.

### A multi-image workflow
- **Folder sidebar:** Open Folder (⇧⌘O) lists a folder's pictures beside the
  print; opening one picture lists its folder too. Step through them with ↑
  and ↓ (⌘↑ and ⌘↓ anywhere); the next picture is decoded ahead, so it is on
  screen at once.
- **Culling:** pick (P), reject (X) or unflag (U) pictures, from the keyboard,
  the right-click menu or the flag and cross on the row under the pointer, and
  show all, only the picks, or all but the rejects. Rejects are left out of
  batch actions and never deleted.
- **Batch editing:** Paste Settings to Selected puts the copied settings on
  every picture selected (⌘-click, ⇧-click, ⌘A), each keeping its own masks,
  gradients and crop.
- **Batch export:** Export Selected (⇧⌘E) prints every picture selected at
  full size, each with its own settings; a picture never opened gets the look
  on screen, metered for itself.
- **Settings kept between launches:** each picture's settings and flag stay in
  the app's library. With Save settings beside images (in Settings) they also
  go into a small `.flx` file beside the picture, which travels with the
  folder and opens in both the Mac and the Windows app.
- **The same in Motion:** a folder of log clips, each shown graded with its
  own look; Copy Look and Paste Look (⇧⌘C, ⇧⌘V), also to a selection; and
  Export Selected, which renders each clip with its own look.

### Other UI improvements
- **A Settings window (⌘,)** for how the app looks and works, the same for
  every picture and clip:
  - **Text size:** Standard, Larger or Largest, for the inspector and the
    sidebar, their text, controls and width together.
  - **Control names:** Photographic, the names Lightroom and Capture One use,
    or Darkroom, the print controls underneath; each tooltip names the other.
  - **Preview size:** how large the Stills preview is drawn, sharper or
    quicker to redraw; export is always at full size.
  - **Save settings beside images:** each picture's settings also in a small
    `.flx` file beside it, which travels with the folder.
  - **Films:** which films the Film menu lists. One left out still opens with
    a picture, clip or preset that uses it.
- **Before / After:** Original (`\`, in the toolbar) shows the RAW as macOS
  renders it, in the print's place.
- **Capture data in the status line:** camera, focal length, shutter speed and
  ISO.
- **Hide Mask Lines** is now an eye in Graduated Exposure and Dodge & Burn
  (⇧⌘H, in the View menu); Before / After takes its place in the toolbar.
- **Switching between Stills and Motion is immediate:** both halves stay open,
  so the window no longer pauses and the toolbar no longer fades. The presets
  now sit with Crop, Before / After and Loupe.

### FLX Film Lab for Windows: a visual overhaul
The Windows app is redrawn to look more in line with the Mac app.
- **A toolbar in icons** of the app's own design, each with its name and
  shortcut in its tooltip.
- **Pop-up menus:** the current choice ticked, long lists in one scrolling
  column, and the mouse wheel scrolls the panel instead of changing a setting.
- **The inspector:** the selected option in the accent colour, and icons on
  the crop, gradient and mask buttons.
- **The sidebar and the window:** pick and reject buttons on the row under the
  pointer, thin scroll bars, rounded menus and tooltips, and dark window
  frames.

### More for Windows
- **Everything new in 2.0,** with Ctrl in place of ⌘.
- **Clear messages for RAW files it cannot read:** Nikon's High Efficiency RAW
  (HE and HE★) and Sony's lossless compressed RAW at M and S size, with what
  to do instead.
- **Previews in the monitor's colour** on wide-gamut and calibrated monitors,
  as on the Mac; exports are unchanged.

### New films and filters
- **Fujifilm Neopan 100 Acros II, Agfa APX 100 and Agfa APX 400:** three
  black-and-white films, each built from its maker's own datasheet; the V-Log
  LUT pack has them too. 58 film stocks in all.
- **Kodak Wratten 82A and 82C cooling filters** on every colour film, from
  Kodak's own data: for warm morning and evening light, and for lamps warmer
  than a tungsten film's 3200 K.

## 1.5.0 (2026-11-11)

Kodak's black-and-white motion picture pair, two Elite Chrome slides,
Polaroid's peel-apart prints, ovals in Graduated Exposure and a switch for the
mask lines: 55 film stocks and 14 print stocks in all.

### FLX Film Lab for Windows
- **Everything new below,** with Ctrl in place of ⌘: the new films, Polaroid's
  processing temperatures, ovals in Graduated Exposure and Hide Mask Lines
  (Ctrl+Shift+H).

### New
- **Kodak Double-X 5222 and its print film, Kodak 2302:** Kodak's
  black-and-white motion picture negative, printed on its release print film
  and projected, each from Kodak's own data. Picking Double-X moves the print
  onto 2302. The V-Log LUT pack has it too.
- **Polaroid's instant prints:** 553, Polapan Pro 100 and Polacolor 559 (the
  Polacolor ER of 669), Polaroid's 4x5 peel-apart films, each from Polaroid's
  own data sheet. The film is the print: shown as it is, on its own 4x5 frame,
  with a choice of the three processing temperatures its sheet plots, 55, 70
  and 95 F. The V-Log LUT pack has them too, at 70 F.
- **Ovals in Graduated Exposure:** exposure compensation inside an oval, or
  outside it, fading out over its Feather: to give a subject more light or its
  surroundings less, on the film. It stretches, tilts and moves like a Dodge &
  Burn oval, and stacks with the gradients.
- **Hide Mask Lines** (⇧⌘H): the masks' and gradients' lines off the print, to
  judge it without them; they go on acting.
- **Kodak Elite Chrome Extra Color 100 and Elite Chrome 200:** Kodak's E-6
  slides of 2005, each from Kodak's own data, as Kodak drew them: Extra Color
  the most saturated of the consumer slides, and both with greys that run cool
  on the light table, as their sheets put them; an 81C warms them back. The
  V-Log LUT pack has them too.

### Changed
- **A line of films in order of speed:** the Film menu lists Velvia 50 before
  Velvia 100, Kodachrome 25, 64 and 200 in that order, and Vision3 50D before
  200T, 250D and 500T.
- **A slide's LUT names no paper:** Motion's Export LUT titles a slide by its
  film alone and says it is viewed on a light table, where it named the paper
  the slide was never printed on.

## 1.4.0 (2026-11-07)

Curves, a histogram, a loupe and undo, eight films from Ilford and Konica,
and a window that keeps up with a dragged slider: 49 film stocks and 13 print
stocks in all.

### FLX Film Lab for Windows
- **Everything new below,** with Ctrl in place of ⌘: the curves and the
  histogram, the loupe (Ctrl+L), undo and redo (Ctrl+Z, Ctrl+Y), the new films
  and the metadata.
- **Graphics cards with less memory:** where the card is short of it, a
  picture is decoded on the CPU, by the same arithmetic, and an export is
  printed in tiles that come out as the whole print would; the loupe holds
  only its part of the picture on the card.

### New
- **Curves and a histogram:** the finished print's RGB histogram, and point
  curves laid on the print last, one for all three channels and one for each.
- **A loupe** (⌘L): the print at 100%, as the export has it, under a square
  dragged over the print.
- **Undo and redo** (⌘Z, ⇧⌘Z), one step per gesture, with a history for each
  picture and each clip.
- **What made the print, in its metadata:** FLX Film Lab and its version, and
  the film, its camera filter and the paper, in exported pictures and clips.
- **Five Ilford films:** Delta 100, Delta 400, FP4 Plus, Pan F Plus and Ortho
  Plus, each from HARMAN's own data.
- **Three Konica films:** Centuria Super 100 and 1600, and Impresa 50, each
  from Konica's own data.

### Changed
- **The Mac app's window keeps up with a dragged slider:** a slider tick
  redraws only its own part of the inspector, and a new frame only the print
  and what is measured of it. That is less than half the work 1.3.0 did for
  each.
- The Print shows the histogram and the curves in place of the paper's
  characteristic curve.

## 1.3.0 (2026-11-02)

FLX Film Lab for Windows, motion picture films and their print films, and
the filters and white balances for shooting tungsten film: 41 film stocks
and 13 print stocks in all.

### FLX Film Lab for Windows
- **Stills and Motion on Windows,** on the same film engine and film data as
  the Mac app, with a RAW decoder of its own that gives each camera Apple's
  colour. An installer for 64-bit Windows 10 and 11; the source is in
  `windows/`.
- **The Mac remains the main development platform.** The Windows app receives
  limited testing, on a single configuration: Windows 11 with an NVIDIA RTX
  graphics card.

### New
- **Motion picture films:** Kodak EXR 50D and EXR 200T, and Kodak 5251 50T,
  Kodak's camera negative of 1962, each built from its own published data.
- **Print films:** Fujifilm F-CP 3519, F-CP 3510 and Eterna-CP 3513DI, and
  Kodak 5385, 5251's print film.
- **Kodak Wratten 85 and 85B conversion filters,** for tungsten film in
  daylight.
- **Camera filters on every colour film,** where slides alone had the 81C and
  812.
- **Daylight D55 and Tungsten 3200 K white balances,** the films' own lights.
  Daylight and Tungsten are now labelled Daylight D65 and Tungsten 2850 K.
- **V-Log LUT pack:** the new films, and EXR 200T and 5251 converted for
  daylight through an 85, EXR 200T also through an 85B.

### Changed
- Tungsten films are balanced for a 3200 K lamp, as their datasheets say,
  instead of a household bulb: under Film reference a 3200 K lamp now prints
  neutral, and household bulbs warm.
- Picking a motion picture film moves the print onto its own print film, and
  picking a still film moves it back onto its paper.
- Fujifilm's motion picture films print on Fujifilm's F-CP 3510 instead of
  Kodak 2383, in the LUT pack too.
- The 81C is Kodak's Wratten 81C instead of Tiffen's, and prints almost the
  same; the 812 stays Tiffen's.
- The V-Log LUT pack leaves out Portra 800 pushed one and two stops; the app
  keeps them.

## 1.2.1 (2026-10-29)

### Fixed
- Every film stock, and every photo, has its own grain. In 1.2.0 all stocks
  drew the same grain pattern, only stronger or weaker, so HP5, Tri-X and
  Neopan 1600 looked alike.

## 1.2.0 (2026-10-28)

### Added
- Sharpness, Film or Camera, under Film & Paper. Camera keeps the camera
  file's own detail, with the film's colour, halation and grain. Film, the
  default, gives the film's own detail, softer at the finest scale on 35 mm,
  as the film is.

### Changed
- Grain, rebuilt. Each stock's grain is its datasheet's — Fujifilm's and
  Agfa's RMS granularity, Kodak's Print Grain Index, and Kodak's Vision3
  curves for each layer — where every colour stock had the same before.
  It is coarsest where a negative is thin, as film's is, and its dye clouds
  and silver clumps have a real size on the film, so the preview shows the
  grain the export has. No more per-pixel colour speckle.
- 120 is a 6×9 frame, 84 × 56 mm, where it was 56 mm on the long side, so
  grain, halation and edge effects are finer on it, as on the real negative.
- A 4:3 picture — Fuji GFX, Micro Four Thirds — spans the frame's short side,
  24 mm on 35 mm and 56 mm on 120, rather than its long side, so it sits on
  the film as large as it fits, as a 3:2 one does.
- Film format sits under Film & Paper, next to Sharpness.

## 1.1.2 (2026-10-26)

A small update, now for macOS 26 and Apple Silicon.

### Fixed
- The export format in the toolbar shows its name again; in 1.1.1 it was an
  empty field.
- The toolbar is one tone across.

### Changed
- Needs macOS 26 or later and a Mac with Apple Silicon. 1.1.1 remains for
  macOS 14 and 15, and for Intel Macs.

## 1.1.1 (2026-10-25)

A small update.

### Fixed
- Double-clicking a slider resets it again; in 1.1.0 it didn't.

### Changed
- Film format defaults to 120, so grain is finer out of the box.
- Built with Xcode 26: on macOS 26 the app takes the system's current look.

## 1.1.0 (2026-10-25)

Crop and straighten, presets, copy and paste settings, and four new film
stocks: 38 film stocks and 9 print stocks in all.

### New
- **Crop & straighten** (⌘R): aspect presets (3:2, 4:3, 5:4, 65:24, custom,
  free), quarter turns and mirrors, and levelling by slider or by drawing
  along the horizon. The meters read only the crop.
- **Presets:** save settings by name and apply them to any image later.
- **Copy and paste settings** between images (⇧⌘C, ⇧⌘V).
- **New film stocks:** Kodak T-Max 100, Royal Gold 100 and Vericolor III 160,
  and HARMAN Phoenix 200, each built from its own datasheet.
- **Tiffen 81C and 812 warming filters** for slide film.
- **Insta360 I-Log** in the Motion mode and LUT export.
- **V-Log LUT pack:** now 46 tables, with the new stocks.

### Changed
- Sharper preview: 2560 px by default, up to 4096, remembered between launches.
- New images start with Auto Exposure on, and Auto Brightness and Auto Contrast off.
- Toolbar reorganised; in Motion mode the export format now sits beside Export.

### Fixed
- Slides could show as negatives after "Print on paper" had been set on a negative.
- Double-clicking a slider now resets it.

## 1.0.0 (2026-10-23)

The first public release.

- **Stills:** a RAW photo through a spectral film model and a darkroom print, after
  spektrafilm, with NegPy-style print controls. These include grade and split
  grade, shadows and highlights, colour timing, masked dodge and burn, graduated
  exposure, bloom and glow.
- **Motion:** log clips graded through the same model, with playback and export.
  The formats are Nikon N-Log, Panasonic V-Log, Apple Log and Apple Log 2,
  Fujifilm F-Log and F-Log2, Canon Log 2 and 3, and Sony S-Log3.
- **LUTs:** `flxlut` bakes a look into a .cube for each of those log formats, and
  the app's Export LUT… does the same for the open clip.
- **V-Log LUT pack:** every film stock as a Real Time LUT for Lumix cameras,
  and Tri-X through its five filters, attached to the release
  (`tools/lut/vlog_pack.py`).
- **Films:** 34 film stocks, 37 counting the pushed versions, and 9 print stocks:
  seven papers and two cinema print films. 20 of the stocks are built here
  from their manufacturers' datasheets:
  - every slide film;
  - Superia 1600 and Superia Reala;
  - Agfa Optima II and Portrait XPS;
  - Eterna Vivid 160T, Eterna 500T and Reala 500D;
  - the black-and-white films (Tri-X, also pushed two stops, HP5 Plus, Neopan
    1600 and APX 25), printed on Ilford Multigrade.
