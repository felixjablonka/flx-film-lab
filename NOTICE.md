# Notices and attribution

FLX Film Lab is licensed under the **GNU General Public License v3.0** (see `LICENSE`).
Copyright © 2026 Felix Jablonka.

## agx-emulsion / spektrafilm

Copyright © Andrea Volpato — <https://github.com/andreavolpato/spektrafilm>
(the project was formerly, and is still reachable as, `agx-emulsion`).

FLX Film Lab's render engine is a port of spektrafilm's physical model to Metal.
The following are direct ports, and the Metal source names its Python original
at each one:

- Hanatos-2025 spectral upsampling and the film sensitivity projection
  (`utils/spectral_upsampling.py`), consumed here as a baked chromaticity LUT
- characteristic-curve development and DIR couplers (`model/develop.py`,
  `model/couplers.py`)
- the dichroic colour enlarger and print exposure (`runtime/stages/printing.py`,
  `model/color_filters.py`)
- the print scan and viewing transform (`runtime/stages/scanning.py`)
- in-emulsion scatter and back-reflection halation (`model/diffusion.py`)
- Mitchell–Netravali LUT interpolation (`utils/fast_interp_lut.py`)

Its grain model's particle counting (`model/grain.py`) is used when the packs
are baked (`tools/bake/grain.py`): it shares each density's grain between a
film's emulsion layers, and gives slides and black-and-white films, whose
sheets plot no granularity curve, the course of their grain with density. The
grain itself is FLX Film Lab's, from each stock's datasheet (item 3 below).

spektrafilm is GPLv3, and its author states that derivative work includes
software directly inspired by its methods. FLX Film Lab is therefore GPLv3.

Film modelling powered by `spektrafilm`.

### Profile data — CC BY-SA 4.0

The film and paper data in `FLXFilmLab/Resources/packs/` is licensed
**CC BY-SA 4.0** (`packs/LICENSE-CC-BY-SA-4.0.txt`; the same text is
`profiles/LICENSE-CC-BY-SA-4.0.txt`). The packs hold each profile re-serialised
for the engine, with what it reads of spektrafilm's spectral data: its
upsampling tables, baked for each stock into the `.tclut` files, and its
filters and illuminants (`shared.json`). The profiles come from two places:

- **spektrafilm's own profiles, by Andrea Volpato**: 14 film stocks (Kodak
  Portra 160, 400 and 800 with Portra 800's two pushes, Ektar 100, Gold 200,
  Ultramax 400, the four Vision3 stocks and Verita 200D, and Fujifilm C200,
  Pro 400H and X-TRA 400) and all eight of its print stocks, baked from
  spektrafilm at 3bb2c2d. Their curves, spectra and couplers are spektrafilm's.
  What this app changes in them is listed below: every stock's grain is FLX
  Film Lab's (item 3), Gold 200 and Ultramax 400 suggest another paper
  (item 14), and Vision3 200T and 500T are balanced for 3200 K (item 16).
- **Profiles by Felix Jablonka, author of FLX Film Lab** (`profiles/`): the
  other 58, built here from the manufacturers' published data, in
  spektrafilm's profile format and for its film model, taking values from its
  profiles where a sheet gives none. Each profile's `datasource` names them
  (items 10, 11, 15, 17 and 18). They are CC BY-SA 4.0, as spektrafilm's
  profiles are.

Attribution: spektrafilm profiles by Andrea Volpato
(<https://github.com/andreavolpato/spektrafilm>); FLX Film Lab profiles by Felix
Jablonka (<https://github.com/felixjablonka/flx-film-lab>). The datasheets are
listed under *Manufacturer datasheets* below.

## NegPy

Copyright © marcinz606 and contributors — <https://github.com/marcinz606/NegPy>

No NegPy code is included. Its **darkroom control design** is the model for
FLX Film Lab's tone stage, and several of its numeric choices are reused:

- contrast as an **ISO-R** grade value, and split grade as zone-local slope
  rotation in ISO-R points
- **zone controls**: separate shadow/highlight moves that spare the midtones,
  and regional colour weighted by the same zones
- regional (global / shadow / highlight) **colour timing**
- per-layer **crossover trims** on grade, toe, shoulder and midtone gamma
- **masked dodge & burn** as a print-exposure change rather than a brightness
  overlay, with polygon / oval / gradient shapes, invert, and a per-mask
  **local grade**
- **auto density and auto grade metered on textured areas only** (NegPy 0.58,
  after Boyack & Juenger, US 5,724,456), with a partial pull so a low-key or
  high-key frame keeps its mood

NegPy is GPLv3.

## Documented departures from the references

Kept here rather than buried in the source, because they are the places where
FLX Film Lab is *not* a faithful reproduction:

1. **Output gamut compression** is spektrafilm's `oklch` algorithm — chroma as
   a fraction of the most the output space can hold at that lightness and hue,
   through the Reinhard knee — with the boundary found per pixel by bisection
   instead of read from a cached table. spektrafilm's main-branch default is
   CAM16-UCS, which is far costlier per pixel. The knee is upstream's retuned
   (0.95, 1.0, 1.6) from its experimental branch, which leaves in-gamut colour
   alone; its optional lightness compression is not ported, since it would pull
   a slide's clear base below white.
2. **In-emulsion scatter** uses the mean of the three per-channel sigmas rather
   than blurring each channel separately. They differ by under 30% and land
   below one pixel at any real output size. Back-reflection halation — the
   visible part — keeps its exact per-channel strengths and sqrt(k) bounce
   widths.
3. **Grain is FLX Film Lab's own, from each stock's datasheet**
   (`tools/bake/grain.py`), spektrafilm's stocks included, where spektrafilm
   gives every colour stock the same grain, set by eye. Each sheet's diffuse
   RMS granularity (for Kodak's colour negatives for stills, its Print Grain
   Index) sets the level; Kodak's per-layer curves for Vision3 and EXR set the
   course with density, which every other colour negative follows, and slides
   and black-and-white films take theirs from spektrafilm's particle counting
   (see above). It is drawn per emulsion layer, fast, medium and slow, as
   Selwyn's law has it: each pixel draws noise of the variance its area on the
   film calls for, spread over the layer's dye clouds or silver clumps, which
   are micrometres in size whatever the pixel pitch. spektrafilm's
   Poisson–Binomial particle draw is not used. The grain's effect on the
   *average* colour is taken back out: the grain's mirror image (the clean
   density less the grain) is printed too, the mean of the two prints holds the
   shift and none of the texture, and each pixel is scaled so that its
   neighbourhood of that mean (a 3 px Gaussian) holds the grain-free light.
   Grain drawn per pixel is noisier the smaller the pixel, and through the
   nonlinear print and scan that noise shifted the mean colour with resolution —
   a full-size export came out cooler and lighter than the preview. The
   measured curves are large-area densities with grain already in them, so the
   grain-free mean is also the faithful one. The correction is a gain rather
   than an offset because an offset pushed the dark channel of saturated
   colours below zero, where every file clips it.
4. **Toe and shoulder** are exponential-reach lifts of the paper-black ceiling
   and paper-white floor, not NegPy's softplus knees. NegPy draws its own
   straight line and adds knees to it; here the paper curve already carries its
   own toe and shoulder, so a softplus bound would compress a second time even
   at slider zero. The reformulation is exactly identity at zero, which is what
   lets the parity tests hold.
5. **RAW decoding** goes through Core Image rather than LibRaw, so the absolute
   scale of the decoded linear values differs from spektrafilm's. The mid-grey
   metering normalises this away before the film stage.
6. **Scanner black/white correction** (`ScannerParams.black_correction` /
   `white_correction`) is not ported. It is off by default upstream.

7. **Exposure holds the print time fixed** rather than re-timing the enlarger
   for the negative's density (agx's `print_exposure_compensation`). Upstream's
   behaviour is the darkroom reflex but makes the control invisible. This
   matches what agx itself does under `lut_mode`.
8. **Transparency scans are white-balanced on the film base**, which agx does
   not do — its `scan_film` reports absolute transmittance. A projector, a light
   table and a scanner all take clear film as their white point. Here that is a
   von Kries adaptation (CAT02) from the base to the light table's own
   illuminant. Off (`Recipe.normalizeToBase = false`) reproduces agx exactly,
   which is how the parity harness runs it.
9. **Brightness, Shadows and Highlights act on the print's lightness**, not on
   density, and move all three dye layers together by their mean density.
   NegPy's zone density offsets and its density-domain zone weights reached
   far into the midtones on these papers and could reverse tones at full
   travel; here each control keeps to its band and the curve stays monotone.
   The split-contrast and regional-colour zones use the same lightness scale.
   Auto Contrast fits the frame's textured shadow-to-highlight range onto the
   paper rather than NegPy's textural-range formula.
10. **27 colour profiles are built here rather than upstream** — every
   slide film (Provia 100F, Provia 400X, Astia 100F, Velvia 50, Velvia 100,
   Ektachrome E100, Elite Chrome Extra Color 100 and Elite Chrome 200,
   Kodachrome 25, 64 and 200), Superia 1600 and Superia Reala
   100, Agfa Optima II 100 and Portrait XPS 160, Fujifilm's Eterna Vivid
   160T, Eterna 500T and Reala 500D motion picture negatives, Kodak Royal Gold
   100 and Vericolor III 160, Kodak's EXR 50D, EXR 200T and 5251 50T motion
   picture negatives, Konica's Centuria Super 100 and 1600 and Impresa 50, and
   HARMAN Phoenix 200, in `profiles/`;
   for the four agx also has (Provia 100F, Velvia 100, Ektachrome E100 and
   Kodachrome 64), they replace its profiles. Their characteristic curves,
   spectral sensitivities and, where a sheet plots them, dye spectra are
   extracted from the manufacturer datasheets. What a sheet does not give — the
   base density, the Hanatos-2025 adaptation, the coupler matrix, and the dye
   spectra the negatives' sheets lack — is inherited from the agx profile of
   the same or a sister stock (for Agfa's two, which agx has none of, the one
   whose dyes fit the neutral spectra Agfa plots best: X-TRA 400). Each records the split in its own `datasource`
   field. They are derivative of agx profile data and so remain CC BY-SA 4.0.
   The sheets' integral densities (Status A for a slide, Status M for the
   negative) are converted into dye amounts with the dye spectra. A slide's red
   and blue layer speeds are set so a grey views neutral from three stops under
   mid-grey to two over, as each of these sheets says its greys are, within
   0.07 decades of where the sheet draws them; a trace alone left visible
   casts. Kodak's Elite Chrome Extra Color 100 (E-126E) and Elite Chrome 200
   (E-148E), both of 2005, are not: their layers stay as drawn, and their
   greys view blue (b* -11 and -8 at mid-grey), where Kodak draws the blue
   layer reaching a density of 1.0 0.10 and 0.07 decades before the green and
   the sheets' own spectral sensitivities put it there too in daylight. They
   take from agx only E100's coupler model, at its own strength: their base is
   their curves' own D-min in their own dyes (neither sheet plots a D-min
   spectrum), their sensitivities continue past the plotted range at their own
   final gradients, and they run without agx's per-stock adaptation window. Superia 1600 is metered at its EI 1600, takes the per-layer contrast
   correction agx applied to its X-TRA 400 against Fujifilm's sheet (red
   x0.922, green x0.965, blue x1.093), and has its layer speeds set so a grey
   prints neutral; Superia Reala 100 takes the same correction, metered at its
   ISO 100. A negative is metered at its rating on its sheet's axis where the
   axis places that rating (Agfa's do exactly), at camera stop 0 on Fujifilm's
   Eterna sheets, and else (Reala 500D) where those put normal exposure, 1.05
   decades over the speed point. Agfa's two print on Portra Endura, agx having
   no Agfa paper, as the paper their greys print most neutral on. A colour negative missing from agx's neutral-filtration
   table, as Superia 1600 is, has the filtration solved for a neutral mid-grey,
   as item 11's black-and-white negatives on colour paper do. The Status A and
   M responsivities in `tools/bake/data/densitometer/` are agx's digitisation
   of ISO 5-3, after Giorgianni & Madden (2009). Colour films can be shot
   through Kodak's Wratten 81C warming filter, 82A and 82C cooling filters
   and 85 and 85B conversion filters, their transmittance read off Kodak's
   Wratten 2 sheets for the 81, 82 and 85 series, and Tiffen's own 812, read
   off Tiffen's *Filter
   Specifications* catalogue (p. 16), each multiplied into the film's
   spectral sensitivities, with the exposure opened up by each filter's
   factor for the green-sensitive layer, taken in daylight for the 85 and 85B,
   the light they are made for, where the print time is set too (agx has
   camera filters for none of its stocks). Royal Gold 100 (Kodak E-41) and Vericolor III 160 (Kodak E-26) take
   less from agx: their base is their sheet's own D-min spectral density rather
   than a donor's base and mask. Their dyes are those of the agx negative that
   best fits what the sheet's midscale neutral adds over D-min (Ektar 100;
   Fujifilm C200), each moved and stretched about its peak until the three add
   up to that neutral. They run without agx's per-stock spectral adaptation
   window, which is fitted to agx's own stocks' sensitivities. Konica's
   Centuria Super 100 and 1600 (2002) and Impresa 50 Professional (TDSN-501,
   1998) are built the same way, all three on Fujifilm X-TRA 400's dyes, whose
   refined sums fit all three sheets' neutrals closely with small moves, as one
   family;
   their spectral sensitivities continue past the plotted range at their own
   final gradients rather than on a donor's tails. The Centurias' D-min
   spectra read 0.05 to 0.10 denser through Status M than their own curves'
   D-min, a conflict within each sheet: the profiles keep the curves'
   densities over the spectral D-min. Impresa 50's sheet gives no granularity;
   it takes Konica's own step between the two Centurias (RMS 4 and 6), carried
   down one stop: 3.6. HARMAN Phoenix
   200 (technical information, Sep 2024) goes further:
   - Its sheet plots relative log exposure, and its ISO 200 was measured by the
     ISO method, so the curves' ISO 5800 speed point is put at sqrt(2) / 200
     lux-seconds. It is metered at EI 125, within HARMAN's EI 100-200.
   - Its spectral sensitivities, plotted on a linear scale, are read as
     plotted. It has no orange mask, so its base is its fog and stain, in Kodak
     Gold 200's dyes (HARMAN publishes no dye spectra).
   - It runs without DIR couplers. Its curves are twice as steep as a usual
     negative's, and at agx's coupler strength the inhibition would exceed its
     whole contrast.
   - Its enlarger filtration is solved at bake time in agx's pipeline for every
     colour paper and carried in the neutral-filter table, since the engine's
     solve does not reach its yellow from agx's default.
   - Its paper grades reach R400 rather than R180, by its contrast over Portra
     400's (`gradeSoftest`), and it opens at R200.5 (`gradeDefault`).
   - Its halation is agx's preset for a film with no antihalation layer.
   Kodak's EXR 50D (H-1-5245, 1999, and its 2003 edition) and EXR 200T
   (H-1-5293, 1999) take their curves, spectral sensitivities, base (D-min),
   midscale neutral, MTF and per-layer granularity from their own sheets, and
   EXR 50D its three dyes, which its 2003 edition plots; EXR 200T's dyes are
   EXR 50D's, the sister stock's own, which add up to 200T's neutral without
   moving. Mid-grey is placed at Kodak's normal exposure, camera stop 0 on the
   2003 edition's scale over 50D's curves (10/EI lux-seconds), 200T by the
   same rule at EI 200. Both sheets plot only to about three stops over normal;
   the curves continue at their final gradient for 0.8 decades, as the
   black-and-white negatives' do. From agx they take only the coupler model
   and the light, of the Vision3 stock of the same balance and speed (for
   200T the 3200 K lamp its own sheet names, item 16), and no spectral
   adaptation window; they print on Fujifilm F-CP 3519 (item 15).
   Kodak's 5251 50T (1962) takes its curves, spectral sensitivities and
   equivalent dyes, with their negative lobes, from the figures of the paper
   that introduced it (W. I. Kisner, Journal of the SMPTE 71(10), 1962), traced
   off scans (`tools/bake/kodak_1962_sheets.py`); their log exposure axis is
   unnumbered and read at the scale of their density, as Kodak draws its
   curves (its 1968 paper on 5254, "structurally the same", marks the axis in
   decades as long as its density units). EI 50 tungsten and the 3200 K
   balance come from Kodak's announcement (American Cinematographer, June
   1962), mid-grey at Kodak's normal exposure, 10/EI, on its ASA/ISO speed
   point. It runs without DIR couplers, which it predates; the BBC's film-only
   MTF (C. B. B. Wood, BBC Research Department Report 1966/31) sets its blur.
   From agx it takes the base and mask of Vision3 200T, and its grain is EXR
   200T's per-layer curves; it prints on Kodak 5385 (item 15).
11. **Black-and-white stocks are built here, from datasheets alone** — Kodak
   Tri-X 400 (Kodak F-4017), Kodak T-Max 100 (Kodak Alaris F-4016), Kodak
   T-Max P3200 (Kodak Alaris F-4001, revised 04-19), Ilford HP5 Plus, Delta
   100, Delta 400, Delta 3200 (with its 2010 edition), FP4 Plus, Pan F Plus,
   Ortho Plus and Ilford Multigrade RC Deluxe and FB Classic (HARMAN technology
   technical information), Fujifilm Neopan 1600
   (Fujifilm AF3-608E), Fujifilm Neopan 100 Acros II (Fujifilm AF3-0258E), Agfa APX 25
   (Agfa's Professional range sheet), Agfa APX 100 and APX 400 (Agfa-Gevaert's
   technical data for each, 1995, read beside the range sheet), Leica
   Monopan 50 (Leica's technical data, June 2025, with ADOX's technical
   description of HR-50, the same emulsion, 20 Nov 2018, for the
   characteristic curve Leica does not plot; `tools/bake/leica_adox_sheets.py`),
   and Kodak Double-X 5222 (Kodak H-1-5222, editions of 2003 and 2022) and its
   release print film Kodak 2302 (Kodak H-1-2302), in
   `profiles/` by
   `tools/bake/build_bw_profiles.py`. agx's own black-and-white work (its own
   Double-X and 2302, a Tri-X reversal) sits on its unmerged `dev` branch with
   a one-channel pipeline; the Double-X and 2302 here are built from Kodak's
   sheets, not from those. Here a silver layer is carried as three identical channels a third
   each, so the three-layer engine renders it unchanged and neutral by
   construction, with grain drawn once for all three. The films copy no agx
   data, only its format and model; the papers' printing level is set against
   agx's Portra Endura, and 2302's against its 2383 (below). Choices the
   datasheets leave open: mid-grey sits
   1.007 decades over the ISO speed point; film curves continue at their final
   gradient for 0.8 decades past the plotted range; Ilford's wedge spectrograms
   are read as relative log sensitivity rather than as tungsten-weighted, which
   would give HP5 Plus a red-filter factor of 12-16x (Ortho Plus's own daylight
   and tungsten ratings, ISO 80 and 40, bear the reading out); Ilford publishes
   no RMS granularity, so each of its films takes the Kodak film of its class:
   HP5 Plus Tri-X's 17, Delta 100 and 400 T-Max 100's and T-Max 400's 8 and 10
   (Kodak F-4016, F-4043), Delta 3200 T-Max P3200's (below), and FP4 Plus,
   Pan F Plus and Ortho Plus HP5 Plus's
   17 stepped to their speeds as Agfa's APX 25, 100 and 400 step (7, 9, 14);
   Ortho Plus takes only the filters its sheet lists, blue, green and yellow;
   Multigrade FB Classic's sheet plots density over the paper base and gives
   the base no figure, so it takes RC Deluxe's, 0.056; Multigrade is modelled as one
   emulsion at grade 1, so its contrast comes from the Contrast control rather
   than from enlarger filtration; halation, which agx tunes per dye layer,
   takes the bottom layer's strength on all three; and the scatter, with
   development's adjacency effect run as the layer's own DIR-style inhibition,
   is fitted to Kodak's published MTF for Tri-X in D-76 (F-4017) rather than
   taken from agx's colour defaults — Ilford's films but Delta 3200, and
   Neopan 1600, with no published MTF, take the same, and APX 25 is fitted to
   Agfa's own curve (to
   50 cycles/mm) with Agfa's RMS 7. APX 100 and 400 are fitted to their own
   sheets' curves, with RMS 9 and 14; the range sheet repeats APX 100's MTF
   for APX 400, and APX 100's density curve for APX 25, whose profile so most
   likely carries APX 100's curve. APX 100's curve, gamma 0.73, is developed
   further than its ratings (0.65). Neopan 100 Acros II is Fujifilm's Microfine
   curve for EI 100 with its RMS 7; with no published MTF it takes T-Max 100's,
   whose resolving power it shares; its daylight spectrogram, divided by CIE
   daylight at 5400 K, gives filter factors of 1.6, 2.6 and 4.2 against its
   table's 2, 4 and 8. Neopan 1600, whose EI 1600 rating sits a push
   above its curve's own ISO speed point (721), has its mid-grey where a meter
   set to EI 1600 puts it on Fujifilm's absolute axis; its daylight
   spectrogram is divided by CIE daylight at 5400 K; and, with no published
   granularity, its grain is Tri-X's 17 scaled by the square root of the two
   speed points, RMS 23. Tri-X 400 (Push 2) takes Kodak's D-76 time for EI 1600,
   10 3/4 minutes, which the sheet does not plot: its curve is interpolated
   between the sheet's 10 and 12 minute curves along exposure at each density,
   and its mid-grey sits where a meter set to EI 1600 puts it on Kodak's
   absolute axis. Kodak gives no granularity for a push, so its grain is Tri-X's
   17 scaled by the square root of the two curves' slopes (Selwyn), RMS 19.
   T-Max 100 takes Kodak's small-tank D-76 time, 6 1/2 minutes, interpolated
   between the sheet's 6 and 7 1/2 minute curves the same way; its scatter and
   edge effect are fitted to Kodak's own T-Max MTF (to 50 cycles/mm), and its
   grain to Kodak's RMS 8. T-Max P3200 takes Kodak's small-tank T-MAX
   Developer time for EI 3200, 12 minutes, interpolated between the sheet's
   11 and 13 minute curves, with mid-grey where a meter set to EI 3200 puts it
   on Kodak's axis; Kodak's edition of 03-18 plots other curves, which put the
   film three stops under its own rating, and is not used. Its spectral plot
   gives filter factors of 2.0 (No. 8), 10.8 (No. 25), 5.6 (No. 47) and 6.5
   (No. 58) against its daylight table's 1.5, 8, 8 and 6, and the film is
   built from the plot; its scatter and edge effect are fitted to its own MTF
   (to 50 cycles/mm), and its grain is Kodak's RMS 18 (D-76) pushed to EI 3200
   as Tri-X's is, 20.1. Delta 3200 takes Ilford's MICROPHEN curve for EI
   3200, 9 minutes, read off the 2010 edition's vector plot, which the 2018
   sheet repeats; the sheet's axis is relative, so Ilford's ISO 1000 (in
   ID-11) is put at the speed point of the MICROPHEN development that meets
   ISO 6's contrast, as if MICROPHEN gave ID-11's speed there, and mid-grey
   goes where a meter set to EI 3200 puts it. With no published MTF or
   granularity it takes T-Max P3200's, the Kodak film of its class: the MTF
   as measured and RMS 18 pushed to EI 3200 from its ISO development, 20.2.
   Its spectrogram, the same in its editions of 2002, 2010 and 2018 and in
   Delta 400's of 2018, stays as high at 670 nm as at 550, so it prints red
   lighter than the eye sees it. Double-X takes the 2022 edition's D-96 curve
   for 6
   1/2 minutes, the development its exposure index is for; its mid-grey sits
   at Kodak's normal exposure, 10/EI, which its own exposure table gives an 18%
   grey card; its spectral sensitivity is the 2003 edition's D = 1.0 curve,
   continued to 400 and 670 nm by the D = 0.3 curve's shape; and its scatter,
   tail as well as core, and edge effect are fitted to its own MTF (to 50
   cycles/mm), its grain to Kodak's RMS 14. 2302 is projected as agx's 2383,
   with mid-grey printing at 18.4% transmission and its sensitivity level set
   to collect as much printer lamp as 2383; its sheet's curves are plotted net
   of the base, which comes from its granularity plot (0.048), and its curve
   is interpolated between its 5 and 7 minute curves at 6.52 minutes, where
   its gamma-against-time plot reaches 2.5, the middle of its control gamma
   (2.4 to 2.6); measured by the sheet's own formula that curve is 2.78, and the
   sheet's curves all measure 0.23 to 0.47 above its plot. A
   black-and-white negative on colour paper, a pair agx's neutral-filtration
   table does not cover, has its filtration solved so a mid-grey prints
   neutral. Camera filters for these
   stocks use Kodak's published Wratten 2 transmittance (47, 58, 8, 22, 25),
   with the exposure opened up by each filter factor. And where agx clamps the
   spectral LUT's coordinate for a chromaticity outside the xy triangle — a
   negative X, Y or Z, which demosaicing noise produces in deep shadow — a
   black-and-white stock has the chromaticity pulled back towards white onto
   the triangle instead: a single layer otherwise prints such a pixel several
   times too light. Colour stocks keep agx's clamp.
12. **Inter-image colour is set from each datasheet's words** for the stocks
   built here, rather than taken from agx, which sets coupler strength by eye.
   No sheet gives it as a number; each says how its colour stands next to a
   sister stock. Only the inter-layer terms of agx's coupler matrix are scaled,
   since same-layer inhibition shapes edges rather than colour, until a
   ColorChecker renders at that stock's chroma, measured unclipped in BT.2020
   against the scene's: Velvia 50 at Velvia 100's 1.31x (its sheet: saturation
   "equal to that of the current Velvia"; x1.8), Provia 400X at Provia 100F's
   1.04x ("ISO 100-level color reproduction"; x0.45), Kodachrome 25 and 200 at
   Kodachrome 64's 0.92x (Kodak E-55 gives them the same words; x1.25 and x1.6),
   Astia 100F at the scene's own 1.00x ("subdued color reproduction ... among
   the 100F films" and "color fidelity"; x0.65). Provia 100F runs at x1.3,
   picked from side-by-sides: at agx's value it rendered 0.94x the scene's
   chroma, where Fujifilm calls it "vivid and faithful"; it now renders 1.03x.
   Velvia 100, Kodachrome 64 and Ektachrome E100 keep agx's values, and Kodak's
   Elite Chromes E100's: on it their own curves and dyes render Extra Color 100
   ("the highest color saturation available today in a 100-speed consumer
   film") at 1.12x, the most of the consumer slides here, and Elite Chrome 200
   ("excellent color ... similar to 100-speed daylight slide films") at 1.08x,
   beside E100's 1.035x in the same harness. Colour
   negatives are measured on the print, a sheet's "restrained" or "natural"
   taken at Kodak Portra 160's chroma (1.06x on Portra Endura) and "high
   saturation" at Ektar 100's (1.20x), whose sheet says just that: Agfa Portrait
   XPS 160 ("restrained") x0.48, Optima II 100 ("high") x0.7, and Eterna Vivid
   160T ("high color saturation") 1.13 times Eterna 500T's chroma on 2383,
   x1.25. Vericolor III 160 ("moderate color saturation", Portra 160NC its
   successor) at Portra 160's chroma, x0.46, and Royal Gold 100, whose sheet
   puts it in the Gold family and says nothing of saturation, at Gold 200's on
   Ektacolor Edge, x0.59. Konica's Centuria Super 100 ("brilliantly colored",
   "for outdoor snapshots", as Kodak's "bright, colorful prints") at Gold 200's
   on the same paper, x0.43, Super 1600, whose sheet has no colour words, at
   Super 100's, x0.41, and Impresa 50 ("subtle color tones ... with this much
   fidelity") at Portra 160's on its own paper, Ektacolor Edge (1.15x),
   x0.47. The overrides are in `tools/bake/stock_overrides.py` and are applied
   to the parity references too, so parity still compares the engine with agx at
   equal parameters.
13. **Slide films' sharpness is fitted to their datasheets' MTF**, and so is
   that of the colour negatives whose sheets plot one, Vericolor III, EXR 50D,
   EXR 200T and Konica's three
   (`tools/bake/slide_mtf.py`), rather than taken from agx's defaults, with two
   engine changes agx does not have. agx's DIR couplers sharpen fine detail by
   1/(1 - b), b the share of a layer's contrast its inhibition takes, which
   grows with the curve's slope, so on a slide's steep shadows the edge effect
   ran away: two stops under mid-grey Velvia 50 read 145% at 10 cycles/mm, and
   Provia 400X on 100F's couplers 180%, where their sheets show 122% and 92%.
   Each slide now lets only a share of its inhibitor diffuse
   (`diffusionFraction`; the rest acts where it is released), and the engine
   holds the diffused part's fine-detail gain at the gain one stop under
   mid-grey (`edgeGainReference`, `FilmMath.edgeGainScale`). The share, the
   inhibitor's reach and the scatter's core, tail and per-layer weights are
   fitted to the sheet's whole MTF curve: one stop under, every slide is within
   6 points of its sheet from 5 to 30 cycles/mm. Separately, the engine inverts
   the couplers (agx's `compute_density_curves_before_dir_couplers`) on a
   log-exposure grid 16 times finer than agx's 256 samples, which undersampled
   the inverted curve under strong couplers (up to 0.017 in density, and slope
   steps of 0.6, on Velvia 50 and 100). The parity references run with spatial
   effects off, so of these only the grid reaches them, and they use it too.
14. **Kodak Gold 200 and Ultramax 400 suggest Kodak Ektacolor Edge** as their
   paper, where agx's profiles name Portra Endura (`target_print`): the paper
   the inspector offers as the film's reference paper, and flxlut's and
   flxrender's default. Only the suggestion changes, not the films' data, and
   agx's neutral-filtration table covers both pairs
   (`tools/bake/stock_overrides.py`).
15. **Four motion picture print films are built here**, Fujifilm's F-CP 3519
   (KB-918E), F-CP 3510 (KB-301E) and ETERNA-CP 3513DI (KB-505E), in
   `profiles/` by `tools/bake/build_print_profiles.py`, as agx ships Kodak's
   2383 and 2393. Their curves, spectral sensitivities, dyes, base (the
   curves' D-min) and midscale neutral come from their own sheets: the dyes
   less the floor all three share, half of what they add up to beyond the
   sheet's grey, which each single-dye density holds once more (as plotted,
   the yellow and magenta lie flat at about 0.05 where neither absorbs); the
   green and blue curves moved back by the 1.0 and 2.0 decades the sheet
   shifts them by; each layer's sensitivity level from where its curve lies
   under the sheet's exposure (2854 K through CC-90Y, CC-60M and an SC-41, the
   CC filters taken as gelatin of the sheet's own dye shapes). From agx they
   take only its format and its conventions for a print stock: the dye-amount
   scale of 2383 (each dye scaled so a unit reads in its own channel what
   2383's does), its printer lamp (TH-KG3) and xenon projector (K75P), and
   where mid-grey sits, log H 0 in each layer being its share of a neutral
   grey of 18.4% luminance; and as much of the lamp collected as 2383, through
   each one's filtration for Vision3 250D. Every colour negative's filtration
   onto them is solved at bake time in agx's pipeline and carried in the
   neutral-filtration table, as agx's table has its own negatives on its own
   papers. Their sheets' CTF is not modelled: no print stage here blurs.
   Fujifilm's motion picture negatives (Eterna Vivid 160T, Eterna 500T, Reala
   500D) name F-CP 3510 as their reference paper, and Kodak's EXR 50D and 200T
   F-CP 3519, where the agx Vision3 stocks they are built on name 2383.
   Kodak's Eastman Color Print 5385 (1962), from the paper that introduced it
   (W. I. Kisner, Journal of the SMPTE 71(10), 1962), traced off scans: its
   curves (integral density, taken as Status A, read at the scale of their
   density), spectral sensitivities and dyes, which add up to its neutral and
   are taken as drawn. The paper moved each curve along the exposure axis, so
   each layer's speed comes from the sensitivity plot's own levels, where its
   curve reaches D-min + 1.0, rather than from where the curve lies. Kodak's
   5251 names it as its reference paper.
16. **Tungsten stocks are balanced for a 3200 K lamp**, the light their
   datasheets name ("balanced for exposure with tungsten illumination
   (3200K)", Kodak's Vision3 200T and 500T; Fujifilm's Eterna sheets expose
   their curves to a "3200K tungsten light source"), where agx balances its
   Vision3 200T and 500T for "T", a household incandescent bulb from NIST's
   tables (about 2813 K). Of agx's data only each layer's sensitivity level
   differs: set again so an 18.4% grey in that light exposes every layer to 1,
   as agx sets it, before the spectral adaptation window. Their filtration
   onto every colour paper is solved again in agx's pipeline and carried in
   the neutral-filtration table, and the parity references print with it.
   The stocks built here on them (EXR 200T, Eterna 500T, Eterna Vivid 160T,
   5251 50T) take the same light, and Film reference decodes them all at the
   Planckian 3200 K (`tools/bake/stock_overrides.py`).
17. **Polaroid's instant prints are built here**, a kind of stock agx does not
   have: Polaroid 553, Polapan Pro 100 and Polacolor 559 (Polaroid
   Corporation's data sheets of 1999), by
   `tools/bake/build_instant_profiles.py`. Each is a positive on a paper support
   (`support: "paper"`), viewed as the engine views a slide, white-pointed on
   its D-min, from its print's own reflection densities; its picture is laid
   on the 4x5 print's 117 x 89 mm whatever the recipe's film format; and it
   carries its print's curves at the three temperatures its sheet plots, 55,
   70 and 95 F, in `profiles/processing/`, one of which the recipe's
   processing temperature picks (`ProfilePack.processed(atC:)`). Mid-grey sits
   where the 70 F curve reads the sheets' reference density, 0.75. The
   black-and-white two are one silver layer, as item 11's; Polacolor's dyes,
   which its sheet does not plot, are Fujifilm Crystal Archive's (agx's), the
   set of agx's slides and papers that views its curves most neutral; as drawn
   they view magenta, Polacolor's known magenta shadows. None has DIR couplers. Their grain is an estimate,
   no sheet giving one; their sharpness is fitted to the black-and-white
   sheets' MTF, Polacolor's to Type 553's moved along frequency as far as the
   two black-and-white sheets show a print's MTF moves with resolving power.
18. **Three Fujifilm colour papers are built here**, Crystal Archive Type CA,
   Crystal Archive Digital Paper Type DPII and Crystal Archive Professional
   Paper Maxima, in `profiles/` by `tools/bake/build_paper_profiles.py`, from
   the bulletins Fujifilm Tokyo printed with vector plots: DP II's AF3-212E
   (2005) and Crystal Archive Paper's AF3-198E (2004), Type CA's line
   (`fuji_paper_sheets.py`), both through the Internet Archive. Each takes its
   own dyes and spectral sensitivity, Maxima DP II's, as its 2019 sheet plots
   the same as DP II's; DP II its own characteristic curves, the only ones
   Fujifilm plots for these papers; Type CA and Maxima DP II's shape, each
   layer's density over D-min scaled so its top moves by the paper's D-max aim
   less DP II's (aims from each paper's own sheet, set 0.15-0.20 under its
   flashed black, Fujifilm's CLP013 rev-E), an estimate that koraks'
   measurements of Type CA beside DP II ("On a Color Mission",
   tinker.koraks.nl, 2025) bear out in shape. The curves are held at their
   plotted shoulders. Fujifilm Europe's redrawn dye and sensitivity plots
   (2014 on, one set on all three current sheets) disagree with both
   bulletins and are not used. From agx they take its format and its
   conventions for a paper: the dye-amount scale of its Crystal Archive Type
   II, its printer lamp (TH-KG3) and D50 viewing, mid-grey at each layer's
   share of a neutral grey of 18.4% luminance, and as much of the lamp
   collected as its Type II, through each one's filtration for Portra 400.
   Every colour negative's filtration onto them is solved at bake time, as for
   item 15's print films.

Everything else matches: `tests/parity` checks the film exposure and negative
density taps as bit-exact and the final RGB to within 6e-4 across four
film/paper combinations, including a positive slide film and a cine print film,
plus two combinations through the direct transparency path.

## Glow

`FLXFilmLab/Effects/` holds Glow's bloom, glow and halation, vendored unchanged
from Glow, the companion stills app, apart from a header, so they can be kept in
step with it. Glow is by the same author, who licenses that code here under the
GPLv3 with the rest. Glow's bloom is the Photoshop "Pro Mist" recipe; its glow and
halation follow NegPy. The Stills mode uses the bloom and the glow; the Motion
mode all three.

## Log curves: N-Log, V-Log, Apple Log, Apple Log 2, F-Log, Canon Log, S-Log3, I-Log

The N-Log curve (`FLXFilmLab/Engine/NLog.swift`) is Nikon's, from the *N-Log
Specification Document* 1.0.0 (Nikon, 2018), with its constants as
colour-science (BSD-3-Clause) implements them in `log_encoding_NLog`. The
V-Log curve and V-Gamut primaries (`FLXFilmLab/Engine/VLog.swift`) are
Panasonic's, from the *V-Log/V-Gamut Reference Manual* (Panasonic, 2014), with
the constants as colour-science gives them in `log_encoding_VLog`. The
Apple Log curve (`FLXFilmLab/Engine/AppleLog.swift`) is Apple's, from the
*Apple Log Profile White Paper* (Apple, 2023), with its constants as
colour-science implements them in `log_encoding_AppleLogProfile`; Apple Log
2's Apple Wide Gamut primaries are from the *Apple Log 2 Profile White Paper*
(Apple, 2025) as OpenColorIO's built-in `APPLE_LOG2` transform gives them.
The F-Log and F-Log2 curves (`FLXFilmLab/Engine/FLog.swift`) are Fujifilm's,
from the *F-Log Data Sheet* Ver.1.1 and *F-Log2 Data Sheet* Ver.1.0
(Fujifilm, 2022), with the constants as colour-science gives them in
`log_encoding_FLog` and `log_encoding_FLog2`. The Canon Log 2 and Canon Log 3
curves (`FLXFilmLab/Engine/CanonLog.swift`) are Canon's, v1.2, from the *Input
Transform Version 202007 for EOS C300 Mark II* (Canon, 2020), with the
constants as colour-science gives them in `log_encoding_CanonLog2_v1_2` and
`log_encoding_CanonLog3_v1_2`; the Cinema Gamut primaries are colour-science's,
from Canon's *EOS C500 Firmware Update* (2014). The S-Log3 curve and the
S-Gamut3 and S-Gamut3.Cine primaries (`FLXFilmLab/Engine/SLog3.swift`) are
Sony's, from the *Technical Summary for S-Gamut3.Cine/S-Log3 and
S-Gamut3/S-Log3* (Sony), with the constants as colour-science gives them in
`log_encoding_SLog3`. The I-Log curve (`FLXFilmLab/Engine/ILog.swift`) is
Insta360's, from the *Insta360 10-bit I-Log White Paper* (Insta360, June
2026), which also puts its primaries at BT.2020's. No colour-science or
OpenColorIO code is included.

## The Windows app

`windows/` holds FLX Film Lab for Windows: the same engine and film data,
ported to C++ and GLSL compute on Qt's QRhi, with a RAW decoder of its own.
Its own code is GPLv3, as the rest. It carries, each under its own licence,
which the installer puts beside the app in `licenses/`:

- **Qt 6.12** (Qt Base, Qt Shader Tools, Qt Multimedia), LGPL-3.0, linked
  dynamically. Its source is Qt's own, 6.12.0, at download.qt.io.
- **FFmpeg 8.1.3**, which reads and writes Motion's clips, LGPL-2.1 or later,
  linked dynamically: the app's own build of FFmpeg's release source
  (`windows/tools/ffmpeg/build.sh`), with no GPL or non-free part and only
  what the app uses. Intel's libvpl (MIT) is linked into it for Intel's HEVC
  encoder, and NVIDIA's and AMD's codec headers (MIT) are compiled in;
  `licenses/FFmpeg - source.txt` names every source and how it was built, and
  `FFmpeg - notices.txt` carries their notices.
- **RawSpeed** (darktable), LGPL-2.1, and **LibRaw**, LGPL-2.1 or CDDL-1.0,
  which unpack the RAW files, and **pugixml**, MIT, which reads RawSpeed's
  camera list: the submodules in `windows/third_party`, at the commits the
  port is built from.
- **Lensfun's lens database**, CC BY-SA 3.0, for lens correction where a
  camera's own file gives none. The port reads it with its own code, not
  Lensfun's library.
- **darktable's camera noise profiles**
  (`windows/third_party/darktable/noiseprofiles.json`, from darktable at
  19b8bd7), GPL-3.0: the measured noise of 440 camera models, which holds the
  noise reduction's and sharpening's measure of a picture's noise to its
  camera's. The port reads them with its own code, not darktable's library.
- **Apple's colour per camera** (`windows/engine/data/apple-colour.json`):
  measured from macOS's own RAW decoding of raw.pixls.us's sample files
  (CC0, a few CC BY-NC-SA, used only to measure; no sample is in the
  repository or the app).

## App icon

The app icon (`FLXFilmLab/Resources/AppIcon.icns` and `AppIcon.icon`, the Windows app's
`windows/app/flx.ico`, the pictures made from it,
`docs/images/icon.png` and `tools/icon/social-preview.png`, and the artwork they
are made from) is © Felix Jablonka, all rights reserved. Neither the GPL nor CC BY-SA
covers it: a fork or redistribution needs its own icon.

## Manufacturer datasheets

The profiles are measured off the manufacturers' published datasheets (Kodak,
Kodak Alaris, Fujifilm, Agfa, HARMAN technology / Ilford, Konica, Polaroid). The sheets themselves
are not included; `docs/datasheets.md` lists them. Film, paper, filter, camera and
format names are trademarks of their owners, used only to say what a profile or
format models; FLX Film Lab is not affiliated with or endorsed by any of them.
