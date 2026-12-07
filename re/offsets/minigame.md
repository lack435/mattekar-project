# Chess board (gmMiniGameUI)

Issue #3225, protocol v147. Retail's only mini-game is chess, played at a game board in the world (the board
near Yaraq is `0x77C66000`, wcid 14341, landblock 0x7C66 local (108, 12)). Using the board sends the client's
BeginGame notice; retail's mini-game window, `gmMiniGameUI`, shows itself and joins the game, and the server's
answers keep its state and its board current. The board is a `GameBoardGrid` over `CChessLogic`, the client's
own chess rules: a click on a square runs them, moves the piece locally and sends the move; the server's answer
confirms it or puts the pieces back. The bridge publishes the window and drives it through its own calls
(`bridge/src/minigame_capture.cpp`). 2015 client, no ASLR; addresses are VAs (RVA = VA - 0x400000). "Live" means
read or called in a running client on 2026-10-18 against ACE; "disk" means disassembled from `acclient.exe` that
day; "static" means read from the client's code without running it.

## Finding the window (no detour)

The window exists for the whole in-world session and listens to the global event handler. The bridge finds it
each tick among the BeginGame (notice 0x4DD219) listeners:

- `gmGlobalEventHandler`: the global **0x00838374** (`GetGlobalEventHandler` 0x43C680 is
  `A1 74 83 83 00 C3`, `mov eax, [0x838374]; ret`; reached through the tail jump at 0x47A810; disk).
- Its vtable slot **0x10** is `FindListeners(notice)` -> collection `{?, head}`, nodes `{listener, next}`; the
  `CM_Game::SendNotice_*` fan-outs walk it the same way (static; live).
- The listener is the window's `gmNoticeHandler` subobject at **window + 0x5F8**, vtable **0x7AED58**; the
  window's own vtable is **0x7AF000** (disk; live). The HUD's mini-game indicator also listens, with its own
  vtable 0x7C1C10, and is skipped.

## gmMiniGameUI (0x620 bytes)

| Offset | Field |
|---|---|
| 0x5F8 | `gmNoticeHandler` subobject (the notice thunks enter with ECX here) |
| 0x5FC / 0x600 / 0x604 | Resign / Pass / Stalemate buttons (Pass is hidden in PostInit) |
| 0x608 | `m_iTeam`: 0 or 1; -1 until the server seats you |
| 0x60C | `m_idCurrentGame`: the board's object id; 0 = no game |
| 0x610 | `m_state`: 0 not playing, 1 joining, 2 waiting to start, 3 my turn, 4 move sent, 5 opponent's turn |
| 0x614 | `m_fStalemate`: you offered a stalemate |
| 0x618 | `GameBoardGrid* m_pGameBoard` |
| 0x61C | `m_uiResignDialogContext` |

All live. Visibility is `UIElement::IsVisible` 0x4603A0; `UIElement::SetVisible(bool)` 0x462390 is the window
vtable's slot 0x18, which BeginGame (show, then `TryToJoinGame`) and EndGame (hide) call (disk).

## GameBoardGrid (0x274 bytes)

| Offset | Field |
|---|---|
| 0x004 | `TChessPiece* m_Board[8][8]`, `[x][y]`: x the file (0 = a), y the rank; team 0 starts on y 0-1 (live) |
| 0x104 | `m_Pieces[2]` (SmartArrays) |
| 0x11C | `m_CurPlayer` (side to move; 0 first) |
| 0x120 | `m_bLastMoveWasCheck` |
| 0x134 | `gmMiniGameUI* m_gameUI` |
| 0x138 | the piece list box (64 cells) |
| 0x13C | twelve piece icon DIDs, team 0 then team 1, each pawn, rook, bishop, knight, queen, king (live: 0x06004CFD.. 0x06004D08) |
| 0x16C | `m_rgPreviousBoard[8][8]` (PrepareNewMove's copy; UndoMoves restores it) |
| 0x26C | `TCoord m_coordSelected` |

`TChessPiece`: `{vtable, m_didIcon +0x04, m_Type +0x08 (1 pawn .. 6 king), m_Player +0x0C, ...}` (live).

## Calls (disk; prologues live)

`GameBoardGrid::HandleMousePresses` 0x4AA9A0 maps a click to a square (flipping it for the player's side), then
runs exactly this, which the bridge repeats with the requested squares:

| Call | VA | Prologue | Notes |
|---|---|---|---|
| `GameBoardGrid::PrepareNewMove()` | 0x4A7EE0 | `8D 81 6C 01 00 00 B9 08` | thiscall on the board; copies the board for undo |
| `CChessLogic::Move(TCoord* from, TCoord* to)` | 0x4AA1C0 | `51 8B 44 24 08 53 55 56` | ret 8; > 0 moved (bits: 0x400 check, 0x800 mate, 0x1000 promotion); < 0 the reason |
| `GameBoardGrid::DoPromotion(x, y, result)` | 0x4AA090 | `83 EC 0C 8B 44 24 10 53` | ret 0xC; always a queen |
| `gmMiniGameUI::DoMove(fx, fy, tx, ty)` | 0x4A8090 | `8B 44 24 10 8B 54 24 08` | ret 0x10; `CM_Game::Event_Move`, state 4 |
| move result line | 0x4AA5C0 | `51 A1 1C F1 8E 00 53 56` | thiscall on the window, ret 4; retail's words in the chat |
| board redraw | 0x4A80C0 | `51 53 55 56 57 8B F9 33` | thiscall on the board |
| `CM_Game::Event_Stalemate(int)` | 0x6A9D10 | `83 EC 0C 53 56 57 E8 85` | cdecl; the window toggles 0x614 and sends the new value |
| `CM_Game::SendNotice_TryToQuitGame(bool)` | 0x6AA140 | `E8 CB 06 DD FF 8B 10 68` | cdecl; what the Resign dialog's Yes calls: `Event_Quit`, the window leaves the game and hides |
| `gmMiniGameUI::RecvNotice_GameOver(game, winner)` | 0x4AACD0 | `8B 44 24 04 55 8B E9 3B` | thiscall on +0x5F8, ret 8. Detoured: it clears the game, so the bridge keeps who won first |

Move reasons (the result line's table): -3 not your turn, -100 cannot move that direction, -101 that far,
-102 empty square, -103 not your piece, -104 off the board, -105 attack your own piece, -106 into check, -107
through pieces, -108 castle out of check, -109 castle through check, -110 castle after moving; any other
negative "That move is invalid".

## Server (ACE `ChessMatch`)

- Join answers with your color (or none). The game starts when both seats are taken; with the server double
  property `chess_ai_start_time` > 0 (`@modifydouble chess_ai_start_time 5`) ACE seats an AI after that many
  seconds. It is off by default.
- GameOver's winner: a team, -1 a stalemate both agreed, -2 a game ended before it started (retail then hides
  the window). After a win or loss retail keeps the window up with the final board.
- A side more than 40 units from the board (checked every 5 s) quits; mid-game that is a loss.

## Proved live (2026-10-18, +Re against ACE's AI, through the bridge request)

- Using the board: joined as team 0, the board reset, then (with the AI on) the game started on my turn.
- A refused move changed nothing and published retail's reason (-100 for a pawn three squares); the opponent's
  piece and an off-board square were refused before the rules ran. e2-e4 moved, state 4 until the server
  confirmed, then the AI answered (Nc6) and it was my turn.
- A stalemate offer and its withdrawal set and cleared 0x614. Hiding the window kept the game; using the board
  again showed it on the same game and board.
- Resign left the game and hid the window. Walking away mid-game lost it: GameOver published LOST and the
  window stayed up.
- A hot swap ejected the bridge through the parked GameOver detour removal.

Not proved live: checkmate, an agreed stalemate, a promotion, and a game between two players.
