# Remastered drag feedback

The four MIT-licensed, project-authored RGBA exports are promoted from the
`remastered-drop-marks` source in mattekar-art-lab. `provenance.json` records
their source routing, revision and SHA-256 digests. Editable geometry and the
export script live in that source repository; no retail pixels are inputs.

Import as Texture2D into `/Game/Mattekar/UI/DropMarks`, using the names from
`tools.interface_art.remastered_drop_marks.texture_path`: UI texture group,
EditorIcon compression, sRGB, trilinear filtering, clamp both axes, SimpleAverage
mipmaps, NeverStream. Mipmaps preserve smooth edge coverage when the 256 px art
is reduced to HUD slot sizes; bilinear filtering alone undersamples the edges.
The normal `/Game/Mattekar/UI` cook inclusion ships these textures.

`python -m tools.rendition.build_p2_base` publishes the four single-object
Interface Art providers and their Base authority rows. They replace item-icon
targets 060011F7 through 060011FA only at Remastered. Classic and Restored keep
their existing Local routes; the inventory resolver uses retail while loading
or if authored art cannot load. Kit high-contrast rings remain visible.
