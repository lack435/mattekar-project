#pragma once

// Map coordinates as the retail client shows them, shared by the Journal (a contract's contacts)
// and the character sheet (a property's location).

#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"
#include "ac_journal_policy.h"

namespace AcUiCellLocation
{
	/**
	 * "12.3N, 45.6E" for an outdoor cell (retail LandDefs::gid_to_lcoord and the Contracts
	 * display), "Indoors" for an interior one, and empty for none.
	 */
	inline FString Format(uint32 CellId)
	{
		if (CellId == 0u)
		{
			return FString();
		}
		double EastWest = 0.0;
		double NorthSouth = 0.0;
		if (!AcJournal_CellCoordinates(CellId, &EastWest, &NorthSouth))
		{
			return TEXT("Indoors");
		}
		const TCHAR* NorthSouthSuffix = NorthSouth < 0.0 ? TEXT("S") : NorthSouth > 0.0 ? TEXT("N") : TEXT("");
		const TCHAR* EastWestSuffix = EastWest < 0.0 ? TEXT("W") : EastWest > 0.0 ? TEXT("E") : TEXT("");
		return FString::Printf(TEXT("%.1f%s, %.1f%s"), FMath::Abs(NorthSouth), NorthSouthSuffix,
			FMath::Abs(EastWest), EastWestSuffix);
	}

	/**
	 * The outdoor cell under a position in CellId's landblock, OriginX and OriginY its metres from
	 * the landblock's corner (retail Position::get_outside_cell_id: eight 24 m cells a side); 0 when
	 * the position is off the landblock.
	 */
	inline uint32 OutsideCell(uint32 CellId, double OriginX, double OriginY)
	{
		constexpr double CellSize = 24.0;
		constexpr int32 CellsPerSide = 8;
		if (CellId == 0u || !FMath::IsFinite(OriginX) || !FMath::IsFinite(OriginY))
		{
			return 0u;
		}
		const int32 CellX = FMath::FloorToInt32(OriginX / CellSize);
		const int32 CellY = FMath::FloorToInt32(OriginY / CellSize);
		if (CellX < 0 || CellX >= CellsPerSide || CellY < 0 || CellY >= CellsPerSide)
		{
			return 0u;
		}
		return (CellId & 0xFFFF0000u) | static_cast<uint32>(CellX * CellsPerSide + CellY + 1);
	}
}
