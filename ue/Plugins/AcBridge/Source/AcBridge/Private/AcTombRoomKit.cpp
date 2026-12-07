#include "AcTombRoomKit.h"
#include "AcTombWallJoints.h"
#include "AcTombAtmosphere.h"
#include "Engine/World.h"
#include "NiagaraSystem.h"
#include "Materials/MaterialParameterCollection.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcAuthoredPropComponent.h"
#include "AcChandelierChain.h"
#include "AcDungeonDressing.h"
#include "AcDungeonSpaces.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcPrefabLightSlotComponent.h"
#include "AcRetiredMarkers.h"
#include "AcRiverstonePassageFit.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcFrameMath.h"
#include "Util/AcMeshCollision.h"

FSoftObjectPath UAcTombRoomKit::AssetPath()
{
	return FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead/DA_TombRoom.DA_TombRoom"));
}

FSoftObjectPath UAcTombRoomKit::PassagePath()
{
	return FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead/Passage/DA_RiverstonePassage.DA_RiverstonePassage"));
}

// The paving, timber ceiling and upper masonry are the common finishes of the
// story kit. This is only the streaming prefilter; attachment checks every slot.
bool UAcTombRoomKit::MayHaveStoryFit(const FAcEnvCell& Cell)
{
	return Cell.Surfaces.ContainsByPredicate([](uint32 Surface)
	{
		return Surface == 0x08000174 || Surface == 0x0800045b || Surface == 0x080004ad || Surface == 0x080004ae;
	});
}

// A repeated bay may have the same immediate neighbors as its mirror or the next
// bay along the nave. Follow corresponding portal faces to distinguish their cuts.
static int32 MatchingOpenings(const FAcEnvCell& Cell, const FAcEnvCell& Source,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TFunctionRef<const FAcEnvCell*(uint16)> FindSource,
	int32 Depth, const FAcEnvCell* Previous = nullptr)
{
	int32 Score = 0;
	for (const FAcEnvCellPortal& Opening : Cell.Portals)
	{
		const FAcEnvCell* Neighbor = FindCell(Opening.OtherCell);
		if (!Neighbor || Neighbor == Previous) { continue; }
		int32 BestOpening = 0;
		for (const FAcEnvCellPortal& Pattern : Source.Portals)
		{
			if (Pattern.PolygonId != Opening.PolygonId) { continue; }
			const FAcEnvCell* Adjacent = FindSource(Pattern.OtherCell);
			if (Adjacent && Adjacent->ShapeKey == Neighbor->ShapeKey)
			{
				const FQuat Turn = Cell.AcRot.Inverse() * Neighbor->AcRot;
				const FQuat PatternTurn = Source.AcRot.Inverse() * Adjacent->AcRot;
				const int32 Correspondence = 1 + int32(Adjacent->Surfaces == Neighbor->Surfaces) + int32(Turn.Equals(PatternTurn, .001));
				int32 OpeningScore = Correspondence << (Depth * 3);
				if (Depth > 0)
				{
					OpeningScore += MatchingOpenings(*Neighbor, *Adjacent, FindCell, FindSource, Depth - 1, &Cell);
				}
				BestOpening = FMath::Max(BestOpening, OpeningScore);
			}
		}
		Score += BestOpening;
	}
	return Score;
}

const FAcTombCell* UAcTombRoomKit::FindStoryFit(const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TFunctionRef<const FAcEnvCell*(uint16)> FindSurveyCell,
	const FAcEnvCell*& OutSource, bool* bOutHalfTurn) const
{
	OutSource = &Cell;
	if (bOutHalfTurn) { *bOutHalfTurn = false; }
	const auto Matches = [&Cell](const FAcTombCell& Fit)
	{
		return Fit.Shape == Cell.ShapeKey && Fit.Surfaces == Cell.Surfaces;
	};
	// The straight middle of a grated walk also occurs above a story wall.
	// Under a story coffer, continue the fitted wall below in its art frame.
	const AcDungeonSpaces::FCellEdges Edges = Cell.ShapeKey == 0x00c50000 ? AcDungeonSpaces::Classify(Cell) : AcDungeonSpaces::FCellEdges{};
	const FAcEnvCell* Ceiling = Edges.CeilingCell ? FindCell(Edges.CeilingCell) : nullptr;
	if (Ceiling && Ceiling->ShapeKey == 0x00ca0000)
	{
		const FAcEnvCell* Floor = FindCell(Edges.FloorCell);
		if (Floor && Floor->ShapeKey != Cell.ShapeKey && Floor->AcPos.Equals(Cell.AcPos - FVector(0, 0, 6), .05))
		{
			const FAcEnvCell* LowerSource = nullptr;
			const FAcTombCell* LowerFit = FindStoryFit(*Floor, FindCell, FindSurveyCell, LowerSource);
			if (LowerFit && LowerFit->Shape)
			{
				const uint16 UpperIndex = AcDungeonSpaces::Classify(*LowerSource).CeilingCell;
				const FAcTombCell* UpperFit = Cells.Find(UpperIndex);
				const FAcEnvCell* UpperSource = UpperFit ? FindSurveyCell(UpperIndex) : nullptr;
				if (UpperSource && Matches(*UpperFit) && UpperSource->AcPos.Equals(LowerSource->AcPos + FVector(0, 0, 6), .05))
				{
					// The two full-length solid sides admit a half-turn. Carry the lower
					// room's turn into the upper cut so its stones stay on the same side.
					const FVector TargetAxis = Cell.AcRot.UnrotateVector(Floor->AcRot.GetAxisX());
					const FVector SourceAxis = UpperSource->AcRot.UnrotateVector(LowerSource->AcRot.GetAxisX());
					const double Alignment = FVector::DotProduct(TargetAxis, SourceAxis);
					if (FMath::Abs(Alignment) > .999)
					{
						OutSource = UpperSource;
						if (bOutHalfTurn) { *bOutHalfTurn = Alignment < 0; }
						return UpperFit;
					}
				}
			}
		}
	}
	else if (const FAcTombCell* Variant = LocalVariants.Find(static_cast<int64>(AcRiverstonePassageFit::Signature(Cell))))
	{
		return Variant;
	}

	// Reuse a saved bay in its own local frame. When an arch, aisle or end bay
	// shares a shape, prefer the one with the same neighbors at its openings.
	const FAcTombCell* Best = nullptr;
	int32 BestScore = INDEX_NONE;
	int32 BestIndex = MAX_int32;
	for (const TPair<int32, FAcTombCell>& Entry : Cells)
	{
		if (!Matches(Entry.Value)) { continue; }
		const FAcEnvCell* Source = FindSurveyCell(Entry.Key);
		if (!Source) { continue; }
		// Isolated inset floor sections have no openings. Prefer the cut facing
		// the same way when the surrounding topology cannot distinguish two fits.
		const int32 Score = 2 * MatchingOpenings(Cell, *Source, FindCell, FindSurveyCell, 2)
			+ int32(Cell.AcRot.Equals(Source->AcRot, .001));
		if (Score > BestScore || (Score == BestScore && Entry.Key < BestIndex))
		{
			Best = &Entry.Value;
			BestIndex = Entry.Key;
			BestScore = Score;
			OutSource = Source;
		}
	}
	return Best;
}

// Use the native placement records so the answer is independent of actor streaming order.
static bool HasNearbyRetailLight(const FAcEnvCell& Cell, uint32 CellId, const FVector& LocalMount,
	const UAcAssetLibrary& Assets, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, uint32 ReplacedSetup = 0)
{
	constexpr double ClearanceCm = 200.0;
	FAcScenePlacement Placement{};
	Placement.AcRot = Cell.AcRot;
	Placement.AcPos = Cell.AcPos;
	const uint32 Block = CellId >> 16;
	const FVector Mount = AcUtil::PlacementWorldTransform(Block, Placement, FIntVector::ZeroValue).TransformPosition(LocalMount);
	const auto Covers = [&](const FAcEnvCell& Bay, uint32 BayId)
	{
		for (const FAcScenePlacement& Static : Bay.Statics)
		{
			if (ReplacedSetup && Static.ModelId == ReplacedSetup) { continue; }
			const uint32 Setup = AcAuthoredProp::EffectsSetup(Static.ModelId);
			const TArray<FAcLight>* Lights = Assets.SetupLightDefs.Find(Setup);
			if (!Lights || AcRetiredMarkers::IsOwned(Bay, BayId, Static, FindCell)) { continue; }
			const FTransform PlacementFrame = AcUtil::PlacementWorldTransform(Block, Static, FIntVector::ZeroValue);
			const FTransform Frame = Setup == Static.ModelId ? PlacementFrame :
				UAcAuthoredPropComponent::RestingMount(Static.ModelId) * PlacementFrame;
			for (const FAcLight& Light : *Lights)
			{
				if (Light.Type == EAcSetupLightType::Directional || Light.Intensity <= 0.f) { continue; }
				const FVector Offset = FVector(Light.AcOffset.X, -Light.AcOffset.Y, Light.AcOffset.Z) * AcUtil::AcToUe;
				if (FVector::DistSquared(Mount, Frame.TransformPosition(Offset)) <= FMath::Square(ClearanceCm)) { return true; }
				// Retail sometimes pushes the light sideways from its stand. The physical
				// fixture at that height also occupies the spot, even before its mesh streams.
				if (!Assets.IsSetupMeshEmptyByDesign(Setup) && FVector::DistSquared(Mount,
					Frame.TransformPosition(FVector(0, 0, Offset.Z))) <= FMath::Square(ClearanceCm)) { return true; }
			}
		}
		return false;
	};
	if (Covers(Cell, CellId)) { return true; }
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (Portal.OtherCell == 0xffff) { continue; }
		if (const FAcEnvCell* Neighbor = FindCell(Portal.OtherCell); Neighbor && Covers(*Neighbor, (Block << 16) | Portal.OtherCell))
		{
			return true;
		}
	}
	return false;
}

static void VisitStaticBounds(const FAcEnvCell& Cell, uint32 Block, UAcAssetLibrary& Assets,
	TFunctionRef<void(const FBox&)> Visit, uint32 ReplacedSetup = 0)
{
	FAcScenePlacement CellPlacement{};
	CellPlacement.AcRot = Cell.AcRot;
	CellPlacement.AcPos = Cell.AcPos;
	const FTransform Frame = AcUtil::PlacementWorldTransform(Block, CellPlacement, FIntVector::ZeroValue);
	for (const FAcScenePlacement& Static : Cell.Statics)
	{
		if (ReplacedSetup && Static.ModelId == ReplacedSetup) { continue; }
		if (const UStaticMesh* Mesh = Assets.ResolveStreamedMesh(Static.ModelId))
		{
			const FTransform Local = AcUtil::PlacementWorldTransform(Block, Static, FIntVector::ZeroValue).GetRelativeTransform(Frame);
			Visit(Mesh->GetBoundingBox().TransformBy(Local));
		}
	}
}

static void TryGratedRoomLamp(UStaticMeshComponent& Shell, uint32 CellId, const FAcEnvCell& Cell,
	UAcAssetLibrary& Assets, UAcEffectsDomain* Effects, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	using namespace AcDungeonSpaces;
	const FCellEdges Edges = Classify(Cell);
	if (Edges.bUnclassified || Edges.bFloorLink || !Edges.CeilingCell) { return; }
	const FAcEnvCell* Upper = FindCell(Edges.CeilingCell);
	// The 10 m walkable grate belongs to the cell above. Its native placement
	// is available even if that cell and its chandelier have not streamed yet.
	const FVector GrateCenter = Cell.AcPos + FVector(0, 0, 6);
	if (!Upper || !Upper->Statics.ContainsByPredicate([&](const FAcScenePlacement& Placement)
	{
		return Placement.ModelId == 0x02000898 && Placement.AcPos.Equals(GrateCenter, .05) &&
			FMath::IsNearlyEqual(Placement.Scale, 1.f) && Placement.AcRot.GetAxisZ().Z > .999;
	})) { return; }

	TArray<FBox> Furniture;
	VisitStaticBounds(Cell, CellId >> 16, Assets, [&](const FBox& Bounds) { Furniture.Add(Bounds); });
	for (ESide Side : {ESide::MinusX, ESide::PlusY, ESide::PlusX, ESide::MinusY})
	{
		if (Edges.Side(Side).Kind != EEdge::Solid) { continue; }
		FVector Inward = FVector::ForwardVector;
		switch (Side)
		{
		case ESide::PlusY: Inward = FVector::RightVector; break;
		case ESide::PlusX: Inward = -FVector::ForwardVector; break;
		case ESide::MinusY: Inward = -FVector::RightVector; break;
		default: break;
		}
		const FVector AcNormal(Inward.X, -Inward.Y, 0);
		if (!Cell.Patches.ContainsByPredicate([&](const FAcEnvCellPatch& Patch)
		{
			return Patch.Normal.Equals(AcNormal, .001) && FMath::IsNearlyEqual(Patch.Distance, -5., .01);
		})) { continue; }
		const FVector Along = FVector::CrossProduct(FVector::UpVector, Inward);
		for (double Station : {0., -200., 200.})
		{
			FAcLightSlot Slot;
			Slot.Id = TEXT("tomb-grate-wall-lamp");
			Slot.Kind = EAcLightSlotKind::GratedRoomOilLamp;
			Slot.bStoryTorch = true;
			// The lugs extend 17 cm behind the mount into the riverstone face.
			Slot.Mount = FTransform(FRotator(0, Inward.Rotation().Yaw - 90, 0),
				Inward * -466. + Along * Station + FVector(0, 0, 263));
			const FBox Housing = FBox(FVector(-28, -20, 28), FVector(28, 40, 66)).TransformBy(Slot.Mount);
			if (Furniture.ContainsByPredicate([&](const FBox& Bounds) { return Bounds.Intersect(Housing); }) ||
				HasNearbyRetailLight(Cell, CellId, Slot.LightLocation(), Assets, FindCell)) { continue; }
			UAcPrefabLightSlotComponent::Create(Shell, CellId, Slot, false, &Assets, Effects);
			return;
		}
	}
}

static bool IsTombGalleryEnd(const FAcEnvCell& Cell, const AcDungeonSpaces::FCellEdges& Edges,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	// A full-height closed end over the paved alcove, under a timber coffer.
	// Two ends can also meet directly to make a short room; a gallery continues through a middle bay.
	if (Cell.ShapeKey != 0x00500000 || !Edges.CeilingCell) { return false; }
	const FAcEnvCell* Floor = FindCell(Edges.FloorCell);
	const FAcEnvCell* Ceiling = FindCell(Edges.CeilingCell);
	if (!Floor || Floor->ShapeKey != 0x00440000 || !Ceiling || !Ceiling->Surfaces.Contains(0x0800045b) ||
		!Floor->AcPos.Equals(Cell.AcPos - FVector(0, 0, 6), .05) ||
		!Ceiling->AcPos.Equals(Cell.AcPos + FVector(0, 0, 6), .05)) { return false; }
	for (const AcDungeonSpaces::FSideEdge& Side : Edges.Sides)
	{
		if (Side.Kind != AcDungeonSpaces::EEdge::Open) { continue; }
		const FAcEnvCell* Next = FindCell(Side.OtherCell);
		return Next && Next->ShapeKey == 0x00c50000;
	}
	return false;
}

static void TryStoryChandelier(UStaticMeshComponent& Shell, uint32 CellId, const FAcEnvCell& Cell, bool bAuthoredMount,
	UAcAssetLibrary& Assets, UAcEffectsDomain* Effects, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	constexpr uint32 RingSetup = 0x02000081;
	const AcDungeonSpaces::FCellEdges Edges = AcDungeonSpaces::Classify(Cell);
	if (!bAuthoredMount && !Edges.bFloorLink) { return; }
	// A ceiling portal marks the join between pieces. The solid roof can be
	// several metres above that join inside the cap.
	const FAcEnvCell* Cap = Edges.CeilingCell ? FindCell(Edges.CeilingCell) : &Cell;
	if (!Cap || !FMath::IsNearlyEqual(Cap->AcPos.X, Cell.AcPos.X, .05) ||
		!FMath::IsNearlyEqual(Cap->AcPos.Y, Cell.AcPos.Y, .05)) { return; }
	const FAcEnvCellRegion* Roof = Cap->Regions.FindByPredicate([](const FAcEnvCellRegion& Region)
	{
		return Region.Kind == 2;
	});
	if (!Roof) { return; }
	const double CeilingZ = (Cap->AcPos.Z + Roof->Height - Cell.AcPos.Z) * AcUtil::AcToUe;
	const double ShortMountZ = CeilingZ - AcChandelierChain::PlateAboveMountCm;
	if (!bAuthoredMount)
	{
		// An upper bay can reuse the gallery walls while retaining its own retail ceiling mount.
		// Give that mount a slot here so an adjoining bay cannot leave this one unlit.
		const FVector Ceiling = Cell.AcPos + Cell.AcRot.RotateVector(FVector(0, 0, CeilingZ / AcUtil::AcToUe));
		const bool bHasRetailMount = Cell.Statics.ContainsByPredicate([&Ceiling](const FAcScenePlacement& Placement)
		{
			if (Placement.ModelId != RingSetup || !FMath::IsNearlyEqual(Placement.Scale, 1.f)) { return false; }
			const FVector Up = Placement.AcRot.GetNormalized().GetAxisZ();
			const FVector Plate = Placement.AcPos + Up * (AcChandelierChain::PlateAboveMountCm / AcUtil::AcToUe);
			return Up.Z > .999 && Plate.Equals(Ceiling, .05);
		});
		if (!bHasRetailMount && !IsTombGalleryEnd(Cell, Edges, FindCell)) { return; }
	}
	constexpr double HeadroomCm = 200.0;
	constexpr double IronBelowMountCm = 25.0;
	constexpr double SwingRadiusCm = 100.0;
	const double LongestMountZ = ShortMountZ - AcChandelierChain::Sections(EAcChandelierChain::Story) * AcChandelierChain::SectionCm;
	const FBox Column(FVector(-SwingRadiusCm, -SwingRadiusCm, LongestMountZ - IronBelowMountCm - HeadroomCm),
		FVector(SwingRadiusCm, SwingRadiusCm, CeilingZ));
	double MinimumMountZ = LongestMountZ;
	const auto CheckBounds = [&Column, &MinimumMountZ](const FBox& Bounds)
	{
		if (Bounds.IsValid && Bounds.Min.Z < Column.Max.Z && Bounds.Intersect(Column))
		{
			MinimumMountZ = FMath::Max(MinimumMountZ, Bounds.Max.Z + HeadroomCm + IronBelowMountCm);
		}
	};
	for (const FAcEnvCellRegion& Region : Cell.Regions)
	{
		if (Region.Kind != 1) { continue; }
		FBox Bounds(ForceInit);
		for (const FVector2D& Point : Region.Outline)
		{
			Bounds += FVector(Point.X, -Point.Y, Region.Height) * AcUtil::AcToUe;
		}
		CheckBounds(Bounds);
	}
	// These meshes have passed the streamer's readiness pass even when their
	// actors have not spawned. A zero-thickness walkable grate counts here.
	VisitStaticBounds(Cell, CellId >> 16, Assets, CheckBounds, RingSetup);
	for (EAcChandelierChain Chain : {EAcChandelierChain::Story, EAcChandelierChain::Long, EAcChandelierChain::Medium, EAcChandelierChain::Short})
	{
		const double MountZ = ShortMountZ - AcChandelierChain::Sections(Chain) * AcChandelierChain::SectionCm;
		if (MountZ < MinimumMountZ) { continue; }
		FAcLightSlot Slot;
		Slot.Id = TEXT("tomb-story-ring");
		Slot.Kind = EAcLightSlotKind::Fixture;
		Slot.FixtureSetup = RingSetup;
		Slot.Chain = Chain;
		Slot.Mount = FTransform(FVector(0, 0, MountZ));
		if (HasNearbyRetailLight(Cell, CellId, Slot.Mount.GetLocation(), Assets, FindCell, RingSetup)) { return; }
		UAcPrefabLightSlotComponent::CreateFitted(Shell, CellId, Slot, &Assets, Effects, Cell, FindCell);
		return;
	}
}

static FTransform TombCellFrame(const FAcEnvCell& Cell)
{
	const FQuat& Rotation = Cell.AcRot;
	return FTransform(FQuat(Rotation.X, -Rotation.Y, Rotation.Z, -Rotation.W).GetNormalized(),
		FVector(Cell.AcPos.X, -Cell.AcPos.Y, Cell.AcPos.Z) * AcUtil::AcToUe);
}

static FTransform TombRoomFrame(const FAcEnvCell& Source)
{
	return FTransform(FVector(7500, 10500, 0)).GetRelativeTransform(TombCellFrame(Source));
}

// The cut supplies the footprint, including holes and raised decks. Place its
// flags in the dungeon frame so changing a neighbor cannot change their phase.
static void BindFlatPaving(UStaticMeshComponent& Draw, const UStaticMeshComponent& Shell,
	const FTransform& Mount, const FTransform& CellFrame)
{
	const FTransform Field = Mount * CellFrame;
	if (Field.GetRotation().GetAxisZ().Z < .9999) { return; }
	const FBox Bounds = Draw.GetStaticMesh()->GetBoundingBox();
	const double Level = FMath::GridSnap(Bounds.Max.Z, 10.);
	if (Bounds.Min.Z < Level - 6. || Bounds.Max.Z > Level + 6.) { return; }
	UMaterialInterface* Finish = Draw.GetMaterial(0);
	FLinearColor Default;
	if (!Finish || !Finish->GetVectorParameterValue(FMaterialParameterInfo(TEXT("FieldU")), Default)) { return; }
	if (UMaterialInstanceDynamic* Paving = Draw.CreateAndSetMaterialInstanceDynamic(0))
	{
		const FVector X = Field.TransformVector(FVector::ForwardVector);
		const FVector Y = Field.TransformVector(FVector::RightVector);
		const FVector Origin = Field.GetLocation();
		Paving->SetVectorParameterValue(TEXT("FieldU"), FLinearColor(Origin.X, X.X, Y.X, 0));
		Paving->SetVectorParameterValue(TEXT("FieldV"), FLinearColor(Origin.Y, X.Y, Y.Y, 0));
		const FVector CellOrigin = CellFrame.GetLocation();
		const FVector CellAxis = CellFrame.GetRotation().GetAxisX();
		Paving->SetVectorParameterValue(TEXT("PavingCell"), FLinearColor(CellOrigin.X, CellOrigin.Y,
			FMath::Atan2(CellAxis.Y, CellAxis.X), 0));
		Paving->SetScalarParameterValue(TEXT("FloorLevel"), Level);
		// The native shell is slightly inset. A continuous floor needs the
		// nominal footprint even when the donor is offset from the cell origin.
		Draw.SetWorldTransform(Mount * FTransform(Shell.GetComponentQuat(), Shell.GetComponentLocation()));
		Draw.ComponentTags.Add(TEXT("MattekarTombSharedPaving"));
	}
}

UAcTombRoomKit::EAttachResult UAcTombRoomKit::Attach(UStaticMeshComponent& Shell, uint32 CellId, const FAcEnvCell& Cell,
	const TMap<FName, int32>& Slots, UAcAssetLibrary* Assets, UAcEffectsDomain* Effects,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TFunctionRef<const FAcEnvCell*(uint16)> FindSurveyCell,
	FName PassageRole)
{
	const UAcTombRoomKit* Kit = Cast<UAcTombRoomKit>((PassageRole.IsNone() ? AssetPath() : PassagePath()).ResolveObject());
	if (!Kit || !Kit->Hidden) { return EAttachResult::Unmatched; }
	const FAcTombPassageRecipe* Passage = Kit->Passages.Find(PassageRole);
	if (PassageRole == TEXT("ForkThreshold") || PassageRole == TEXT("RampThreshold"))
	{
		// Both use the outer portal's frame. Older kits still have the ordinary reveal.
		PassageRole = TEXT("Threshold");
		if (!Passage)
		{
			Passage = Kit->Passages.Find(PassageRole);
		}
	}
	const FAcEnvCell* Source = &Cell;
	bool bHalfTurn = false;
	const FAcTombCell* Fit = PassageRole.IsNone() ? Kit->FindStoryFit(Cell, FindCell, FindSurveyCell, Source, &bHalfTurn) : nullptr;
	if (!Passage && !Fit) { return EAttachResult::Unmatched; }
	if (UAcDungeonDressing::RoomUsesGreyMasonry(Cell, FindCell))
	{
		return EAttachResult::Unmatched;
	}
	if (Passage && !Passage->OilLamps.IsEmpty() && (!Kit->OilLamp || !Kit->OilWicks)) { return EAttachResult::Unmatched; }
	const FAcTombPassageRecipe* Gallery = nullptr;
	if (Fit && Cell.ShapeKey == 0x00bd0000)
	{
		// A divider between the two paved corner cuts needs the middle strip
		// of their floor and entry wall. Its opposite wall still faces the aisle.
		const auto MeetsCorner = [&](uint16 Polygon, int32 CornerCut, const FVector& Axis)
		{
			const FAcEnvCellPortal* Opening = Cell.Portals.FindByPredicate(
				[Polygon](const FAcEnvCellPortal& Portal) { return Portal.PolygonId == Polygon; });
			const FAcEnvCell* Corner = Opening ? FindCell(Opening->OtherCell) : nullptr;
			const FAcTombCell* Expected = Kit->Cells.Find(CornerCut);
			const FAcEnvCell* CornerSource = nullptr;
			return Corner && Expected && Corner->ShapeKey == 0x00940000 &&
				Cell.AcRot.UnrotateVector(Corner->AcRot.GetAxisX()).Equals(Axis, .001) &&
				Kit->FindStoryFit(*Corner, FindCell, FindSurveyCell, CornerSource) == Expected &&
				!UAcDungeonDressing::RoomUsesGreyMasonry(*Corner, FindCell);
		};
		if (MeetsCorner(8, 0x0157, FVector::RightVector) && MeetsCorner(7, 0x0194, FVector::ForwardVector))
		{
			Gallery = Kit->Passages.Find(TEXT("GalleryBetweenCorners"));
		}
	}
	const TArray<FAcTombPiece>& BasePieces = Gallery ? Gallery->Pieces : (Passage ? Passage->Pieces : Fit->Pieces);
	TArray<FAcTombPiece> JoinedPieces;
	if (Fit && Cell.ShapeKey == 0x00940000)
	{
		// Across this end of the paved corner the shaft turns a quarter turn.
		// The other open edge can lead to an ordinary bay with continuous stone.
		const AcDungeonSpaces::FSideEdge End = AcDungeonSpaces::Classify(Cell).Side(AcDungeonSpaces::ESide::MinusY);
		const FAcEnvCell* Shaft = End.Kind == AcDungeonSpaces::EEdge::Open ? FindCell(End.OtherCell) : nullptr;
		const FAcEnvCell* ShaftSource = nullptr;
		if (Shaft && Shaft->ShapeKey == 0x00a00000 &&
			Cell.AcRot.UnrotateVector(Shaft->AcRot.GetAxisX()).Equals(FVector::RightVector, .001) &&
			Kit->FindStoryFit(*Shaft, FindCell, FindSurveyCell, ShaftSource) &&
			!UAcDungeonDressing::RoomUsesGreyMasonry(*Shaft, FindCell))
		{
			if (const FAcTombPassageRecipe* Join = Kit->Passages.Find(TEXT("CornerShaftPier")))
			{
				JoinedPieces = BasePieces;
				JoinedPieces.Append(Join->Pieces);
			}
		}
	}
	const TArray<FAcTombPiece>& Pieces = JoinedPieces.IsEmpty() ? BasePieces : JoinedPieces;
	const TArray<TObjectPtr<UMaterialInterface>>& Finishes = Passage ? Passage->Finishes : Fit->Finishes;
	if (Finishes.Num() != Cell.Surfaces.Num() ||
		Pieces.ContainsByPredicate([](const FAcTombPiece& Piece) { return !Piece.Mesh || !Piece.Finish; }))
	{
		return EAttachResult::Unmatched;
	}
	if (Shell.ComponentHasTag(TEXT("MattekarTombShell"))) { return EAttachResult::Attached; }
	FTransform RoomFrame = Passage ? Passage->ArtFrame : TombRoomFrame(*Source);
	if (bHalfTurn) { RoomFrame = RoomFrame * FTransform(FRotator(0, 180, 0)); }
	FTransform ThresholdFrame = FTransform::Identity;
	if (PassageRole == TEXT("Threshold") || PassageRole == TEXT("LeftStoryThreshold") || PassageRole == TEXT("RightStoryThreshold"))
	{
		// The authored reveal faces local AC +Y. Align every piece, including
		// the cell-local paving and cornice, to the outer portal of this reveal.
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (Portal.PolygonId == 4 && Portal.bHasBounds)
			{
				const FVector Center = (Portal.Min + Portal.Max) * 0.5;
				ThresholdFrame.SetRotation(FQuat(FVector::UpVector, FMath::Atan2(Center.X, Center.Y)));
				break;
			}
		}
	}
	// The two corner bays own their meshes independently. Join the entry and
	// return only when the neighbor will draw the matching cut of this recipe.
	bool bContinueEntry = false;
	FTransform ContinuationFrame = RoomFrame;
	if (Fit && Cell.ShapeKey == 0x00c80005)
	{
		// Follow the arch opening through the reveal and around the aisle.
		// At a rounded divider, both cut halves share the return's art frame.
		const FAcEnvCell* Bay = &Cell;
		for (uint16 Polygon : {9, 15, 8})
		{
			const FAcEnvCellPortal* Door = Bay->Portals.FindByPredicate(
				[Polygon](const FAcEnvCellPortal& Portal) { return Portal.PolygonId == Polygon; });
			if (!Door || !(Bay = FindCell(Door->OtherCell))) { Bay = nullptr; break; }
		}
		const FAcTombCell* ReturnFit = Kit->Cells.Find(0x016c);
		const FAcEnvCell* ReturnSource = nullptr;
		if (Bay && ReturnFit && Kit->FindStoryFit(*Bay, FindCell, FindSurveyCell, ReturnSource) == ReturnFit)
		{
			const FTransform ReturnFrame = TombCellFrame(*Bay).GetRelativeTransform(TombCellFrame(Cell));
			if (ReturnFrame.GetLocation().Equals(FVector(-1000, 1000, 0), 2.) &&
				ReturnFrame.GetRotation().GetAxisX().Equals(-FVector::RightVector, .001))
			{
				ContinuationFrame = TombRoomFrame(*ReturnSource) * ReturnFrame;
				bContinueEntry = true;
			}
		}
	}
	else if (Fit && Cell.ShapeKey == 0x00ae0000)
	{
		// Across the open bay, a reused upper divider can bring its rounded
		// end to the normally straight end of this arch. Match the art frames
		// before selecting the complementary half of the stone and timber.
		const FAcEnvCell* Bay = &Cell;
		for (uint16 Polygon : {8, 4})
		{
			const FAcEnvCellPortal* Opening = Bay->Portals.FindByPredicate(
				[Polygon](const FAcEnvCellPortal& Portal) { return Portal.PolygonId == Polygon; });
			if (!Opening || !(Bay = FindCell(Opening->OtherCell))) { Bay = nullptr; break; }
		}
		const FAcTombCell* Divider = Kit->Cells.Find(0x021c);
		const FAcEnvCell* DividerSource = nullptr;
		bool bTurnDivider = false;
		if (Bay && Divider && Kit->FindStoryFit(*Bay, FindCell, FindSurveyCell, DividerSource, &bTurnDivider) == Divider)
		{
			FTransform DividerFrame = TombRoomFrame(*DividerSource);
			if (bTurnDivider) { DividerFrame = DividerFrame * FTransform(FRotator(0, 180, 0)); }
			const FTransform Relative = (DividerFrame * TombCellFrame(*Bay).GetRelativeTransform(TombCellFrame(Cell))).GetRelativeTransform(RoomFrame);
			bContinueEntry = Relative.GetLocation().Equals(FVector(1000, 1000, 0), 2.) &&
				Relative.GetRotation().GetAxisX().Equals(-FVector::ForwardVector, .001);
		}
	}
	else if (Fit && Cell.ShapeKey == 0x00440000)
	{
		// The rounded gallery lip wraps a corner. Where the straight east aisle
		// continues in the same plane, use its next course through the end bay.
		const FAcTombCell* EastAisle = Kit->Cells.Find(0x019b);
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const FAcEnvCell* Aisle = FindCell(Portal.OtherCell);
			const FAcEnvCell* AisleSource = nullptr;
			if (!Aisle || Aisle->ShapeKey != 0x00bd0000 || !EastAisle ||
				Kit->FindStoryFit(*Aisle, FindCell, FindSurveyCell, AisleSource) != EastAisle ||
				UAcDungeonDressing::RoomUsesGreyMasonry(*Aisle, FindCell))
			{
				continue;
			}
			const FTransform Relative = TombRoomFrame(*AisleSource) * TombCellFrame(*Aisle).GetRelativeTransform(TombCellFrame(Cell));
			if (Relative.GetLocation().Equals(FVector(-1500, -500, 0), 2.) &&
				Relative.GetRotation().GetAxisX().Equals(FVector::ForwardVector, .001))
			{
				bContinueEntry = true;
				break;
			}
		}
	}
	else if (Fit && Cell.ShapeKey == 0x00d80000)
	{
		// The paved aisle's plinth ends at an open shaft. Its flat-cut stones
		// meet the upper wall mid-course; the aisle owns the pier at that end.
		const AcDungeonSpaces::FSideEdge End = AcDungeonSpaces::Classify(Cell).Side(AcDungeonSpaces::ESide::PlusY);
		const FAcEnvCell* Shaft = End.Kind == AcDungeonSpaces::EEdge::Open ? FindCell(End.OtherCell) : nullptr;
		if (Shaft && Shaft->ShapeKey == 0x00a00000 && Shaft->AcRot.Equals(Cell.AcRot, .001))
		{
			const FAcEnvCell* ShaftSource = nullptr;
			bContinueEntry = Kit->FindStoryFit(*Shaft, FindCell, FindSurveyCell, ShaftSource) != nullptr &&
				!UAcDungeonDressing::RoomUsesGreyMasonry(*Shaft, FindCell);
		}
	}
	else if (Fit && Pieces.ContainsByPredicate([](const FAcTombPiece& Piece) { return !!Piece.CornerContinuation; }))
	{
		const auto CellRotation = [](const FAcEnvCell& Bay)
		{
			const FQuat& Rotation = Bay.AcRot;
			return FQuat(Rotation.X, -Rotation.Y, Rotation.Z, -Rotation.W).GetNormalized();
		};
		const FQuat Rotation = CellRotation(Cell);
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const FAcEnvCell* Neighbor = FindCell(Portal.OtherCell);
			if (!Neighbor || Neighbor->ShapeKey != Cell.ShapeKey || Neighbor->Surfaces != Cell.Surfaces) { continue; }
			const FVector Delta = Neighbor->AcPos - Cell.AcPos;
			const FVector Offset = Rotation.UnrotateVector(FVector(Delta.X, -Delta.Y, Delta.Z));
			if (!Offset.Equals(FVector(0, 10, 0), 0.02) ||
				!Rotation.UnrotateVector(CellRotation(*Neighbor).GetAxisX()).Equals(-FVector::RightVector, 0.001)) { continue; }
			const FAcEnvCell* NeighborSource = nullptr;
				bContinueEntry = Kit->FindStoryFit(*Neighbor, FindCell, FindSurveyCell, NeighborSource) == Fit;
			if (bContinueEntry) { break; }
		}
	}
	// An async-loaded kit can still have meshes compiling in the editor. Check the
	// actual variant before touching its properties or changing the native shell.
	if (Pieces.ContainsByPredicate([bContinueEntry](const FAcTombPiece& Piece)
	{
		const UStaticMesh* Mesh = bContinueEntry && Piece.CornerContinuation ? Piece.CornerContinuation.Get() : Piece.Mesh.Get();
		return Mesh->IsCompiling();
	}))
	{
		return EAttachResult::PendingMesh;
	}
	const TArray<FName> Names = Shell.GetMaterialSlotNames();
	TArray<UMaterialInterface*> Materials;
	bool bMixed = false;
	for (FName Name : Names)
	{
		const int32* Index = Slots.Find(Name);
		if (!Index || !Finishes.IsValidIndex(*Index)) { return EAttachResult::Unmatched; }
		UMaterialInterface* Finish = Finishes[*Index];
		if (Finish && Finish->GetFName() == TEXT("M_PartitionUpperCap"))
		{
			// The mask reveals the player-supplied wall above the fitted courses.
			if (UMaterialInterface* Native = Shell.GetMaterial(Materials.Num()))
			{
				UMaterialInstanceDynamic* Cap = UMaterialInstanceDynamic::Create(Finish, &Shell);
				Cap->CopyMaterialUniformParameters(Native);
				Finish = Cap;
			}
		}
		Materials.Add(Finish);
		bMixed |= !Finish;
	}
	// The native shell supplies occlusion and camera collision. In a mixed shell,
	// split the authored surfaces onto their own receiver for the remastered ambient.
	using Presentation = UAcHoltburgPresentationComponent;
	UStaticMeshComponent* Receiver = nullptr;
	if (bMixed && Materials.ContainsByPredicate([](const UMaterialInterface* Finish) { return Finish != nullptr; }))
	{
		Receiver = Presentation::AddMesh(Shell, Shell, Shell.GetStaticMesh(), EAcPresentationLighting::SourceProxy);
		if (!Receiver) { return EAttachResult::Unmatched; }
		AcUtil::OptOutOfCameraCollision(*Receiver);
	}
	for (int32 Index = 0; Index < Materials.Num(); ++Index)
	{
		if (Receiver) { Receiver->SetMaterial(Index, Materials[Index] ? Materials[Index] : Kit->Hidden.Get()); }
		if (Materials[Index]) { Presentation::AddSurface(Shell, Index, Receiver ? Kit->Hidden.Get() : Materials[Index]); }
	}
	const FTransform CellFrame = TombCellFrame(Cell);
	TArray<FAcTombWallCut> WallCuts;
	for (const FAcTombPiece& Piece : Pieces)
	{
		const bool bUseContinuation = bContinueEntry && Piece.CornerContinuation;
		UStaticMesh* Mesh = bUseContinuation ? Piece.CornerContinuation.Get() : Piece.Mesh.Get();
		const FTransform& ArtFrame = bUseContinuation ? ContinuationFrame : RoomFrame;
		const FTransform Mount = (Piece.bRoomFrame ? ArtFrame : FTransform::Identity) * Piece.CellOffset * ThresholdFrame;
		UStaticMeshComponent* Draw = Presentation::AddMesh(Shell, Shell, Mesh, EAcPresentationLighting::SourceProxy, NAME_None, Mount);
		if (Draw)
		{
			// The alternate has its own stone finish. The ordinary piece can have a per-cell override.
			if (!bUseContinuation)
			{
				Draw->SetMaterial(0, Piece.Finish);
			}
			Draw->ComponentTags.Add(TEXT("MattekarTombRoom"));
			BindFlatPaving(*Draw, Shell, Mount, CellFrame);
			if (const FAcTombWallBorders* Borders = Kit->WallBorders.Find(Mesh->GetFName()))
			{
				UAcTombWallJoints::Collect(WallCuts, *Draw, Borders->Samples, Cell, CellId, Mount, CellFrame, Passage != nullptr);
			}
			Draw->SetVisibleInRayTracing(false);
			Draw->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
			AcUtil::OptOutOfCameraCollision(*Draw);
			if (Assets && !Piece.DustSites.IsEmpty() && Kit->Dust && Kit->DustHaze && Kit->HazeSphere && Kit->Weather)
			{
				if (UAcTombAtmosphere* Air = Draw->GetWorld()->GetSubsystem<UAcTombAtmosphere>())
				{
					Air->AddRoof(*Draw, Piece.DustSites, CellId, PassageRole, *Kit->Dust, *Kit->DustHaze,
						*Kit->HazeSphere, *Kit->Weather, *Assets);
				}
			}
		}
	}
	if (!WallCuts.IsEmpty())
	{
		if (UAcTombWallJoints* Joints = Shell.GetWorld()->GetSubsystem<UAcTombWallJoints>())
		{
			Joints->Mount(Shell, CellId, MoveTemp(WallCuts));
		}
	}
	for (const FTransform& Mount : (Passage ? Passage->OilLamps : Fit->TorchMounts))
	{
		if (Assets && HasNearbyRetailLight(Cell, CellId, Mount.GetLocation(), *Assets, FindCell)) { continue; }
		FAcLightSlot Slot;
		Slot.Id = Passage ? TEXT("riverstone-oil-lamp") : TEXT("tomb-story-torch");
		if (Passage)
		{
			Slot.Kind = PassageRole == TEXT("Crown") ? EAcLightSlotKind::RoomOilLamp : EAcLightSlotKind::PassageOilLamp;
		}
		Slot.Mount = Mount;
		Slot.bRock = true;
		Slot.bStoryTorch = true;
		UAcPrefabLightSlotComponent::Create(Shell, CellId, Slot, false, Assets, Effects);
	}
	if (Fit && Assets)
	{
		TryStoryChandelier(Shell, CellId, Cell, Fit->bEntryChandelier, *Assets, Effects, FindCell);
	}
	if (Fit && Fit->TorchMounts.IsEmpty() && Assets)
	{
		TryGratedRoomLamp(Shell, CellId, Cell, *Assets, Effects, FindCell);
	}
	Shell.ComponentTags.AddUnique(TEXT("MattekarTombShell"));
	if (PassageRole == TEXT("ThreeDoorChamber"))
	{
		UE_LOG(LogAcWorldStream, Display, TEXT("Tomb three-door chamber fitted in cell %08X"), CellId);
	}
	return EAttachResult::Attached;
}
