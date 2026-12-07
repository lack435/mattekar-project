"""Generate the ADR 0025 P3 Mattekar audio bus graph + DID->USoundWave registry.

Run in a LIVE editor: `py <repo>/ue/Tools/create_audio_buses.py`. Authors the USoundClass /
USoundSubmix hierarchy and the UAcSoundRegistry under /Game/Mattekar/Audio (committed + cooked).
Import the DAT sounds first (import_sounds.py) so the registry can be populated from
sound_assets.json; otherwise the registry is written empty and re-run after import.
"""

import unreal


def main():
    result = unreal.AcAudioBusGeneratorLibrary.generate()
    if result != 0:
        raise RuntimeError(f"audio bus generator failed with code {result}")


main()
