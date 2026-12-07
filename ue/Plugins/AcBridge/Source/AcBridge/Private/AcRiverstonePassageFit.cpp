#include "AcRiverstonePassageFit.h"

#include "AcWorldStreamerTypes.h"

using FFindRiverstoneCell = TFunctionRef<const FAcEnvCell*(uint16)>;
static constexpr uint64 MouthSignature = 0x27f230583f0ff503ull;
static constexpr uint64 ElbowSignature = 0xcc41412aa2828296ull;

// FNV-1a over the shape and its ordered actual finishes (one word per input).
uint64 AcRiverstonePassageFit::Signature(const FAcEnvCell& Cell)
{
	constexpr uint64 Prime = 1099511628211ull;
	uint64 Value = (14695981039346656037ull ^ Cell.ShapeKey) * Prime;
	for (const uint32 Surface : Cell.Surfaces)
	{
		Value = (Value ^ Surface) * Prime;
	}
	return Value;
}

// The two bends share a native shape. Dress the one feeding a story doorway
// with the matching far-end finish. Other bends use the chamber-side variant.
static bool LeadsToStoryRoom(const FAcEnvCell& Mouth, FFindRiverstoneCell FindCell)
{
	for (const FAcEnvCellPortal& Portal : Mouth.Portals)
	{
		const FAcEnvCell* Neighbor = FindCell(Portal.OtherCell);
		if (Neighbor && AcRiverstonePassageFit::Signature(*Neighbor) == 0xb3e2c196b9059e7eull) { return true; }
	}
	return false;
}

static FName JunctionRole(const FAcEnvCell& Cell)
{
	switch (AcRiverstonePassageFit::Signature(Cell))
	{
	case 0xa9a34766cb648296ull: return Cell.Portals.Num() == 2 ? FName(TEXT("StraightHall")) : NAME_None;
	case 0x54015a411df98cd0ull: return Cell.Portals.Num() == 3 ? FName(TEXT("JunctionBar")) : NAME_None;
	case 0xb554ac89220c2ff9ull: return Cell.Portals.Num() == 2 ? FName(TEXT("JunctionStem")) : NAME_None;
	case 0x893fa82b56120b1bull: return Cell.Portals.Num() == 2 ? FName(TEXT("LowerRamp")) : NAME_None;
	case 0xe4f0078b829e3aaeull: return Cell.Portals.Num() == 2 ? FName(TEXT("RampLanding")) : NAME_None;
	case 0x96133f8141cc49e1ull: return Cell.Portals.Num() == 2 ? FName(TEXT("UpperRamp")) : NAME_None;
	case 0xdb86d10e42705ae8ull: return Cell.Portals.Num() == 4 ? FName(TEXT("FourWayCrossing")) : NAME_None;
	case 0xcf12744788efa509ull: return Cell.Portals.Num() == 2 ? FName(TEXT("FourWaySouthArm")) : NAME_None;
	case 0xd1050ffd4e41edfaull: return Cell.Portals.Num() == 2 ? FName(TEXT("FourWayNorthArm")) : NAME_None;
	case 0xc0e7f16438998cd0ull: return Cell.Portals.Num() == 1 ? FName(TEXT("DeadEnd")) : NAME_None;
	default: return NAME_None;
	}
}

static FName ChoosePassageEnd(const FAcEnvCell& Cell, FFindRiverstoneCell FindCell, uint64 Value)
{
	if (Value == MouthSignature)
	{
		// Face 10 is the outer opening of this short passage. Its inner opening
		// always leads back into the bend, even when the outer end faces a room.
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (Portal.PolygonId != 10) { continue; }
			const FAcEnvCell* Beyond = FindCell(Portal.OtherCell);
			if (!Beyond) { continue; }
			const uint64 BeyondSignature = AcRiverstonePassageFit::Signature(*Beyond);
			// The opposite-handed upper ramp has its own cell fit, but shares the hall's bonded stones at its head.
			const bool bMeetsUpperRamp = BeyondSignature == 0x109ac8dc37f43aaeull && Beyond->Portals.Num() == 2;
			if (BeyondSignature == MouthSignature || BeyondSignature == ElbowSignature ||
				bMeetsUpperRamp || !JunctionRole(*Beyond).IsNone())
			{
				return FName(TEXT("HallMouth"));
			}
		}
		return LeadsToStoryRoom(Cell, FindCell) ? FName(TEXT("StoryMouth")) : FName(TEXT("ChamberMouth"));
	}
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Mouth = FindCell(Portal.OtherCell);
		if (Mouth && AcRiverstonePassageFit::Signature(*Mouth) == MouthSignature && LeadsToStoryRoom(*Mouth, FindCell))
		{
			return FName(TEXT("SecondElbow"));
		}
	}
	return FName(TEXT("FirstElbow"));
}

static FName ThresholdRole(const FAcEnvCell& Cell, FFindRiverstoneCell FindCell)
{
	for (const FAcEnvCellPortal& Opening : Cell.Portals)
	{
		const FAcEnvCell* Beyond = Opening.PolygonId == 4 ? FindCell(Opening.OtherCell) : nullptr;
		if (!Beyond)
		{
			continue;
		}
		const uint64 Signature = AcRiverstonePassageFit::Signature(*Beyond);
		for (const FAcEnvCellPortal& End : Beyond->Portals)
		{
			if (FindCell(End.OtherCell) != &Cell) { continue; }
			// The ramp head and the outer end of a T-junction stem meet the same flat chamber reveal.
			if ((Signature == 0x462978f28a830b1bull && End.PolygonId == 31) ||
				(Signature == 0xb554ac89220c2ff9ull && End.PolygonId == 10))
			{
				return FName(TEXT("RampThreshold"));
			}
			if (Signature == 0x6a040eea8fbf8cd0ull && End.PolygonId == 23)
			{
				return FName(TEXT("ForkThreshold"));
			}
		}
	}
	return FName(TEXT("Threshold"));
}

FName AcRiverstonePassageFit::Choose(const FAcEnvCell& Cell, FFindRiverstoneCell FindCell)
{
	// The lower masonry follows the door openings. The roof and reveals
	// share the same sections across all three chamber plans.
	if (Cell.Surfaces.Num() == 9)
	{
		switch (Signature(Cell))
		{
		case 0x5405970475a4d425ull: return FName(TEXT("Chamber"));
		case 0x5b4167bd2a36d425ull: return FName(TEXT("ThreeDoorChamber"));
		case 0xc4ea872f1111d425ull: return FName(TEXT("TwoDoorChamber"));
		case 0x20cc966f24f45848ull:
		case 0x920034b700615848ull:
		case 0xf47c759f59865848ull: return FName(TEXT("Crown"));
		case 0x8b4b931938c69583ull:
		case 0x57137448b4339583ull:
		case 0x97e7754ae61322deull:
		case 0x5f72677d6355dc49ull: return ThresholdRole(Cell, FindCell);
		case 0x34c9593d5d589583ull:
		case 0x980ec7054f3822deull:
			// The side reveals get a sill where they meet the story-room flags.
			for (const FAcEnvCellPortal& Portal : Cell.Portals)
			{
				const FAcEnvCell* Beyond = Portal.PolygonId == 4 ? FindCell(Portal.OtherCell) : nullptr;
				if (Beyond && Beyond->ShapeKey == 0x00a50000 && Beyond->Surfaces.Contains(0x08000174))
				{
					return Cell.ShapeKey == 0x01010002 ? FName(TEXT("LeftStoryThreshold")) : FName(TEXT("RightStoryThreshold"));
				}
			}
			return ThresholdRole(Cell, FindCell);
		}
	}
	// The crossbar and its perpendicular stem share a cell frame but stream
	// separately. Each fit leaves its native portal faces open.
	if (Cell.Surfaces.Num() == 5)
	{
		const uint64 Value = Signature(Cell);
		if (Value == MouthSignature || Value == ElbowSignature) { return ChoosePassageEnd(Cell, FindCell, Value); }
		return JunctionRole(Cell);
	}
	return NAME_None;
}
