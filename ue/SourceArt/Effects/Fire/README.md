# Fire kit source (GH #3558)

Public inputs for the fire kit's saved assets under
`/Game/Mattekar/RuntimeContent/Effects/Fire/`; `ue/Tools/build_fire_kit.py` builds them
(the shaders themselves are `ue/Plugins/AcBridge/Shaders/Private/AcFire.ush`). How the
kit looks and moves: `docs/fire.md`.

| File | What |
|---|---|
| `fire-flipbook.png` | 8 x 8 atlas (2048 x 4096, 256 x 512 cells), 64 frames of an original 2D combustion simulation. Linear data: R temperature, G density/opacity, B glow, A 1. The fire stands at the bottom centre of each cell. |
| `fire-flipbook-motion.png` | Matching motion-vector atlas: RG = 0.5 + d / (2 x 0.25), d in cell UV per frame, +V down. |

One cell is 0.64 x 1.28 m (0.25 cm per texel); 64 frames play at 20 fps (3.2 s, seven
whole puffs) and loop seamlessly. The material plays a card L times smaller than the
simulated cell sqrt(L) times faster (Froude scaling).

Both atlases are original: a fixed-seed numpy simulation, no downloaded simulations,
textures or game pixels. The generator, its notes and previews live in the private
art-lab at `source/assets/fire-kit/flipbook/` (`make_fire_flipbook.py`); regenerate
there and copy the two atlases here. MIT, as the rest of our own content.
