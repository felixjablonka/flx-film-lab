"""The credit of every profile in `profiles/`: built here by Felix Jablonka,
author of FLX Film Lab, from the manufacturer's published data, in the
profile format of spektrafilm by Andrea Volpato and for its film model. The
same for every builder; the values a profile takes from spektrafilm's
profiles, its datasource names. A builder that starts from a clone of a
spektrafilm profile must not keep that profile's credit.
"""

from __future__ import annotations

FLX = "https://github.com/felixjablonka/flx-film-lab"
SPEKTRAFILM = "https://github.com/andreavolpato/spektrafilm"


def credit() -> dict[str, str]:
    """A profile's copyright, license and citation."""
    return {
        "copyright": f"Copyright (c) 2026 Felix Jablonka, author of FLX Film Lab ({FLX}). Built from the "
                     f"manufacturer's published data, in the profile format of spektrafilm by Andrea Volpato "
                     f"({SPEKTRAFILM}) and for its film model; where it takes values from spektrafilm's profiles, "
                     "the datasource names them.",
        "license": "CC BY-SA 4.0 (https://creativecommons.org/licenses/by-sa/4.0/; the full text is in "
                   "profiles/LICENSE-CC-BY-SA-4.0.txt), as spektrafilm's profiles are.",
        "citation": f"FLX Film Lab by Felix Jablonka, {FLX}. Profile format and film model: spektrafilm by Andrea "
                    f"Volpato, {SPEKTRAFILM}.",
    }


def apply(metadata) -> None:
    """Set a ProfileMetadata's credit fields."""
    for name, value in credit().items():
        setattr(metadata, name, value)
