# View choice during a running game

Owner-defined behavior for issue 6813:

- A fresh game launch starts in Remastered.
- Choosing Original View keeps that choice for the running game, including
  logout to the character list and entry into the same or another character.
- Choosing Remastered changes the session choice back.
- The choice is memory only. It is not a player option, account preference,
  layout field or configuration setting, and is never saved to disk.

The transition sweep observed native logout/relog returning to Remastered.
Explicitly returning to Original View restored its expected panels. The gap is
the session's chosen view, not lost window state. Private observations are on
the LAN NAS under `AC/Reports/6795/w680-transition-state-2026-12-04`.

Presentation teardown is separate from choosing a view. The old in-world
renderer and input ownership still end at logout. Once the next world is
available, restore the session's choice through the normal Original View entry
path and its readiness checks. A blocked entry waits without repeated refusal
messages; an entry that actually fails uses the existing fallback behavior.
The session choice also survives recreation of the world presentation owner
within the same game instance. A new game instance starts with Remastered.
