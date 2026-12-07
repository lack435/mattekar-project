# Item inscription actions

## Retail send and ownership boundary

Stock's item examination field commits changed text on focus loss. The writing
entry at `0x006AA810` sends queue 3 GameAction `0x00BF`: the `0xF7B1` action
envelope and sequence, then the item IID as u32, then a packed Windows-1252
string with the ordinary four-byte alignment. An empty string clears an
existing inscription. Unchanged text, including an empty unsigned item, sends
nothing. No dedicated success acknowledgement follows; a fresh appraisal is
the authority for both inscription and scribe.

The item must exist, be owned by the local player (including carried nested
containers and worn items), and have the public description's inscribable bit
`0x2`. An unsigned item or an item whose original scribe name matches the
player may be edited. ASCII letters fold for the name comparison; other bytes
compare exactly. Someone else's signature prevents changing or clearing it.
The server independently enforces its own rules. Mattekar keeps the normal
player rule even on generated administrator accounts.

The normal UI filters CRLF and lone CR to LF, drops other control characters
and characters Windows-1252 cannot represent, and limits the result to the
existing detail record's 511 UTF-8 bytes. Native preserves the retail code page,
including the existing ACE limitation for non-ASCII inscription bytes described
in [the inscription notes](../offsets/item-examine-panel.md#inscription-v161-4010).
The worker also validates submitted text and current item state before encoding;
invalid requests send no message.

## Native path

The existing inscription domain owns availability, single-flight progress,
filtering and re-appraisal. Its native route submits a session command bound
to the current player/session epoch and appraisal generation. The worker
rechecks the item instance, ownership, inscribable bit and original scribe
against its current world and retained successful appraisal before sending
`0x00BF`. A queued request is not a server success.

After successful transport submission, the domain uses its existing refresh
path to request a new appraisal. It displays the returned words and scribe,
never a locally fabricated signature. Replacement and clearing follow the same
route. Disconnect and identity changes invalidate pending requests.

Native item-detail projection supplies inscription string property 7 and scribe
name property 8, together with the inscribable and scribe-is-player flags.
Projection is bounded by the existing detail capacities. Truncated source text
or scribe information prevents destructive editing. Failed or stale appraisals
cannot authorize a write. The retained appraisal set is bounded to 256 items.
A stale refusal, including eviction from that set, requests a fresh appraisal
so the UI and worker regain current authority. It never retries the write
automatically; the player can review the returned text and explicitly retry.
