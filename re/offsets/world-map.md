# Retail world-map offsets and semantics

2015-06-12 `acclient.exe`. The bridge reads `IsOutside` and `InqPlayerCoords`
(`bridge/src/object_walk_map_player.cpp`, `radar_capture.cpp`); the `gmMapUI` rows are
reference for the retail map.

## Operative addresses

| Symbol | VA | RVA | Calling convention |
|---|---:|---:|---|
| `gmMapUI::PlaceMarkerOnMap` | `0x004A1BE0` | `0x0A1BE0` | `bool __thiscall(gmMapUI*, UIElement*, double eastWest, double northSouth)` |
| `gmMapUI::Update` | `0x004A21E0` | `0x0A21E0` | `bool __thiscall(gmMapUI*)` |
| `gmMapUI::Create` | `0x004A1E70` | `0x0A1E70` | factory callback |
| `gmMapUI::Register` | `0x004A1EC0` | `0x0A1EC0` | static |
| `CPlayerSystem::IsOutside` | `0x0055E5C0` | `0x15E5C0` | `bool __thiscall(CPlayerSystem*)` |
| `CPlayerSystem::InqPlayerCoords` | `0x00560E00` | `0x160E00` | `bool __thiscall(CPlayerSystem*, double*, double*)` |
| `CM_Character_Event_Suicide` | `0x006A2920` | `0x2A2920` | `bool __cdecl()` |

The map registration type is `0x10000026`. The constructor installs primary
vtable VA `0x007ABFC0` (RVA `0x3ABFC0`) and secondary vtable VA `0x007ABD18`
(RVA `0x3ABD18`). The object size is `0x670`.

## `gmMapUI` fields

| Offset | Field |
|---:|---|
| `0x5FC` | `UIElement_Text* m_pDateTimeText` |
| `0x600` | `UIElement_Text* m_pCoordinateText` |
| `0x604` | `UIElement* m_pPlayerLocationIcon` |
| `0x608` | `UIElement* m_pHouseLocationIcon` |
| `0x60C` | `UIElement* m_pMap` |
| `0x610` | `Box2D m_boxMapMarkerArea` |
| `0x620` | `double m_nextUpdate` |

The instance address is heap state and must be rediscovered after lifecycle changes.

## Semantic rule

`gmMapUI::Update` uses `CPlayerSystem::IsOutside` as the player-marker visibility
gate. False clears coordinate text and hides the player icon. True calls
`InqPlayerCoords`, formats north/south then east/west, and places/shows the icon.
The coordinate query's return value is ignored by this retail path.

`CoordinatesOnRadar` is absent from the map path: toggling it changes neither the
query result, the coordinates, nor the player icon.

`IsOutside == true` with a failed coordinate query is reachable (portal entry,
and transiently after death/resurrection). The protocol validity bit therefore
mirrors `IsOutside`, not the query return. Initialize both coordinate outputs to
zero before the client call, as retail does, so the transient acquisition sample
is deterministic. Death is not a separate map-validity override: the marker stays
visible through the lifestone portal.

## Coordinate transform

`CPlayerSystem::InqPlayerCoords` calls the client landscape-coordinate path,
which derives the 24 m landcell solely from `Position.objcell_id`. For a surface
cell ID, with `cell_low` in `1..64`:

```text
grid_x = landblock_x * 8 + ((cell_low - 1) >> 3)
grid_y = landblock_y * 8 + ((cell_low - 1) & 7)
coord  = (grid - 1024) * 0.1 + 0.5
```

The coordinates are therefore quantized per landcell. Grid `0..2039` maps to
`-101.9..102.0`. For Holtburg cell `0xA9B40019`, the grid is `(1355, 1440)` and
the client result is `33.6 E, 42.1 N`. `tools/map/p0_spike.py` round-trips both
world edges and the values on either side of every landblock seam.
