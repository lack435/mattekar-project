"""Audition install-local generated hive surfaces without saving native geometry.

Prepare outside PIE, then apply after the selected room has streamed. Native
shells remain the collision and GI owners. The shared art session restores the
audition on source retirement, changes, and PIE teardown.
"""
import json
from pathlib import Path

import unreal

import art_preview_session as owner
import olthoi_hive_materials as finishes
import audition_olthoi_room_kit as kit
import olthoi_ramp_materials as ramp_finishes
import dungeon_lod_budget as lod_budget

STATE = "_olthoi_patch_fit_session"
PREPARED = "_olthoi_patch_fit_meshes"


def prepare(filename):
    if owner.world():
        raise RuntimeError("Prepare the fitted room outside PIE")
    source = Path(filename).resolve()
    project = Path(unreal.Paths.project_dir()).resolve().parent
    if not source.is_relative_to(project/"out"):
        raise ValueError("Only install-local out/ geometry can be auditioned")
    builder = finishes.recipe("olthoi-academy-v1")
    def existing(name, *_args):
        suffix = "Height" if name in ("substrate","cuticle") else "Colour"
        result = unreal.load_asset(finishes.ROOT+"Textures/T_"+name.title()+suffix)
        if not result:
            raise RuntimeError("Missing accepted Olthoi map: "+name)
        return result
    builder["create"].__globals__["import_texture"] = existing
    materials = {}
    for role, keys in (("floor",("floorcolour","floorsurface")), ("wall",("palettev8","surfacev8")), ("crown",("crowncolour","crownsurface"))):
        material = builder["create"](finishes.RECIPES/"olthoi-surface-hierarchy-v1"/(role+".hlsl"), {key:(None,False) for key in keys})
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError(str(errors))
        materials[role] = material
    prepared = {}
    spine_material = unreal.load_asset(kit.ROOT+"OlthoiTunnel/M_floor")
    if not spine_material:
        raise RuntimeError("The accepted gallery spine finish is not installed")
    ramp_material = ramp_finishes.chitin()
    mucus_material = ramp_finishes.mucus()
    groups = json.loads((finishes.SOURCE/"modules.json").read_text(encoding="ascii"))["groups"]
    kit_finishes = {}
    textures = {key:(finishes.SOURCE/"Recipe/exports"/folder/file,False)
                for folder,keys in (("olthoi-worked-floor-v2",("floorcolour","floorsurface")),
                                    ("olthoi-pincer-crown-v1",("crowncolour","crownsurface")),
                                    ("olthoi-wall-relief-v8",("palettev8","surfacev8")))
                for key,file in zip(keys,("colour.png","surface.png"))}
    for cell, record in json.loads(source.read_text(encoding="ascii")).items():
        meshes = {}
        for role, levels in (record["groups"] | {"spine_"+k:v for k,v in record.get("spines",{}).items()}).items():
            descriptions = []
            for index, data in enumerate(levels):
                lod = unreal.AcPreviewMeshLod()
                lod.vertices = [unreal.Vector(*v) for v in data["vertices"]]
                lod.triangles = data["triangles"]
                lod.u_vs = [unreal.Vector2D(*v) for v in data["uvs"]]
                lod.colors = [unreal.LinearColor(*v) for v in data["colors"]]
                lod.screen_size = (1.,.25,.10,.035)[index]
                descriptions.append(lod)
            material = mucus_material if role=="spine_ramp_mucus" else ramp_material if role.startswith("spine_ramp_") else spine_material if role.startswith("spine_") else materials[role]
            mesh = unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(descriptions,material,750. if role == "wall" else 300. if role == "floor" else 450.,unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:
                raise RuntimeError("Cannot build "+cell+" "+role)
            plan = record.get("spine_lods",{}).get(role.removeprefix("spine_"))
            if plan:
                sizes = lod_budget.screen_sizes(mesh.get_bounds().sphere_radius,plan["swaps_cm"])
                editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
                if not editor.set_lod_screen_sizes(mesh,sizes):
                    raise RuntimeError("Cannot set generated ramp LODs")
            meshes[role] = mesh
        group = record.get("reuse_group")
        if group and group not in kit_finishes:
            spec = groups[group]
            roles = {piece["finish"] for piece in spec["pieces"]} & {"wall","join","lower"}
            kit_finishes[group] = {role:finishes.candidate(group,role,spec["frame"],textures) for role in sorted(roles)}
        prepared[cell] = dict(record, meshes=meshes, kit_materials=kit_finishes.get(group,{}))
    setattr(unreal, PREPARED, prepared)
    print("OLTHOI_PATCH_FIT_PREPARED",len(prepared),sum(len(p["meshes"]) for p in prepared.values()))


class FitSession(owner.Session):
    def __init__(self, source, record):
        self.record = record
        self.pieces = kit.saved_pieces(record)
        generated = {name:dict(mesh=mesh) for name,mesh in record["meshes"].items()
                     if name != "wall" or not record.get("reuse_group")}
        self.pieces = generated | self.pieces | kit.spine_organs(record)
        self.fit_meshes = {name:p["mesh"] for name,p in self.pieces.items()}
        super().__init__(dict(component=source.get_path_name(),mesh=next(iter(self.fit_meshes.values())),lod=-1))

    def clone(self, source, mesh, placements, indices, replacement):
        # Single-placement ramp copies use automatic ISM LODs while #4282 tracks HISM draws.
        automatic = replacement and self.lod<0 and any(name.startswith("ramp_") for name in self.record.get("spines",{}))
        previous = self.lod
        try:
            if automatic:
                self.lod = 0
            clone = super().clone(source,mesh,placements,indices,replacement)
        finally:
            self.lod = previous
        if automatic:
            clone.set_forced_lod_model(0)
            clone.set_editor_property("override_min_lod",False)
        return clone

    def bind(self, targets):
        super().bind(targets)
        try:
            pair = self.pairs[0]
            pair["fit_indirect_hidden"] = pair["source"].get_editor_property("affect_indirect_lighting_while_hidden")
            if self.record.get("reuse_group"):
                pair["source"].set_editor_property("affect_indirect_lighting_while_hidden",True)
            for mesh in list(self.fit_meshes.values())[1:]:
                clone = self.clone(pair["source"],mesh,pair["placements"],pair["selected"],True)
                clone.set_material(0,mesh.get_material(0))
                pair["clones"].append((clone,pair["selected"]))
            pair["fit_components"] = {}
            pair["fit_local"] = {}
            pair["fit_frame"] = pair["placements"][0]
            for (clone,_), (name,mesh) in zip(pair["clones"],self.fit_meshes.items()):
                pair["fit_components"][name] = clone
                material = self.record["kit_materials"].get(self.pieces[name].get("finish"),mesh.get_material(0))
                clone.set_material(0,material)
                clone.set_editor_property("affect_distance_field_lighting",False)
                clone.set_editor_property("affect_dynamic_indirect_lighting",False)
                piece = self.pieces[name]
                local = unreal.Transform(location=unreal.Vector(*piece.get("translation",(0,0,0))),rotation=unreal.Quat(*piece.get("rotation",(0,0,0,1))).rotator(),scale=unreal.Vector(*([piece.get("scale",1.)]*3)))
                if piece.get("no_shadow"):
                    clone.set_cast_shadow(False)
                pair["fit_local"][name] = local
                clone.update_instance_transform(0,unreal.MathLibrary.compose_transforms(local,pair["placements"][0]),True,True,True)
                if piece.get("parameters"):
                    material = clone.create_dynamic_material_instance(0)
                    for parameter,value in piece["parameters"].items():
                        if isinstance(value,list):
                            material.set_vector_parameter_value(parameter,unreal.LinearColor(*(value+[1.])[:4]))
                        else:
                            material.set_scalar_parameter_value(parameter,value)
            kit.bind(self,pair,self.record,self.pieces)
        except Exception:
            self.clear_bindings()
            raise

    def advance(self):
        baseline = self.baseline
        presented = kit.remastered(self.active_world) if self.active_world and owner.valid(self.active_world) else False
        comparison = baseline or not presented
        # Keep the native shell drawn as a source proxy; only the fitted skin toggles.
        self.baseline = comparison if self.record.get("reuse_group") else True
        try:
            super().advance()
        finally:
            self.baseline = baseline
        if self.state in ("ready","settling"):
            for pair in self.pairs:
                shown = not comparison and pair["visible"] and not pair["source"].get_owner().hidden
                for clone,_ in pair["clones"]:
                    clone.set_visibility(shown)
                if not pair["placements"][0].is_near_equal(pair["fit_frame"]):
                    for name,clone in pair["fit_components"].items():
                        desired = unreal.MathLibrary.compose_transforms(pair["fit_local"][name],pair["placements"][0])
                        clone.update_instance_transform(0,desired,True,True,True)
                    pair["fit_frame"] = pair["placements"][0]
                kit.advance(pair,shown)

    def clear_bindings(self):
        for pair in self.pairs:
            kit.clear(pair)
            if owner.valid(pair["source"]) and "fit_indirect_hidden" in pair:
                pair["source"].set_editor_property("affect_indirect_lighting_while_hidden",pair["fit_indirect_hidden"])
        super().clear_bindings()


class RoomSession:
    def __init__(self, sessions):
        self.sessions = sessions

    def restore(self):
        for session in self.sessions:
            session.restore()

    def baseline(self, enabled):
        for session in self.sessions:
            session.baseline = bool(enabled)

    def status(self):
        return {"owners":len(self.sessions),"states":[s.status()["state"] for s in self.sessions]}


def apply():
    restore()
    prepared = getattr(unreal,PREPARED,None)
    if not prepared or not owner.world():
        raise RuntimeError("Prepare the room, start PIE and stream the room first")
    # Explicit preview scope only: identities bind these local results, never choose finishes.
    found = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(owner.world(),unreal.Actor):
        if owner.TAG in [str(t) for t in actor.tags]:
            continue
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if "MattekarDungeonShell" not in [str(t) for t in component.component_tags] or not component.static_mesh:
                continue
            found.append(component)
    origin = unreal.GameplayStatics.get_world_origin_location(owner.world())
    candidates = []
    for cell, record in prepared.items():
        def matches(component):
            box = component.static_mesh.get_bounding_box()
            if any(abs(a-b*100)>.2 for actual,expected in zip((owner.xyz(box.min),owner.xyz(box.max)),record["bounds"]) for a,b in zip(actual,expected)):
                return False
            q = component.get_world_transform().rotation
            w,x,y,z = record["rotation"]
            return abs(q.w*w-q.x*x+q.y*y-q.z*z) > .99999
        matching = [c for c in found if matches(c)]
        # Resolve the requested occurrence in the installed landblock, allowing world-origin rebasing.
        expected = record["position"]
        matching = [c for c in matching if abs((c.get_world_transform().translation.z+origin.z)-expected[2]*100) < 2.]
        candidates.append((cell,record,matching))
    # The translation between the install's landblock frame and UE's absolute world is common.
    offsets = {}
    for cell,record,matching in candidates:
        for component in matching:
            p = component.get_world_transform().translation
            key = (round(p.x+origin.x-record["position"][0]*100),round(p.y+origin.y+record["position"][1]*100))
            offsets.setdefault(key,set()).add(cell)
    if not offsets:
        raise RuntimeError("No matching native room shells are streamed")
    offset = max(offsets,key=lambda k:len(offsets[k]))
    sessions = []
    for cell,record,matching in candidates:
        expected = (record["position"][0]*100+offset[0],-record["position"][1]*100+offset[1],record["position"][2]*100)
        matching = [c for c in matching if all(abs(a+b-e)<2 for a,b,e in zip(owner.xyz(c.get_world_transform().translation),owner.xyz(origin),expected))]
        if len(matching) != 1:
            raise RuntimeError("Stream exactly one shell for "+cell+": "+str(len(matching)))
        sessions.append(FitSession(matching[0],record))
    circuit = RoomSession(sessions)
    setattr(unreal,STATE,circuit)
    try:
        for session in sessions:
            session.resume()
            if session.state == "failed":
                raise RuntimeError(session.error)
    except Exception:
        circuit.restore()
        raise
    return circuit.status()


def restore():
    previous = getattr(unreal,STATE,None)
    if previous:
        previous.restore()


def baseline(enabled):
    session = getattr(unreal,STATE,None)
    if session:
        session.baseline(enabled)


def status():
    session = getattr(unreal,STATE,None)
    return session.status() if session else {"owners":0}
