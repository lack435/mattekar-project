# Decal opened-container identity

The source-only Adapter observer compared rendered stock with installed Decal
and native on generated characters in Arwic. `Core.Actions.OpenedContainer`
describes an external container, not the player's inventory side packs.

Stock reported zero at LoginComplete even though the server sent ViewContents
(`0x0196`) for the owned Sack. Using that Sack also left the getter at zero.
After opening the character's corpse, the getter reported the corpse identity.
Using the owned Sack while the corpse was open preserved the corpse identity.
Owned contents updates must still place their children in the world filter.

Two generated ground Sacks established external transitions. Opening the first
sent ViewContents for it and the getter returned its identity. Opening the second
sent CloseContainer (`0x0052`) for the first, followed by ViewContents for the
second; the getter returned the second identity. Teleporting out of range sent
CloseContainer for the second and the getter returned zero.

Determine ownership from the existing world-filter parent chain, including
placements received before the container's object description. The player and
its inventory descendants cannot replace the external opened-container identity.
An external ViewContents updates the identity; CloseContainer clears it. Login
and logout retain the existing hook reset behavior. No hook return predicts an
open or a close before its server message arrives.

These are installed-client traffic and Adapter observations only; no server
implementation material was used.
