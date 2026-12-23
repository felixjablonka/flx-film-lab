"""Leica MONOPAN 50, off Leica's technical data (June 2025), with ADOX HR-50's
technical description (ADOX Fotowerke, 20 Nov 2018) for what Leica's leaves out.

The two are one emulsion. The sheets agree wherever both speak: ISO 50/18°,
super-panchromatic to 780 nm, 280 lines/mm at an object contrast of 1000:1, a
0.1 mm PET base with an anti-halation layer under the emulsion, the same
reciprocity table (1/2 s +1/3 stop to 30 s +1 1/3) and the same development
table (ATOMAL, FX-39 1+9 and DDX to gamma 0.65; HR-DEV 1+49 at 22 C for N and
N+0.5, ISO 50 and 80; Leica adds Kodak XTOL, ADOX names Rodinal and D-76 as
not recommended). Their spectral plots are one curve, Leica's a redrawing of
ADOX's: within 0.03 of each other from 400 to 750 nm, both peaking at 726 nm.
(ADOX's first page says "ISO: 50/17°", and so does its box; its development
table and Leica's sheet say 50/18°. Fotoimpex, its distributor, describes it
as sensitized to about 770 nm with its peak at 740; the plots peak at 726 and
end at 779.)

Both plots are vectors, read exactly, each axis by its own labels:

- Spectral sensitivity, Leica's page 2 ("Color spectral sensitivity"): one
  curve, labelled "LogD" from 0 to 2.0 against 300 to 800 nm. Taken as the
  film's relative log sensitivity, as Ilford's spectrograms are.
- The characteristic curve: only ADOX gives one, "Characteristic Curve ADOX
  HR-50 in ADOX FX-39" (page 1), two curves: HR-50 "with ADOX SPEED BOOST"
  (red), the film as sold, and the "Base film material for technical
  applications" (blue), which the boost lifts in the toe, 0.23 decades at the
  speed point, with more fog (0.20 against 0.10) and the curves meeting by net
  density 0.3. Density is labelled, 0 at the frame's bottom and 1.7 at its top
  (the sheet's rulings agree within 0.01); log E is not, the frame being ruled
  into eight equal columns. FX-39 1+9, 7 1/4 min at 20 C develops the film to
  gamma 0.65 by both development tables, and at half a decade a column the
  red curve's straight part, net density 0.30 to 0.15 under its top, measures
  0.66: the plot spans four decades. Its steepest point would read 0.65 at
  0.645 decades a column, but then the density would rise only 0.50 over the
  1.30 decades past the speed point, where ISO's contrast for a speed rating is
  0.80; half a decade gives 0.72.

Neither sheet gives a granularity or an MTF: `bake_packs.BW_RMS_GRANULARITY`
takes Rollei RPX 25's, the same base film's, and `bw_mtf.SHEET_MTF` says what
the sharpness is fitted to.

Run:  PYTHONPATH=<spektrafilm>/src python tools/bake/leica_adox_sheets.py
      (prints the checks above)
"""

from __future__ import annotations

from pathlib import Path

import numpy as np
import pymupdf

SHEETS = Path(__file__).resolve().parents[2] / "film spec sheets"
LEICA_SHEET = SHEETS / "Leica-Monopan50_Technical-Data_en_2025-06.pdf"
ADOX_SHEET = SHEETS / "ADOX-HR-50_ASC5011_Datenblatt_e_2018-11.pdf"

COLUMNS = 8                     # the characteristic plot's equal columns of log E
LOG_E_PER_COLUMN = 0.5          # decades: what FX-39's gamma 0.65 makes of them
TOP_DENSITY = 1.7               # the characteristic plot's top label, at its frame
SPEED_BOOST = (0.93, 0.19, 0.17)            # the red curve: HR-50 as sold
BASE_FILM = (0.13, 0.34, 0.65)              # the blue curve and the frame


def _labels(page: pymupdf.Page, region: tuple[float, float, float, float]) -> list[tuple[float, float, float]]:
    """The numbers printed in `region` (x0, y0, x1, y1): (value, x, y) of each, at its centre."""
    out = []
    for block in page.get_text("dict")["blocks"]:
        for line in block.get("lines", []):
            for span in line["spans"]:
                try:
                    value = float(span["text"].strip().replace(",", "."))
                except ValueError:
                    continue
                x0, y0, x1, y1 = span["bbox"]
                x, y = (x0 + x1) / 2, (y0 + y1) / 2
                if region[0] <= x <= region[2] and region[1] <= y <= region[3]:
                    out.append((value, x, y))
    return out


def _points(path: dict, per_segment: int = 60) -> np.ndarray:
    """A path's Bezier and straight segments, sampled, in page coordinates."""
    pieces = []
    for item in path["items"]:
        if item[0] == "c":
            p0, p1, p2, p3 = (np.array([q.x, q.y]) for q in item[1:5])
            t = np.linspace(0.0, 1.0, per_segment)[:, None]
            pieces.append((1 - t) ** 3 * p0 + 3 * (1 - t) ** 2 * t * p1 + 3 * (1 - t) * t ** 2 * p2 + t ** 3 * p3)
        elif item[0] == "l":
            pieces.append(np.array([[item[1].x, item[1].y], [item[2].x, item[2].y]]))
    return np.concatenate(pieces)


def _stroked(page: pymupdf.Page, colour: tuple[float, float, float], inside: pymupdf.Rect,
             kind: str = "c") -> list[dict]:
    """The paths stroked in `colour` within `inside` that have items of `kind`."""
    return [d for d in page.get_drawings()
            if d.get("color") and np.allclose(d["color"], colour, atol=0.02) and inside.contains(d["rect"])
            and any(item[0] == kind for item in d["items"])]


def _spectral(sheet: Path, page_number: int, region: tuple[float, float, float, float]) -> np.ndarray:
    """A sheet's spectral curve, black, as (nm, the plot's log value), calibrated
    on its own labels: wavelengths 300 to 800 along the bottom, 0 to 2 up the side."""
    page = pymupdf.open(str(sheet))[page_number]
    numbers = _labels(page, (region[0] - 30, region[1] - 10, region[2] + 30, region[3] + 25))
    along = [(v, x) for v, x, y in numbers if 300 <= v <= 800 and y > region[3]]
    up = [(v, y) for v, x, y in numbers if 0 <= v <= 2.0 and x < region[0]]
    if len(along) < 6 or len(up) < 4:
        raise ValueError(f"{sheet.name}: the spectral plot's labels not found ({len(along)}, {len(up)})")
    nm = np.polyfit([x for _, x in along], [v for v, _ in along], 1)
    log = np.polyfit([y for _, y in up], [v for v, _ in up], 1)
    black = [d for d in page.get_drawings() if d.get("color") and max(d["color"]) < 0.1
             and pymupdf.Rect(*region).contains(d["rect"]) and any(i[0] == "c" for i in d["items"])]
    if not black:
        raise ValueError(f"{sheet.name}: no curve in the spectral plot")
    xy = _points(max(black, key=lambda d: len(d["items"])))
    curve = np.stack([np.polyval(nm, xy[:, 0]), np.polyval(log, xy[:, 1])], axis=-1)
    curve = curve[np.argsort(curve[:, 0])]
    # one value a wavelength: the plotted outline, its ends where it meets the axis
    keep = np.concatenate([[True], np.diff(curve[:, 0]) > 1e-6])
    return curve[keep]


def spectral_sensitivity() -> np.ndarray:
    """Leica's "Color spectral sensitivity": (nm, log sensitivity)."""
    return _spectral(LEICA_SHEET, 1, (160.0, 440.0, 432.0, 580.0))


def adox_spectral_sensitivity() -> np.ndarray:
    """ADOX's "Spectral sensitization ADOX HR-50", for the check."""
    return _spectral(ADOX_SHEET, 0, (405.0, 330.0, 535.0, 400.0))


def characteristic_curve(curve: str = "speed boost") -> np.ndarray:
    """ADOX's curve in FX-39: (log E in decades from the plot's left edge,
    density), "speed boost" (the film as sold) or "base film"."""
    page = pymupdf.open(str(ADOX_SHEET))[0]
    area = pymupdf.Rect(395, 455, 550, 575)
    frames = [d for d in page.get_drawings() if d.get("color") and np.allclose(d["color"], BASE_FILM, atol=0.02)
              and area.contains(d["rect"]) and any(i[0] == "re" for i in d["items"])]
    if len(frames) != 1:
        raise ValueError(f"{ADOX_SHEET.name}: the characteristic plot's frame not found")
    frame = frames[0]["rect"]
    colour = SPEED_BOOST if curve == "speed boost" else BASE_FILM
    paths = _stroked(page, colour, pymupdf.Rect(frame.x0 - 1, frame.y0 - 1, frame.x1 + 1, frame.y1 + 1))
    if len(paths) != 1:
        raise ValueError(f"{ADOX_SHEET.name}: {len(paths)} {curve} curves in the characteristic plot")
    xy = _points(paths[0])
    log_e = (xy[:, 0] - frame.x0) / frame.width * COLUMNS * LOG_E_PER_COLUMN
    density = (frame.y1 - xy[:, 1]) / frame.height * TOP_DENSITY
    out = np.stack([log_e, density], axis=-1)
    out = out[np.argsort(out[:, 0])]
    keep = np.concatenate([[True], np.diff(out[:, 0]) > 1e-6])
    return out[keep]


def straight_gamma(curve: np.ndarray) -> float:
    """The slope of a curve's straight part: a line fitted from net density
    0.30 to 0.15 under its top (Agfa's 0.30 to 1.50 runs off this one)."""
    net = curve[:, 1] - curve[:, 1].min()
    sel = (net >= 0.30) & (net <= net.max() - 0.15)
    return float(np.polyfit(curve[sel, 0], curve[sel, 1], 1)[0])


def iso_contrast_rise(curve: np.ndarray) -> float:
    """How far the net density rises over the 1.30 decades past the ISO speed
    point (0.10 net): ISO 6's development for a speed rating rises 0.80."""
    e = np.linspace(curve[0, 0], curve[-1, 0], 4000)
    net = np.interp(e, *curve.T) - curve[:, 1].min()
    speed = float(np.interp(0.10, net, e))
    return float(np.interp(speed + 1.30, e, net) - 0.10)


def check() -> None:
    leica, adox = spectral_sensitivity(), adox_spectral_sensitivity()
    nm = np.arange(400, 751, 5)
    gap = np.abs(np.interp(nm, *leica.T) - np.interp(nm, *adox.T))
    print(f"spectral: Leica peaks {leica[:, 1].max():.3f} at {leica[leica[:, 1].argmax(), 0]:.0f} nm, ADOX "
          f"{adox[:, 1].max():.3f} at {adox[adox[:, 1].argmax(), 0]:.0f} nm; 400-750 nm apart by "
          f"{gap.max():.3f} at most, {gap.mean():.3f} on average")
    for name in ("speed boost", "base film"):
        c = characteristic_curve(name)
        print(f"{name:11s}: base + fog {c[:, 1].min():.3f}, top {c[:, 1].max():.3f}, straight part "
              f"{straight_gamma(c):.3f}, rise over ISO's 1.30 decades {iso_contrast_rise(c):.3f}")


if __name__ == "__main__":
    check()
