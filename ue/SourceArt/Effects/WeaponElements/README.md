# Weapon fire atlas

`flame-flipbook.png` is an original RGBA 4x4 combustion atlas generated with
OpenAI image generation on 2026-10-18 from a text-only prompt. No screenshot,
retail texture or other reference image was supplied to the atlas generation.
It is Mattekar-authored art, distributed under the repository's MIT license.

Frames run left-to-right, then top-to-bottom. The material interpolates adjacent
frames with premultiplied color and alpha. The imported texture stretches to a
power-of-two square for BC7 compression and mipmaps, preserving the 4x4 layout.

The runtime dependency is `T_AcWeaponFireFlipbook` in
`/Game/Mattekar/RuntimeContent/Effects/WeaponElements/`. The editable material,
Niagara recipe, original source atlas and generation prompt are maintained in
the authored-art repository under `source/assets/weapon-fire/`. Runtime loading
and product builds do not require that repository.

# Frost crystal shards

`SM_AcWeaponFrostShard0..2` (a five-sided splinter, a six-sided pointed prism and a
flat flake, one unit long on +X with flat faces) are original procedural geometry.
The authored-art repository's `source/assets/weapon-frost/shards.py` generates them
from fixed numbers, so the generator is their source; it writes the intermediate
OBJ files under `ue/Intermediate/` and imports them. No retail or third-party mesh
was used.

# Acid drop meshes

`SM_AcWeaponAcidDrop` (a smooth teardrop) and `SM_AcWeaponAcidThread` (a thin open tube), one unit long on +X,
are original procedural geometry. The authored-art repository's `source/assets/weapon-acid/drops.py` generates
them from fixed numbers, so the generator is their source; it writes the intermediate OBJ files under
`ue/Intermediate/` and imports them. No retail or third-party mesh was used.
