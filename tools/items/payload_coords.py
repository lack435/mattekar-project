"""Map a mesh from Blender's import of a datpipe Setup glTF into the item payload's UE space.

datpipe converts AC coordinates (right-handed, Z-up, metres) to glTF Y-up as (x, z, -y) (Exporter.Gltf),
and Blender's importer undoes exactly that, so Blender coordinates are AC coordinates. The runtime static
meshes use UE = (100 x, -100 y, 100 z) of AC coordinates (datpipe RuntimeContentArchive.Meshes
OutputPosition). That map is a reflection, which by itself turns Blender's counter-clockwise front faces into
the runtime's front-face order (normal = cross(c - a, b - a), datpipe Exporter.RuntimeCornerOrder), so corners
keep their order. V is inverted to match the runtime UV origin, as the creature exporter does.
"""

UE_FROM_BLENDER = ((1.0, 0.0, 0.0), (0.0, -1.0, 0.0), (0.0, 0.0, 1.0))


def _apply(matrix, vector, scale=1.0):
    return tuple(scale * sum(matrix[row][k] * vector[k] for k in range(3)) for row in range(3))


def ue_position(blender_position):
    """Blender metres -> UE centimetres in the canonical Setup mesh frame."""
    return _apply(UE_FROM_BLENDER, blender_position, 100.0)


def ue_normal(blender_normal):
    return _apply(UE_FROM_BLENDER, blender_normal)


def ue_uv(blender_uv):
    return (blender_uv[0], 1.0 - blender_uv[1])


def surface_list(surfaces):
    """Each triangle's retail surface id as an item-4 LOD's 'surfaces': per surface, its triangles in order."""
    surfaces = [int(value) for value in surfaces]
    if not all(surfaces):
        raise ValueError('every triangle of an item-4 LOD names a retail surface')
    return [{'surface': f'0x{surface:08X}', 'triangles': [i for i, value in enumerate(surfaces) if value == surface]}
            for surface in sorted(set(surfaces))]


def build_lod(triangles, digits=5, surfaces=None):
    """triangles: iterable of three (position, normal, uv) corners in Blender space; surfaces, when given, the
    retail surface id each triangle stands in for (surface_tags.tag). Returns one LOD's {'vertices', 'indices'}
    with welded, rounded vertices, plus 'surfaces' (surface_list) when surfaces is given."""
    vertices, index_of, indices = [], {}, []
    for triangle in triangles:
        for position, normal, uv in triangle:
            row = tuple(round(v, digits) for v in (*ue_position(position), *ue_normal(normal), *ue_uv(uv)))
            if row not in index_of:
                index_of[row] = len(vertices)
                vertices.append(list(row))
            indices.append(index_of[row])
    lod = {'vertices': vertices, 'indices': indices}
    if surfaces is not None:
        lod['surfaces'] = surface_list(surfaces)
    return lod


def build_payload(detail, budget, detail_surfaces=None, budget_surfaces=None):
    """detail, budget: the two LODs' triangles (build_lod), and optionally each triangle's retail surface. Returns
    the detail LOD the game draws up close, then the budget LOD it draws everywhere else: a
    mattekar-authored-item-4 document (each LOD also says which retail surface each triangle stands in for, which
    picks its material and the palette range it recolours from), or mattekar-authored-item-2 without surfaces."""
    if detail_surfaces is None or budget_surfaces is None:
        return {'format': 'mattekar-authored-item-2', 'lods': [build_lod(detail), build_lod(budget)]}
    return {'format': 'mattekar-authored-item-4',
            'lods': [build_lod(detail, surfaces=detail_surfaces), build_lod(budget, surfaces=budget_surfaces)]}


def with_surfaces(document, surfaces_per_lod):
    """An existing two-LOD payload (item-2 or item-3) as item-4: the same vertices and indices, with each LOD's
    triangle surfaces (the retag of a payload written before item-4, which needs no refit)."""
    if document.get('format') not in ('mattekar-authored-item-2', 'mattekar-authored-item-3'):
        raise ValueError(f'cannot retag a {document.get("format")} payload')
    lods = document['lods']
    if len(surfaces_per_lod) != len(lods):
        raise ValueError(f'{len(surfaces_per_lod)} surface lists for {len(lods)} LODs')
    out = []
    for lod, surfaces in zip(lods, surfaces_per_lod):
        if len(surfaces) != len(lod['indices']) // 3:
            raise ValueError(f'{len(surfaces)} surfaces for {len(lod["indices"]) // 3} triangles')
        out.append({'vertices': lod['vertices'], 'indices': lod['indices'], 'surfaces': surface_list(surfaces)})
    return {'format': 'mattekar-authored-item-4', 'lods': out}
