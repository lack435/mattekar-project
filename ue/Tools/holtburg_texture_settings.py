"""Runtime texture builds for the cottage and recent tavern exterior maps."""
import unreal


def configure(texture, color, *, stream=False):
    """Keep source pixels/UV coverage and the custom shaders' raw RGB normals."""
    texture.set_editor_property('srgb', color)
    # BC7 retains RGB; normal-map compression would change the shader's decoding.
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    # Resample the full image, without padded borders changing its UV coverage.
    texture.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    # Custom HLSL UVs lack reliable streaming density: PIE requests 128px even
    # beside the cottage. Keep those maps resident until density is authored.
    # A map behind a normal texture sample can stream safely.
    texture.set_editor_property('never_stream', not stream)


def compress(texture):
    """BC7 for a colour plate whose size is no power of two; its accepted look has no mips.

    Unreal imports such a picture as an uncompressed editor icon without mips. Block compression
    needs sides that are multiples of four. A plate its importer already resizes keeps that size."""
    if texture.get_editor_property('power_of_two_mode') == unreal.TexturePowerOfTwoSetting.NONE:
        unreal.AcAssetCompilationLibrary.finish_pending_compilation()
        texture.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.RESIZE_TO_SPECIFIC_RESOLUTION)
        texture.set_editor_property('resize_during_build_x', (texture.blueprint_get_size_x() + 3) // 4 * 4)
        texture.set_editor_property('resize_during_build_y', (texture.blueprint_get_size_y() + 3) // 4 * 4)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
