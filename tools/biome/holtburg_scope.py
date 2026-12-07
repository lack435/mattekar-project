"""Persisted clearance scope for the Holtburg outcrop, the one town-clearance prop left (ADR 0049).

Holtburg's ground cover is the world tiers steered by its region file; the town-clearance
schemas 4-9 retired with its planting recipes."""


def town_scope_valid(schema, landblock, species):
    return schema == 3 and landblock == 0xA9B4 and species in (
        b"species/terrain-outcrop-a9b4", b"species/short-grass")
