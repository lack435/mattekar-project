# HUD menu-bar glyphs

The MIT-licensed, project-authored white-on-transparent glyphs of the HUD menu bar
(#2247; Edit HUD #2304): Inventory, Character, Magic, Social, Journal, Map, Edit HUD (a window
pane with a four-way move arrow) and System (the Mask M monogram), and the combat stance
button's four states (#7432): StancePeace (a dove), StanceMelee (crossed swords), StanceMissile
(a bow) and StanceMagic (an open hand under a spark); and Examine (a magnifier), the target
frame's Examine button (#7487), drawn at 24 layout units; and Chevron (a bold caret pointing down),
the target frame's Details tab (#7751), turned up while the Details show;
and Trade, Tell, AddFriend, Swear and Recruit, the gamepad's wheel over another player (#10119).
They are promoted from the `menu-bar-icons` source in mattekar-art-lab; `provenance.json`
records their source routing, revision and SHA-256 digests, and
`python -m tools.interface_art.menu_bar_icons` checks the bytes against it. Editable
geometry and the export script live in that source repository; no retail pixels are inputs.

Only the 64 px exports are promoted. The menu bar draws each glyph at 24 layout units
(UAcMenuBarWidget::GlyphSize), so a mipmapped 64 px texture covers UI Scale 0.75 to 1.5.

Import as Texture2D into `/Game/Mattekar/UI/MenuBarIcons`, named
`tools.interface_art.menu_bar_icons.texture_path` gives (`T_MenuBar_<Name>`): UI texture
group, EditorIcon compression, sRGB, trilinear filtering, clamp both axes, SimpleAverage
mipmaps, NeverStream (the drag marks' settings, ue/SourceArt/Mattekar/UI/DropMarks). The
kit button tints each glyph by its foreground, so the white pixels take the theme's colour.
In editor Python, `menu_bar_icons.import_textures()` imports them with those settings, and
`menu_bar_icons.scrub_textures()` strips the dev box's paths from their
import data (docs/asset-pipeline.md). The normal `/Game/Mattekar/UI` cook inclusion ships
these textures.
