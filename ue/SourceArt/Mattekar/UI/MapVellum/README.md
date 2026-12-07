# Map dungeon page vellum layers

The paper of the Map window's dungeon page (ADR 0058 lookdev): two MIT-licensed, project-authored
white-on-alpha layers the page tints with the theme's `document.rule` over its `document.ground`
(UAcDungeonMapSurface), so High Contrast and a theme keep the page's colours:

- `map_vellum_fibre_512.png` (`Fibre`): a seamless fibre tile, tiled over the page; imported with wrap
  addressing (`"address": "wrap"` in `provenance.json`).
- `map_vellum_edge_1024.png` (`Edge`): the aged border, drawn as a box with fixed corners; clamped.

They are promoted from the `map-vellum` source in mattekar-art-lab (`scripts/ui/build_map_vellum.py`);
`provenance.json` records the source revision and SHA-256 digests, and
`python -m tools.interface_art.map_vellum` checks the bytes against it.

Import as Texture2D into `/Game/Mattekar/UI/MapVellum` (`T_MapVellum_<Name>`) with the UI glyphs'
settings: in editor Python, `map_vellum.import_textures()`, then `map_vellum.scrub_textures()`
(docs/asset-pipeline.md). The normal `/Game/Mattekar/UI` cook inclusion ships them.
