# Native appearance part swaps

The animation-part records on CreateObject and ObjDesc updates describe part
assignments. A record may repeat the GfxObj already defined by the object's
Setup. The last assignment for a part determines its effective GfxObj.

The presentation frame publishes a part swap when that effective GfxObj
differs from the Setup's base part. Keep assignments with unknown base parts
so an unavailable DAT record does not discard an object's appearance. The
local player's equipped material provenance can still require a frame row
whose GfxObj equals the base part. Palette shifts use the effective parts
regardless of whether those parts need swap rows.

A generated Male Tusker (WCID 11, Setup 0x02000964) assigns the Setup defaults
to parts 1 and 14 and assigns a different GfxObj to parts 19 through 24. The
first two records describe the base model. The last six records are the
appearance swaps that its creature payload owns. A generated Female Tusker
also changes part 14 to the long-tusk GfxObj.
