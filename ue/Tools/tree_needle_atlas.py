"""Shared tree needle/leaf atlases, re-imported only when their source PNG changes."""
import hashlib
import json
import struct

import unreal

# Each atlas file keeps its own texture asset; the broadleaf leaf atlas must not
# overwrite the conifer needle atlas the conifer materials already sample.
ATLAS_NAMES = {'fine-fir-needles.png': 'T_FineFirNeedles',
               'tiered-fir-needles.png': 'T_TieredFirNeedles',
               'tiered-fir-bark-basecolor.png': 'T_TieredFirBark',
               'tiered-fir-bark-normal.png': 'T_TieredFirBarkNormal',
               'tiered-fir-bark-micro.png': 'T_TieredFirBarkMicro',
               'T_TwinElm.png': 'T_TwinElm',
               'T_TwinElmGrain.png': 'T_TwinElmGrain',
               'T_PaperBirchGrain.png': 'T_PaperBirchGrain',
               'T_Marae.png': 'T_Marae',
               'T_PaperBirch.png': 'T_PaperBirch',
               'T_PaperBirchWood.png': 'T_PaperBirchWood',
               'T_TwinElmWood.png': 'T_TwinElmWood',
               'T_MaraeWood.png': 'T_MaraeWood',
               'T_Oak.png': 'T_Oak',
               'T_UmbrellaSpray.png': 'T_UmbrellaSpray',
               'T_UmbrellaRelief.png': 'T_UmbrellaRelief',
               'T_RedGiantNeedles.png': 'T_RedGiantNeedles',
               'T_RedGiantBark.png': 'T_RedGiantBark',
               'T_RedGiantRelief.png': 'T_RedGiantRelief',
               'leaf-atlas.png': 'T_BroadleafLeafAtlas',
               'columnar-leaf-atlas.png': 'T_ColumnarBroadleafLeafAtlas',
               'academy-leaf-atlas.png': 'T_AcademyUprightLeafAtlas'}
ALPHA_COVERAGE_THRESHOLDS = (0.0, 0.0, 0.0, 0.333)


def atlas_name(filename):
    return ATLAS_NAMES.get(filename, 'T_ConiferNeedleAtlas')


def imported_source_md5(import_json):
    """MD5 of the single source file a texture was last imported from, else None."""
    try:
        files = json.loads(import_json or '')
    except ValueError:
        return None
    if not isinstance(files, list) or len(files) != 1:
        return None
    return str(files[0].get('FileMD5', '')).lower() or None


def _thresholds_match(value):
    actual = (value.x, value.y, value.z, value.w)
    return all(abs(a - b) < 1e-5 for a, b in zip(actual, ALPHA_COVERAGE_THRESHOLDS))


def import_needle_atlas(tools, root, atlas_file):
    """Return the atlas texture under `root`, importing and saving only what changed.

    Every tree sharing the atlas imports through here, so an unchanged PNG must
    leave the committed texture package byte-identical.
    """
    library = unreal.EditorAssetLibrary
    name = atlas_name(atlas_file.name)
    path = root + '/' + name
    texture = None
    if library.does_asset_exist(path):
        recorded = imported_source_md5(library.find_asset_data(path).get_tag_value('AssetImportData'))
        if recorded == hashlib.md5(atlas_file.read_bytes()).hexdigest():
            texture = unreal.load_asset(path)
    if texture is None:
        task = unreal.AssetImportTask()
        task.filename = str(atlas_file)
        task.destination_path = root
        task.destination_name = name
        task.automated = True
        task.replace_existing = True
        task.save = True
        tools.import_asset_tasks([task])
        texture = unreal.load_asset(path)
    if not isinstance(texture, unreal.Texture2D):
        raise RuntimeError('Needle atlas import failed: ' + path)
    if atlas_file.suffix.lower() == '.png':
        # Imported textures may still report the 32px placeholder while compiling.
        with atlas_file.open('rb') as stream:
            width, height = struct.unpack_from('>II', stream.read(24), 16)
        limit = texture.get_editor_property('max_texture_size')
        if max(width, height) > 4096 and (not limit or limit > 4096):
            unreal.log_warning(f'{path}: {width}x{height} tree atlas exceeds 4096px. '
                               'Check the 32 MiB cooked package budget.')
    # Assigning a property marks the package dirty even when the value is unchanged.
    # Bark alpha stores roughness, not silhouette coverage.
    coverage = name not in ('T_RedGiantBark', 'T_PaperBirchWood', 'T_TwinElmGrain', 'T_PaperBirchGrain',
                            'T_TieredFirBark', 'T_TieredFirBarkNormal', 'T_TieredFirBarkMicro')
    if texture.get_editor_property('do_scale_mips_for_alpha_coverage') != coverage:
        texture.set_editor_property('do_scale_mips_for_alpha_coverage', coverage)
    if coverage and not _thresholds_match(texture.get_editor_property('alpha_coverage_thresholds')):
        texture.set_editor_property('alpha_coverage_thresholds',
                                    unreal.Vector4(*ALPHA_COVERAGE_THRESHOLDS))
    if not library.save_loaded_asset(texture, only_if_is_dirty=True):
        raise RuntimeError('Needle atlas save failed')
    return texture
