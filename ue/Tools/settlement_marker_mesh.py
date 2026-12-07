"""Keep the authored marker footing fixed without adding a material or draw call."""


def unreal_indices(triangles):
    """Blender/source uses cross(B-A,C-A); Unreal builds normals with cross(C-A,B-A)."""
    return [index for a, b, c in triangles for index in (a, c, b)]


def split_footing(column, figure):
    fixed = figure['fixed_triangles']
    if (not fixed or len(set(fixed)) != len(fixed)
            or any(type(i) is not int or not 0 <= i < len(figure['triangles']) for i in fixed)
            or len(fixed) == len(figure['triangles'])):
        raise ValueError('Invalid fixed-footing triangle group')
    fixed = set(fixed)

    def compact(indices):
        selected = [tri for i, tri in enumerate(figure['triangles']) if (i in fixed) == indices]
        used = sorted({v for tri in selected for v in tri})
        remap = {old: new for new, old in enumerate(used)}
        result = {key: [figure[key][i] for i in used] for key in ('vertices', 'colors', 'uvs')}
        result['triangles'] = [[remap[v] for v in tri] for tri in selected]
        return result

    footing, moving = compact(True), compact(False)
    result = {key: list(column[key]) for key in ('vertices', 'triangles', 'colors', 'uvs')}
    offset = len(result['vertices'])
    for key in ('vertices', 'colors', 'uvs'):
        result[key].extend(footing[key])
    result['triangles'].extend([[v + offset for v in tri] for tri in footing['triangles']])
    return result, moving
