"""Save the canyon artist kit as reusable Unreal assets."""
import unreal as u


class Packager:
    def __init__(self, root):
        self.root = root
        self.assets = u.AssetToolsHelpers.get_asset_tools()
        self.materials = {}
        self.textures = {}

    def save_copy(self, source, name):
        path = self.root + "/" + name
        if name.startswith(("Kit/", "Textures/")) and u.EditorAssetLibrary.does_asset_exist(path):
            return u.load_asset(path)
        folder, leaf = path.rsplit("/", 1)
        asset = self.assets.duplicate_asset(leaf, folder, source)
        if not asset or asset.get_path_name().split(".")[0] != path:
            raise RuntimeError("Could not create " + path)
        if not u.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
            raise RuntimeError("Could not save " + path)
        return asset

    def material(self, source, name):
        if source in self.materials:
            return self.materials[source]
        if not isinstance(source, u.MaterialInstanceDynamic) and source.get_path_name().startswith("/Game/"):
            return source
        editing = u.MaterialEditingLibrary
        if isinstance(source, u.MaterialInstanceDynamic):
            parent = self.material(source.get_editor_property("parent"), name + "_Base")
            path = self.root + "/" + name
            if name.startswith("Kit/") and u.EditorAssetLibrary.does_asset_exist(path):
                self.materials[source] = u.load_asset(path)
                return self.materials[source]
            folder, leaf = path.rsplit("/", 1)
            asset = self.assets.create_asset(leaf, folder, u.MaterialInstanceConstant,
                                             u.MaterialInstanceConstantFactoryNew())
            if not asset:
                raise RuntimeError("Could not create " + path)
            editing.set_material_instance_parent(asset, parent)
            for kind in ("scalar", "vector"):
                for entry in source.get_editor_property(kind + "_parameter_values"):
                    parameter = entry.get_editor_property("parameter_info").get_editor_property("name")
                    if str(parameter) != "FrameOffset":
                        setter = getattr(editing, "set_material_instance_" + kind + "_parameter_value")
                        setter(asset, parameter, entry.get_editor_property("parameter_value"))
            if not u.EditorAssetLibrary.save_loaded_asset(asset):
                raise RuntimeError("Could not save " + path)
        else:
            for node in editing.get_material_expressions(source):
                if isinstance(node, u.MaterialExpressionTextureBase):
                    texture = node.get_editor_property("texture")
                    if texture and texture.get_path_name().startswith("/Temp/"):
                        if texture not in self.textures:
                            self.textures[texture] = self.save_copy(texture, "Textures/T_" + texture.get_name())
                        node.set_editor_property("texture", self.textures[texture])
            if name.startswith("Kit/") or name.endswith("/M_Rock"):
                import authored_roof_weather
                import material_weather_intent
                material_weather_intent.exterior(source, authored_roof_weather.STONE)
            asset = self.save_copy(source, name)
        self.materials[source] = asset
        return asset

    def lods(self, levels, surface, stem):
        path = self.root + "/Kit/SM_" + stem
        if u.EditorAssetLibrary.does_asset_exist(path):
            return u.load_asset(path)
        material = self.material(surface, "Kit/M_" + stem)
        meshes = []
        for level in levels:
            dynamic = u.new_object(u.DynamicMesh)
            indices = list(level.triangles)
            faces = [u.IntVector(*indices[i:i+3]) for i in range(0,len(indices),3)]
            dynamic.append_buffers_to_mesh(u.GeometryScriptSimpleMeshBuffers(
                vertices=level.vertices,triangles=faces,vertex_colors=level.colors,uv0=level.u_vs))
            dynamic.compute_split_normals(u.GeometryScriptSplitNormalsOptions(),
                                          u.GeometryScriptCalculateNormalsOptions())
            meshes.append(dynamic)
        options = u.GeometryScriptCreateNewStaticMeshAssetOptions()
        options.enable_collision = False
        mesh,outcome = u.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh_lods(meshes,path,options)
        if not mesh or outcome != u.GeometryScriptOutcomePins.SUCCESS:
            raise RuntimeError("Could not build " + path)
        mesh.set_material(0,material)
        if len(levels) > 1:
            # This operation only touches the mesh. Commandlets have no live
            # StaticMeshEditorSubsystem, so use its stateless default object.
            subsystem = u.get_default_object(u.StaticMeshEditorSubsystem)
            if not subsystem.set_lod_screen_sizes(mesh, [level.screen_size for level in levels]):
                raise RuntimeError("Could not set kit LOD screen sizes " + stem)
        if not u.EditorAssetLibrary.save_loaded_asset(mesh) or mesh.get_num_lods() != len(levels):
            raise RuntimeError("Could not save kit LODs " + stem)
        return mesh

    def kit(self, kind, variant, part, mesh, material, end):
        return mesh, self.material(material, f"Kit/M_{kind}_{variant}_{part}"), end
