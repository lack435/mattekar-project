# Notice -- preservation intent

This is a non-commercial **fan preservation** project for *Asheron's Call*, a
massively-multiplayer game whose official retail service shut down in January 2017.

- It targets **community server emulators** (ACE, GDLE) -- there are no official
  servers to interact with.
- Its code, toolchain, and game bundles contain **no raw Turbine/Microsoft/WB
  game assets, data files, or binaries**. The separately hosted derived
  cartographic pack described below is the narrow exception.
  The original client (`acclient.exe`), its `.pdb`, and the `.dat` data files are
  **not** distributed here and are git-ignored. Users supply their own legally
  obtained copy of the client.
- Reverse-engineering notes in `re/` describe interoperability interfaces for the
  purpose of building a compatible renderer, in the spirit of preservation and
  interoperability.

*Asheron's Call* and related marks are property of their respective owners. This
project is not affiliated with or endorsed by them.

## Thanks

With thanks to the [ACEmulator (ACE)](https://github.com/ACEmulator/ACE) project and its
contributors. Their server emulator keeps Asheron's Call alive, and without it Mattekar
would not be possible. Thanks also to the GDLE project, another community server that
keeps the game running.

## Derived world-map artifact

Mattekar separately publishes one project-generated cartographic pack required
by the native world map. It is derived from normalized terrain heights and
classifications, derived road/blend control data, and static placement records
read from a user-supplied retail DAT installation. The project-authored map
style transforms those records into an ACMP cartographic representation.

The pack does not contain raw DAT files, retail texture pixels, source meshes,
audio, client binaries, or a general-purpose extracted asset corpus. It is
content-addressed, distributed separately from the code/toolchain/game bundles,
and accepted only after exact hash and structural validation. It is a narrow
fan-preservation exception that the project reviewed before release. This notice
does not grant rights to Asheron's Call data or marks, which remain the property of
their respective owners.

The map's built-in point-of-interest list
(`ue/Plugins/AcBridge/Resources/Map/canonical_pois_v1.json`: place names and map
coordinates) holds facts only. Its town names come from the map-label table in the
player's own retail `acclient.exe`, read by `tools/map/derive_retail_locations.py` (the
exe is never committed or shipped), and their positions are estimated from each label's
place on retail's map, except six Gharu'ndim towns placed at their town signs as the
music's town table places them; its earlier hand-placed records were compiled with reference to the Asheron's Call
Community Wiki's [Ingame Map](https://asheron.fandom.com/wiki/Ingame_Map) page, whose
content is available under [CC BY-SA](https://www.fandom.com/licensing). Its island and
region labels (`ac:region:*`) are placed where the same wiki's map of Dereth names them,
under the same licence.

The dungeon name table (`ue/Plugins/AcBridge/Resources/Map/dungeon_names_v1.json`:
landblock ids and dungeon names, ADR 0058) is built by `tools/map/dungeon_names.py` from the
Asheron's Call Community Preservation Project's wiki (its dungeon lists and dungeon pages), whose
content is available under [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/); the
table is distributed under the same licence. With thanks to the wiki's contributors. Where two or more
dungeons share a landblock, the table names a cell of each, taken from where the
[ACE-World-16PY-Patches](https://github.com/ACEmulator/ACE-World-16PY-Patches) world database's portals
land; only those cell numbers are used, read at build time. With thanks to the ACEmulator project.

The map's wiki places (`ue/Plugins/AcBridge/Resources/Map/wiki_places_v1.json`: the names and map
coordinates of dungeon entrances and housing settlements, with each settlement's count of dwellings) are
built by `tools/map/wiki_places.py` from the same Asheron's Call Community Preservation Project wiki (its
dungeon tables and settlement pages), whose content is available under
[CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/); the list is distributed under the same
licence. With thanks to the wiki's contributors.

## Third-party code

| Component | Where | Licence | Notes |
|---|---|---|---|
| [MinHook](https://github.com/TsudaKageyu/minhook) (with Hacker Disassembler Engine) | `bridge/third_party/minhook/` | BSD 2-Clause | vendored; [LICENSE.txt](bridge/third_party/minhook/LICENSE.txt) |
| [bcdec](https://github.com/iOrange/bcdec) (v0.985, commit 80859ed) | `ue/Plugins/AcBridge/Source/AcBridge/Private/third_party/bcdec/` | MIT (or Unlicense) | vendored single header; decodes baked BC7/BC4 item maps on the CPU for recolour; [LICENSE.txt](ue/Plugins/AcBridge/Source/AcBridge/Private/third_party/bcdec/LICENSE.txt) |
| AMD FSR Unreal Engine plugin | `ue/Plugins/third_party/AMD/FSR/` | MIT | vendored source, trimmed; [LICENSE.txt](ue/Plugins/third_party/AMD/FSR/LICENSE.txt) |
| AMD FidelityFX SDK signed runtime DLLs | fetched by setup into the FSR plugin's `signedbin/` folder | AMD binary redistribution licence | not in this repository; downloaded from [AMD's FidelityFX SDK repository](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) and installed with AMD's [notice](ue/Plugins/third_party/AMD/FSR/Source/fidelityfx-sdk/LICENSE-FidelityFX-SDK.md) |
| NVIDIA DLSS / Streamline plugins | `ue/Plugins/third_party/NVIDIA/` (gitignored) | NVIDIA RTX SDK EULA | optional and not in this repository: each developer installs their own download ([details](ue/Plugins/third_party/README.md)). A player release built with them ships their runtime DLLs, with NVIDIA's licence |
| [Chorizite](https://github.com/Chorizite/Chorizite) | `re/chorizite/` | MIT | no code is copied: the notes record addresses, layouts and names distilled from it |
| ["Hash without Sine"](https://www.shadertoy.com/view/4djSRW) (David Hoskins) | the arithmetic hashes in `AcPrecisionField.ush` and the biome stone shaders (`AcBiomeStoneMaterial.cpp`, `shrub-stone.hlsl`) | MIT | adapted; [LICENSE](licenses/third_party/hash-without-sine/LICENSE) |

A player release is more than this repository: it also carries Unreal Engine and the
libraries inside it, the .NET runtime, Python, and datpipe's packages. Its
`THIRD-PARTY-NOTICES.md` lists everything in it that someone else wrote, with each licence
under `licenses/`, and `TERMS.md` holds the terms players agree to. Both are built from
[`licenses/components.json`](licenses/components.json) and [`TERMS.md`](TERMS.md), and the
bundle build refuses to ship a binary, package or engine library that the manifest does not
account for. The game's System Menu has a Credits page read from the same manifest.

## Bundled third-party fonts

The game ships three open-licensed typefaces as plain TTF files under
`ue/Content/Slate/Fonts/Mattekar/` (ADR 0046). All are under the **SIL Open Font License
1.1**; the full licence text for each is in `assets/fonts/` and, in the player bundle, in
`licenses/fonts/` beside this notice. None is a Turbine/Microsoft/WB asset.

| Font | Used for | Source | Licence |
|---|---|---|---|
| IM Fell English SC (`IMFellEnglishSC-Regular.ttf`, Igino Marini) | window titles, tabs, the shell's titles and headings, the wordmark | [google/fonts `ofl/imfellenglishsc`](https://github.com/google/fonts/tree/main/ofl/imfellenglishsc) | [OFL 1.1](assets/fonts/IMFellEnglish-OFL.txt) |
| EB Garamond (`EBGaramond[wght].ttf`) | character names and the client's lore prose | [google/fonts `ofl/ebgaramond`](https://github.com/google/fonts/tree/main/ofl/ebgaramond) | [OFL 1.1](assets/fonts/EBGaramond-OFL.txt) |
| Fira Sans (`FiraSans-Regular.ttf`, `FiraSans-Medium.ttf`, `FiraSans-Bold.ttf`) | the default functional face, chosen by the UI theme (the engine's Roboto stays selectable) | [google/fonts `ofl/firasans`](https://github.com/google/fonts/tree/main/ofl/firasans) | [OFL 1.1](assets/fonts/FiraSans-OFL.txt) |

A face whose file is missing renders in the engine's Roboto, and the game stays complete.

The brand build (`tools/make_brand_assets.py`, which outlines the type into the wordmark
and splash) and the website also use **IM Fell English** (the italic,
`IMFellEnglish-Italic.ttf`), committed under `assets/fonts/` with the SC face under the
same [licence](assets/fonts/IMFellEnglish-OFL.txt), source
[google/fonts `ofl/imfellenglish`](https://github.com/google/fonts/tree/main/ofl/imfellenglish).
The italic is not packaged into the game.

The setup app (`MattekarSetup.exe`, `wizard/`) embeds IM Fell English SC and the italic for
its headings and tagline, and Fira Sans (Regular and Medium) for its text. It shows their
licences, with its own, the .NET runtime's and the player terms, from the "Terms and licences"
link in its sidebar, since
the setup players download is a single exe.

## Bundled music recordings

The original adaptive score uses 1,448 recordings under CC0 1.0, CC BY 4.0 or The Unlicense; see
[`ue/SourceArt/Mattekar/Audio/Music/CREDITS.md`](ue/SourceArt/Mattekar/Audio/Music/CREDITS.md)
for the per-collection credits. 1,423 are CC0: 1,296 from Versilian Studios'
[VSCO 2 Community Edition](https://versilian-studios.com/vsco-community/) and
[VCSL](https://github.com/sgossner/VCSL), forty-two Spanish classical guitar, button accordion,
hang, bagpipe-drone and struck-glass notes from [FreePats](https://freepats.zenvoid.org/), eighty-one bigcat cello,
Sneakybass double-bass, Bear Sax baritone, Osiris piano and war-tuba notes from [Karoryfer Samples](https://www.karoryfer.com/), three oud
notes by
[hammondman on Freesound](https://freesound.org/people/hammondman/) and one musical-saw
take by [Rgoldkind on Freesound](https://freesound.org/people/Rgoldkind/). One more
Rgoldkind musical-saw take ("sing 10") is under CC BY 4.0, and twenty-four steel-pan notes by
[jlearman](https://github.com/sfzinstruments/jlearman.SteelDrum) are under The Unlicense, a
public-domain dedication.
The bank's manifest and per-recording provenance are in
`ue/SourceArt/Mattekar/Audio/Music/`; the prepared PCM files, original downloads and the
preparation recipe are retained in the private art repository (ADR 0048), and packaged
builds bundle the prepared files. No AC2 audio is a production input.

CC0 and The Unlicense do not require attribution (the steel drum is credited anyway); CC BY
4.0 does, and CREDITS.md gives each such
recording's title, author, source and license. Courtesy Credits and full license notices are
included through `licenses/components.json` and `licenses/third_party/music/` (the CC BY 4.0
legal code is `licenses/third_party/music/CC-BY-4.0-LEGALCODE.txt`). Source
recordings retain their own license or dedication; this project's code and original
arrangements use the project license below.

## Bundled weather recordings

The rain bed and thunder use four CC0 1.0 Freesound recordings by
[soundrecorder7](https://freesound.org/people/soundrecorder7/),
[BlueDelta](https://freesound.org/people/BlueDelta/),
[bajko](https://freesound.org/people/bajko/) and
[Dave Welsh](https://freesound.org/people/Dave%20Welsh/). The prepared PCM files, their
manifest, provenance and
[`CREDITS.md`](ue/SourceArt/Mattekar/Audio/Weather/CREDITS.md) are tracked in
`ue/SourceArt/Mattekar/Audio/Weather/`. The original downloads and the preparation recipe are
kept in the private art repository. Courtesy Credits come from `licenses/components.json`
and `licenses/third_party/weather/`.

## Bundled Sho gate bell recordings

The bronze bells on the Sho ceremonial gate use three CC0 1.0 "Hand Bells, Nepalese" strikes
from the [Versilian Community Sample Library](https://versilian-studios.com/vcsl/) (Versilian
Studios LLC and contributors). The prepared PCM files, their manifest, provenance and
[`CREDITS.md`](ue/SourceArt/Mattekar/Audio/ShoGateBells/CREDITS.md) are tracked in
`ue/SourceArt/Mattekar/Audio/ShoGateBells/`; the originals and the preparation recipe are kept
in the private art repository.

## This project's licence

This project's *own* code (bridge, UE project, datpipe, tools, docs) is licensed under the
[MIT License](LICENSE). datpipe builds published before #3982 included ACEmulator/ACE's
`ACE.DatLoader` and were conveyed under the AGPLv3; see [datpipe/README.md](datpipe/README.md).
None of this
grants any rights to Asheron's Call assets or the original client, which remain the
property of their respective owners.
