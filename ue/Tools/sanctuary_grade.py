"""Read the built UE vertex stream before saving a Sanctuary FBX mesh."""

import statistics

import unreal as u


def mesh_grade(mesh, lod, mode):
    """Read colour in triangle corners, keeping the shader's material and key split."""
    request = u.GeometryScriptMeshReadLOD()
    request.lod_type = mode
    request.lod_index = lod
    dynamic, status = u.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        mesh, u.DynamicMesh(), u.GeometryScriptCopyMeshFromAssetOptions(), request)
    if status != u.GeometryScriptOutcomePins.SUCCESS:
        raise ValueError(f"{mesh.get_name()} LOD{lod} cannot read {mode}")
    values = {}
    for slot in range(len(mesh.get_editor_property("static_materials"))):
        mat = mesh.get_material(slot)
        name = mat.get_name() if mat else "missing"
        _, triangles = dynamic.get_triangles_by_material_id(slot)
        if not triangles.get_index_list_length():
            continue
        dressed = name == "M_SanctuaryHilltopMossy"
        green = [color.g for index in triangles.convert_index_list_to_array()
                 for color in dynamic.get_triangle_vertex_colors(index)[1:4]
                 if not dressed or color.a < 0.1]
        if not green:
            raise ValueError(f"{mesh.get_name()} LOD{lod} missing dressed stone")
        values[slot] = (name, statistics.median(green))
    return values


def check_render_grade(mesh):
    """Stop on lost colour during mesh build or dark dressed Hilltop stone."""
    for lod in range(mesh.get_num_lods()):
        src = mesh_grade(mesh, lod, u.GeometryScriptLODType.SOURCE_MODEL)
        gpu = mesh_grade(mesh, lod, u.GeometryScriptLODType.RENDER_DATA)
        if not gpu or not gpu.keys() <= src.keys():
            raise ValueError(f"{mesh.get_name()} LOD{lod} source/render slot mismatch {src} {gpu}")
        for slot in src.keys() - gpu.keys():
            if src[slot][0] != "M_SanctuaryMortar":
                raise ValueError(f"{mesh.get_name()} LOD{lod} lost section {slot}")
        for slot, (name, stored) in gpu.items():
            target = src[slot][1]
            if name == "M_SanctuaryHilltopMossy" and abs(stored - 0.42) > 0.042:
                raise ValueError(f"{mesh.get_name()} LOD{lod} dressed Grade {stored:.4f}, expected 0.42")
            if name == "M_SanctuaryArwicStone":
                # The intact pedestal has a higher fraction of pale corner
                # stones than the two piers with exposed packing.
                expected = 0.254 if mesh.get_name() == "SM_holt_pedestal" else 0.228
                if abs(stored - expected) > 0.018:
                    raise ValueError(f"{mesh.get_name()} LOD{lod} stone Grade {stored:.4f}, expected about {expected}")
            if name == "M_SanctuaryFragment" and not 0.39 <= stored <= 0.56:
                raise ValueError(f"{mesh.get_name()} LOD{lod} facing Grade {stored:.4f}, expected 0.44-0.50")
            if name == "M_SanctuaryBreak" and not 0.18 <= stored <= 0.35:
                raise ValueError(f"{mesh.get_name()} LOD{lod} core Grade {stored:.4f}, expected 0.225-0.30")
            if abs(stored - target) > 2 / 255:
                raise ValueError(f"{mesh.get_name()} LOD{lod} {name} Grade {stored:.4f}, expected {target:.4f}")
