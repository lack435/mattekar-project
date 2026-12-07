"""Audition rebuilt meshes over a saved dungeon kit in a running PIE world, without importing them.

A kit importer saves each payload mesh as a static mesh asset; the streamer then draws that asset
wherever the kit fits. This session reads the candidate payload mesh (the importer's own reader,
first level) and draws it, unsaved, in place of every loaded copy of the saved mesh, on top of the
art preview session (art_preview_session.py): the source keeps collision and the comparison camera,
`baseline` shows the saved kit again and `replacement` the candidate. Nothing is saved; an import
takes minutes per mesh, this takes seconds. The other levels and the LOD rule still need the import.

A mesh that cannot be previewed is named with the builder's reason (AcHoltburgPreviewLibrary says
which input or limit refused it); a candidate whose saved mesh has no loaded placement is reported,
not silently skipped.

Kit entry points: preview_drudge_citadel_saved.py, preview_tomb_room_saved.py.
"""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import art_preview_session as preview


def transient(level, finish):
    """One candidate level as an unsaved mesh; the builder raises a RuntimeError naming any refusal."""
    positions, normals, colors, uvs = level['positions'], level['normals'], level['colors'], level['uvs']
    count = len(positions) // 3
    return unreal.AcHoltburgPreviewLibrary.create_prop_mesh(
        [unreal.Vector(positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]) for i in range(count)],
        list(level['indices']),
        [unreal.LinearColor(colors[4 * i] / 255, colors[4 * i + 1] / 255, colors[4 * i + 2] / 255, colors[4 * i + 3] / 255)
         for i in range(count)],
        [unreal.Vector2D(uvs[2 * i], uvs[2 * i + 1]) for i in range(count)],
        [unreal.Vector(normals[3 * i] / 127, normals[3 * i + 1] / 127, normals[3 * i + 2] / 127) for i in range(count)],
        finish, '', vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.AUTHORED)


class SavedKitSession(preview.Session):
    """Every loaded copy of the named saved meshes, each drawn as its unsaved candidate.

    With keep_source_materials, a copy wears the material its source component draws with (a kit
    that binds a finish per placement); otherwise every copy wears the candidate's own finish.
    """

    def __init__(self, auditions, keep_source_materials):
        first = next(iter(auditions.values()))
        super().__init__({'component': 'saved-kit-audition', 'mesh': first, 'materials': {0: first.get_material(0)}})
        self.auditions = auditions
        self.keep_source_materials = keep_source_materials

    def find(self):
        previous = getattr(unreal, preview.STATE, None)
        owned = [pair['source'] for pair in previous.pairs] if previous else []
        targets = []
        for actor in unreal.GameplayStatics.get_all_actors_of_class(self.active_world, unreal.Actor):
            if actor.hidden or preview.TAG in [str(tag) for tag in actor.tags]:
                continue
            for component in actor.get_components_by_class(unreal.StaticMeshComponent):
                mesh = component.static_mesh
                if not mesh or mesh.get_path_name().split('.')[0] not in self.auditions:
                    continue
                if (not component.is_visible() or component.get_editor_property('hidden_in_game')) and component not in owned:
                    continue
                placements = preview.transforms(component)
                targets.append((component, placements, list(range(len(placements)))))
        return targets

    def clone(self, source, mesh, placements, indices, replacement):
        if replacement:
            mesh = self.auditions[source.static_mesh.get_path_name().split('.')[0]]
        clone = super().clone(source, mesh, placements, indices, replacement)
        if replacement:
            if self.keep_source_materials:
                clone.set_material(0, source.get_material(0))
            # Shallow dressing, as a saved lining is (SourceProxy): no distance field, no cards.
            clone.set_editor_property('affect_distance_field_lighting', False)
            clone.set_editor_property('affect_dynamic_indirect_lighting', False)
        return clone


def run(root, names, read_level, finish_for, keep_source_materials, tag):
    """Bind the named candidates over the saved kit under `root` (a content folder ending in '/').

    read_level(name) returns the candidate's first level; finish_for(name, saved_mesh) the material
    its mesh is built with. Every mesh is built before anything changes, so one bad candidate
    leaves a working audition alone. Returns the session; prints `<tag> {json}`.
    """
    if not names:
        raise ValueError('Name at least one mesh to audition')
    auditions, failures = {}, []
    for name in names:
        saved = unreal.load_asset(root + 'SM_' + name)
        if not saved:
            failures.append('%s: the saved kit has no SM_%s; import it first' % (name, name))
            continue
        try:
            mesh = transient(read_level(name), finish_for(name, saved))
            if not mesh:
                raise RuntimeError('the editor refused it; its reason is in the editor log')
            auditions[root + 'SM_' + name] = mesh
        except Exception as error:
            failures.append('%s: %s' % (name, error))
    if failures:
        raise ValueError('Cannot preview: ' + '; '.join(failures))
    candidate = SavedKitSession(auditions, keep_source_materials)
    candidate.active_world = preview.world()
    if not candidate.active_world:
        raise ValueError('Start PIE before applying')
    targets = candidate.find()
    placed = {target[0].static_mesh.get_path_name().split('.')[0] for target in targets}
    unplaced = [path.rsplit('/SM_', 1)[1] for path in auditions if path not in placed]
    if not targets:
        raise ValueError('No loaded placement draws ' + ', '.join(unplaced) +
                         '; stand where the kit streams (and World Art is Remastered) and apply again')
    candidate.prepare(targets)
    candidate.unplaced = unplaced
    previous = getattr(unreal, preview.STATE, None)
    if previous:
        candidate.bookmark = previous.bookmark
        previous.restore()
    setattr(unreal, preview.STATE, candidate)
    candidate.resume()
    print(tag + ' ' + json.dumps({'placements': len(targets), 'unplaced': unplaced, 'state': candidate.status()['state']}))
    return candidate
