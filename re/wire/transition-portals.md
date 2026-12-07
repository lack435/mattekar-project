# Retail sphere transition portals

This extends the [sphere transition](sphere-transition.md) to the resident
cell graph around a building entrance and between EnvCells. The input
positions and result use landblock frames. The cell's membership and
portal tests use that cell's local frame.

## Portal links and discovery order

| Link | Source | Destination |
|---|---|---|
| Building entrance | The building attached to a landcell | Resident EnvCell and signed opposite portal index |
| Interior portal | EnvCell portal, flags bit 2 clear | The portal's other cell low half combined with the source landblock |
| Outdoor portal | EnvCell portal, flags bit 2 set | Outside discovery at the sphere centres |

`CCellPortal::UnPack` (VA `0x53C810`) reads the flags, polygon id, other
cell low half and signed other portal index. The outdoor flag replaces
the destination with the outside sentinel. Bit 1 set gives `portal_side`
zero, the positive plane side used by the
[indoor renderer](original-view-indoor.md#visibility-and-order). Bit 0
preserves the exact-match flag. Neither flag changes the loaded-neighbour
sphere test.

`CObjCell::find_cell_list` (VA `0x52C0F0`) starts with outdoor discovery
or the current EnvCell. It walks the growing list in insertion order.
Each live candidate can append transit cells to the tail, and duplicate
ids keep their first position. A newly appended live cell is visited
even if it cannot contain the first sphere centre. Ownership is a
separate scan after discovery and uses that centre. The first accepting
EnvCell wins. When only landcells accept, the last one wins.

- A landcell passes its building's entrance slots in array order
  (`CSortCell::find_transit_cells`, VA `0x534DA0`;
  `CBuildingObj::find_building_transit_cells`, VA `0x6B6170`).
  Skip an unresolved destination or negative opposite portal index.
  `CEnvCell::check_building_transit` (VA `0x52D1E0`) uses the opposite
  index only as this gate. A sphere that overlaps the destination
  membership BSP adds the cell. The moving sphere path has no
  entrance-face clipping test. The native world receives the valid
  entrance links from its caller in that same order.
- An EnvCell visits its portal array in order (VA `0x52D430`).
  For a resident interior link, test each sphere in the destination
  frame against its membership BSP. Append the destination on the first
  partial or full overlap. This branch uses neither the source portal
  polygon nor the destination's reciprocal link.
- For an unresolved interior link, retail may append an id with a null
  cell pointer. On the positive side this requires signed distance
  greater than `-(radius + 0.0002f)`; on the negative side it requires
  distance less than `radius + 0.0002f` (VA `0x52D620..0x52D6DE`).
  Null entries are skipped by discovery, ownership and collision.
  The resident-world sweep omits them.
- An outdoor portal requests outside discovery when either sphere
  overlaps the portal plane. Bounds are strict on both sides, and
  `radius + 0.0002f` is stored as float32 before the comparison
  (VA `0x52D4F5..0x52D535`). Use the face's plane without its polygon
  edges. The distance sums local Z, Y and X contributions in that order
  and then adds the plane constant.
- Append outside candidates **after the entire portal array** for the
  current EnvCell (VA `0x52D5C4..0x52D605`). A qualifying outside portal
  earlier in the array still leaves every loaded interior neighbour
  from that array ahead of the newly discovered landcells. Run outside
  discovery once for the whole list, with all spheres in array order.
  The landcell and seam rules are those of the sphere transition.

The store of a local coordinate during the outdoor plane test differs
by axis. The X and Y coordinates are stored as float32, while Z stays
in the FP register through its plane product
(VA `0x52D4BD..0x52D516`). The local coordinates use the sphere centre
relative to the EnvCell origin and the inverse rotation of its frame.
Keep the three centre-minus-origin differences in the FP registers
through rotation. For both local X and local Y, add the X and Z
products before adding the Y product.
Ordinary membership uses all three float32 local coordinates.
