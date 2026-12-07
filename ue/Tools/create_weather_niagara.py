"""Generate the four project-owned ADR 0015 P7 precipitation systems."""

import unreal


def main():
    result = unreal.AcWeatherNiagaraGeneratorLibrary.generate()
    if result != 0:
        raise RuntimeError(f"weather Niagara generator failed with code {result}")


main()
