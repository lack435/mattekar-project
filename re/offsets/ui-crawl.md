# Retail UI crawl observations

The background audit uses `re/tools/frida/ui_crawl_probe.js` through the normal
ac-bridge probe loader. All offsets below are for the installed 32-bit 2015
client. PDB-derived fields were checked live against the toolbar and small bar,
including `GetChildRecursive` identities, runtime state, geometry and image IDs.

| Owner | Offset | Meaning |
| --- | --- | --- |
| UIElementManager | `+0x14`, `+0x1C` | live element pointer array and count |
| UIElementManager | `+0x24C` | element holding the UI pointer capture |
| UIRegion | `+0x98` | Graphic pointer; Graphic `+4` is its image ID |
| UIRegion | `+0xA4` | flags: bit 0 over-top, bit 1 own visibility |
| UIRegion | `+0xA8` | runtime BlitMode, not the DAT image draw-mode enum |
| UIRegion | `+0xAC` | parent region |
| UIElement | `+0x2E4`, `+0x2E8` | runtime element ID and type |
| UIElement | `+0x400` | current state |
| UIElement | `+0x541` | current mouse visibility |

The manager singleton, root lookup and region geometry functions are documented
in [ui-layout-state.md](ui-layout-state.md). The probe bounds the registry and
ancestry and checks prologues before calling them on `Client::UseTime`'s thread.
`GetAttribute_Bool` (`0x460CC0`) fills its output with the property's default even
when its return is false; retail callers read that output, rather than treating
the false return as an unknown boolean.

`MouseHitTester::MouseOverCriteria_Recurse` is a cdecl call at `0x459490`, taking
the root, root-local X/Y and a `UIElement**` output. A callback test first checks
that this resolves to the requested control. `UIRegion::NotifyMouseDown/Up` use
virtual slots `+0x60` / `+0x64`, with X, Y and input action 7 for left click;
the hover callback is virtual `+0x54`, taking a boolean. The audit invokes these
control callbacks with normal ghosting, not the UICommands action dispatcher.
An explicit press point is allowed only with an exact observed control box and
activation. The probe also checks the point against the current clipped rectangle
and requires the same control from the hit test. This lets sliders be pressed on
their track when their thumb covers the center, without bypassing admission.

It deliberately omits `UIElementManager::CheckCursor`. That calls the retail
device's `SetCursorFromIcon` (`0x4395D0`), which uses Win32 `SetCursor` and changes
the class cursor. The callback audit is therefore narrower than a full manager
input replay; it is not evidence for the excluded manager cursor path.

Live checks on a generated fixture: the toolbar Options control opened Options,
its close control closed it, and a naturally ghosted idle Game Center remained
in state 13 through hover and press. The close control's pressed image differed
from its resting image after a client tick. A toolbar control covered by the
open panel was refused. Pointer, cursor shape, clip, capture and foreground
snapshots stayed unchanged. Stock GPU pixels and first-frame layout are not
established by these checks.

`re/tools/frida/ui_crawl_figure_probe.js` hides one element through its own
`UIElement::SetVisible` (virtual `+0x18`, [ui-layout-state.md](ui-layout-state.md))
from the frame hook, holds it hidden for a bounded time and shows it again from the
same thread. Hiding the examination window's paper doll viewport `0x10000148`
removes the figure from the next presented frame and leaves the attribute and misc
text over it drawn, so a frame captured meanwhile differs from one before only where
the figure drew. Live on a generated fixture: the player's figure measured
0.34-0.68 across and 0.06-0.96 down the 300 x 265 viewport, and the window showed
the figure again after the hold.
