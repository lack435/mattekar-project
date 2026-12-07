"""The typefaces the game ships (ADR 0046 P2) and the licence each one carries.

The game reads the TTFs loose from RUNTIME_FONT_DIR (staged as UFS by the engine's Slate rule
for Content/Slate). assets/fonts holds the canonical copy of each face marked `copied`, and
tools/make_brand_assets.py copies it into RUNTIME_FONT_DIR; the others live only there.
tools/make_product_bundle.py ships every licence listed here, with NOTICE.md, in the bundle.
"""

RUNTIME_FONT_DIR = "ue/Content/Slate/Fonts/Mattekar"
FONT_SOURCE_DIR = "assets/fonts"

# runtime file -> (its OFL text in FONT_SOURCE_DIR, copied from FONT_SOURCE_DIR by the brand build)
RUNTIME_FONTS = {
    "IMFellEnglishSC-Regular.ttf": ("IMFellEnglish-OFL.txt", True),
    "FiraSans-Regular.ttf": ("FiraSans-OFL.txt", True),
    "FiraSans-Medium.ttf": ("FiraSans-OFL.txt", True),
    "FiraSans-Bold.ttf": ("FiraSans-OFL.txt", True),
    "EBGaramond[wght].ttf": ("EBGaramond-OFL.txt", False),
}


def copied_fonts():
    """The runtime files whose canonical copy is in FONT_SOURCE_DIR."""
    return sorted(name for name, (_licence, copied) in RUNTIME_FONTS.items() if copied)


def shipped_licences():
    """Every licence text a shipped face needs, once each."""
    return sorted({licence for licence, _copied in RUNTIME_FONTS.values()})
