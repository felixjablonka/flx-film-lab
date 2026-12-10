# darktable's camera noise profiles

`noiseprofiles.json` is darktable's database of measured camera noise
profiles, taken unchanged from darktable (https://github.com/darktable-org/darktable),
`data/noiseprofiles.json` at commit 19b8bd7bcdd8cb3547fb06415c540f1d32babf01
(fetched 2026-12-10; SHA-256
58fa4cb6f66826c5c33fbaf0f1c81df357759fe4881c01748f1910e583a5ce04): 440
camera models from 19 makers.

Copyright the darktable developers and the photographers who measured the
profiles. darktable is free software under the GNU General Public License,
version 3 or (at your option) any later version; FLX Film Lab is under the
GPL version 3 as well (its LICENSE).

The port reads the file itself (engine/NoiseProfiles): for a camera and an
ISO, the green channel's a and b, interpolated between ISOs as darktable
does, as a model of the sensor's noise that the detail steps' own measure of
a picture's noise is held to. darktable's library isn't used.

To update: replace the file with a newer darktable's, and the commit and
checksum above.
