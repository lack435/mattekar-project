# UI mini-game (the Game Center page)

How the 2015 client shows its chess game: a page of the panels window ([ui-panels.md](ui-panels.md), "The panels
window") titled "Game Center", with one tiled board, a cell per square, a selection frame and three buttons. It has no
status text, turn indicator, player names, move list, last-move mark, legal-move hints or tooltips: every message goes
to the chat window or the centre-screen line. Moves are click-click; there is no drag. The game itself (seats, moves,
the server's answers) is [chess.md](chess.md) and `re/offsets/minigame.md`. VAs are from the disassembly.

## The page

The Game Center is panel 9 of the panels window (`MiniGamePanel_Field` `0x10000188`, 300 x 362), layout `0x2100001E`
(`classic_minigame`), root `0x1000016A` (`RootMiniGame_Field`, element type `0x1000001E`, gmMiniGameUI). Its
visibility toggle is input action `0x1000000A`, which both its close button and the HUD's mini-game indicator
([ui-indicators.md](ui-indicators.md)) send. It has no tag in the gameplay layout of its own.

| Element | Name | Box | Notes |
|---|---|---|---|
| `0x1000016B` | MiniGame_ClosePanelButton | 276, 0, 24 x 25 | click action `0x1000000A` |
| `0x1000016C` | MiniGame_TitleBackground | 0, 0, 276 x 25 | holds the title text `0x1000016D`, "Game Center" |
| `0x1000016E` | MiniGame_Background | 0, 25, 300 x 337 | image `0x06001398` tiled |
| `0x1000016F` | MiniGame_BoardBase | 10, 10, 280 x 280 in the background | the wooden frame, four edges `0x10000170` to `0x10000173` (no coordinates) |
| `0x10000174` | MiniGame_PieceListBox | 12, 12, 256 x 256 in BoardBase | a list box, eight columns; image `0x06001FD5` tiled |
| `0x10000175` | MiniGame_Resign | 5, 300, 94 x 22 in the background | "Resign" |
| `0x10000176` | MiniGame_Pass | 103, 300, 94 x 22 | "Pass"; hidden |
| `0x10000177` | MiniGame_Stalemate | 201, 300, 94 x 22 | "Stalemate" |
| `0x10000178` | MiniGame_Piece | 32 x 32 | the cell template (a sibling of the root), no image of its own |
| `0x10000179` | MiniGame_Piece_Selected | 0, 0, 32 x 32 in a cell | image `0x06004D09`, a thin gold frame |

The board image is a 64 x 64 tile of four squares, light at the top left, so the top-left square shows light from
either side (a8 for white, h1 for black). The three buttons share one template (`0x1000017A`: states 1 normal, 3
pressed, `0x0D` ghosted). Nothing ever ghosts a button, and Stalemate has no "offered" look.

The pieces are twelve 32 x 32 icons the board loads once, index team * 6 + kind - 1 (team 0 is white, the light art;
kinds pawn 1, rook 2, knight 3, bishop 4, queen 5, king 6):

| Kind | White | Black |
|---|---|---|
| pawn | `0x06004CFD` | `0x06004D03` |
| rook | `0x06004D00` | `0x06004D06` |
| knight | `0x06004CFF` | `0x06004D05` |
| bishop | `0x06004CFE` | `0x06004D04` |
| queen | `0x06004D01` | `0x06004D07` |
| king | `0x06004D02` | `0x06004D08` |

## gmMiniGameUI

**PostInit** (`0x4A94A0`) sets Resign and Stalemate to state 1, hides Pass, listens to the game's notices and creates
the board (`0x4A8F50`): 64 cells from the template in the list box, and the twelve icons. The board starts empty; pieces
appear once the player has a seat.

**Opening.** Using a game board (a chess board is weenie type 60) raises the BeginGame notice locally; no server message
opens the page. BeginGame (`0x4AAC10`) shows the root, which shows page 9 of the panels window, and tries to join:
playing this board already or another one says so on the centre line; otherwise the client sends the join and says
"Attempting to join game, please wait..." in chat.

**Closing.** The close button and the indicator only toggle the page; the game goes on. The page hides on EndGame: a
resign, or a game the server ended before play. A game that ends in play leaves the page up with its final position.

**The redraw** (`0x4A80C0`). For the square at file x and rank y (both 0 to 7) the list cell is:

- team 0 (white): (7 - y) * 8 + x, rank 8 on top and file a on the left;
- any other team (1, and -1 before a seat): y * 8 + (7 - x), the board turned 180 degrees.

A cell with a piece shows the piece's icon (drawn with draw mode 3) and is shown; an empty cell is hidden. The frame
child shows only on the selected square's cell. That is the whole drawing.

**Moving** (`GameBoardGrid::HandleMousePresses`, `0x4AA9A0`). A left press on the list maps the cell back to its square
by the same flip and acts only on the player's turn (state 3):

1. With nothing selected a press on one of the player's pieces selects it; any other press is ignored.
2. A press on the selected square lets it go.
3. A press on any other square, another of the player's pieces too, tries the move: retail never moves the selection
   there. The client's own rules check it (`CChessLogic::Move`); a pawn reaching the last rank always becomes a queen.
   A legal move is sent (state 4) and the selection moves to the destination, so the frame follows the piece until
   the server answers. A refused move lets go. Either way the result goes to chat.

The server's answer: a confirmed move clears the selection and waits for the opponent; a refused one puts the pieces
back but leaves the selection set on the now empty square, so the next press elsewhere tries to move an empty square
(reason -102) and lets go. That is a retail quirk.

**Buttons.** Resign asks one Yes/No question at a time: "If a game is in progress, resigning will be recorded as your
loss. Are you sure you want to resign?"; Yes leaves the game (the page hides). Stalemate in a game offers a stalemate,
or withdraws the offer when one is out, with no line and no change of look; with no game it says "You are not
currently playing a game." on the centre line.

**Messages.** The join, the start, each move's result in retail's words (reason, ", try again.  ", "It is your turn to
move."), the opponent's move and check, stalemate offers and the game's end all go to chat as chat type 0
(`SetInfoText`, `0x4AA040`, through `ClientSystem::AddTextToScroll`); "already playing" and "not currently playing" go
to the centre line (type `0x1A`). Each chat line ends in a newline; Mattekar's chat gets it trimmed. All of them are the client's
own; the server's text in a game (ACE's "If another player doesn't join within 5 seconds, ..." when its AI is on)
arrives separately.

| When | Line |
|---|---|
| Using a board: the one being played | centre: "You are already playing this game." |
| Using a board while playing another | centre: "You are already playing another game." |
| Using a board, no game: the join is sent | "Attempting to join game, please wait..." |
| Join answer while joining: no seat (-1) | "You could not join that game." |
| Join answer while joining: a seat | "You have joined the game, waiting for all players to be ready." |
| Start while seated: the player's side starts | "The game has begun, it is your turn to move." |
| Start while seated: the opponent starts | "The game has begun, waiting for your opponent to move." |
| Own move the rules accept (sent) | "Move in progress." / "Move in progress.  Your opponent is in Check." / mate: "You have checkmated your opponent!" |
| Own move refused by the rules or the server, -3 | "Its not your turn, please wait for your opponents move." |
| Own move refused by the rules or the server, any other code | reason + ", try again.  It is your turn to move." (reasons in `re/offsets/minigame.md`; else "That move is invalid") |
| The server confirms the move | "Waiting for your opponent to move." |
| The opponent's move, legal by the client's rules | "It is your turn to move." / "You are in check!  It is your turn to move." / mate: "You have been checkmated!" |
| The opponent offers / withdraws a stalemate | "Your opponent has declared a stalemate.  To agree, press your stalemate button." / "Your opponent has retracted their offer of stalemate." |
| Game over: the player's side / the other / -1 | "You are victorious!  " / "You have been defeated!  " / "The game has ended in a stalemate.  ", then "To join a game, select and use the game board." |
| Game over, -2 (ended before play); a resign | "To join a game, select and use the game board." |

The player's own stalemate offer, and a press off the player's turn, say nothing.

## How Original View hosts it

`UAcRetailMiniGameDomain` builds the page from the player's DATs and shows it as the panels window's page
(`UAcRetailUiDomain::HostPanelPage`) while the game's window shows (`UAcMiniGameDomain::IsWindowShown`): from using a
board until the page's close button, a resign or a game ended before play hides it. The game's state and every request
stay with `UAcMiniGameDomain`, on both backends; the Chess window stands down while retail's UI is hosted. Outside
Original View nothing changes.

- **As PostInit leaves it:** Pass hidden, Resign and Stalemate in state 1, the title from the layout.
- **The board:** the 64 cells are the list's rows (`IAcOriginalViewRetailWindow::SetLayoutList`, each the cell template)
  in the order of the redraw's flip. Each cell shows its square's icon from the session's published art
  (`UAcMiniGameDomain::GetPieceIconId`, the twelve DIDs at team * 6 + kind - 1); an empty cell gets no image, rather than
  being hidden, so every cell keeps its place for the pointer. The page faces the player's last seat
  (`GetViewTeam`), so a finished game's board keeps its side up, as retail's undrawn board does.
- **The frame** shows on the selected square's cell when a piece stands there, as a hidden empty cell hides its frame.
- **Moves:** a left press on a cell (`UAcRetailWindowSurface::OnSlotPressed`) follows the rules above, only while
  `UAcMiniGameDomain::CanMove` (the player's turn and no request of theirs on its way), and sends the move through
  `UAcMiniGameDomain::Move`. The frame moves to the destination once the client has moved the piece (state 4); a move
  refused before it was sent lets go; a move the server refused leaves the selection set, and the next press elsewhere
  says retail's -102 reason on the centre line and lets go.
- **Buttons:** Resign asks retail's question in the retail confirmation dialog over the windows
  (`UAcRetailDialogSurface`), and Yes calls `UAcMiniGameDomain::Resign`. Stalemate offers or withdraws
  (`SetStalemateOffer`), or with no game says "You are not currently playing a game." centre-screen. The close button,
  another page taking the panels window, and the mini-game indicator's click while the page shows call
  `UAcMiniGameDomain::Close`, which hides retail's window; the game goes on, and using the board shows it again.
- **Messages:** on the bridge backend the hidden client says retail's own lines itself (the bridge plays a move through
  the client's own calls, result line included), and they reach Mattekar's chat through the client's text sink. On the
  native backend the native chess session (`AcNativeChess.cpp`) says the same lines (the table above) under the same
  conditions, as native gameplay text: chat type 0 for the chat lines, the centre line (type `0x1A`) for "already
  playing". Either way a move its rules refused is not said again. ac_ui reports the Chess window open while the page
  shows.

**Not hosted** (#5403):
- The mini-game indicator's click while the page is hidden: retail shows the page again; nothing here shows retail's
  window again but using the board (the mini-game request has no "show").
- Resign with no game: retail still sends its quit; `UAcMiniGameDomain::Resign` sends nothing then.
- The buttons' pressed state is the core's; Pass never shows.
