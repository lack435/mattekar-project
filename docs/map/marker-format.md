# ADR 0026 personal marker format

Personal markers are local durable state. They are not canonical POIs, user POI
overrides, client objects, or server records. Mattekar resolves exactly one file
for the current `MATTEKAR_ACCOUNT_SCOPE`:

```text
Saved/Mattekar/Accounts/<scope>/markers.json
```

Manual and editor launches use the established `LocalDefault` scope. An invalid
production scope is read-only and cannot select another path.

The document is strict UTF-8 JSON:

```json
{
  "schema": 1,
  "markers": [
    {
      "id": "79d22cad-b98a-493b-9122-f78ee380e9c2",
      "name": "Meeting stone",
      "note": "Optional local note.",
      "icon": "star",
      "color": "violet",
      "east_west": 12.3,
      "north_south": -45.6,
      "created_utc": "2026-08-09T00:00:00.000Z",
      "updated_utc": "2026-08-09T00:05:00.000Z"
    }
  ]
}
```

A marker inside a dungeon (ADR 0058) goes in an optional `dungeon_markers` list
beside `markers`, with a dungeon position in place of the coordinates:

```json
"dungeon_markers": [
  {
    "id": "0b3c5a8e-2f71-4c1d-9a6e-5d2f8b1c7e40",
    "name": "Lever room",
    "icon": "waypoint",
    "color": "gold",
    "landblock": "0x01E3",
    "cell": 542,
    "x": 30.1,
    "y": -55.26,
    "z": 0.0,
    "created_utc": "2026-11-26T00:00:00.000Z",
    "updated_utc": "2026-11-26T00:00:00.000Z"
  }
]
```

Every marker requires:

- a canonical lowercase hyphenated UUID;
- a nonempty name of at most 128 UTF-8 bytes, with no line break;
- an optional note of at most 2,048 UTF-8 bytes;
- icon `pin`, `star`, or `waypoint`;
- color `gold`, `blue`, `green`, `violet`, `red`, or `white`;
- finite signed `east_west` and `north_south` coordinates inside the supported
  `-101.9..102.0` world rectangle (a dungeon marker instead: `landblock` exactly
  `0x%04X` uppercase, `cell` an integer `256..65533`, and finite `x`, `y`, `z`, the
  landblock-local metres it stands at, each within `-4096..4096`); and
- ISO-8601 creation/update timestamps, with update not earlier than creation.

Ids are unique across both lists, and the 256-record cap counts both. A file
with no dungeon markers is written without the list.

Unknown fields are ignored for forward schema evolution. Known fields with a
wrong type reject the complete candidate. The hard envelope is 1 MiB, 256
records, and 32 JSON levels. Duplicate object fields, duplicate ids, malformed
UTF-8, raw or escaped NUL, unsupported schema, invalid coordinates, vocabulary,
UUID, timestamp, or string bounds reject the whole document without partially
applying earlier records. The 256-record cap also bounds the retained vector
features and synchronous current-plus-last-valid publication cost.

Create, edit, drag-to-move, and confirmed delete build and validate a complete
candidate before changing the in-memory model. The current file is the commit
point: a temporary sibling is fully flushed and atomically replace/write-through
published at the fixed account-scoped destination, then a validated `.lkg`
companion is refreshed. A malformed startup file recovers that last-valid copy;
when neither file is valid, no personal markers load. Deliberately removing the
current file clears the companion.

The map window exposes independent marker visibility, and a right click on the map opens its
context menu (#4956): on an empty spot "Copy coordinates", "Add marker here" (at the exact map
coordinate under the pointer) and "Add marker where I stand"; on a location "Copy name" too; on one
of the player's markers "Edit marker..." and "Remove marker..." first. Add and Edit open a dialog
over the map with the labeled name and note fields and the bounded icon and color choices; nothing
is written until Save (one write of the file; none when nothing changed), Cancel and Escape write
nothing, a blank name is "Marker", Enter in a field saves, and a refused write keeps the dialog and
shows on the Map's status line. A new marker starts in the style last added (a gold pin at first).
Remove asks first, in the dialog. A hover shows the details box (the note on its own line,
shortened to 3 lines or 200 characters), and a left click on empty map lets go of the selection.
A single personal marker can be dragged through the surface's captured pointer gesture, keeping the
point grabbed under the pointer; persistence occurs only on release onto the map, and capture loss
cancels the preview. A pin and a waypoint mark their spot with their point (drawn above it); the
symbol grid never moves a personal marker (the Map has no keyboard actions of its own). MCP `ac_map` provides coordinate-bearing `add_marker` plus stable
UUID-targeted `update_marker` and confirmed `delete_marker` actions through the
same store, and returns the created UUID. For dungeon markers (`dungeon_markers`) it has
`add_dungeon_marker` and `move_dungeon_marker`, at a `cell` (`"0xLLLLCCCC"`) and `position`
(`[x, y, z]`, landblock metres) or, with both left out, where the player stands; a marker moves
only within its own landblock. `list_markers` lists every marker with its UUID and place. No
marker action writes to the retail
client, ACE/GDLE server, or shared-memory input protocol.
