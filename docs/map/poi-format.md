# ADR 0026 POI catalog and user overlay format

Mattekar ships one read-only canonical catalog, in two files of this format under
`ue/Plugins/AcBridge/Resources/Map/`: `canonical_pois_v1.json` (towns, outposts, portal hubs,
landmarks, regions) and `wiki_places_v1.json` (dungeon entrances and housing settlements,
built by `tools/map/wiki_places.py` from the community wiki, CC BY-SA; a regeneration
keeps a dropped place's id in its `retired_ids` for good, and a place that comes back takes
a new id). A wiki file that does not load leaves the first as it is. A retired id of either
file stays reserved: a user record under it is ignored. Mattekar accepts one externally edited
`user_pois.json` per `MATTEKAR_ACCOUNT_SCOPE`. Manual/editor launches use the
explicit `LocalDefault` scope. The resolved file is:

```text
Saved/Mattekar/Accounts/<scope>/user_pois.json
```

The document is strict UTF-8 JSON:

```json
{
  "schema": 1,
  "records": [
    {
      "id": "user:landmark:my_place",
      "category": "landmark",
      "name": "My Place",
      "description": "Optional local note.",
      "icon": "star",
      "east_west": 12.3,
      "north_south": -45.6,
      "maximum_visible_level": 5
    },
    {
      "id": "ac:city:arwic",
      "deleted": true
    }
  ]
}
```

Complete records require:

- a stable namespaced `id` using letters, digits, `.`, `_`, `-`, and `:`, except
  for the runtime-reserved `cluster:` prefix;
- category `city`, `outpost`, `portal_hub`, `landmark`, `dungeon` (a dungeon's entrance),
  `settlement` (a housing settlement), or `region` (an island's or
  region's name, which the Map paints as a spaced, muted label with no pin and never
  groups with the locations around it; a click on the name zooms in on it, to level 4
  or one level closer, and selects nothing);
- a nonempty name;
- icon `city`, `outpost`, `portal`, `landmark`, `dungeon`, `settlement`, `region`, `star`, or
  `waypoint`;
- finite signed `east_west` and `north_south` coordinates inside the supported
  `-101.9..102.0` world rectangle; and
- optional integer `maximum_visible_level` from 0 (most detailed) through 8
  (whole-world overview), defaulting to 8; and
- optional integer `minimum_visible_level` from 0 through `maximum_visible_level`,
  defaulting to 0: the record hides at more detailed levels than this. The shipped
  region labels show from level 5 to 7 (the large regions and islands) or 6 (the
  smaller areas), so they name the land when zoomed out, give way to towns and
  landmarks when zoomed in, and leave the whole-world thumbnail (8) unlabelled. An
  island or area that is also a landmark (Obsidian Plains, Singularity Caul, Aerlinthe,
  Ulgrim's Island) is labelled only further out than its landmark shows (6, or 6 to 7),
  so one name never draws twice at a level.

The shipped catalog also marks the places the retail client labels itself, whatever DATs it
runs with, with `"retail_label": true` (`tools/map/derive_retail_locations.py`). A map made from
the player's own DATs, or a server's map published without a place list, shows those of them that
stand in that world, and nothing else from the shipped files: a place counts when the cell DAT has at least two buildings within 600 m of its
label, or one for an island. A user or server document does not use the field.

`description` is optional. Unknown fields are ignored. A matching id completely
replaces the canonical presentation record; fields are not merged. A
`deleted:true` record needs only its id and suppresses that id. Removing the user
record restores canonical content.

The hard envelope is 5 MiB, 50,000 records, 32 JSON levels, 256 UTF-8 bytes for
ids/names/icon keys, and 4 KiB for descriptions. Duplicate ids, invalid records,
and malformed documents reject the whole candidate with an index/id diagnostic.
Reload retains the active last-valid overlay. A validated `.lkg` companion
recovers that overlay across restart if the externally edited current file is
corrupt; deliberately deleting `user_pois.json` clears the companion and restores
canonical-only state.

Where symbols would overlap, the Map groups locations, never a town, outpost, portal hub,
landmark or player marker with a dungeon, settlement or place the character has seen; a
group holding one town and no marker shows as that town. Symbols that would still crowd
(a town's vendors, a hub's portals) are spread onto a grid of symbol-sized cells, each in the
free cell nearest its place within two cells, the more important first; from zoom 0 in, the
grid eases off until, at the closest zoom, every symbol stands on its true place. Hover and
click follow where a symbol is drawn. The Map names each location
beside its symbol from a level that depends on its category (towns from 6, outposts and
landmarks from 5, portal hubs from 4, markers from 3, dungeons and settlements from 2,
lifestones and seen portals from 1, vendors at 0), fading a name in over the last zoom
step. Names are placed town first; one that would cover another name, a symbol of a
location ranked as high, a region's name or the player's arrow moves to the symbol's other
side or is left out. A hovered, focused or pinned location is always named.

"Reload locations" in the Map settings menu (the title row's settings button) reparses the fixed file and says the result
on the Map's status line: how many custom locations it read (tombstones are not
counted), "No custom locations to load." for an empty or missing file, or, in the
warning tone, that the file couldn't be read (the diagnostic with the path and
parser text stays in `ac_map status`). The Map's location search matches a name or
the words the Map shows for its category ("Portal", "portals"), never the stored
category key. MCP `ac_map` supports
`reload_pois` and `import_pois`; import requires a source path,
`mode=merge|replace`, and `confirmed=true`. It validates into a temporary model,
enforces the post-merge count and normalized byte bounds, then publishes the
current file through a full-flush atomic replacement before refreshing its
recovery companion. No POI operation writes to the retail client or server.
