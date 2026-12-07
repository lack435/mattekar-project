"""Generate the four project-owned ADR 0029 P3C contact-burst systems."""

import unreal


def main():
    result = unreal.AcWeatherNiagaraGeneratorLibrary.generate_environmental_contacts()
    if result != 0:
        raise RuntimeError(
            f"environment contact Niagara generator failed with code {result}")


main()
