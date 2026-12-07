"""The night glow gain (#2970) for fixed-emission flame materials (#2998).

UAcLightingController publishes UAcLightingController::GetGlowGain() -- 1 by day, blended
toward ac.GlowGainNight at night -- to MPC_AcLighting.GlowGain once per frame. A flame
material multiplies its emission by that scalar, so every instance follows the gain with no
per-component writes. The collection's default is 1, so a material outside a live world (an
editor preview, a missing writer) keeps its authored emission.
"""
import unreal

LIGHTING_MPC = '/Game/Mattekar/RuntimeContent/MPC_AcLighting'
GLOW_GAIN = 'GlowGain'


def lighting_collection():
    """Load MPC_AcLighting, creating it or appending GlowGain only when missing.

    Materials bind a collection parameter by its hidden GUID, minted per construction, so an
    existing parameter is never recreated (see build_weather_mpc in import_assets_authored.py).
    The collection is resolved by loading it: EditorAssetLibrary's existence checks and saves
    report failure while PIE runs (#3354), so a transient look-dev material built in PIE would
    otherwise try to recreate the live collection. Authoring it needs PIE stopped.
    """
    mpc = unreal.load_asset(LIGHTING_MPC)
    in_pie = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() is not None
    if mpc is None:
        if in_pie:
            raise RuntimeError('Stop PIE to create ' + LIGHTING_MPC)
        folder, name = LIGHTING_MPC.rsplit('/', 1)
        mpc = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, folder, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
        if mpc is None:
            raise RuntimeError('Cannot create ' + LIGHTING_MPC)
    scalars = list(mpc.get_editor_property('scalar_parameters') or [])
    if GLOW_GAIN not in {str(p.get_editor_property('parameter_name')) for p in scalars}:
        if in_pie:
            raise RuntimeError('Stop PIE to add ' + GLOW_GAIN + ' to ' + LIGHTING_MPC)
        parameter = unreal.CollectionScalarParameter()
        parameter.set_editor_property('parameter_name', GLOW_GAIN)
        parameter.set_editor_property('default_value', 1.0)
        mpc.set_editor_property('scalar_parameters', scalars + [parameter])
        if not unreal.EditorAssetLibrary.save_loaded_asset(mpc):
            raise RuntimeError('Cannot save ' + LIGHTING_MPC)
    return mpc


def connect_emission(mat, source, output=''):
    """Wire source (an expression's output pin) times GlowGain into the emissive color."""
    edit = unreal.MaterialEditingLibrary
    gain = edit.create_material_expression(mat, unreal.MaterialExpressionCollectionParameter)
    gain.set_editor_property('collection', lighting_collection())
    gain.set_editor_property('parameter_name', GLOW_GAIN)
    scaled = edit.create_material_expression(mat, unreal.MaterialExpressionMultiply)
    edit.connect_material_expressions(source, output, scaled, 'A')
    edit.connect_material_expressions(gain, '', scaled, 'B')
    edit.connect_material_property(scaled, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return scaled
