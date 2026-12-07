"""Dependency-free identity contract for the ADR 0027 P3-B particle slice."""

# Bounded representative set: all three are additive textures reached by the
# retail human setup's animation hooks. Keep this module free of image-tooling
# dependencies so catalog/Base generation does not require numpy or Pillow.
PARTICLES = (
    (0x01000FC4, 0x06003AB4),
    (0x010010F2, 0x06004438),
    (0x01001101, 0x06004D92),
)
