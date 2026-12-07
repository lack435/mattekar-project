# VTank fellowship create

Decal's SDK can recruit, open, quit and disband a fellowship
([decal-fellowship-hooks.md](decal-fellowship-hooks.md)) but cannot create one, so VTank creates
it through two private Hooks lookup keys (the receiver lookup in
[native-decal-skill-receiver.md](native-decal-skill-receiver.md)):

| Key | Stock value | Use |
|---|---|---|
| `89eadf284c1d426b39561f6d318c583b` | `0x0048C3E0`, `AC1Legacy::PStringBase<char>::PStringBase(const char*)` | thiscall: builds the name in a one-word string the plugin owns |
| `aa442292878b3cd80c4e2c2779faaa71` | `0x006A7700`, `CM_Fellowship::Event_Create` | `(PStringBase<char>* name, int shareXp)`: sends CreateFellowship `0x00A2` |

The stock values come from the private stock lookup witness on the LAN share under
`AC/Reports/6983/`; the prototypes match [../offsets/fellowship.md](../offsets/fellowship.md).

## What VTank does

From the installed build's own declarations (no plugin code is reproduced here):

1. It resolves both keys and gives up, sending nothing, when either is zero, when the name is
   empty, or when its own name cleanup leaves it empty.
2. It calls the constructor (declared thiscall, the name marshalled as an ANSI string) on a
   one-word local.
3. It calls the create entry (declared stdcall) with the address of that word and 1 or 0 for
   sharing experience.
4. It releases the string itself: it decrements the word at buffer `+0x04` and then calls the
   buffer's vtable entry 0 (declared thiscall) with the buffer and 1, unconditionally.

So the buffer the constructor returns must carry a vtable whose first entry is a deleting
destructor taking one stack word, and a writable reference count at `+0x04`.

Before this change the sidecar answered both keys with zero, so VTank's fellowship creation
silently did nothing. The Mag-Tools route to the same server action, through the UI, is
tracked as #7045.

## Native route

The sidecar's constructor allocates a host-owned buffer in the retail layout (vtable `+0x00`,
reference count 1 at `+0x04`, byte count including the terminator at `+0x08`, the narrow text
at `+0x14`). Its vtable entry 0 frees only buffers the sidecar made. The create entry accepts
only such a buffer, converts the narrow name from the ANSI code page, and sends nothing when no
character is logged in or the name is empty.

Action channel v24 appends `FellowshipCreate` as action 45: First is 1 to share experience,
else 0; the name follows the request as UTF-16LE, 1 to 256 characters; every other word is zero.
The native session sends the ordinary CreateFellowship `0x00A2` with the name as given and the
plugin's share flag. Like the other raw fellowship requests, it does not run the social panel's
planner: it neither formats the name nor refuses a player already in a fellowship, and only the
server's fellowship events change the roster. Both the native session and the sidecar must be
rebuilt for v24.
