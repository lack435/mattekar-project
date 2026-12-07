# Decal plugin-posted keyboard input

Clean-room scope: Win32 message behavior observed on the installed client with
real Decal, normal VTank commands, native host traces, and owned host/input code.
No server or plugin implementation was inspected.

## Observed boundary

On the generated +Futokeve in Arwic, native VTank selects Navigate and repeatedly
posts WM_KEYUP/WM_KEYDOWN for VK_LEFT (0x25) to the HWND supplied by the host.
The LPARAM words are 0xC14B0001 and 0x014B0001. The player's position and heading
remain unchanged while the host and native session continue ticking.

The same character on stock with real Decal accepts a bounded PostMessageW
control addressed to its Turbine Device Class window, without OS keyboard
injection or foreground changes:

- VK_LEFT down (0x0100, 0x25, 0x014B0001), then up after 500 ms (0x0101,
  0x25, 0xC14B0001), changes the quaternion from [0.9624,0,0,0.2715] to
  [0.6967,0,0,0.7174]. Position remains [46.805,2.654,42.005].
- VK_UP down/up with scan 0x48 over the same interval moves the character to
  [39.120,2.430,42.005]. The released key leaves turn speed zero.

Stock VTank accepted the saved route and start/stop commands in this hidden
take, but did not advance its active-rule trace. This is not a complete stock
navigation acceptance result. The direct window-message controls establish
that ordinary posted gameplay keys must reach the game's input routing.

## Native routing contract

The native host window is both a destination for plugin PostMessage calls and
for copies of player input sent by UE. These origins must remain distinct.
UE-forwarded keyboard messages are tagged at ingress and delivered to the same
Decal sinks, with their original message/arguments and text translation. They
never return to gameplay. The retail backend continues posting ordinary window
messages to its actual client window.

An unconsumed plugin-origin key down/up is delivered asynchronously to the
native game-thread input owner. Service sinks run before plugin sinks. An eaten
press does not start gameplay; a release for a previously accepted press still
releases that source, even if a sink eats the release. Character-select input
does not start in-world gameplay.

Plugin keys resolve against the saved retail/Original View keyboard projection
in both views, including movement, modifiers, and melee/missile attack keys.
The same routing includes held camera keys and the camera's one-shot view
actions; their existing camera integrator and dispatch remain the owners.
They do not pass through Slate, change physical keyboard state, or replace the
player's holds. Releasing a plugin key cannot release an independently held
physical key or combat-bar attack, and vice versa. Repeats do not duplicate
one-shot actions. A view switch retains valid plugin holds.

The host's existing local overlay endpoint also carries a bounded ordered key
stream, independent of overlay pixel updates. The overlay layout version and
section name change together; existing fields keep their meaning. The live
producer identity/generation owns the stream. Lost producer, character logoff,
endpoint change, teardown, or an overrun releases plugin holds. A short press
and release between game frames must both survive. This channel carries input
intent only; the normal native gameplay routes retain authority.

The game-thread input owner retains ordered movement-mask transitions until
publication, including releases. It publishes one transition per input frame,
then repeats the published state while the key remains held. A down/up pair in
one overlay read therefore cannot collapse to an idle mask, and opposed taps
remain separate. This pending list is bounded to the key-stream capacity;
overrun or producer/session teardown cancels the source and all pending edges.
