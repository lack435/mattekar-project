# Map dungeon page ornaments

The compass rose and the title banner on the Map window's dungeon page (ADR 0058 lookdev): MIT-licensed,
project-authored white-on-alpha layers the page tints from the theme (UAcDungeonMapSurface):

- `RoseInk`, `BannerInk` (`map_<name>_ink_<width>.png`): the pen lines, in `document.ink`;
- `RoseFill`, `BannerFill` (`map_<name>_fill_<width>.png`): what each outline encloses, in the page's
  `document.ground`, so the dungeon plan does not show through.

No lettering is baked in: the page sets the rose's north mark and the banner's dungeon name and level in live
text. The banner is drawn as a box whose curled ends (the outer 20 percent each side) keep their shape while
its straight band stretches to the name.

They are promoted from the `map-ornaments` source in mattekar-art-lab (`scripts/ui/build_map_ornaments.py`);
`provenance.json` records the source revision and SHA-256 digests, and
`python -m tools.interface_art.map_ornaments` checks the bytes against it.

Import as Texture2D into `/Game/Mattekar/UI/MapOrnaments` (`T_MapOrnament_<Name>`) with the UI glyphs'
settings: in editor Python, `map_ornaments.import_textures()`, then `map_ornaments.scrub_textures()`
(docs/asset-pipeline.md). The normal `/Game/Mattekar/UI` cook inclusion ships them.
