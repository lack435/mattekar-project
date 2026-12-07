"""The public boundary of a promoted asset's saved dependency closure (#4215).

The closure validators walk every saved dependency of what they promote and refuse anything a
player build would not ship: local auditions, developer folders, the Development-only rendition
proof (docs/packaging.md) and the player-local rendition install (ADR 0028). Shared kits under any
public root are fine.
"""
PUBLIC_ROOTS = ('/Game/Mattekar/Rendition/', '/Game/Mattekar/RuntimeContent/')
PRIVATE_ROOTS = ('/Game/Mattekar/Rendition/BaseProof/', '/Game/Mattekar/Rendition/Local/')


def is_public_package(path):
    """Whether a saved package may sit in a promoted asset's dependency closure."""
    return path.startswith(PUBLIC_ROOTS) and not path.startswith(PRIVATE_ROOTS)
