# UI layout state (retail client)

Reading and writing the 2015 client's in-game window layout from the bridge: the gameplay windows, their saved options
in the player module, and the login's world name. The layout itself is described in
[re/wire/ui-layout-state.md](../wire/ui-layout-state.md).

All addresses are VAs of the 2015 acclient.exe (no ASLR; base 0x400000).

## Finding a gameplay window

| What | Where | Notes |
|---|---|---|
| UIElementManager instance | global `0x83E03C` | pointer |
| Its root element | manager `+0x9C` | the screen's root (1732 x 1080 in the live client) |
| `UIElement::GetChildRecursive` | `0x463C00` | `thiscall(this, elementId) -> UIElement*` |
| `UIRegion::GetScreenX0` / `Y0` / `GetWidth` / `GetHeight` | `0x69FE00` / `0x69FE30` / `0x69FE60` / `0x69FE70` | `thiscall(this) -> int` |
| `UIElement::MoveTo` | vtable `+0x2C` | `thiscall(this, x, y)` |
| `UIElement::ResizeTo` | vtable `+0x30` | `thiscall(this, width, height)` |

Each gameplay window overrides MoveTo and ResizeTo; the overrides store the new box in the player module's options
(property `0x1000008C`), as the windows' own drags do. Live (2026-11-30), from the root found above:

| Window | Element | MoveTo | ResizeTo | Box at 1732 x 1080 |
|---|---|---|---|---|
| Radar | `0x100006D2` | `0x4D8E00` (gmRadarUI) | `0x463D60` (UIElement) | 1612, 0, 120 x 140 |
| Toolbar | `0x10000603` | `0x4D0C00` | `0x4D0A90` | 1422, 980, 310 x 100 |
| Panels | `0x100005FF` | `0x4D1800` | `0x4D2D70` | 1422, 608, 310 x 372 |
| Main chat | `0x10000601` | `0x4D3940` | `0x4D3830` | 0, 980, 410 x 100 |

## The player module's window options

| What | Where | Notes |
|---|---|---|
| Player system | global `0x87119C` | pointer (`CPlayerSystem`) |
| Player module | player system `+0x34` | embedded `PlayerModule` |
| Layout-file flag | player system `+0x240` | byte; set when the automatic layout file opened at login |
| `PlayerModule::InqChatWindowOption` | `0x5D6690` | `thiscall(this, windowId, propertyName, BaseProperty* out) -> bool`, `ret 0xC` |
| `PlayerModule::SetChatWindowOption` | `0x5D66C0` | `thiscall(this, windowId, BaseProperty*) -> bool`, `ret 8` |
| `BaseProperty::SetPropertyName` | `0x42A2D0` | creates the typed value for the name |
| `BaseProperty::CheckCopyOnWrite` | `0x429B10` | |
| An integer value's getter / setter | value vtable `+0x78` / `+0x7C` | `thiscall(this, int* out) -> bool` / `thiscall(this, int)` |

| A byte value (visibility, `0x1000008A`) | vtable `0x796ED0` | the byte at value `+8` |

A `BaseProperty` is two ref-counted pointers (descriptor, value; each `m_cRef` at `+4`, released through vtable slot 0
with 1 when it reaches 0). Inq fills a zeroed one.

## Visibility and chat opacity

| What | Where | Notes |
|---|---|---|
| `UIElement::IsVisible` | `0x4603A0` | `thiscall(this) -> bool` |
| `UIElement::SetVisible` | vtable `+0x18` | `thiscall(this, bool)`, one stack argument; a floating chat's override (`0x4CF620`, first instruction `mov eax, [esp+4]`) also stores the module's `0x1000008A` at once |
| A chat window's `ChatInterface` | the window element `- 4` | window id at `+0x5FC` |
| Its resting and active opacities | `ChatInterface` `+0x600` / `+0x604` | float; current at `+0x608` |

The bridge (protocol v195) publishes, for each gameplay window, the module's visibility byte (Inq, the value's vtable
checked before the byte is read), the element's `IsVisible` and, for the five chat windows, the two opacities (the
window id at `+0x5FC` checked first). It shows or hides one of the eight windows that keep their visibility through the
window's `SetVisible`, called with ESP saved and restored by hand inside `__try`. Live: floating chat 1's
slot resolved to `0x4CF620`; the call showed and hid the window and stored the module byte at once.

## The world name

| What | Where | Notes |
|---|---|---|
| `Client::m_instance` | global `0x8379E4` | pointer |
| `Client::m_worldName` | client `+0xA8` | `PStringBase<unsigned short>`: a pointer to the UTF-16 characters, the ref-counted header before them |

## Verification

Live on 2026-11-30 against the 2015 client (in-world, 1732 x 1080), each call on the client's main thread
(a `Client::UseTime` entry listener, `0x411FA0`):

- The table's windows were found from the root by id, with the MoveTo and ResizeTo above.
- The radar's MoveTo to (600, 300) moved retail's radar there, and InqChatWindowOption then read `0x10000086` = 600 and
  `0x10000087` = 300 for window `0x0E`. No size was stored, since the radar had never been resized. The flag at
  `+0x240` read 0. The radar was then moved back.
- `m_worldName` read "ACEmulator", the world the automatic layout file is named for.
