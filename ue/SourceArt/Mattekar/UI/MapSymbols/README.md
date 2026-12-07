# World map location symbols

The symbols the Map window's world map draws for its locations and personal markers (#4917, the atlas look):
MIT-licensed, project-authored watercolour and ink on transparent ground, drawn as painted (AcMapAtlas):

- `City`, `Outpost`, `Portal`, `Landmark`, `Lifestone`, `Vendor`, `Dungeon`, `Settlement`: a location's kind;
- `Pin`, `Star`, `Waypoint`: a personal marker's shape, multiplied by the colour its owner chose (it fills the
  pale inside); `Group`: several locations drawn as one, with their count over it.

Each is `map_symbol_<name>_128.png`, the symbol fitted to 116 px in a 128 px square.

They are promoted from the `map-symbols` source in mattekar-art-lab (`scripts/ui/build_map_symbols.py`);
`provenance.json` records the source revision and SHA-256 digests, and
`python -m tools.interface_art.map_symbols` checks the bytes against it.

Import as Texture2D into `/Game/Mattekar/UI/MapSymbols` (`T_MapSymbol_<Name>`) with the UI glyphs' settings: in
editor Python, with no play session running (assets do not save during one), `map_symbols.import_textures()`,
then `map_symbols.scrub_textures()` (docs/asset-pipeline.md). The normal `/Game/Mattekar/UI` cook inclusion ships
them.
