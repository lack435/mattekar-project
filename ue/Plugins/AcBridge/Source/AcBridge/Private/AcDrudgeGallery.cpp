#include "AcDrudgeGallery.h"

#include "AcDrudgeCitadel.h"
#include "AcDrudgePassageFit.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Math/Box2D.h"
#include "Util/AcMeshCollision.h"

static const FName GalleryBound(TEXT("MattekarDrudgeGalleryBound"));
// The crossing's cell structures. Glenden Wood's environment (0x00C8) and the Underground City's (0x0052) build it with the
// same faces; the latter's north mouth only lacks one outer portal.
static constexpr uint32 ArchDeck = 0x0000;
static constexpr uint32 SouthMouth = 0x0003;
static constexpr uint32 NorthMouth = 0x0004;
static constexpr uint32 Vault = 0x0005;

static const TArray<uint32> TurnedArchFinishes{0x08000185, 0x08000115, 0x08000114, 0x080000DD, 0x0800016A};

bool AcDrudgeGallery::IsDiagonalDeck(const FAcEnvCell& Cell)
{
	return Cell.ShapeKey == 0x009A0000 && Cell.Surfaces == TurnedArchFinishes;
}

uint32 AcDrudgeGallery::HalfArchSlots(const FAcEnvCell& Cell)
{
	// The crossing's passage cells own the four sloping haunches. Part 7 owns the
	// flat stone at their meeting; part 4 has the same native face in its upper deck.
	if (Cell.ShapeKey < 0x00960007 || Cell.ShapeKey > 0x00960009) { return 0; }
	static const TArray<uint32> Finishes{0x08000115, 0x08000185, 0x08000114, 0x080000DD, 0x0800016A};
	if (Cell.Surfaces != Finishes) { return 0; }
	return Cell.ShapeKey == 0x00960007 ? (1u << 4) | 1u : 1u;
}

/** Unroll each haunch from its foot so a course continues across the changes in slope at its original scale. */
FVector2D AcDrudgeGallery::HalfArchOrigin(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch, double PanelWidth)
{
	if (Patch.Normal.Z < -.999) { return FVector2D(-PanelWidth / 2, -PanelWidth / 2); }
	const FBox2D Bounds(Patch.Outline);
	double LengthBelow = 0;
	for (const FAcEnvCellPatch& Other : Cell.Patches)
	{
		// Each successive facet leans farther in. Only count the lower facets on this side.
		if (Other.Slot == Patch.Slot && Other.Normal.Z > Patch.Normal.Z && Other.Normal.Z < 0 &&
			FVector2D::DotProduct(FVector2D(Other.Normal), FVector2D(Patch.Normal)) > 0)
		{
			LengthBelow += FBox2D(Other.Outline).GetSize().Y;
		}
	}
	return FVector2D(-PanelWidth / 2, (Bounds.Min.Y - LengthBelow) * 100.0);
}

static bool IsTurnedArch(const FAcEnvCell& Cell)
{
	const uint32 Environment = Cell.ShapeKey >> 16;
	return Environment == 0x00E6 || Environment == 0x00D5 || Environment == 0x00A1 || Environment == 0x006C;
}

namespace
{
	struct FDiagonalArch
	{
		uint32 Environment;
		int32 Parts[4];
		int32 YawOffset;
		const TArray<uint32>& Finishes;
	};
}

static const FDiagonalArch* FindDiagonalArch(const FAcEnvCell& Cell)
{
	static const TArray<uint32> DiagonalFinishes{0x08000185, 0x08000115, 0x0800016A, 0x08000114, 0x080000DD};
	static const TArray<uint32> FloorFirstFinishes{0x08000114, 0x08000115, 0x080000DD, 0x0800016A, 0x08000185};
	static const TArray<uint32> FloorFirstTimberFinishes{0x08000114, 0x08000115, 0x080000DD, 0x08000185, 0x0800016A};
	static const TArray<uint32> PortalFinishes{0x08000185, 0x08000115, 0x08000114, 0x080000DD, 0x08000034, 0x0800016A};
	static const TArray<uint32> WallFirstPortalFinishes{0x08000115, 0x08000114, 0x080000DD, 0x08000034, 0x08000185, 0x0800016A};
	static const TArray<uint32> RepeatedStoneFinishes{0x08000185, 0x0800016A, 0x08000115, 0x08000114, 0x080000DD, 0x0800016A};
	// Native part order and rotation from the original diagonal. The upper deck has its own paving.
	static const FDiagonalArch Arches[]{
		{0x009A, {INDEX_NONE, NorthMouth, Vault, SouthMouth}, 0, TurnedArchFinishes},
		{0x00DE, {INDEX_NONE, NorthMouth, Vault, SouthMouth}, 0, TurnedArchFinishes},
		{0x0082, {INDEX_NONE, NorthMouth, SouthMouth, Vault}, 0, TurnedArchFinishes},
		{0x0069, {INDEX_NONE, Vault, NorthMouth, SouthMouth}, 90, DiagonalFinishes},
		{0x0080, {NorthMouth, INDEX_NONE, SouthMouth, Vault}, 90, FloorFirstTimberFinishes},
		{0x011C, {NorthMouth, Vault, INDEX_NONE, SouthMouth}, 0, FloorFirstFinishes},
		{0x0074, {NorthMouth, INDEX_NONE, Vault, SouthMouth}, 0, FloorFirstTimberFinishes},
		{0x0146, {INDEX_NONE, NorthMouth, SouthMouth, Vault}, -90, PortalFinishes},
		{0x009C, {INDEX_NONE, NorthMouth, SouthMouth, Vault}, -90, TurnedArchFinishes},
		{0x00E0, {INDEX_NONE, NorthMouth, SouthMouth, Vault}, -90, RepeatedStoneFinishes},
		{0x009E, {INDEX_NONE, NorthMouth, SouthMouth, Vault}, 180, TurnedArchFinishes},
		{0x00E2, {INDEX_NONE, NorthMouth, SouthMouth, Vault}, 180, TurnedArchFinishes},
		{0x014D, {NorthMouth, INDEX_NONE, SouthMouth, Vault}, 180, WallFirstPortalFinishes},
	};
	for (const FDiagonalArch& Arch : Arches)
	{
		if ((Cell.ShapeKey >> 16) == Arch.Environment && Cell.Surfaces == Arch.Finishes) { return &Arch; }
	}
	return nullptr;
}

bool AcDrudgeGallery::IsDiagonalWall(const FAcEnvCell& Cell, int32 Slot)
{
	// E0 binds its flat arch faces and curved intrados to the same stone.
	// The first three parts carry the walls; the fourth carries the fitted barrel.
	return Slot == 1 && Cell.ShapeKey >= 0x00E00000 && Cell.ShapeKey <= 0x00E00002 && FindDiagonalArch(Cell);
}

bool AcDrudgeGallery::IsDiagonalMouth(const FAcEnvCell& Cell)
{
	const FDiagonalArch* Arch = FindDiagonalArch(Cell);
	const uint32 Part = Cell.ShapeKey & 0xFFFF;
	return Arch && Part < UE_ARRAY_COUNT(Arch->Parts) && (Arch->Parts[Part] == NorthMouth || Arch->Parts[Part] == SouthMouth);
}

/** The cell's role in the Glenden Wood crossing's frame. */
static int32 ArchPart(const FAcEnvCell& Cell)
{
	const uint32 Environment = Cell.ShapeKey >> 16;
	const int32 Part = static_cast<int32>(Cell.ShapeKey & 0xFFFF);
	if (const FDiagonalArch* Arch = FindDiagonalArch(Cell))
	{
		return Part < UE_ARRAY_COUNT(Arch->Parts) ? Arch->Parts[Part] : INDEX_NONE;
	}
	if (Environment == 0x014A)
	{
		static constexpr int32 Parts[]{INDEX_NONE, ArchDeck, INDEX_NONE, NorthMouth, Vault, SouthMouth};
		return Part < UE_ARRAY_COUNT(Parts) ? Parts[Part] : INDEX_NONE;
	}
	if (Environment == 0x00A3 || Environment == 0x006C)
	{
		// Both crossings number the north mouth first in the donor's frame.
		if (Part == 3) { return NorthMouth; }
		if (Part == 4) { return SouthMouth; }
		return Part;
	}
	if (IsTurnedArch(Cell))
	{
		// A1 turns the opening but keeps the original mouth and vault numbering.
		if (Environment == 0x00A1) { return Part; }
		// The D5 crossing swaps the deck and the first solid pier.
		if (Environment == 0x00D5 && Part < 2) { return Part == 1 ? static_cast<int32>(ArchDeck) : INDEX_NONE; }
		// Its west mouth is part 3, its barrel part 4, and its east mouth part 5.
		if (Part == 4) { return Vault; }
		if (Part == 5) { return NorthMouth; }
		return Part;
	}
	return Environment == 0x00C8 || Environment == 0x0052 || Environment == 0x00E8 ? Part : INDEX_NONE;
}
static constexpr uint32 DoorWall = 0x00860000;

static bool IsArch(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Finishes{0x08000115, 0x08000185, 0x08000114, 0x080000DD, 0x0800016A};
	static const TArray<uint32> FloorFirstFinishes{0x08000114, 0x08000115, 0x08000185, 0x080000DD, 0x0800016A};
	const int32 Part = ArchPart(Cell);
	if (Part != ArchDeck && Part != SouthMouth && Part != NorthMouth && Part != Vault) { return false; }
	const uint32 Environment = Cell.ShapeKey >> 16;
	if (Environment == 0x00D5) { return Cell.Surfaces == FloorFirstFinishes; }
	if (Environment == 0x014A)
	{
		static const TArray<uint32> PortalFinishes{0x08000114, 0x08000115, 0x08000185, 0x080000DD, 0x0800016A, 0x08000034};
		return Cell.Surfaces == PortalFinishes;
	}
	return FindDiagonalArch(Cell) || Cell.Surfaces == (IsTurnedArch(Cell) ? TurnedArchFinishes : Finishes);
}

/** A whole ten-metre side of a six-metre storey in the landing wall finish: the band's own panel. */
static bool IsWholeLandingWall(const FAcEnvCellPatch& Patch)
{
	FBox2D Extent(ForceInit);
	for (const FVector2D& Point : Patch.Outline)
	{
		Extent += Point;
	}
	// A rectangle, not merely a quad of that extent: each point on one of the box's corners, each corner taken once.
	uint32 Corners = 0;
	for (const FVector2D& Point : Patch.Outline)
	{
		const bool bLeft = FMath::IsNearlyEqual(Point.X, Extent.Min.X, .01);
		const bool bLow = FMath::IsNearlyEqual(Point.Y, Extent.Min.Y, .01);
		if ((!bLeft && !FMath::IsNearlyEqual(Point.X, Extent.Max.X, .01)) || (!bLow && !FMath::IsNearlyEqual(Point.Y, Extent.Max.Y, .01)))
		{
			return false;
		}
		Corners |= 1u << ((bLeft ? 0 : 1) + (bLow ? 0 : 2));
	}
	// The band is seated on the cell's own frame, so the wall must stand where it does: across the face from -5 m to
	// 5 m and up from the floor to 6 m (a vertical patch's outline is along its face, then world up).
	return Patch.Slot == 0 && Patch.Outline.Num() == 4 && Corners == 15u && FMath::Abs(Patch.Normal.Z) < .001 &&
		FMath::IsNearlyEqual(double(Patch.Distance), -5., .01) && Extent.Min.Equals(FVector2D(-5., 0.), .01) &&
		Extent.Max.Equals(FVector2D(5., 6.), .01);
}

bool AcDrudgeGallery::IsMiddleWall(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Door{0x08000116, 0x08000034, 0x080000DD};
	if (Cell.ShapeKey == DoorWall)
	{
		return Cell.Surfaces == Door;
	}
	// Any storey of one to three whole landing walls and nothing else drawn: its other sides open on the hall. Retail fills
	// the openings with either portal finish (0x00C5 takes 0x080000DD where 0x00A0 and 0x00E4 take 0x08000034).
	if (Cell.Surfaces.Num() != 2 || Cell.Surfaces[0] != 0x08000116 ||
		(Cell.Surfaces[1] != 0x08000034 && Cell.Surfaces[1] != 0x080000DD) || Cell.Patches.Num() < 1 || Cell.Patches.Num() > 3)
	{
		return false;
	}
	return !Cell.Patches.ContainsByPredicate([](const FAcEnvCellPatch& Patch) { return !IsWholeLandingWall(Patch); });
}

static bool IsPitLip(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Finishes{0x08000116, 0x080000DD};
	return Cell.ShapeKey == 0x00AE0000 && Cell.Surfaces == Finishes;
}

static bool IsPitShaft(const FAcEnvCell& Cell)
{
	static const TArray<uint32> Finishes{0x080004AE, 0x08000034};
	return Cell.ShapeKey == 0x00640000 && Cell.Surfaces == Finishes;
}

bool AcDrudgeGallery::IsStyled(const FAcEnvCell& Cell)
{
	return IsArch(Cell) || IsMiddleWall(Cell) || IsPitLip(Cell) || IsPitShaft(Cell);
}

static FString MeshPath(const FString& Name)
{
	return FString(AcDrudgeCitadel::AssetRoot) + TEXT("SM_") + Name;
}

static FString GalleryPath(const FString& Name)
{
	return MeshPath(TEXT("gallery_") + Name);
}

static FString BandName(bool bDoor, int32 Phase)
{
	return FString::Printf(TEXT("band_%s_%d"), bDoor ? TEXT("door") : TEXT("full"), Phase);
}

void AcDrudgeGallery::AppendAssets(TArray<FSoftObjectPath>& Paths)
{
	for (const TCHAR* Name : {TEXT("north"), TEXT("south"), TEXT("vault"), TEXT("deck_eastwest"), TEXT("deck_northsouth")})
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(GalleryPath(Name)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(GalleryPath(TEXT("pit_surround"))));
	for (int32 Phase = 0; Phase < 4; ++Phase)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(GalleryPath(BandName(false, Phase))));
		Paths.Add(AcTownDecorationAssets::ObjectPath(GalleryPath(BandName(true, Phase))));
		Paths.Add(AcTownDecorationAssets::ObjectPath(GalleryPath(FString::Printf(TEXT("pit_shaft_%d"), Phase))));
	}
}

static const FAcEnvCell* ArchNeighbour(const FAcEnvCell& From, const FAcEnvCell& Frame, uint32 Shape,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	for (const FAcEnvCellPortal& Portal : From.Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (Other && ArchPart(*Other) == static_cast<int32>(Shape) && Other->ShapeKey >> 16 == Frame.ShapeKey >> 16 && IsArch(*Other) &&
			Other->AcPos.Equals(Frame.AcPos, .01) &&
			Other->AcRot.Equals(Frame.AcRot, .001))
		{
			return Other;
		}
	}
	return nullptr;
}

static bool CompleteArch(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Centre = nullptr;
	if (ArchPart(Cell) == ArchDeck)
	{
		// The walkable cap opens into the storey above the two masonry mouths.
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const FAcEnvCell* Above = FindCell(Portal.OtherCell);
			const FAcEnvCell* Mouth = Above ? ArchNeighbour(*Above, Cell, NorthMouth, FindCell) : nullptr;
			if (Mouth)
			{
				Centre = ArchNeighbour(*Mouth, Cell, Vault, FindCell);
				if (Centre) { break; }
			}
		}
	}
	else
	{
		Centre = ArchPart(Cell) == Vault ? &Cell : ArchNeighbour(Cell, Cell, Vault, FindCell);
	}
	return Centre && ArchNeighbour(*Centre, Cell, NorthMouth, FindCell) && ArchNeighbour(*Centre, Cell, SouthMouth, FindCell);
}

// The broad mouth of this crossing opens up beside the deck. The deck is a sibling
// reached through the upper storey, and must be included when clearing a hanging light.
const FAcEnvCell* AcDrudgeGallery::TallArchDeck(const FAcEnvCell& Mouth, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Mouth.ShapeKey != 0x00800000 || !IsDiagonalMouth(Mouth) || !CompleteArch(Mouth, FindCell)) { return nullptr; }
	for (const FAcEnvCellPortal& Portal : Mouth.Portals)
	{
		const FAcEnvCell* Storey = FindCell(Portal.OtherCell);
		if (!Storey || !IsMiddleWall(*Storey) || !Storey->AcPos.Equals(Mouth.AcPos + FVector(0, 0, 6), .05)) { continue; }
		for (const FAcEnvCellPortal& Opening : Storey->Portals)
		{
			const FAcEnvCell* Deck = FindCell(Opening.OtherCell);
			if (Deck && Deck->ShapeKey == 0x00800001 && Deck->Surfaces == Mouth.Surfaces &&
				Deck->AcPos.Equals(Mouth.AcPos, .01) && Deck->AcRot.Equals(Mouth.AcRot, .001)) { return Deck; }
		}
	}
	return nullptr;
}

static bool AddGalleryMesh(UStaticMeshComponent& Shell, const FString& Path, const FTransform& Placement)
{
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path);
	if (UStaticMeshComponent* Added = Mesh ? UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Mesh,
		EAcPresentationLighting::SourceProxy, NAME_None, Placement) : nullptr)
	{
		Added->SetLightingChannels(true, true, Added->LightingChannels.bChannel2);
		Added->ComponentTags.Add(TEXT("MattekarDrudgeGallery"));
		AcUtil::OptOutOfCameraCollision(*Added);
		return true;
	}
	return false;
}

static bool BetweenHallStoreys(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	bool bFloor = false;
	bool bRoof = false;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (const FAcEnvCell* Other = FindCell(Portal.OtherCell))
		{
			const FVector Step = Other->AcPos - Cell.AcPos;
			bFloor |= Step.Equals(FVector(0, 0, -6), .01) && Other->Surfaces.Contains(0x08000114) && Other->Surfaces.Contains(0x08000115);
			if (Step.Equals(FVector(0, 0, 6), .01))
			{
				// Under a windowed crossing, the bridge soffit takes the place of the ordinary hall roof.
				bRoof |= (Other->Surfaces.Contains(0x0800011F) && Other->Surfaces.Contains(0x0800018E)) ||
					(Other->ShapeKey == 0x029F0003 && AcDrudgePassageFit::IsCandidate(*Other));
			}
		}
	}
	return bFloor && bRoof;
}

static const FAcEnvCell* VerticalNeighbour(const FAcEnvCell& Cell, double Step, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Next = FindCell(Portal.OtherCell);
		if (Next && Next->AcPos.Equals(Cell.AcPos + FVector(0, 0, Step), .01)) { return Next; }
	}
	return nullptr;
}

static int32 GalleryPitDepth(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Above = &Cell;
	int32 Depth = 0;
	while (Above && IsPitShaft(*Above))
	{
		Above = VerticalNeighbour(*Above, 6., FindCell);
		++Depth;
	}
	if (!Above || !IsPitLip(*Above)) { return INDEX_NONE; }
	const FAcEnvCell* BelowLip = VerticalNeighbour(*Above, -6., FindCell);
	return BelowLip && IsPitShaft(*BelowLip) ? Depth : INDEX_NONE;
}

void AcDrudgeGallery::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Shell.ComponentHasTag(GalleryBound)) { return; }
	bool bAdded = false;
	// The pit lip's doorway is also used between ordinary hall storeys.
	const bool bPitLip = IsPitLip(Cell);
	const int32 Depth = (bPitLip || IsPitShaft(Cell)) ? GalleryPitDepth(Cell, FindCell) : INDEX_NONE;
	if (Depth != INDEX_NONE || ((bPitLip || IsMiddleWall(Cell)) && BetweenHallStoreys(Cell, FindCell)))
	{
		TArray<FVector> Faces;
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			const FVector Normal = Patch.Normal;
			if (Patch.Slot != 0 || FMath::Abs(Normal.Z) > .001 || !FMath::IsNearlyEqual(double(Patch.Distance), -5., .01) ||
				Faces.ContainsByPredicate([Normal](const FVector& Face) { return Face.Equals(Normal, .001); }))
			{
				continue;
			}
			Faces.Add(Normal);
			const FVector Facing = Cell.AcRot.RotateVector(Normal);
			const int32 Bay = FMath::RoundToInt((-Facing.Y * Cell.AcPos.X + Facing.X * Cell.AcPos.Y) / 10.);
			const bool bDoor = (Cell.ShapeKey == DoorWall && Normal.Y < -.999) || (bPitLip && Normal.X > .999);
			const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(-Normal.X, -Normal.Y));
			const FVector Seat = FVector(Normal.X, -Normal.Y, 0) * (Patch.Distance * 100.);
			FString Name = BandName(bDoor, Depth == 0 ? 0 : (Bay % 4 + 4) % 4);
			if (Depth > 0)
			{
				// The panel's increasing X meets the next panel around the inside perimeter.
				const int32 Side = Normal.Y > .999 ? 0 : Normal.X > .999 ? 1 : Normal.Y < -.999 ? 2 : 3;
				Name = FString::Printf(TEXT("pit_shaft_%d"), (Side + Depth - 1) % 4);
			}
			const FTransform Band(FRotator(0, Yaw, 0), Seat);
			bAdded |= AddGalleryMesh(Shell, GalleryPath(Name), Band);
			if (bDoor && Depth == 0)
			{
				bAdded |= AddGalleryMesh(Shell, GalleryPath(TEXT("pit_surround")), Band);
			}
			else if (bDoor)
			{
				// The front donor's Y points down and Z faces the gallery. The returns are
				// authored at the passage's -Y end, five metres from its cell origin.
				const FTransform Front(FRotator(0, 0, 90), FVector(0, .5, 0));
				bAdded |= AddGalleryMesh(Shell, MeshPath(TEXT("hall_doorway")), Front * Band);
				const FTransform Returns(FRotator(0, 180, 0), FVector(0, -500, 0));
				bAdded |= AddGalleryMesh(Shell, MeshPath(TEXT("passage_jamb_back")), Returns * Band);
			}
		}
	}
	else if (IsArch(Cell) && CompleteArch(Cell, FindCell))
	{
		if (ArchPart(Cell) == ArchDeck)
		{
			// The stone at both ends is in world space. Use the deck cut against those same flags.
			const FVector Across = IsTurnedArch(Cell) ? Cell.AcRot.GetAxisY() : Cell.AcRot.GetAxisX();
			const bool bEastWest = FMath::Abs(Across.X) > .999;
			if (bEastWest || FMath::Abs(Across.Y) > .999)
			{
				const FVector CellX = Cell.AcRot.GetAxisX();
				const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(CellX.Y, CellX.X));
				bAdded = AddGalleryMesh(Shell, GalleryPath(bEastWest ? TEXT("deck_eastwest") : TEXT("deck_northsouth")), FTransform(FRotator(0, Yaw, 0)));
			}
		}
		else
		{
			const int32 Part = ArchPart(Cell);
			const TCHAR* Name = Part == Vault ? TEXT("vault") : Part == NorthMouth ? TEXT("north") : TEXT("south");
			FTransform Seat(FRotator(0, IsTurnedArch(Cell) ? 90.0 : 0.0, 0));
			if (const FDiagonalArch* Arch = FindDiagonalArch(Cell))
			{
				// The opening is centred 2.5 m into the corner along each axis. Its span is 3.2 m
				// against the donor's 8 m; its depth is the donor depth projected onto the diagonal.
				Seat = FTransform(FRotator(0, -45, 0), FVector(250, 250, 0), FVector(.4, UE_INV_SQRT_2, 1));
				Seat = Seat * FTransform(FRotator(0, Arch->YawOffset, 0));
			}
			bAdded = AddGalleryMesh(Shell, GalleryPath(Name), Seat);
		}
	}
	if (bAdded) { Shell.ComponentTags.Add(GalleryBound); }
}
