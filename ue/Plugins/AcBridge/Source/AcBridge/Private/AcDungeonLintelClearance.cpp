#include "AcDungeonFrame.h"

#include "AcDungeonFeatures.h"
#include "AcWorldStreamerTypes.h"

// Exact DAT vertical extents (AC metres relative to placement origin) for tall dungeon wall hangings whose
// origin sits near mid-height while their cloth extends across a doorway's head and lintel (#10303).
static bool WallHangingVerticalSpan(uint32 ModelId, double& OutMinZ, double& OutMaxZ)
{
	switch (ModelId)
	{
	case 0x0100061D: // ochre-pennon
	case 0x02000186: // academy-banner
	case 0x02000A8F: // marked-hide
		OutMinZ = 0.50;
		OutMaxZ = 3.00;
		return true;
	case 0x01000EBA: // scarlet-panel
		OutMinZ = 0.00;
		OutMaxZ = 2.00;
		return true;
	case 0x0100093A: // split-pennon
		OutMinZ = -1.15;
		OutMaxZ = 1.15;
		return true;
	case 0x01003133: // ember-frieze
	case 0x01003134: // moss-frieze
		OutMinZ = -0.40;
		OutMaxZ = 0.60;
		return true;
	case 0x02000FE9: // runic-open
	case 0x02000FEA: // runic-arc
		OutMinZ = -0.74;
		OutMaxZ = 0.74;
		return true;
	case 0x02001259: // ram-fork
	case 0x0200125A: // stag-fork
	case 0x0100367E: // ram-fork-part
		OutMinZ = -3.24;
		OutMaxZ = 1.52;
		return true;
	case 0x020017B4: // hand-standard
	case 0x020017B5: // web-standard
	case 0x020017F0: // wolf-standard
		OutMinZ = -3.14;
		OutMaxZ = 1.52;
		return true;
	default:
		return false;
	}
}

// The placement origin of a wall hanging sits at its back. Fit behind the
// nearest mount over this opening, even before the prop mesh streams in.
double AcDungeonFrame::DoorwayLintelDepth(const FAcEnvCell& Cell, const FVector& Middle, const FVector& Along,
	const FVector& Inward, double HalfSpan, double HeadZ, double FullDepth)
{
	double Depth = FullDepth;
	for (const FAcScenePlacement& Item : Cell.Statics)
	{
		const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
		const FVector Offset = Local - Middle;
		const double Projection = Offset.Dot(Inward);
		if (Projection < -.01 || FMath::Abs(Offset.Dot(Along)) > HalfSpan)
		{
			continue;
		}
		double MinZ = 0.0;
		double MaxZ = 0.0;
		bool bCrossesHead = false;
		if (WallHangingVerticalSpan(Item.ModelId, MinZ, MaxZ))
		{
			const double Scale = Item.Scale > 0.f ? static_cast<double>(Item.Scale) : 1.0;
			const double ItemBottom = Local.Z + MinZ * Scale;
			const double ItemTop = Local.Z + MaxZ * Scale;
			bCrossesHead = ItemTop >= HeadZ - .22 && ItemBottom <= HeadZ + .68;
		}
		else
		{
			bCrossesHead = FMath::Abs(Local.Z - (HeadZ + .23)) <= .45;
		}
		if (bCrossesHead)
		{
			// Place embeds the back centimetre in the wall. Omit a flush sliver.
			Depth = FMath::Min(Depth, FMath::Max(0., Projection));
		}
	}
	return Depth > .03 ? Depth : 0.;
}

double AcDungeonFrame::LintelDepth(const FAcEnvCell& Cell, const AcDungeonFeatures::FOpening& Door, double FullDepth)
{
	return DoorwayLintelDepth(Cell, (Door.JambA + Door.JambB) * .5, (Door.JambB - Door.JambA).GetSafeNormal(),
		FVector(Door.Inward, 0.), Door.Width() * .5, Door.Head(), FullDepth);
}
