#pragma once

#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"

/**
 * Retail's Game Center page (gmMiniGameUI, the panels window's page 9; re/wire/ui-minigame.md): layout 0x2100001E
 * (classic_minigame), its chess board and its three buttons.
 */
namespace AcMiniGameRetail
{
	inline constexpr uint32 LayoutId = 0x2100001Eu;
	inline constexpr uint32 RootKey = 0x1000016Au;
	inline constexpr uint32 CloseButton = 0x1000016Bu;
	/** The 8 x 8 list box over the tiled board image: one cell per square, eight to a row. */
	inline constexpr uint32 PieceList = 0x10000174u;
	inline constexpr uint32 ResignButton = 0x10000175u;
	/** Hidden by PostInit: chess has no pass. */
	inline constexpr uint32 PassButton = 0x10000176u;
	inline constexpr uint32 StalemateButton = 0x10000177u;
	/** A cell (MiniGame_Piece, 32 x 32, no image of its own) and its gold selection frame child. */
	inline constexpr uint32 PieceTemplate = 0x10000178u;
	inline constexpr uint32 SelectedFrame = 0x10000179u;
	/** The buttons' normal state, which PostInit sets on Resign and Stalemate. */
	inline constexpr uint32 ButtonNormalState = 1u;
	inline constexpr int32 BoardSize = 8;
	inline constexpr int32 Cells = BoardSize * BoardSize;

	/**
	 * The list cell that shows the square x * 8 + y, as the redraw places it: team 0 (white) sees rank 8 on top and file
	 * a on the left; any other team (1, or -1 before a seat) sees the board turned 180 degrees. INDEX_NONE off the board.
	 */
	inline int32 CellForSquare(int32 Square, int32 Team)
	{
		if (Square < 0 || Square >= Cells)
		{
			return INDEX_NONE;
		}
		const int32 File = Square / BoardSize;
		const int32 Rank = Square % BoardSize;
		return Team == 0 ? (BoardSize - 1 - Rank) * BoardSize + File : Rank * BoardSize + (BoardSize - 1 - File);
	}

	/** The square (x * 8 + y) a list cell shows for Team: CellForSquare the other way. INDEX_NONE off the list. */
	inline int32 SquareForCell(int32 Cell, int32 Team)
	{
		if (Cell < 0 || Cell >= Cells)
		{
			return INDEX_NONE;
		}
		const int32 Row = Cell / BoardSize;
		const int32 Column = Cell % BoardSize;
		const int32 File = Team == 0 ? Column : BoardSize - 1 - Column;
		const int32 Rank = Team == 0 ? BoardSize - 1 - Row : Row;
		return File * BoardSize + Rank;
	}
}
