"""What each saved mesh holds in video memory, and where some of it is spent for little (docs/lod-audit.md).

Every imported level stays resident while its mesh is loaded, so the audit ranks it from the level
layouts ue/Tools/lod_audit_dump.py records. Bytes follow UE's static mesh vertex buffers: 12 B of
position a vertex, 8 B of tangent basis (16 B at high precision), 4 B a UV channel (8 B at full
precision), 4 B of color when the mesh has a color stream, and 3 indices a triangle at 2 B (4 B once a
level passes 65,535 vertices; UE picks the width itself). It is a model, not a GPU dump: it matched
`rhi.DumpResourceMemory`'s per-stream buffers for the Sho buildings and temperate trees (#4995).

Flagged, never enforced:
- a level keeping more than WEAK_SHARE of the previous level's triangles (ue/Tools/lod_chain.py's rule,
  which only the Sho and fortification importers apply);
- high-precision tangents (the Rendition save guard refuses them unless the mesh says why);
- full-precision UVs, which are right for UVs that carry data (tree branch pivots) and twice the memory
  for plain texture coordinates.
Which UV channels a material samples is not knowable here: most Mattekar materials sample in custom
HLSL. The channel count is listed for a person to judge.
"""
MEGABYTE = 1024.0 * 1024.0
WEAK_SHARE = .6


def level_bytes(level, vertex_colors):
    """Resident bytes of one level by stream; None when the dump predates the layout fields.
    UE keeps a color buffer per LOD: the level's own flag wins over the mesh's (older dumps)."""
    if 'vertices' not in level:
        return None
    vertices = level['vertices']
    vertex_colors = level.get('vertex_colors', vertex_colors)
    return dict(position=12 * vertices,
                tangent=(16 if level['high_precision_tangents'] else 8) * vertices,
                uv=level['uv_channels'] * (8 if level['full_precision_uvs'] else 4) * vertices,
                color=4 * vertices if vertex_colors else 0,
                index=3 * level['triangles'] * (4 if vertices > 65535 else 2))


def mesh_summary(mesh):
    """Totals, per-level bytes and flags of one manifest entry; None without layout fields."""
    levels = mesh.get('levels') or []
    per_level = [level_bytes(level, mesh.get('vertex_colors')) for level in levels]
    if not per_level or any(level is None for level in per_level):
        return None
    totals = [sum(level.values()) for level in per_level]
    weak = []
    for index in range(1, len(levels)):
        previous = levels[index - 1]['triangles']
        if previous and levels[index]['triangles'] > WEAK_SHARE * previous:
            weak.append(dict(level=index, share=levels[index]['triangles'] / previous, bytes=totals[index]))
    lod0 = levels[0]
    return dict(path=mesh['path'], total=sum(totals), lod0=totals[0], far=sum(totals[1:]),
                bytes_per_vertex=totals[0] / lod0['vertices'] if lod0['vertices'] else 0.0,
                uv_channels=lod0['uv_channels'], vertex_colors=bool(mesh.get('vertex_colors')),
                color=sum(level['color'] for level in per_level),
                high_precision_tangents=any(level['high_precision_tangents'] for level in levels),
                tangent_reason=mesh.get('tangent_reason') or '',
                full_precision_uv_bytes=sum(stream['uv'] // 2 for stream, layout in zip(per_level, levels)
                                            if layout['full_precision_uvs']),
                weak=weak)


def summaries(manifest):
    return [summary for summary in (mesh_summary(mesh) for mesh in manifest['meshes'] if 'error' not in mesh)
            if summary]


def _mb(value):
    return '%.1f' % (value / MEGABYTE)


def section(manifest, group_of, top):
    """The report's memory section as Markdown lines; empty for a dump without layout fields."""
    items = summaries(manifest)
    if not items:
        return []
    lines = ['', '## Memory', '',
             'Resident vertex and index bytes as UE builds them (a model of its static mesh buffers, every '
             'level counted: all stay loaded). Weak: levels keeping more than %d%% of the previous level\'s '
             'triangles. HP tangents: high-precision tangents (needs the Mattekar.HighPrecisionTangents reason). '
             'Full UVs: what half precision would save, right to keep where UVs carry data. Listed, not enforced.'
             % round(WEAK_SHARE * 100), '',
             '| folder | meshes | MB | far levels MB | weak levels MB | HP tangents | full UVs MB | color MB |',
             '|---|---|---|---|---|---|---|---|']
    groups = {}
    for item in items:
        groups.setdefault(group_of(item['path']), []).append(item)
    for group, members in sorted(groups.items(), key=lambda pair: -sum(item['total'] for item in pair[1])):
        lines.append('| %s | %d | %s | %s | %s | %d | %s | %s |' % (
            group, len(members), _mb(sum(item['total'] for item in members)),
            _mb(sum(item['far'] for item in members)),
            _mb(sum(weak['bytes'] for item in members for weak in item['weak'])),
            sum(1 for item in members if item['high_precision_tangents']),
            _mb(sum(item['full_precision_uv_bytes'] for item in members)),
            _mb(sum(item['color'] for item in members))))
    lines += ['', '### Largest meshes', '',
              '| mesh | MB | far levels MB | B per vertex (LOD0) | UV channels | flags |', '|---|---|---|---|---|---|']
    for item in sorted(items, key=lambda entry: -entry['total'])[:top]:
        flags = []
        if item['weak']:
            flags.append('weak ' + ', '.join('LOD%d %.0f%%' % (weak['level'], weak['share'] * 100) for weak in item['weak']))
        if item['high_precision_tangents']:
            flags.append('HP tangents' + (' (%s)' % item['tangent_reason'] if item['tangent_reason'] else ''))
        if item['full_precision_uv_bytes']:
            flags.append('full UVs')
        lines.append('| %s | %s | %s | %.0f | %d | %s |' % (
            item['path'].split('.')[0], _mb(item['total']), _mb(item['far']), item['bytes_per_vertex'],
            item['uv_channels'], '; '.join(flags) or '-'))
    weak = sorted(((item, entry) for item in items for entry in item['weak']), key=lambda pair: -pair[1]['bytes'])
    if weak:
        lines += ['', '### Weak levels', '', '| mesh | level | share of previous | MB |', '|---|---|---|---|']
        for item, entry in weak[:top]:
            lines.append('| %s | LOD%d | %.0f%% | %s |' % (item['path'].split('.')[0], entry['level'],
                                                           entry['share'] * 100, _mb(entry['bytes'])))
    hp = [item for item in items if item['high_precision_tangents'] and not item['tangent_reason']]
    if hp:
        lines += ['', '### High-precision tangents without a reason', ''] + [
            '- %s' % item['path'].split('.')[0] for item in sorted(hp, key=lambda entry: entry['path'])]
    return lines
