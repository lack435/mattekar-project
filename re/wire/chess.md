# Chess

Using a game-board object takes a local branch of PlayerSystem::UsingItem
(`0x563DD4`), which publishes BeginGame (`0x6A9E60`) with that object's id.
The chess window opens and initiates the join. BeginGame and EndGame are
local notices. The generic Use action is not the chess join request.

## Client to server

The [GameAction envelope](physics-messages.md#0xf7b1-gameaction-envelope)
puts the following little-endian words at offset 12. All are four bytes
wide, with no extra padding.

| Action | Writer VA | Fields after the envelope |
|---|---|---|
| 0x0269 Join | `0x6A9950` | u32 board object id, i32 requested team (-1 for automatic in the chess window) |
| 0x026A Quit | `0x6A9C80` | none |
| 0x026B Move | `0x6A9A60` | i32 from file, i32 from rank, i32 to file, i32 to rank |
| 0x026D Pass | `0x6A9BF0` | none |
| 0x026E Stalemate | `0x6A9D10` | i32 offer state (1 offers, 0 retracts) |

Only Join identifies a board in the action payload. Move carries neither
the moving player nor a promotion choice. The Pass button is hidden in
PostInit (`0x4A94A0`); its handler sends the action for an active game
without performing a board move or entering the pending-move state.

## Server to client

The [GameEvent envelope](physics-messages.md#0xf7b0-gameevent-envelope)
puts these little-endian payloads at offset 16. The board id in the
payload is independent of the recipient in the envelope.

| Event | Dispatcher VA | Fields after the envelope |
|---|---|---|
| 0x0281 Join response | `0x6A9880` | u32 board id, i32 assigned team (-1 refused) |
| 0x0282 Start | `0x6A9920` | u32 board id, i32 starting team |
| 0x0283 Move response | `0x6A98B0` | u32 board id, i32 result (>0 accepted, <=0 refused) |
| 0x0284 Opponent turn | `0x6A9DE0` | u32 board id, i32 result, GameMoveData |
| 0x0285 Opponent stalemate state | `0x6A98E0` | u32 board id, i32 team, i32 offer state (nonzero offered) |
| 0x028C Game over | `0x6A9850` | u32 board id, i32 winner (team, -1 stalemate, -2 ended before play) |

GameMoveData (`0x6B85A0`, `0x6B8680`) starts with a u32 type and u32
player id. Type 4 (grid) adds i32 from file and from rank. Type 5
(from/to) adds the full four coordinates in outbound Move order. Type 6
(selected piece) adds only i32 from file. All
other types have only the two common words. Named types include invalid
(0), pass (1), resign (2) and stalemate (3). Coordinates have no extra
alignment. Retail's opponent callback discards the outer result and the
player id and supplies the coordinates to the board. The core retains
all wire fields and uses coordinates for type 5 only. This avoids
reading unset coordinates on the other forms. Core decoders clear
their output on wrong type or truncation and ignore trailing bytes.

## Board and results

The grid reset (`0x4A9630`) establishes an 8 by 8 board indexed
`[file][rank]`. Zero-based (0,0) is a1. Team 0 starts on ranks 0-1
and goes toward increasing ranks, team 1 on ranks 6-7 goes in the other
direction. Back ranks are rook, knight, bishop, queen, king, bishop,
knight, rook from file 0. The reset sets side to move to 0 and clears
the last-check and en passant state. Piece ids are pawn 1, rook 2,
knight 3, bishop 4, queen 5, king 6. Each piece tracks whether it has
moved. Retail stores the king first in each team's list and uses that
entry for board sanity and threat queries. Captured pieces are moved
off-board. Screen rotation is outside the board model.

Move (`0x4AA1C0`) checks both coordinates, then the presence of both
king entries, then the source occupancy and side to move. A same-square
move reaches the friendly-occupancy test, although clicking the same
square in the window deselects it before calling Move. Normal validation
(`0x4A8C20`, `0x4A9B60`) checks destination occupancy before direction,
then intermediate squares, then self-check with the move and capture
temporarily applied. Sliding movement and the knight's jump use their
usual geometry. An unmoved pawn can advance two squares from any rank
where both squares exist and are clear. Its occupied destination must
be one diagonal square forward. An attack on a king is tested by piece
geometry and obstruction, without checking whether the attacking piece
is pinned. Castling and en passant are excluded from threat queries.

A king moving two files along its rank takes the castling path
(`0x4A99F0`). The path checks the stored last-check flag and the king's
moved flag, then scans toward the destination for the first occupied
square. That piece must be an unmoved friendly rook. This uses neither
fixed corner squares nor a home rank test. The king tests the adjacent
square, then its destination, for self-check before the rook is moved
to the adjacent square. No rook gives -102. An intervening wrong piece
gives -107. An occupied king destination that is the rook itself can
also be selected by the scan in an artificial board. Retail's final
capture step removes that original destination piece after the castle.

A committed two-rank pawn advance records its destination as the
en passant victim and its intermediate square as the attack site.
Any subsequent committed move clears the old opportunity. Retail uses
off-board coordinates to mark a missing attack site. The core uses
one invalid coordinate consistently. A pawn diagonal to that site
takes the enemy pawn for success 3. Retail
temporarily moves the victim to the attack site before the self-check
test, so the test sees both original squares vacated. The self-check
probe (`0x4A9430`) restores both pieces before returning. The core
tests the equivalent position on a copy and leaves the board unchanged
on refusal.

Move flips the board turn on success. It marks a pawn that reaches
either edge rank for promotion. The window replaces it immediately
with a queen (`0x4AA090`) for both sides. The board's raw move result
has the pre-promotion check or mate bit. The window recomputes check
with the new queen and ORs the two results, so both bits can coexist.
The board's stored last-check flag reflects the queen's final position.

Retail check and mate (`0x4A93B0`, `0x4A9BA0`, `0x4A9FB0`) return
no check, check, or mate. The mate test first tries king steps, then
tries responses which capture the first attacker or block its ray.
A knight's ray is one step long, so only its own square is tried.
The local rules do not declare automatic draws, including no-check
positions without legal moves. The server ends the game.

| Result | Meaning |
|---|---|
| 1 / 2 / 3 | Empty destination / capture / en passant (low 10 bits) |
| 0x400 / 0x800 / 0x1000 | Check / mate / promotion flags |
| -100 / -101 | Invalid direction / too far (message code; bad geometry in Move returns -100) |
| -102 / -103 / -104 / -105 | Empty source or no castle rook / wrong side / off-board / own piece at destination |
| -106 / -107 | Into check (including castle destination) / obstructed path |
| -108 / -109 / -110 | Castle after a check / through check / after king or rook moved |
| -111 | Board lacks either king entry |
| -3 | Not your turn (message code; the window gates entry to Move) |

## Session

- Idle -> joining on a local board use (`0x4AAC10`, `0x4AA4A0`).
  Using the current board only shows the existing window. Using a
  different board while playing sends no join.
- The board starts empty. In joining, a matching Join response
  (`0x4AA3E0`) with team -1 clears the active game. A seat sets up
  the pieces and waits for Start.
  In that state a matching Start (`0x4AA450`) chooses the interface
  turn by comparison with the local team; the reset board's own side
  stays 0.
- In local turn, a legal move updates the display and sends Move,
  entering pending (`0x4A8090`). A matching positive Move response
  finalizes it and enters opponent turn. Zero or a negative result
  puts the interface back in local turn and restores the board
  (`0x4AAC40`). Retail's undo copies square pointers back
  (`0x4A8410`) without rewinding piece coordinates, move flags, side,
  or en passant state. The core restores the entire pre-move position
  on refusal so a corrected move can be tried and a refused capture,
  castle or promotion cannot corrupt state.
- In opponent turn, a matching Opponent turn (`0x4AACA0`) applies the
  remote move with the same rules. Retail gives the interface back to
  the local player even if the board move fails, leaving the two turns
  out of sync. The core advances both turns after a legal from/to move
  or an explicit pass. A pass leaves the pieces in place and clears
  en passant and the last-check flag. Illegal or unsupported opponent
  notices leave the last consistent board and turn intact. An early
  opponent turn while a response is pending is ignored.
- Stalemate toggles the local offer while a game id is active
  (`0x4AADB0`). The opponent's offer notice updates any active matching
  game; the window uses the offer word and does not consult its team.
- Quit clears the active game and hides the board (`0x4AB050`). A
  matching Game over (`0x4AACD0`) clears game and team, pending moves
  and offers, leaving the displayed board with its result. Winner -2
  hides the window. EndGame hides the window independently of the
  board state. The core retains the final board and raw winner for
  the consumer, along with the outcome relative to the local team.
  It stages local changes only after the caller can
  enqueue an action and keeps an independent position per game.
