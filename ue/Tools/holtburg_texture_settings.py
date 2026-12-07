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
