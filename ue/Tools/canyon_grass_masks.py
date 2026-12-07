"""Load a prepared canyon's slope masks for native meadow and short grass."""
import unreal


def grass_masks(directory, words):
    masks = {}
    for word in words:
        data = (directory / f'{word:04x}.grass').read_bytes()
        if len(data) != 128 * 128:
            raise ValueError(f'Invalid grass mask for landblock {word:04x}')
        if any(data):
            mask = unreal.AcRegionalGrassMask()
            mask.set_editor_property('exclusion', data)
            masks[word] = mask
    return masks
