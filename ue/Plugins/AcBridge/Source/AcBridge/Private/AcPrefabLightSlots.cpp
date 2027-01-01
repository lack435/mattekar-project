#include "AcPrefabLightSlots.h"

#include "AcAuthoredPropPolicy.h"
#include "AcBridgeLog.h"
#include "AcExcavatedPassageMesh.h"
#include "Algo/BinarySearch.h"
#include "Containers/BitArray.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Math/RandomStream.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr const TCHAR* AcPrefabLightSlotsSchema = TEXT("mattekar.prefab-light-slots.v1");

// Clearances a slot takes when its entry names none, in the slot's frame (cm): the torch kit
// stands out from its wall along +Y; a fixture is a lamp-sized box around its origin.
static const FBox AcWallTorchClearance(FVector(-20.0, 0.0, -30.0), FVector(20.0, 45.0, 80.0));
static const FBox AcFixtureClearance(FVector(-25.0, -25.0, -40.0), FVector(25.0, 25.0, 40.0));
static constexpr float AcDefaultCoversCm = 150.0f;

FVector FAcLightSlot::LightLocation() const
{
	if (IsMineLantern(Kind)) { return Mount.TransformPosition(AcMineWickOffset); }
	if (Kind == EAcLightSlotKind::QuartzPocket)
	{
		return Mount.TransformPosition(AcQuartzGlowOffset);
	}
	return Kind == EAcLightSlotKind::Fixture
		? Mount.GetLocation()
		: Mount.TransformPosition(AcWallTorchFlameOffset);
}

FBox FAcLightSlot::PrefabClearance() const
{
	return Clearance.TransformBy(Mount);
}

uint32 AcPrefabLightSlots::MineralSeed(uint32 CellId, const FString& SlotId)
{
	return HashCombineFast(CellId, GetTypeHash(SlotId));
}

static bool IsSlotBlocked(const FAcLightSlot& Slot, TConstArrayView<FBox> Props)
{
	const FBox Clearance = Slot.PrefabClearance();
	for (const FBox& Prop : Props)
	{
		if (AcPrefabLightSlots::IsBlockingProp(Prop, Slot.Kind) && Prop.Intersect(Clearance)) { return true; }
	}
	return false;
}

TSharedPtr<const FAcLightRoom> FAcLightRoom::SanctuaryVariant(uint32 ShapeKey) const
{
	// The shipped rooms pool lights across adjacent cells. Only the trial separates
	// these bays. Keep the original slots together in the remaining cells.
	TSharedPtr<FAcLightRoom> Variant = MakeShared<FAcLightRoom>(*this);
	Variant->CellShapes = {ShapeKey};
	Variant->Slots.Reset();
	const auto AddTorch = [&Variant](const TCHAR* Id, double X, double Y, double Z, double Yaw)
	{
		FAcLightSlot& Slot = Variant->Slots.AddDefaulted_GetRef();
		Slot.Id = Id;
		Slot.Kind = EAcLightSlotKind::WallTorch;
		Slot.Priority = Variant->Slots.Num();
		Slot.Mount = FTransform(FRotator(0, Yaw, 0), FVector(X, Y, Z));
		Slot.Clearance = AcWallTorchClearance;
		Slot.CoversCm = AcDefaultCoversCm;
		Slot.bSanctuaryTrial = true;
	};
	switch (ShapeKey)
	{
	case 0x03E20000: break;
	case 0x03E20003:
	case 0x03E20008: Variant->CellShapes = {0x03E20003, 0x03E20008}; break;
	case 0x03E2001C:
	case 0x03E2001D: Variant->CellShapes = {0x03E2001C, 0x03E2001D}; break;
	case 0x03E20001: AddTorch(TEXT("north-passage"), -155, -980, -825, 0); break;
	case 0x03E20002: AddTorch(TEXT("lower-north"), -10, -980, -1345, 0); break;
	case 0x03E20005: AddTorch(TEXT("lower-center-stair"), -110, 245, -1345, -90); break;
	case 0x03E20009: AddTorch(TEXT("lower-sw-stair"), -390, 1450, -1345, -90); break;
	case 0x03E2000C: AddTorch(TEXT("mural-center-south"), 130, -510, -325, 180); break;
	case 0x03E2000D: AddTorch(TEXT("mural-east-wall"), 370, -905, -320, 90); break;
	case 0x03E2000E: AddTorch(TEXT("mural-west-wall"), -390, -900, -315, -90); break;
	case 0x03E2000F:
		AddTorch(TEXT("east-hall-south"), 482, 660, -825, 180);
		AddTorch(TEXT("east-hall-north"), 871, -980, -810, 0);
		break;
	default: return nullptr;
	}
	Variant->Name = FString::Printf(TEXT("room-%04X"), Variant->CellShapes[0] & 0xFFFF);
	if (Variant->Slots.IsEmpty()) { Variant->Slots = Slots; }
	else { Variant->Minimum = Variant->Slots.Num(); }
	return Variant;
}

void FAcLightRoom::FitMineLanterns(uint32 AnchorCell, TConstArrayView<FVector> Lights, TConstArrayView<FBox> Props)
{
	// The two wall plates are alternatives. In an unlit cut prefer either
	// bank, then fall through to the torch if both hangers are obstructed.
	const uint32 Seed = AnchorCell * 2654435769u;
	const uint32 Wear = Seed >> 30;
	double BestDistance = 145.;
	FAcLightSlot* Spare = nullptr;
	for (FAcLightSlot& Slot : Slots)
	{
		if (!IsMineLantern(Slot.Kind)) { continue; }
		Slot.Wick = EAcLanternWick::Full;
		const bool bPreferRight = (Seed & 0x10000u) != 0;
		Slot.Priority = (Slot.Mount.GetLocation().X > 0.) == bPreferRight ? -2 : -1;
		// A light across a bank or around a bend can leave the approach
		// in shadow. Yield these brackets only to a nearby fixture.
		// Required slots still check prop clearance during resolution.
		if (bRetailLightsFirst && Slot.Kind == EAcLightSlotKind::MineBracketLantern &&
			(Slot.Id == TEXT("bank-door") || Slot.Id == TEXT("outer-bend")))
		{
			const FVector Wick = Slot.LightLocation();
			const double Reach = Slot.Id == TEXT("bank-door") ? 420. : Slot.CoversCm;
			Slot.bRequired = !Lights.ContainsByPredicate([&Wick, Reach](const FVector& Light)
			{
				return FVector::DistSquared(Wick, Light) <= FMath::Square(Reach);
			});
			if (Slot.bRequired) { continue; }
		}
		// In half the retail-lit cuts retain one housing away from the
		// torch. Suppression alone does not check furniture clearance.
		if (!bRetailLightsFirst || Lights.IsEmpty() || (Wear != 0 && Wear != 3) || IsSlotBlocked(Slot, Props))
		{
			continue;
		}
		double Nearest = UE_DOUBLE_BIG_NUMBER;
		for (const FVector& Light : Lights)
		{
			Nearest = FMath::Min(Nearest, FVector::Dist(Slot.LightLocation(), Light));
		}
		if (Nearest > BestDistance)
		{
			BestDistance = Nearest;
			Spare = &Slot;
		}
	}
	if (Spare) { Spare->Wick = Wear == 0 ? EAcLanternWick::Out : EAcLanternWick::Low; }
}

static void FitElbowCrown(FAcLightSlot& Slot, TConstArrayView<FBox> Props, FRandomStream& Random, bool bHasWestElbow)
{
	// Vary the strike and station through repeated turns. If the first
	// choice is obstructed, try the other shoulder of the same vault.
	const FTransform Original = Slot.Mount;
	const double Turn = Random.FRandRange(31.f, 62.f);
	const double Strike = Random.FRandRange(-18.f, 18.f);
	for (const double Angle : {Turn, Turn < 46. ? 68. : 27., Turn < 46. ? 27. : 68., 78., 20.})
	{
		// A pendant or column can occupy the entire bend. Fit a shorter
		// seam on the approach, testing its actual footprint as usual.
		if (Angle > 68. || Angle < 27.)
		{
			Slot.Mount.SetScale3D(Original.GetScale3D().ComponentMin(FVector(.9, 1., 1.)));
		}
		Slot.Mount.SetLocation(AcExcavatedPassageMesh::ElbowCrown(Angle));
		Slot.Mount.SetRotation(FRotator(0., Angle - 90. + Strike, 90.).Quaternion());
		if (!IsSlotBlocked(Slot, Props)) { return; }
	}
	// Keep the short seam across the straight panel beyond the turn.
	// A web can cover both the bend and the entire outgoing panel.
	for (const bool bWest : {false, true})
	{
		if (bWest && !bHasWestElbow) { break; }
		Slot.Mount.SetLocation(AcExcavatedPassageMesh::ElbowApproachCrown(bWest));
		Slot.Mount.SetRotation(FRotator(0., bWest ? 90. : 0., 90.).Quaternion());
		if (!IsSlotBlocked(Slot, Props)) { return; }
	}
	Slot.Mount = Original;
}

static void FitJunctionCrown(FAcLightSlot& Slot, TConstArrayView<FBox> Props, uint32 AnchorCell, bool bFourWay)
{
	// Keep the wide end of a landmark on the central roof panel. Across
	// adjacent junctions vary both the mineral seam and its direction,
	// independently of the bank size and spill sequence.
	FRandomStream Placement(static_cast<int32>(AcPrefabLightSlots::MineralSeed(AnchorCell, Slot.Id)));
	const double Angle = Placement.FRandRange(0.f, 360.f);
	const double Strike = Angle + Placement.FRandRange(-35.f, 35.f);
	const FVector2D Offset = FVector2D(Placement.FRandRange(95.f, 148.f), 0.).GetRotated(Angle);
	const FTransform Original = Slot.Mount;
	for (const double Side : {1., -1.})
	{
		FVector2D Station = Offset * Side;
		// The tee has a solid bank on the negative Y side.
		if (!bFourWay) { Station.Y = FMath::Max(-75., Station.Y); }
		Slot.Mount.SetLocation(AcExcavatedPassageMesh::JunctionCrown(Station, bFourWay));
		Slot.Mount.SetRotation(FRotator(0., Strike, 90.).Quaternion());
		if (!IsSlotBlocked(Slot, Props)) { return; }
	}
	Slot.Mount = Original;
	if (bFourWay && IsSlotBlocked(Slot, Props))
	{
		// A full-height centre pillar can take the entire central panel.
		// Lay the seam across a clear arm, short of its broken lintel.
		// Size it for a floor pool before testing the wider footprint.
		const FVector Scale = Slot.Mount.GetScale3D();
		Slot.Mount.SetScale3D(FVector(FMath::Max(2.12, Scale.X), Scale.Y, Scale.Z));
		const int32 First = Placement.RandRange(0, 3);
		for (int32 Arm = 0; Arm < 4; ++Arm)
		{
			const double Yaw = 90. * (First + Arm);
			Slot.Mount.SetLocation(AcExcavatedPassageMesh::JunctionCrown(FVector2D(238., 0.).GetRotated(Yaw), true));
			Slot.Mount.SetRotation(FRotator(0., Yaw + 90., 90.).Quaternion());
			if (!IsSlotBlocked(Slot, Props)) { return; }
		}
		Slot.Mount = Original;
	}
}

void FAcLightRoom::FitPassageQuartz(uint32 AnchorCell, TConstArrayView<FBox> Props, bool bHasWestElbow)
{
	FRandomStream Random(static_cast<int32>(AnchorCell * 2654435769u));
	for (FAcLightSlot& Slot : Slots)
	{
		if (Slot.Kind != EAcLightSlotKind::QuartzPocket || Slot.bChamberQuartz)
		{
			continue;
		}
		// Only the straight and the grade have two interchangeable banks.
		const bool bGrade = Name.EndsWith(TEXT("-descent"));
		if (Name.EndsWith(TEXT("-straight")) || bGrade)
		{
			const double Side = Random.FRand() < .5f ? -1. : 1.;
			// The crest is at -500 cm. Light the upper half of the slope
			// without carrying the pocket into the next passage.
			const double Along = bGrade ? Random.FRandRange(-210.f, -50.f) : Random.FRandRange(-118.f, 118.f);
			const double Height = Random.FRandRange(211.f, 276.f);
			// The middle course narrows by 36 cm per metre of rise. Embed
			// the root behind that surface and follow the retail 60% grade.
			const double Across = 276. - .36377 * (Height - 210.);
			const double Floor = bGrade ? -.6 * (Along + 500.) : 0.;
			Slot.Mount.SetLocation(FVector(Side * Across, Along, Floor + Height));
			Slot.Mount.SetRotation(FRotator(0., Side * 90., 0.).Quaternion());
		}
		// Five consecutive cells make up a crossing. Alternate the preferred
		// landmark across a run, leaving the other mount as a clearance fallback.
		const bool bWarmCrossing = Name == TEXT("warm-four-way");
		const bool bCrossing = bWarmCrossing || Name == TEXT("gray-four-way");
		if (bWarmCrossing)
		{
			Slot.Priority = Slot.bCeilingQuartz == ((AnchorCell & 1u) == 0) ? 0 : 1;
		}
		const double Spread = Random.FRandRange(.85f, 1.85f);
		// A few cool crowns mark a choice of routes. Widen along the rock
		// before clearance testing, keeping both the root and glow in place.
		const bool bGrayTee = Name == TEXT("gray-three-way") || Name == TEXT("gray-compact-three-way");
		const bool bGrayJunction = bGrayTee || Name == TEXT("gray-four-way");
		const bool bLandmark = bGrayJunction && Slot.bCeilingQuartz && Spread > 1.35 &&
			(AcPrefabLightSlots::MineralSeed(AnchorCell, Slot.Id) & 1u) == 0;
		const double Width = bLandmark || (bWarmCrossing && Slot.bCeilingQuartz) ? Spread + .85 : Spread;
		Slot.Mount.SetScale3D(FVector(Width, 1., .65 + .41 * Spread));
		// Refit one optional slot before resolving the retail minimum.
		if (bRetailLightsFirst && !Slot.bRequired && Slot.bCeilingQuartz)
		{
			if (Name == TEXT("gray-elbow") || Name == TEXT("warm-elbow"))
			{
				FitElbowCrown(Slot, Props, Random, bHasWestElbow);
			}
			else if (bCrossing || bGrayTee || Name == TEXT("warm-three-way"))
			{
				FitJunctionCrown(Slot, Props, AnchorCell, bCrossing);
			}
		}
		else if (bRetailLightsFirst && !Slot.bRequired && (bGrade || Name.EndsWith(TEXT("-straight"))) &&
			IsSlotBlocked(Slot, Props))
		{
			const FTransform Original = Slot.Mount;
			const FVector Root = Original.GetLocation();
			const auto TryBank = [&](double Across, double Along)
			{
				Slot.Mount.SetLocation(FVector(Across, Along, Root.Z));
				Slot.Mount.SetRotation(FRotator(0., Across > 0. ? 90. : -90., 0.).Quaternion());
				return !IsSlotBlocked(Slot, Props);
			};
			// Roots and pillars can block both banks at mid-run. The level
			// course continues on either side, short of the end openings.
			// Grades can only mirror in place at this elevation.
			const double Near = Root.Y < 0. ? -265. : 265.;
			if (!TryBank(-Root.X, Root.Y) && (bGrade ||
				(!TryBank(Root.X, Near) && !TryBank(-Root.X, Near) &&
				 !TryBank(Root.X, -Near) && !TryBank(-Root.X, -Near))))
			{
				Slot.Mount = Original;
			}
		}

		// Short alcoves often frame an active portal. Keep their spill on the side bank.
		Slot.MoodyQuartzSpill = Name == TEXT("narrow-end") ? .18f : 1.f;
		// Gray junctions have paired lights. Let the small crystals catch
		// the rock locally and reserve full floor pools for the broad ones.
		if (bGrayJunction)
		{
			const double Spill = Slot.bCeilingQuartz ? (Slot.Mount.GetScale3D().X - 1.35) / .85 : (Width - 1.24) / .33;
			Slot.MoodyQuartzSpill = static_cast<float>(FMath::Clamp(Spill, 0., 1.));
		}
	}
}

FAcLightSlotResolution AcPrefabLightSlots::Resolve(const FAcLightRoom& Room, TConstArrayView<FVector> Lights,
	TConstArrayView<FBox> Props, bool bGloomy, TConstArrayView<bool> Held, TConstArrayView<FVector> Chandeliers)
{
	FAcLightSlotResolution Result;
	Result.States.Init(EAcLightSlotState::NotNeeded, Room.Slots.Num());
	Result.LightCount = Lights.Num();
	const int32 Minimum = bGloomy && Room.GloomyMinimum >= 0 ? Room.GloomyMinimum : Room.Minimum;
	// A gloomy copy lights only the room's gloomy slots; a room that marks none keeps them all.
	const bool bGloomySubset = bGloomy &&
		Room.Slots.ContainsByPredicate([](const FAcLightSlot& Slot) { return Slot.bGloomy; });
	auto IsUsable = [bGloomySubset](const FAcLightSlot& Slot) { return !bGloomySubset || Slot.bGloomy; };
	TArray<int32> Order;
	for (int32 Index = 0; Index < Room.Slots.Num(); ++Index) { Order.Add(Index); }
	Order.Sort([&Room](int32 A, int32 B)
	{
		const FAcLightSlot& Left = Room.Slots[A];
		const FAcLightSlot& Right = Room.Slots[B];
		return Left.Priority != Right.Priority ? Left.Priority < Right.Priority : Left.Id < Right.Id;
	});
	const auto IsBlocked = [Props](const FAcLightSlot& Slot) { return IsSlotBlocked(Slot, Props); };
	auto IsCoveredByChandelier = [Chandeliers](const FAcLightSlot& Slot)
	{
		const FVector Location = Slot.LightLocation();
		for (const FVector& Chandelier : Chandeliers)
		{
			if (Slot.CoversChandelierCm > 0.0f &&
				FVector::DistSquared2D(Chandelier, Location) <= FMath::Square(Slot.CoversChandelierCm)) { return true; }
		}
		return false;
	};
	auto IsSuppressed = [Lights, &IsCoveredByChandelier](const FAcLightSlot& Slot)
	{
		const FVector Location = Slot.LightLocation();
		for (const FVector& Light : Lights)
		{
			if (FVector::DistSquared(Light, Location) <= FMath::Square(Slot.CoversCm)) { return true; }
		}
		return IsCoveredByChandelier(Slot);
	};
	for (const int32 Index : Order)
	{
		const FAcLightSlot& Slot = Room.Slots[Index];
		if (!Slot.bRequired || !IsUsable(Slot)) { continue; }
		if (IsBlocked(Slot)) { Result.States[Index] = EAcLightSlotState::Blocked; }
		else
		{
			Result.States[Index] = EAcLightSlotState::Lit;
			++Result.LightCount;
		}
	}
	auto IsHeld = [&Room, Held](int32 Index) { return !Room.bRetailLightsFirst && Held.IsValidIndex(Index) && Held[Index]; };
	for (const int32 Index : Order)
	{
		const FAcLightSlot& Slot = Room.Slots[Index];
		if (Slot.bRequired || !IsUsable(Slot) || !IsHeld(Index)) { continue; }
		// A chandelier the table room lit after this room settled still takes the slot: it lights the same bay, and
		// the rule rooms resolve before the larger table rooms they reach finish loading.
		if (IsCoveredByChandelier(Slot)) { Result.States[Index] = EAcLightSlotState::Suppressed; }
		else if (IsBlocked(Slot)) { Result.States[Index] = EAcLightSlotState::Blocked; }
		else
		{
			Result.States[Index] = EAcLightSlotState::Lit;
			++Result.LightCount;
		}
	}
	for (const int32 Index : Order)
	{
		const FAcLightSlot& Slot = Room.Slots[Index];
		if (Slot.bRequired || !IsUsable(Slot) || IsHeld(Index)) { continue; }
		// A retail-first room's minimum sizes the fallback for an unlit copy.
		// Count only lights gathered before placing slots, never the first pocket of a pair.
		if (Room.bRetailLightsFirst && !Lights.IsEmpty())
		{
			Result.States[Index] = EAcLightSlotState::Suppressed;
			continue;
		}
		if (Result.LightCount >= Minimum) { continue; }
		if (IsSuppressed(Slot)) { Result.States[Index] = EAcLightSlotState::Suppressed; }
		else if (IsBlocked(Slot)) { Result.States[Index] = EAcLightSlotState::Blocked; }
		else
		{
			Result.States[Index] = EAcLightSlotState::Lit;
			++Result.LightCount;
		}
	}
	return Result;
}

bool AcPrefabLightSlots::IsBlockingProp(const FBox& Prop, EAcLightSlotKind Kind)
{
	const FVector Size = Prop.GetSize();
	return Prop.IsValid && Size.Z >= MinBlockingPropHeightCm &&
		(Kind == EAcLightSlotKind::MineHoistLantern || Size.X * Size.Y <= MaxBlockingPropFootprintCm2);
}

const TCHAR* AcPrefabLightSlots::StateName(EAcLightSlotState State)
{
	switch (State)
	{
	case EAcLightSlotState::Lit: return TEXT("lit");
	case EAcLightSlotState::Suppressed: return TEXT("suppressed");
	case EAcLightSlotState::Blocked: return TEXT("blocked");
	case EAcLightSlotState::NotNeeded: return TEXT("not_needed");
	}
	return TEXT("unknown");
}

static bool AcHasSorted(TConstArrayView<uint32> Sorted, uint32 Value)
{
	return Algo::BinarySearch(Sorted, Value) != INDEX_NONE;
}

bool FAcLightRoomFinishCell::Matches(uint32 InShapeKey, TConstArrayView<uint32> CellSurfaces) const
{
	if (InShapeKey != ShapeKey) { return false; }
	for (const uint32 Surface : Surfaces)
	{
		if (!CellSurfaces.Contains(Surface)) { return false; }
	}
	for (const uint32 Surface : CellSurfaces)
	{
		if (AcHasSorted(Without, Surface)) { return false; }
	}
	return true;
}

bool AcPrefabLightSlots::CanMatchOneCell(const FAcLightRoomFinishCell& A, const FAcLightRoomFinishCell& B)
{
	if (A.ShapeKey != B.ShapeKey) { return false; }
	// A cell carrying both rules' required surfaces matches both, unless one excludes what the other needs.
	for (const uint32 Surface : A.Surfaces)
	{
		if (AcHasSorted(B.Without, Surface)) { return false; }
	}
	for (const uint32 Surface : B.Surfaces)
	{
		if (AcHasSorted(A.Without, Surface)) { return false; }
	}
	return true;
}

bool AcPrefabLightSlots::GroupFinishCopy(const FAcLightRoom& Room, uint32 Anchor,
	TFunctionRef<bool(uint32 FullCellId, FFinishCellData& OutCell)> FindCell, TSet<uint32>& OutCells)
{
	OutCells.Reset();
	if (Room.FinishCells.IsEmpty()) { return false; }
	FFinishCellData Cell;
	if (!FindCell(Anchor, Cell) || !Room.FinishCells[0].Matches(Cell.ShapeKey, Cell.Surfaces)) { return false; }
	TBitArray<> Covered(false, Room.FinishCells.Num());
	Covered[0] = true;
	TArray<uint32, TInlineAllocator<16>> Open = { Anchor };
	OutCells.Add(Anchor);
	while (!Open.IsEmpty())
	{
		FFinishCellData Current;
		if (!FindCell(Open.Pop(EAllowShrinking::No), Current)) { continue; }
		for (const uint32 Neighbour : Current.Neighbours)
		{
			FFinishCellData Next;
			if (OutCells.Contains(Neighbour) || !FindCell(Neighbour, Next) ||
				Room.FinishCells[0].Matches(Next.ShapeKey, Next.Surfaces))
			{
				continue;
			}
			const int32 Member = Room.FinishCells.IndexOfByPredicate([&Next](const FAcLightRoomFinishCell& Finish)
			{
				return Finish.Matches(Next.ShapeKey, Next.Surfaces);
			});
			if (Member == INDEX_NONE) { continue; }
			Covered[Member] = true;
			OutCells.Add(Neighbour);
			Open.Add(Neighbour);
		}
	}
	if (Covered.Find(false) != INDEX_NONE)
	{
		OutCells.Reset();
		return false;
	}
	return true;
}

bool AcPrefabLightSlots::ReadHexId(const FString& Text, uint32& OutId)
{
	FString Digits = Text;
	if (Digits.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase)) { Digits.RightChopInline(2); }
	if (Digits.IsEmpty() || Digits.Len() > 8) { return false; }
	for (const TCHAR Character : Digits)
	{
		if (!FChar::IsHexDigit(Character)) { return false; }
	}
	OutId = static_cast<uint32>(FCString::Strtoui64(*Digits, nullptr, 16));
	return true;
}

static bool ReadAcVector(const FJsonObject& Object, const TCHAR* Field, FVector& OutVector)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object.TryGetArrayField(Field, Values) || Values->Num() != 3) { return false; }
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		double Value = 0.0;
		if (!(*Values)[Axis]->TryGetNumber(Value) || !FMath::IsFinite(Value)) { return false; }
		OutVector[Axis] = Value;
	}
	return true;
}

bool AcPrefabLightSlots::ReadSlot(const FJsonObject& Object, FAcLightSlot& OutSlot, FString& OutError, bool bNeedsLocation)
{
	FString Kind;
	if (!Object.TryGetStringField(TEXT("id"), OutSlot.Id) || OutSlot.Id.IsEmpty() ||
		!Object.TryGetStringField(TEXT("kind"), Kind))
	{
		OutError = TEXT("slot needs an id and a kind");
		return false;
	}
	if (Kind == TEXT("wall_torch")) { OutSlot.Kind = EAcLightSlotKind::WallTorch; }
	else if (Kind == TEXT("oil_lamp")) { OutSlot.Kind = EAcLightSlotKind::PassageOilLamp; }
	else if (Kind == TEXT("mine_lantern")) { OutSlot.Kind = EAcLightSlotKind::MineLantern; }
	else if (Kind == TEXT("mine_bracket")) { OutSlot.Kind = EAcLightSlotKind::MineBracketLantern; }
	else if (Kind == TEXT("mine_hoist")) { OutSlot.Kind = EAcLightSlotKind::MineHoistLantern; }
	else if (Kind == TEXT("quartz_pocket") || Kind == TEXT("ceiling_quartz")) { OutSlot.Kind = EAcLightSlotKind::QuartzPocket; }
	else if (Kind == TEXT("fixture")) { OutSlot.Kind = EAcLightSlotKind::Fixture; }
	else
	{
		OutError = FString::Printf(TEXT("slot %s: unknown kind %s"), *OutSlot.Id, *Kind);
		return false;
	}
	Object.TryGetNumberField(TEXT("priority"), OutSlot.Priority);
	FVector Location = FVector::ZeroVector;
	if ((bNeedsLocation || Object.HasField(TEXT("location"))) && !ReadAcVector(Object, TEXT("location"), Location))
	{
		OutError = FString::Printf(TEXT("slot %s: location must be three numbers"), *OutSlot.Id);
		return false;
	}
	double Yaw = 0.0;
	Object.TryGetNumberField(TEXT("yaw"), Yaw);
	// Quartz grows out along local +Y. Lay its root plane against the vault and aim its glow down.
	OutSlot.bCeilingQuartz = Kind == TEXT("ceiling_quartz");
	const double Roll = OutSlot.bCeilingQuartz ? 90.0 : 0.0;
	OutSlot.Mount = FTransform(FRotator(0.0, Yaw, Roll), Location);
	if (OutSlot.Kind == EAcLightSlotKind::Fixture)
	{
		FString Setup;
		if (!Object.TryGetStringField(TEXT("setup"), Setup) || !AcPrefabLightSlots::ReadHexId(Setup, OutSlot.FixtureSetup) ||
			(OutSlot.FixtureSetup >> 24) != 0x02)
		{
			OutError = FString::Printf(TEXT("slot %s: a fixture needs a 0x02 setup"), *OutSlot.Id);
			return false;
		}
	}
	OutSlot.Clearance = OutSlot.Kind == EAcLightSlotKind::WallTorch ? AcWallTorchClearance : AcFixtureClearance;
	if (OutSlot.Kind == EAcLightSlotKind::MineLantern)
	{
		OutSlot.Mount.SetScale3D(FVector(.80));
		OutSlot.Clearance = FBox(FVector(-32., -32., -85.), FVector(32., 32., 8.));
	}
	if (OutSlot.Kind == EAcLightSlotKind::MineBracketLantern)
	{
		OutSlot.Mount.SetScale3D(FVector(.90));
		OutSlot.Clearance = FBox(FVector(-24., -63., -60.), FVector(24., 24., 22.));
	}
	if (OutSlot.Kind == EAcLightSlotKind::MineHoistLantern)
	{
		OutSlot.Mount.SetScale3D(FVector(1.30));
		// Include the pull eye's arc under the breeze and spell wakes.
		OutSlot.Clearance = FBox(FVector(-52., -54., -113.), FVector(70., 54., 174.));
	}
	if (OutSlot.Kind == EAcLightSlotKind::PassageOilLamp)
	{
		OutSlot.bStoryTorch = true;
		OutSlot.Clearance = FBox(FVector(-28, -20, 28), FVector(28, 40, 66));
	}
	const TSharedPtr<FJsonObject>* Clearance = nullptr;
	if (Object.TryGetObjectField(TEXT("clearance"), Clearance))
	{
		FVector Min = FVector::ZeroVector;
		FVector Max = FVector::ZeroVector;
		if (!ReadAcVector(**Clearance, TEXT("min"), Min) || !ReadAcVector(**Clearance, TEXT("max"), Max) ||
			Min.X > Max.X || Min.Y > Max.Y || Min.Z > Max.Z)
		{
			OutError = FString::Printf(TEXT("slot %s: clearance needs min <= max"), *OutSlot.Id);
			return false;
		}
		OutSlot.Clearance = FBox(Min, Max);
	}
	double Covers = AcDefaultCoversCm;
	Object.TryGetNumberField(TEXT("covers_cm"), Covers);
	OutSlot.CoversCm = static_cast<float>(FMath::Max(Covers, 0.0));
	if (const TSharedPtr<FJsonValue> CoversChandelier = Object.TryGetField(TEXT("covers_chandelier_cm")))
	{
		if (CoversChandelier->Type != EJson::Number || CoversChandelier->AsNumber() < 0.0)
		{
			OutError = FString::Printf(TEXT("slot %s: covers_chandelier_cm must be a distance in centimetres"), *OutSlot.Id);
			return false;
		}
		OutSlot.CoversChandelierCm = static_cast<float>(CoversChandelier->AsNumber());
	}
	Object.TryGetBoolField(TEXT("required"), OutSlot.bRequired);
	// The JSON type itself: TryGetBoolField would take the string "false" as false, as Python would not.
	if (const TSharedPtr<FJsonValue> Gloomy = Object.TryGetField(TEXT("gloomy")))
	{
		if (Gloomy->Type != EJson::Boolean)
		{
			OutError = FString::Printf(TEXT("slot %s: gloomy must be true or false"), *OutSlot.Id);
			return false;
		}
		OutSlot.bGloomy = Gloomy->AsBool();
	}
	if (const TSharedPtr<FJsonValue> Rock = Object.TryGetField(TEXT("rock")))
	{
		if (Rock->Type != EJson::Boolean || (Rock->AsBool() && OutSlot.Kind != EAcLightSlotKind::WallTorch))
		{
			OutError = FString::Printf(TEXT("slot %s: rock is true or false, and only a wall torch is held from rock"), *OutSlot.Id);
			return false;
		}
		OutSlot.bRock = Rock->AsBool();
	}
	if (const TSharedPtr<FJsonValue> Broad = Object.TryGetField(TEXT("broad_chandelier")))
	{
		if (Broad->Type != EJson::Boolean || OutSlot.Kind != EAcLightSlotKind::Fixture ||
			AcAuthoredProp::Role(OutSlot.FixtureSetup) != AcAuthoredProp::ERole::Chandelier)
		{
			OutError = FString::Printf(TEXT("slot %s: broad_chandelier requires a chandelier fixture and a boolean"), *OutSlot.Id);
			return false;
		}
		OutSlot.bBroadChandelier = Broad->AsBool();
	}
	if (const TSharedPtr<FJsonValue> Chain = Object.TryGetField(TEXT("chain")))
	{
		if (Chain->Type != EJson::String || OutSlot.Kind != EAcLightSlotKind::Fixture ||
			AcAuthoredProp::Role(OutSlot.FixtureSetup) != AcAuthoredProp::ERole::Chandelier ||
			!AcChandelierChain::Parse(Chain->AsString(), OutSlot.Chain))
		{
			OutError = FString::Printf(TEXT("slot %s: expected a chandelier with a short, medium, long or extra-long chain"), *OutSlot.Id);
			return false;
		}
	}
	if (const TSharedPtr<FJsonValue> Fixing = Object.TryGetField(TEXT("fixing")))
	{
		if (!ReadFixing(*Fixing, OutSlot.FixtureSetup, OutSlot.Fixing))
		{
			OutError = FString::Printf(TEXT("slot %s: fixing is bracket, chain or ceiling_chain, on a wall lantern fixture"), *OutSlot.Id);
			return false;
		}
	}
	if (const TSharedPtr<FJsonValue> Warm = Object.TryGetField(TEXT("warm")))
	{
		if (Warm->Type != EJson::Boolean || AcAuthoredProp::Role(OutSlot.FixtureSetup) != AcAuthoredProp::ERole::WallLantern)
		{
			OutError = FString::Printf(TEXT("slot %s: warm is true or false, on a wall lantern fixture"), *OutSlot.Id);
			return false;
		}
		OutSlot.bWarm = Warm->AsBool();
	}
	return true;
}

bool AcPrefabLightSlots::ReadFixing(const FJsonValue& Value, uint32 SetupId, EAcLanternFixing& OutFixing)
{
	if (Value.Type != EJson::String || AcAuthoredProp::Role(SetupId) != AcAuthoredProp::ERole::WallLantern) { return false; }
	const FString Name = Value.AsString();
	OutFixing = Name == TEXT("bracket") ? EAcLanternFixing::Bracket : Name == TEXT("chain") ? EAcLanternFixing::Chain
		: Name == TEXT("ceiling_chain") ? EAcLanternFixing::CeilingChain : EAcLanternFixing::None;
	return OutFixing != EAcLanternFixing::None;
}

static bool ReadAcSurfaceSet(const FJsonObject& Object, const TCHAR* Field, bool bRequired, TArray<uint32>& OutSet)
{
	OutSet.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	// Absent is an empty set (when allowed); present but not a list is malformed.
	if (!Object.HasField(Field)) { return !bRequired; }
	if (!Object.TryGetArrayField(Field, Values)) { return false; }
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		uint32 Surface = 0;
		if (Value->Type != EJson::String || !AcPrefabLightSlots::ReadHexId(Value->AsString(), Surface) || OutSet.Contains(Surface)) { return false; }
		OutSet.Add(Surface);
	}
	OutSet.Sort();
	return !bRequired || !OutSet.IsEmpty();
}

bool AcPrefabLightSlots::ReadFinishCell(const FJsonObject& Object, FAcLightRoomFinishCell& OutCell, FString& OutError)
{
	FString Shape;
	OutCell = FAcLightRoomFinishCell();
	if (!Object.TryGetStringField(TEXT("shape"), Shape) || !AcPrefabLightSlots::ReadHexId(Shape, OutCell.ShapeKey) ||
		!ReadAcSurfaceSet(Object, TEXT("surfaces"), true, OutCell.Surfaces) ||
		!ReadAcSurfaceSet(Object, TEXT("without"), false, OutCell.Without))
	{
		OutError = TEXT("a finish cell needs a shape and its surfaces (and optionally the surfaces it is without), each once");
		return false;
	}
	for (const uint32 Surface : OutCell.Surfaces)
	{
		if (OutCell.Without.Contains(Surface))
		{
			OutError = FString::Printf(TEXT("finish cell 0x%08X both needs and excludes 0x%08X"), OutCell.ShapeKey, Surface);
			return false;
		}
	}
	return true;
}

bool AcPrefabLightSlots::ReadExposure(const FJsonObject& Room, FAcRoomExposure& OutExposure, FString& OutError)
{
	OutExposure = FAcRoomExposure();
	const TSharedPtr<FJsonValue> Value = Room.TryGetField(TEXT("exposure"));
	if (!Value) { return true; }
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Value->TryGetObject(Object))
	{
		OutError = TEXT("exposure must be an object");
		return false;
	}
	auto Read = [&Object, &OutError](const TCHAR* Field, double Min, double Max, TOptional<float>& OutValue)
	{
		const TSharedPtr<FJsonValue> Number = (*Object)->TryGetField(Field);
		if (!Number) { return true; }
		if (Number->Type != EJson::Number || !FMath::IsFinite(Number->AsNumber()) ||
			Number->AsNumber() < Min || Number->AsNumber() > Max)
		{
			OutError = FString::Printf(TEXT("exposure %s must be a number from %g to %g"), Field, Min, Max);
			return false;
		}
		OutValue = static_cast<float>(Number->AsNumber());
		return true;
	};
	if (!Read(TEXT("range_ev"), 0.0, 4.0, OutExposure.RangeEV) || !Read(TEXT("bias_ev"), -4.0, 4.0, OutExposure.BiasEV))
	{
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : (*Object)->Values)
	{
		if (Field.Key != TEXT("range_ev") && Field.Key != TEXT("bias_ev"))
		{
			OutError = FString::Printf(TEXT("exposure has no field %s"), *Field.Key);
			return false;
		}
	}
	return true;
}

bool AcPrefabLightSlots::ReadRoom(const FJsonObject& Object, const FString& Prefab, const FString& Name, FAcLightRoom& OutRoom,
	FString& OutError)
{
	OutRoom = FAcLightRoom();
	OutRoom.Prefab = Prefab;
	OutRoom.Name = Name;
	const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* FinishCells = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
	// A building room lists its cell shapes; a dungeon room the shape and finish of each cell.
	if (Name.IsEmpty() || Object.HasField(TEXT("cells")) == Object.HasField(TEXT("finish_cells")) ||
		(Object.HasField(TEXT("cells")) && !Object.TryGetArrayField(TEXT("cells"), Cells)) ||
		(Object.HasField(TEXT("finish_cells")) && !Object.TryGetArrayField(TEXT("finish_cells"), FinishCells)) ||
		!Object.TryGetNumberField(TEXT("minimum"), OutRoom.Minimum) ||
		!Object.TryGetArrayField(TEXT("slots"), Slots) || OutRoom.Minimum < 0)
	{
		OutError = FString::Printf(TEXT("%s: a room needs a name, cells or finish_cells (not both), a minimum and slots"), *Prefab);
		return false;
	}
	if (FinishCells)
	{
		for (const TSharedPtr<FJsonValue>& FinishValue : *FinishCells)
		{
			const TSharedPtr<FJsonObject>* FinishObject = nullptr;
			FAcLightRoomFinishCell& Finish = OutRoom.FinishCells.AddDefaulted_GetRef();
			if (!FinishValue->TryGetObject(FinishObject) || !AcPrefabLightSlots::ReadFinishCell(**FinishObject, Finish, OutError))
			{
				OutError = FString::Printf(TEXT("%s/%s: %s"), *Prefab, *Name, *OutError);
				return false;
			}
		}
		// Within a room no cell may match two finish cells: traversal stops at anchors, and a cell covers one
		// finish cell (one finish cell already matches any number).
		bool bOverlaps = OutRoom.FinishCells.IsEmpty();
		for (int32 First = 0; First < OutRoom.FinishCells.Num(); ++First)
		{
			for (int32 Second = First + 1; Second < OutRoom.FinishCells.Num(); ++Second)
			{
				bOverlaps |= AcPrefabLightSlots::CanMatchOneCell(OutRoom.FinishCells[First], OutRoom.FinishCells[Second]);
			}
		}
		if (bOverlaps)
		{
			OutError = FString::Printf(TEXT("%s/%s: finish_cells needs cells no one cell matches two of, and a first cell no cell matches together with another room's first cell (exclude a surface one needs)"),
				*Prefab, *Name);
			return false;
		}
	}
	if (!AcPrefabLightSlots::ReadExposure(Object, OutRoom.Exposure, OutError))
	{
		OutError = FString::Printf(TEXT("%s/%s: %s"), *Prefab, *Name, *OutError);
		return false;
	}
	if (OutRoom.Exposure.IsSet() && OutRoom.FinishCells.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s/%s: only a dungeon room (finish_cells) takes an exposure"), *Prefab, *Name);
		return false;
	}
	if (const TSharedPtr<FJsonValue> GloomyValue = Object.TryGetField(TEXT("gloomy_minimum")))
	{
		const double GloomyMinimum = GloomyValue->Type == EJson::Number ? GloomyValue->AsNumber() : -1.0;
		if (GloomyMinimum < 0.0 || GloomyMinimum > static_cast<double>(MAX_int32) ||
			GloomyMinimum != FMath::FloorToDouble(GloomyMinimum))
		{
			OutError = FString::Printf(TEXT("%s/%s: gloomy_minimum must be a whole number, not negative"), *Prefab, *Name);
			return false;
		}
		OutRoom.GloomyMinimum = static_cast<int32>(GloomyMinimum);
	}
	for (const TSharedPtr<FJsonValue>& Cell : Cells ? *Cells : TArray<TSharedPtr<FJsonValue>>())
	{
		uint32 Shape = 0;
		if (!AcPrefabLightSlots::ReadHexId(Cell->AsString(), Shape) || OutRoom.CellShapes.Contains(Shape))
		{
			OutError = FString::Printf(TEXT("%s/%s: bad or repeated cell %s"), *Prefab, *Name, *Cell->AsString());
			return false;
		}
		OutRoom.CellShapes.Add(Shape);
	}
	for (const TSharedPtr<FJsonValue>& SlotValue : *Slots)
	{
		const TSharedPtr<FJsonObject>* SlotObject = nullptr;
		FAcLightSlot Slot;
		if (!SlotValue->TryGetObject(SlotObject) || !AcPrefabLightSlots::ReadSlot(**SlotObject, Slot, OutError))
		{
			OutError = FString::Printf(TEXT("%s/%s: %s"), *Prefab, *Name, *OutError);
			return false;
		}
		if (OutRoom.Slots.ContainsByPredicate([&Slot](const FAcLightSlot& Other) { return Other.Id == Slot.Id; }))
		{
			OutError = FString::Printf(TEXT("%s/%s: repeated slot %s"), *Prefab, *Name, *Slot.Id);
			return false;
		}
		if (Slot.Kind == EAcLightSlotKind::QuartzPocket && Prefab == TEXT("EarthTunnel") && Name.StartsWith(TEXT("gray-chamber-")))
		{
			Slot.bChamberQuartz = true;
			// Grow along the bank, keeping the walkable side (+Y) unchanged. Only the
			// overhead seam grows out of the rock. The clearance follows the mount.
			const double Width = Name == TEXT("gray-chamber-corner") ? 1.85 : 2.65;
			Slot.Mount.SetScale3D(Slot.bCeilingQuartz ? FVector(2.8, 2., 2.) : FVector(Width, 1., 1.55));
		}
		OutRoom.Slots.Add(MoveTemp(Slot));
	}
	return true;
}

bool FAcPrefabLightTable::AddRoom(FAcLightRoom Room, FString& OutError)
{
	for (const uint32 Shape : Room.CellShapes)
	{
		if (RoomByShape.Contains(Shape))
		{
			OutError = FString::Printf(TEXT("%s/%s: bad or repeated cell 0x%08X"), *Room.Prefab, *Room.Name, Shape);
			return false;
		}
	}
	// The anchor starts a copy wherever it matches, so no cell it matches may match another room's anchor.
	if (!Room.FinishCells.IsEmpty())
	{
		const int32* Winner = FinishRoomIndices.FindByPredicate([this, &Room](int32 Index)
			{
				return AcPrefabLightSlots::CanMatchOneCell(Room.FinishCells[0], Rooms[Index].FinishCells[0]);
			});
		if (Winner)
		{
			// Name the room that keeps the anchor too, so the author knows which selector to make disjoint.
			OutError = FString::Printf(TEXT("%s/%s: its first cell (shape 0x%08X) can match the same cell as %s/%s's first cell, which keeps it (exclude a surface the other needs)"),
				*Room.Prefab, *Room.Name, Room.FinishCells[0].ShapeKey, *Rooms[*Winner].Prefab, *Rooms[*Winner].Name);
			return false;
		}
	}
	// A copy of a room is keyed by its prefab and name, so two rooms of one prefab need two names.
	if (Rooms.ContainsByPredicate([&Room](const FAcLightRoom& Other) { return Other.Prefab == Room.Prefab && Other.Name == Room.Name; }))
	{
		OutError = FString::Printf(TEXT("%s: repeated room %s"), *Room.Prefab, *Room.Name);
		return false;
	}
	const int32 Index = Rooms.Add(MoveTemp(Room));
	for (const uint32 Shape : Rooms[Index].CellShapes) { RoomByShape.Add(Shape, Index); }
	if (!Rooms[Index].FinishCells.IsEmpty()) { FinishRoomIndices.Add(Index); }
	return true;
}

bool FAcPrefabLightTable::LoadFromString(const FString& Json, FString& OutError)
{
	Rooms.Reset();
	RoomByShape.Reset();
	FinishRoomIndices.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	FString Schema;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != AcPrefabLightSlotsSchema)
	{
		OutError = TEXT("not a prefab light slot table");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Prefabs = nullptr;
	if (!Root->TryGetArrayField(TEXT("prefabs"), Prefabs))
	{
		OutError = TEXT("missing prefabs");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& PrefabValue : *Prefabs)
	{
		const TSharedPtr<FJsonObject>* Prefab = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* RoomValues = nullptr;
		FString PrefabName;
		if (!PrefabValue->TryGetObject(Prefab) || !(*Prefab)->TryGetStringField(TEXT("name"), PrefabName) ||
			!(*Prefab)->TryGetArrayField(TEXT("rooms"), RoomValues))
		{
			OutError = TEXT("a prefab needs a name and rooms");
			return false;
		}
		// The interior light pass rewrites only generated prefabs (#3091): a marker that is not a
		// boolean would make that call ambiguous, so the table refuses it.
		const TSharedPtr<FJsonValue> Generated = (*Prefab)->TryGetField(TEXT("generated"));
		if (Generated && Generated->Type != EJson::Boolean)
		{
			OutError = FString::Printf(TEXT("%s: generated must be true or false"), *PrefabName);
			return false;
		}
		for (const TSharedPtr<FJsonValue>& RoomValue : *RoomValues)
		{
			const TSharedPtr<FJsonObject>* RoomObject = nullptr;
			FString RoomName;
			FAcLightRoom Room;
			if (!RoomValue->TryGetObject(RoomObject) || !(*RoomObject)->TryGetStringField(TEXT("name"), RoomName))
			{
				OutError = FString::Printf(TEXT("%s: a room needs a name, cells or finish_cells (not both), a minimum and slots"),
					*PrefabName);
				return false;
			}
			if (!AcPrefabLightSlots::ReadRoom(**RoomObject, PrefabName, RoomName, Room, OutError) || !AddRoom(MoveTemp(Room), OutError))
			{
				return false;
			}
		}
	}
	return true;
}

FString FAcPrefabLightTable::ShippedPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	return Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Lighting"),
		TEXT("prefab_light_slots_v1.json")) : FString{};
}

bool FAcPrefabLightTable::LoadShipped(FString& OutError)
{
	const FString Path = ShippedPath();
	FString Json;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
	{
		OutError = TEXT("missing prefab light slot table");
		return false;
	}
	return LoadFromString(Json, OutError);
}

const FAcLightRoom* FAcPrefabLightTable::FindRoom(uint32 ShapeKey) const
{
	const int32* Index = RoomByShape.Find(ShapeKey);
	return Index ? &Rooms[*Index] : nullptr;
}

const FAcLightSlot* FAcPrefabLightTable::FindLanternHold(uint32 ShapeKey, const FVector& Location) const
{
	// The furthest of the tavern's retail lanterns stands 47 cm from its slot, in any copy.
	constexpr double ReachCm = 60.0;
	const FAcLightRoom* Room = ShapeKey >> 16 == 0x034E ? FindRoom(ShapeKey) : nullptr;
	return Room ? Room->Slots.FindByPredicate([&Location](const FAcLightSlot& Slot)
	{
		return Slot.Fixing != EAcLanternFixing::None && FVector::Distance(Slot.Mount.GetLocation(), Location) <= ReachCm;
	}) : nullptr;
}

const FAcLightRoom* FAcPrefabLightTable::FindFinishAnchor(uint32 ShapeKey, TConstArrayView<uint32> Surfaces) const
{
	for (const int32 Index : FinishRoomIndices)
	{
		if (Rooms[Index].FinishCells[0].Matches(ShapeKey, Surfaces)) { return &Rooms[Index]; }
	}
	return nullptr;
}

int32 FAcPrefabLightTable::IndexOf(const FAcLightRoom& Room) const
{
	return Rooms.IsEmpty() ? INDEX_NONE : static_cast<int32>(&Room - Rooms.GetData());
}

/** The process-wide tables: the slot table as loaded (or as the slot editor previews it), the rooms the dungeon
 *  recipes light, and what the runtime reads, the two together. */
struct FAcPrefabLightTables
{
	FAcPrefabLightTable Base;
	TArray<FAcLightRoom> RecipeRooms;
	FAcPrefabLightTable Active;

	void Rebuild()
	{
		Active = Base;
		for (const FAcLightRoom& Room : RecipeRooms)
		{
			// The table's own rooms are added first and keep their cells: a hand-placed room overrides a recipe's.
			FString Error;
			if (!Active.AddRoom(Room, Error))
			{
				UE_LOG(LogAcBridge, Warning, TEXT("Recipe light room left out (the slot table's rooms win): %s"), *Error);
			}
		}
	}
};

static FAcPrefabLightTables& AcShippedTables()
{
	static FAcPrefabLightTables Tables = []
	{
		FAcPrefabLightTables Loaded;
		FString Error;
		if (!Loaded.Base.LoadShipped(Error))
		{
			// The legacy torches stay with their owners when no table loads, so nothing goes dark.
			UE_LOG(LogAcBridge, Error, TEXT("Prefab light slots unavailable: %s"), *Error);
			Loaded.Base = FAcPrefabLightTable();
		}
		Loaded.Rebuild();
		return Loaded;
	}();
	return Tables;
}

const FAcPrefabLightTable& FAcPrefabLightTable::Shipped()
{
	return AcShippedTables().Active;
}

void FAcPrefabLightTable::ReplaceShipped(FAcPrefabLightTable Table)
{
	FAcPrefabLightTables& Tables = AcShippedTables();
	Tables.Base = MoveTemp(Table);
	Tables.Rebuild();
}

void FAcPrefabLightTable::SetRecipeRooms(TArray<FAcLightRoom> Rooms)
{
	FAcPrefabLightTables& Tables = AcShippedTables();
	Tables.RecipeRooms = MoveTemp(Rooms);
	Tables.Rebuild();
}
