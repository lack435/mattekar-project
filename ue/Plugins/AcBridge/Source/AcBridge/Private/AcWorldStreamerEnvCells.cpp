#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcDatMesh.h"
#include "AcWorldTeardownHelpers.h"
#include "AcSanctuarySpireLightComponent.h"
#include "AcSpireOrbLightComponent.h"
#include "AcTombRoomKit.h"
#include "AcRiverstonePassageFit.h"
#include "AcTombChandelierComponent.h"
#include "AcDungeonChandelierFit.h"
#include "AcDungeonAmbientChannels.h"
#include "AcOccupantLighting.h"
#include "AcOwnPrimitiveData.h"
#include "AcSandEntrance.h"
#include "AcFireComponent.h"
#include "AcGiantMushroomLightComponent.h"
#include "AcPrefabLightService.h"
#include "AcWinterWindowLightComponent.h"
#include "AcSeasonDrifts.h"
#include "AcRetiredMarkers.h"
#include "AcGharundimBazaar.h"
#include "AcGharundimTerrace.h"
#include "AcGharundimSmith.h"
#include "AcGharundimF38.h"
#include "AcGharundimArcanum.h"
#include "AcGharundimTowerHouse.h"
#include "AcShoSmith.h"
#include "AcShoTrader.h"
#include "AcShoArchmage.h"
#include "AcShoInn.h"
#include "AcShoBlackSwan.h"
#include "AcShoTower.h"
#include "AcShoGrocer.h"
#include "AcShoArcanum.h"
#include "AcShoArcanumB.h"
#include "AcShoArcanumC.h"
#include "AcShoJeweler.h"
#include "AcShoFletcher.h"
#include "AcShoScribe.h"
#include "AcGharundimTent.h"
#include "AcGharundimCave.h"
#include "AcDungeonSpaces.h"
#include "AcFurnishedChamber.h"
#include "AcDungeonDressing.h"
#include "AcDungeonFrame.h"
#include "AcEarthTunnel.h"
#include "AcEarthDoorReducer.h"
#include "AcEarthPillars.h"
#include "AcSanctuaryDungeon.h"
#include "AcDrudgeCitadel.h"
#include "AcHoltburgCommonPropComponent.h"
#include "AcDrudgePassageFit.h"
#include "AcDrudgeArmory.h"
#include "AcDrudgeGallery.h"
#include "AcDrudgeHall.h"
#include "AcMossDungeon.h"
#include "AcOlthoiHive.h"
#include "AcFurnishedChamberHearthComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcGharundimTerracePropComponent.h"
#include "AcGharundimBazaarInterior.h"
#include "AcGharundimTerraceInterior.h"
#include "AcGharundimLanternComponent.h"
#include "AcCragstoneStructures.h"
#include "AcAuthoredPropComponent.h"
#include "Misc/ScopeExit.h"
#include "AcItemReplacementComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcHoltburgTradeProps.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcFixtureLight.h"
#include "AcGeneralStore.h"
#include "AcAncientSanctuary.h"
#include "AcTowerHouse.h"
#include "AcArcanum.h"
#include "AcTownWallTorches.h"
#include "AcCottageInterior.h"
#include "AcHoltburgInteriors.h"
#include "AcHoltburgBronze.h"
#include "AcTraderShack.h"
#include "AcDryreachCottage.h"
#include "AcLogCottage.h"
#include "AcCanvasPavilion.h"
#include "AcSharedFortifications.h"
#include "AcCastleFortifications.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcRestingPropSettleComponent.h"
#include "AcWallArtAmbient.h"
#include "AcWallMountClearanceComponent.h"
#include "AcWorldStreamerHelpers.h"
#include "AcHangingFacing.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcObjectMirror.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcPresentationFrameDomain.h"
#include "AcLightingController.h"
#include "AcParticlePresentation.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

#include "AcBridgeLog.h"
#include "AcPrimitiveDataSlots.h"

using AcUtil::AcToUe;             // AC meters -> UE centimeters (Util/AcFrameMath.h)
using AcUtil::AcLandblockMeters;  // a landblock is 8x8 cells of 24m

// Retail's per-cell interior ambient (issue #1009 s5 basement finding): acclient lights every
// interior cell by its own CONSTANT ambient, independent of the world day/night curve -- a
// windowless basement renders identically at noon and midnight. The mirror restores that as a
// per-primitive albedo-shaped glow on interior EnvCell geometry (shells + furniture) through
// custom primitive data float 1 (the masters' InteriorCellAmbient parameter), so the room
// self-lights like retail while the outdoors seen through the doorway keeps the true time of
// day. (A global-SkyLight floor was tried first and made night read as day through every
// interior door.) Lumen's surface cache captures the glow, so bounce also reaches occupants.
// Exposure-relative like ac.LightFixtureEmissive; 4 (default, 2026-11) leaves the room's fixtures to
// shape its occupants after the later lighting work (10 was the 2026-09 retune, 15 the ADR 0041 s5
// interior value); 0 = authored geometry only, restores live.
static TAutoConsoleVariable<float> CVarInteriorCellAmbient(TEXT("ac.InteriorCellAmbient"), 4.0f,
	TEXT("Per-primitive constant ambient glow on interior EnvCell geometry (retail's per-cell\n")
	TEXT("interior light; albedo-shaped, exposure-relative). 4 default; 0 = off, and\n")
	TEXT("restores the authored look live."));
// Mirrored objects in a building interior (characters, creatures, items) take the same constant
// ambient as the room (ReapplyMirroredOccupantLighting). Without it they had no fill at all: the
// cell glow only reached cell geometry, the building skylight leak is deliberately small, and
// the oversized ac.LightSourceRadius had been wrapping lantern light around them -- shrinking it
// for crisp occupant shadows left anyone out of a lantern's direct line pure black (tavern
// finding). Retail lit objects with the cell's ambient too. -1 = follow ac.InteriorCellAmbient.
static TAutoConsoleVariable<float> CVarInteriorObjectAmbient(TEXT("ac.InteriorObjectAmbient"), -1.0f,
	TEXT("Constant ambient glow on mirrored objects standing in a building interior (same\n")
	TEXT("exposure-relative scale as ac.InteriorCellAmbient). -1 (default) = follow\n")
	TEXT("ac.InteriorCellAmbient; 0 = off, and restores live."));
// The same glow on occupants (characters, creatures, corpses, and what they wield or wear) standing
// outdoors, faded in by the lighting night blend: the environment can be tuned darker at night while
// creatures stay readable. Keyed on the object's flags, not on having a rig, so an animated door or
// prop stays lit like the scenery around it (#4221). Environment, shadows, dungeons and building
// interiors are untouched. 10 default; 0 = off.
static TAutoConsoleVariable<float> CVarNightCharacterAmbient(TEXT("ac.NightCharacterAmbient"), 10.0f,
	TEXT("Constant ambient glow on characters, creatures and corpses (and what they wield or wear)\n")
	TEXT("outdoors at night (same exposure-relative scale as ac.InteriorCellAmbient; fades in with the\n")
	TEXT("night blend). 10 default; 0 = off."));
// The interior-cell and night-character ambient scale by
// UAcLightingController::GetGlowExposureCompensation(), the same exposure compensation as the
// fixture glow and interior lights, so they stay constant across the day cycle together.


// Shared-wall depth order (issue #1425). Adjacent EnvCells each author the FULL wall they share,
// so the wall between two rooms is rasterised twice from bit-identical corners, fanned along
// opposite diagonals whenever the placements differ by a rotation. Measured live with
// ac.EnvCellDepthProbe (re/offsets/render-depth-state.md): same-rotation pairs tie EXACTLY on
// every pixel; rotated pairs differ by 0-25 um (0-25 float32 reversed-Z LSBs at 11-19 m), with
// 6-92% exact ties depending on the pose. Retail's D24 buffer cannot resolve any of that
// (<0.2 LSB), so its LESSEQUAL test hands every pixel to the last-drawn copy; ours resolves the
// few-LSB cases, so the winner is a per-polygon patchwork that changes with the camera.
//
// Removing one copy at export is NOT correct: the two cells need not be co-resident (measured on
// 0x545A, 61 viewpoints render one and not the other), so the drop holes the wall from the
// viewpoints that stream only the loser. Both copies must keep rendering.
//
// What made the fight VISIBLE was a separate bug, fixed with it: the runtime masters shaded every
// face with its authored normal regardless of the viewer (a TwoSidedSign multiply that cancelled
// the engine's own back-face flip), so the neighbour's copy of a wall was lit for the neighbour's
// room and read as a hard-edged dark or bright rectangle whenever it won. The masters now shade
// with a camera-facing world-space normal (build_runtime_content_base.py), so both copies light
// identically from any viewpoint and the residual fight is texture-phase and edge-smoothing only.
//
// The shrink orders that residual: each cell's shell is scaled very slightly TOWARD ITS OWN BOUNDS
// CENTRE, so from inside a room that room's own faces are nearest and win, and the neighbour's
// copy stays resident to cover the wall from the other side. 0 disables it. Live-tunable
// (ReapplyEnvCellDepthNudge). Magnitude, measured on the 0x545A pairs:
//   * 0.3 mm separates every rotated pair by 200-400 um (150-230 LSB), 100% one-sided, 0 ties.
//   * 0.1 mm is BELOW THE FLOOR: two placements of the same mesh (0x010D/0x0113, 0x010B/0x0111)
//     collapse back to the raw fight while different-mesh pairs still separate -- the game-thread
//     and scene-proxy transforms carry the 0.999987 scale, the GPU result does not. Mechanism not
//     identified; 0.2 mm was the lowest value that behaved. Do not go below 0.3.
//   * A SeenOutside cell's terrain cutout is still cut from the UNSHRUNK floor, so the shell sits
//     up to this far inside its own hole; at 0.3 mm that is invisible, at 1 mm it was borderline.
static TAutoConsoleVariable<float> CVarEnvCellDepthNudgeMm(TEXT("ac.EnvCellDepthNudgeMm"), 0.3f,
	TEXT("Inward shrink of each EnvCell shell toward its own centre, in millimetres (0 = off).\n")
	TEXT("Orders the two authored copies of a shared wall so the room you stand in wins.\n")
	TEXT("Measured floor 0.2 mm: below it same-mesh placements stop separating. Default 0.3."));

// Fold the inward shrink into one cell's ACTOR transform.
//
// It must go on the actor, not on the mesh component: the component IS the actor's root, so a
// relative transform on it REPLACES the actor transform rather than composing with it, and every
// cell collapses to the world origin (caught live).
//
// Scaling is about the MESH BOUNDS CENTRE, not the component origin: an AC cell frame sits on the
// floor, so scaling about the origin would leave the floor exactly where it was and separate
// nothing there. In world terms p -> R*(S*(p - C) + C) + T = R*S*p + R*(C*(1 - S)) + T, so the
// scale is S and the location gains the ROTATED centre offset.
static FTransform AcEnvCellShrunkTransform(
	const FTransform& SpawnTransform, const UStaticMesh& MeshAsset, float Millimetres)
{
	if (!(Millimetres > 0.0f)) { return SpawnTransform; }
	const FBoxSphereBounds Bounds = MeshAsset.GetBounds();
	const float Radius = static_cast<float>(Bounds.SphereRadius);
	if (!(Radius > 1.0f)) { return SpawnTransform; }   // degenerate or tiny: nothing to separate
	const float ShrinkCm = Millimetres * 0.1f;         // mm -> UE centimetres
	const float Scale = 1.0f - ShrinkCm / Radius;
	if (!(Scale > 0.0f) || Scale >= 1.0f) { return SpawnTransform; }
	FTransform Shrunk(SpawnTransform);
	Shrunk.SetScale3D(FVector(Scale));
	Shrunk.SetLocation(SpawnTransform.GetLocation() +
		SpawnTransform.GetRotation().RotateVector(FVector(Bounds.Origin) * (1.0f - Scale)));
	return Shrunk;
}

// A resident cell survives a world-origin rebase (UAcBridgeSubsystem::MaybeRebaseWorldOrigin), which
// shifts its actors but not a recorded transform. ShellSpawnTransforms therefore holds the unshrunk
// frame in origin-independent coordinates; convert back with the world's CURRENT origin on use.
static FTransform AcEnvCellFrameToAbsolute(const FTransform& Frame, const UWorld& World)
{
	FTransform Absolute(Frame);
	Absolute.AddToTranslation(FVector(World.OriginLocation));
	return Absolute;
}

static FTransform AcEnvCellFrameFromAbsolute(const FTransform& Absolute, const UWorld& World)
{
	FTransform Frame(Absolute);
	Frame.AddToTranslation(-FVector(World.OriginLocation));
	return Frame;
}


void UAcWorldStreamer::LoadEnvCellManifest()
{
	// Cell openings for the dungeon space kits (#3398); without them every dungeon room stays native.
	const FString PortalsPath = AcUtil::AcLooseArtifactPath(TEXT("landblock_envcell_portals.bin"));
	TArray<uint8> PortalsBlob;
	FString PortalsError;
	if (!FFileHelper::LoadFileToArray(PortalsBlob, *PortalsPath, FILEREAD_Silent))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("no %s: dungeon rooms keep their native presentation ")
			TEXT("(re-run datpipe export-envcells)"), *PortalsPath);
	}
	else if (!State().EnvCellPortals.Parse(MoveTemp(PortalsBlob), PortalsError))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: %s"), *PortalsPath, *PortalsError);
	}
	// Prefer the packed whole-world blob; the JSON manifest is the small-region fallback. The .bin
	// lives at the AcAssets ROOT (like the terrain blobs -- staged out of packaging per ADR 0004),
	// not in manifests/.
	if (LoadPlacementBinTable(AcUtil::AcLooseArtifactPath(TEXT("landblock_envcells.bin")),
		"ACEC", 5, State().EnvCellsBin, /*bEntryHasBuildingsFlag=*/true, /*LegacyVersion=*/4))
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("envcells bin-backed: %d landblocks (cells parse on block entry)"),
			State().EnvCellsBin.Table.Num());
		return;
	}
	const FString Path = AcUtil::AcManifestPath(TEXT("landblock_envcells.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("no envcell manifest at %s"), *Path);
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
	const TSharedPtr<FJsonObject>* Cells = nullptr;
	if (!FJsonSerializer::Deserialize(R, Root) || !Root.IsValid() || !Root->TryGetObjectField(TEXT("cells"), Cells))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("failed to parse envcell manifest %s (no 'cells')"), *Path);
		return;
	}
	int32 Total = 0;
	TSet<uint32> Blocks;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& BlockPair : (*Cells)->Values)
	{
		FString Key = BlockPair.Key; Key.RemoveFromStart(TEXT("0x")); // landblock word
		const uint32 Word = static_cast<uint32>(FCString::Strtoui64(*Key, nullptr, 16));
		Blocks.Add(Word);
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (!BlockPair.Value->TryGetArray(Arr)) { continue; }
		for (const TSharedPtr<FJsonValue>& Val : *Arr)
		{
			const TSharedPtr<FJsonObject>* Ob = nullptr;
			if (!Val->TryGetObject(Ob)) { continue; }
			FString CellStr, ShapeStr;
			const TArray<TSharedPtr<FJsonValue>>* Pos = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Rot = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Vis = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Surf = nullptr;
			if (!(*Ob)->TryGetStringField(TEXT("cell"), CellStr) ||
				!(*Ob)->TryGetStringField(TEXT("shape"), ShapeStr) ||
				!(*Ob)->TryGetArrayField(TEXT("pos"), Pos) || Pos->Num() != 3 ||
				!(*Ob)->TryGetArrayField(TEXT("rot"), Rot) || Rot->Num() != 4)
			{
				continue;
			}
			FString CellHex = CellStr; CellHex.RemoveFromStart(TEXT("0x"));
			const uint32 CellIdx = static_cast<uint32>(FCString::Strtoui64(*CellHex, nullptr, 16)) & 0xFFFF;
			FString ShapeHex = ShapeStr; ShapeHex.RemoveFromStart(TEXT("0x"));
			FAcEnvCell C;
			C.ShapeKey = static_cast<uint32>(FCString::Strtoui64(*ShapeHex, nullptr, 16));
			C.AcPos = FVector((*Pos)[0]->AsNumber(), (*Pos)[1]->AsNumber(), (*Pos)[2]->AsNumber());
			// rot stored (w, x, y, z); FQuat ctor is (x, y, z, w).
			C.AcRot = FQuat((*Rot)[1]->AsNumber(), (*Rot)[2]->AsNumber(), (*Rot)[3]->AsNumber(), (*Rot)[0]->AsNumber());
			if ((*Ob)->TryGetArrayField(TEXT("visible"), Vis))
			{
				C.Visible.Reserve(Vis->Num());
				for (const TSharedPtr<FJsonValue>& V : *Vis) { C.Visible.Add(static_cast<int32>(V->AsNumber())); }
			}
			C.bSeenOutsideKnown =
				(*Ob)->TryGetBoolField(TEXT("seen_outside"), C.bSeenOutside);
			if ((*Ob)->TryGetArrayField(TEXT("surfaces"), Surf)) // this cell's tileset, "0x{id:X8}" strings
			{
				C.Surfaces.Reserve(Surf->Num());
				for (const TSharedPtr<FJsonValue>& V : *Surf)
				{
					FString SHex = V->AsString(); SHex.RemoveFromStart(TEXT("0x"));
					C.Surfaces.Add(static_cast<uint32>(FCString::Strtoui64(*SHex, nullptr, 16)));
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Stats = nullptr;
			if ((*Ob)->TryGetArrayField(TEXT("statics"), Stats))
			{
				for (const TSharedPtr<FJsonValue>& SV : *Stats)
				{
					const TSharedPtr<FJsonObject>* SO = nullptr;
					if (!SV->TryGetObject(SO)) { continue; }
					FString ModelStr;
					const TArray<TSharedPtr<FJsonValue>>* SP = nullptr;
					const TArray<TSharedPtr<FJsonValue>>* SR = nullptr;
					if (!(*SO)->TryGetStringField(TEXT("model"), ModelStr) ||
						!(*SO)->TryGetArrayField(TEXT("pos"), SP) || SP->Num() != 3 ||
						!(*SO)->TryGetArrayField(TEXT("rot"), SR) || SR->Num() != 4)
					{
						continue;
					}
					FString MH = ModelStr; MH.RemoveFromStart(TEXT("0x"));
					FAcScenePlacement P;
					double PlacementId = 0.0;
					(*SO)->TryGetNumberField(TEXT("placement_id"), PlacementId);
					P.PlacementId = static_cast<uint32>(FMath::Max(PlacementId, 0.0));
					P.ModelId = static_cast<uint32>(FCString::Strtoui64(*MH, nullptr, 16));
					P.AcPos = FVector((*SP)[0]->AsNumber(), (*SP)[1]->AsNumber(), (*SP)[2]->AsNumber());
					P.AcRot = FQuat((*SR)[1]->AsNumber(), (*SR)[2]->AsNumber(), (*SR)[3]->AsNumber(), (*SR)[0]->AsNumber());
					C.Statics.Add(P);
				}
			}
			if (C.bSeenOutside) { State().BuildingCellsByBlock.FindOrAdd(Word).Add(static_cast<uint16>(CellIdx)); }
			State().EnvCellsByCell.Add((Word << 16) | CellIdx, MoveTemp(C));
			++Total;
		}
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("loaded %d interior cells across %d landblocks"), Total, Blocks.Num());
}

// Retexture a spawned shape mesh to its cell's tileset. datpipe baked one material slot per class,
// named "surface_0x{repId:X8}"; the slot map pairs each name with the surface INDEX into the cell's
// Surfaces list. We find the mesh's slot BY NAME (GetMaterialIndex) and override it to the shared MIC
// for Surfaces[index]. Keying by name -- not slot position -- is required because UE Interchange sorts
// the imported material slots alphabetically, so slot j is NOT glTF primitive j (that positional
// assumption silently mistextured every shape whose rep-ids were not already ascending).
// Missing slot map / slot / MIC / out-of-range index leaves the baked slot material (graceful fallback).
void UAcWorldStreamer::ApplyEnvCellSurfaces(UStaticMeshComponent* Mesh, uint32 ShapeKey, const TArray<uint32>& Surfaces)
{
	const TMap<FName, int32>* Slots = Assets->EnvCellShapeSlots.Find(ShapeKey);
	if (Mesh == nullptr || Slots == nullptr || Surfaces.Num() == 0)
	{
		return;
	}
	for (const TPair<FName, int32>& Slot : *Slots)
	{
		const int32 SlotIndex = Mesh->GetMaterialIndex(Slot.Key); // by material name, order-independent
		if (SlotIndex == INDEX_NONE)
		{
			continue; // mesh has no such slot (baked material kept)
		}
		const int32 SurfIdx = Slot.Value;
		if (!Surfaces.IsValidIndex(SurfIdx))
		{
			bool bAlreadyWarned = false;
			State().EnvCellSlotWarned.Add(ShapeKey, &bAlreadyWarned);
			if (!bAlreadyWarned)
			{
				UE_LOG(LogAcWorldStream, Verbose,
					TEXT("envcells: shape 0x%08X slot %s wants surface index %d but the cell has %d surfaces; baked material kept"),
					ShapeKey, *Slot.Key.ToString(), SurfIdx, Surfaces.Num());
			}
			continue;
		}
		if (UMaterialInterface* MIC = Assets->ResolveSurfaceMIC(Surfaces[SurfIdx]))
		{
			Mesh->SetMaterial(SlotIndex, MIC);
		}
	}
}

// The shell of a cell still building: the ROOT of the one pending actor PlaceMesh recorded a spawn
// transform for. Kit additions attached to it are static mesh components too, so a by-class search
// can hand back one of them instead.
static const UMeshComponent* FindBuiltShell(const TArray<TWeakObjectPtr<AActor>>& Actors,
	const TMap<TWeakObjectPtr<AActor>, FTransform>& ShellTransforms)
{
	for (const TWeakObjectPtr<AActor>& Weak : Actors)
	{
		if (const AActor* Built = Weak.Get(); Built && ShellTransforms.Contains(Built))
		{
			return Cast<UMeshComponent>(Built->GetRootComponent());
		}
	}
	return nullptr;
}

/** Bind a placed prop to the fitted room that owns its presentation, when it needs one. */
static void DressCellProp(UMeshComponent& Prop, uint32 Model, uint32 FullCellId, int32 StaticIndex, const FAcEnvCell& Cell,
	const TArray<TWeakObjectPtr<AActor>>& Actors, const TMap<TWeakObjectPtr<AActor>, FTransform>& ShellTransforms,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const bool bHiveFixture = AcAuthoredProp::IsOlthoiRoomFixture(AcAuthoredProp::Role(Model));
	bool bSeenOutside = false;
	if (AcAuthoredProp::Role(Model) == AcAuthoredProp::ERole::Chandelier && Cell.TryGetSeenOutside(bSeenOutside) && !bSeenOutside)
	{
		AcDungeonChandelierFit::RegisterRetail(*Prop.GetOwner(), FullCellId, StaticIndex);
	}
	const bool bTombChandelier = Model == 0x02000081 && (FullCellId == 0x01F30214 || FullCellId == 0x01F30229);
	const bool bPillar = AcEarthPillars::Fit(Cell, Cell.Statics[StaticIndex]).IsSet();
	const bool bRoomProp = bHiveFixture || AcDungeonFrame::IsTimber(Model);
	const bool bSupport = Model == AcDrudgeCitadel::CeilingBeamModel || Model == AcDrudgeCitadel::DoorFrameSetup;
	const UMeshComponent* Shell = bRoomProp || bTombChandelier || bPillar || bSupport
		? FindBuiltShell(Actors, ShellTransforms) : nullptr;
	UAcAuthoredPropComponent::Attach(Prop, Model, true, false, 0, bRoomProp ? Shell : nullptr);
	if (bPillar && Shell) { UAcEarthPillarBinding::Bind(*Shell, Prop); }
	// This flat inlay sits on the native paving. Keep its half-centimetre separation
	// above the hall's flags when the open floor takes that kit.
	if (Model == 0x01000D82 && Cell.ShapeKey == 0x00650000 && AcDrudgeHall::FloorSlots(Cell) && AcDrudgeHall::MatchesSurroundings(Cell, FindCell))
	{
		UStaticMeshComponent* Inlay = Cast<UStaticMeshComponent>(&Prop);
		const UStaticMesh* Flags = Cast<UStaticMesh>(AcDrudgeHall::FloorDonorPath().ResolveObject());
		if (Inlay && Flags)
		{
			const double FloorZ = Prop.GetComponentLocation().Z - (Cell.Statics[StaticIndex].AcPos.Z - Cell.AcPos.Z) * 100.0;
			AcFurnishedChamber::AttachFloorDecoration(*Inlay, FloorZ, Flags->GetBoundingBox().Max.Z);
		}
	}
	if (Shell && Model == AcDrudgeCitadel::CeilingBeamModel)
	{
		AcDrudgeCitadel::CoverCeilingBeam(Prop, *Shell);
	}
	if (bTombChandelier && Shell && Shell->ComponentHasTag(TEXT("MattekarTombShell")))
	{
		UAcTombChandelierComponent::Attach(Prop, *Shell);
	}
	AcDrudgeCitadel::AttachPier(Prop, Model, Cell);
	if (!AcDrudgeCitadel::AttachDoorFrame(Prop, Model, Cell, FindCell) && Shell && bSupport &&
		!UAcHoltburgPresentationComponent::ReplacesSource(Prop))
	{
		UAcDungeonFrameFinish::BindSupport(*Shell, Prop, Model);
	}
}

static void DressMeshlessHolder(AActor& Holder, uint32 FullCellId, const FAcScenePlacement& Placement, bool bSurfaceBuildingCell,
	const FAcEnvCell& Cell, const TMap<uint32, FAcEnvCell>& Cells)
{
	auto FindCell = [&Cells, FullCellId](uint16 Index) { return Cells.Find((FullCellId & 0xFFFF0000u) | Index); };
	if (bSurfaceBuildingCell) { Holder.Tags.Add(UAcFireComponent::ShelteredActorTag); }
	if (AcRetiredMarkers::IsOwned(Cell, FullCellId, Placement, FindCell)) { Holder.Tags.Add(AcRetiredMarkers::Tag); }
}

void UAcWorldStreamer::CancelPendingEnvCell(uint32 FullCellId)
{
	FAcPendingEnvCellBuild Pending;
	if (!State().PendingEnvCellBuilds.RemoveAndCopyValue(FullCellId, Pending))
	{
		return;
	}
	for (TWeakObjectPtr<AActor>& Weak : Pending.Actors)
	{
		State().ShellSpawnTransforms.Remove(Weak);
		if (AActor* Actor = Weak.Get()) { AcWorldTeardown::DestroyActorUnlessTearingDown(Actor); }
	}
}

bool UAcWorldStreamer::EnsureDrudgeCellAssets(const FAcEnvCell& Cell, uint32 FullCellId)
{
	if (DungeonDressing && (AcDrudgePassageFit::IsCandidate(Cell) || AcDrudgeArmory::IsCandidate(Cell)))
	{
		return DungeonDressing->EnsurePassageFit(Cell, [this, FullCellId](uint16 Index)
		{
			return static_cast<const FAcEnvCell*>(State().EnvCellsByCell.Find((FullCellId & 0xFFFF0000u) | Index));
		});
	}
	return !(AcDrudgeCitadel::IsStyled(Cell) || AcDrudgeGallery::IsStyled(Cell) || AcDrudgeHall::StyledSlots(Cell) || AcDrudgeHall::CitadelPanels(Cell).Slots) ||
		EnsureTownDecorationSet(AcTownDecorationAssets::ESet::DrudgeCitadel);
}

FName UAcWorldStreamer::RiverstonePassageRole(const FAcEnvCell& Cell, uint32 FullCellId) const
{
	return AcRiverstonePassageFit::Choose(Cell, [this, FullCellId](uint16 Index)
	{
		return static_cast<const FAcEnvCell*>(State().EnvCellsByCell.Find((FullCellId & 0xFFFF0000u) | Index));
	});
}

bool UAcWorldStreamer::EnsureDungeonCellAssets(const FAcEnvCell& Cell, uint32 FullCellId, bool bChamber)
{
	bool bPending = false;
	// A furnished room and a generated-dressing placement both draw from the chamber set.
	// Armory caps also occur without the adjoining Drudge hall. Their ordinary
	// dressing must be ready if the contextual fit declines the shell.
	bPending |= (bChamber || (DungeonDressing && DungeonDressing->IsDressed(Cell) && (!AcEarthTunnel::IsStyled(Cell) || AcEarthDoorReducer::IsCandidate(Cell)) && !AcSanctuaryDungeon::StyledSlots(Cell) && !AcMossDungeon::StyledSlots(Cell) && !AcOlthoiHive::IsStyled(Cell) &&
		(!AcDrudgeCitadel::IsStyled(Cell) || AcDrudgeArmory::IsCandidate(Cell)) &&
		!AcDrudgeGallery::IsStyled(Cell) && !AcDrudgeHall::StyledSlots(Cell) && !AcDrudgeHall::CitadelPanels(Cell).Slots)) &&
		!EnsureTownDecorationSet(AcTownDecorationAssets::ESet::FurnishedChamber);
	// A recipe's wall finish and ceiling pieces (docs/dungeon-generation.md "Recipes").
	bPending |= DungeonDressing && DungeonDressing->IsDressed(Cell) && !DungeonDressing->AreRecipeKitsLoaded();
	bPending |= AcEarthTunnel::IsStyled(Cell) && !EnsureTownDecorationSet(AcTownDecorationAssets::ESet::EarthTunnel);
	bPending |= AcMossDungeon::StyledSlots(Cell) && !EnsureTownDecorationSet(AcTownDecorationAssets::ESet::MossGarden);
	bPending |= AcOlthoiHive::IsStyled(Cell) && !EnsureTownDecorationSet(AcTownDecorationAssets::ESet::OlthoiHive);
	bPending |= AcSanctuaryDungeon::StyledSlots(Cell) && !EnsureTownDecorationSet(AcTownDecorationAssets::ESet::SanctuaryDungeon);
	if (!RiverstonePassageRole(Cell, FullCellId).IsNone())
	{
		bPending |= !EnsureTownDecorationSet(AcTownDecorationAssets::ESet::RiverstonePassage);
	}
	else if (UAcTombRoomKit::MayHaveStoryFit(Cell))
	{
		bPending |= !EnsureTownDecorationSet(AcTownDecorationAssets::ESet::TombRoom);
		bPending |= !EnsureTownDecorationSet(AcTownDecorationAssets::ESet::WallTorch);
	}
	bPending |= !EnsureDrudgeCellAssets(Cell, FullCellId);
	bPending |= AcDrudgeHall::IsLowerHallFloor(Cell) && !EnsureTownDecorationSet(AcTownDecorationAssets::ESet::WallTorch);
	return !bPending;
}

bool UAcWorldStreamer::AdvanceEnvCell(uint32 FullCellId, double DeadlineSeconds)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const FAcEnvCell* C = FindOrLoadNativeRoomCell(FullCellId);
	if (World == nullptr)
	{
		return false; // no world -- retry
	}
	if (C == nullptr)
	{
		CancelPendingEnvCell(FullCellId);
		State().EnvCellActors.FindOrAdd(FullCellId); // cell data absent -> key empty so the readiness gate can't hang
		State().EnvCellSetupMeshGenerations.Add(
			FullCellId, Assets->GetSetupMeshGeneration());
		State().EnvCellContextualMeshGenerations.Add(
			FullCellId, Assets->GetContextualMeshGeneration());
		return true;
	}
	// #4507: per-phase cost of the build, logged per tick as [envcell-prof].
	const bool bProfile = AcWorldStreamerPrivate::StreamProfileEnabled();
	FAcEnvCellBuildProfile& Profile = State().EnvCellBuildProfile;
	const double CallStart = bProfile ? FPlatformTime::Seconds() : 0.0;
	if (bProfile) { ++Profile.Calls; }
	ON_SCOPE_EXIT
	{
		if (bProfile)
		{
			const double CallSeconds = FPlatformTime::Seconds() - CallStart;
			if (CallSeconds > Profile.WorstCallSeconds)
			{
				Profile.WorstCallSeconds = CallSeconds;
				Profile.WorstCell = FullCellId;
			}
		}
	};
	const uint64 SetupGeneration = Assets->GetSetupMeshGeneration();
	const uint64 ContextualGeneration = Assets->GetContextualMeshGeneration();
	if (FAcPendingEnvCellBuild* Existing = State().PendingEnvCellBuilds.Find(FullCellId);
		Existing && (Existing->SetupMeshGeneration != SetupGeneration ||
			Existing->ContextualMeshGeneration != ContextualGeneration))
	{
		CancelPendingEnvCell(FullCellId);
	}
	FAcPendingEnvCellBuild* Pending = State().PendingEnvCellBuilds.Find(FullCellId);
	if (Pending == nullptr)
	{
		FAcPendingEnvCellBuild& Added = State().PendingEnvCellBuilds.Add(FullCellId);
		Added.SetupMeshGeneration = SetupGeneration;
		Added.ContextualMeshGeneration = ContextualGeneration;
		Added.Actors.Reserve(1 + C->Statics.Num());
		bool bAddedSeenOutside = false;
		if (PrefabLights && C->TryGetSeenOutside(bAddedSeenOutside) && bAddedSeenOutside)
		{
			FindSceneObjectsInCell(FullCellId, Added.ContainedStatics);
		}
		Pending = &Added;
	}
	if (!Pending->bMeshesReady && FPlatformTime::Seconds() < Pending->NextMeshPassSeconds) { return false; }
	const FAcDatMesh* DatRoom = ResolveDatRoom(FullCellId, *C);
	AcFurnishedChamber::FRoomPlan ChamberPlan;
	const auto FindNeighbor = [this, FullCellId](uint16 Index) -> const FAcEnvCell*
	{
		return State().EnvCellsByCell.Find((FullCellId & 0xFFFF0000u) | Index);
	};
	const bool bChamber = !DatRoom && AcFurnishedChamber::Plan(*C, FindNeighbor, ChamberPlan) &&
		!UAcDungeonDressing::RoomUsesGreyMasonry(*C, FindNeighbor);
	int32 Advanced = 0;
	if (!Pending->bMeshesReady)
	{
		const double MeshPassStart = bProfile ? FPlatformTime::Seconds() : 0.0;
		ON_SCOPE_EXIT
		{
			if (bProfile) { Profile.MeshPassSeconds += FPlatformTime::Seconds() - MeshPassStart; }
		};
		if (bProfile && !Pending->bShapeMeshChecked && Pending->NextStaticMeshCheckIndex == 0)
		{
			++Profile.MeshPasses;
		}
		if (!Pending->bShapeMeshChecked && !DatRoom)
		{
			bool bShapePending = false;
			Assets->ResolveEnvCellMesh(C->ShapeKey, &bShapePending);
			const bool bShapeDecorationPending = !EnsureTownDecorationAssets(FullCellId >> 16, C->ShapeKey);
			const bool bDungeonAssetsPending = !EnsureDungeonCellAssets(*C, FullCellId, bChamber);
			if (bProfile)
			{
				Profile.PendingShapeMesh += bShapePending ? 1 : 0;
				Profile.PendingDecoration += bShapeDecorationPending ? 1 : 0;
				Profile.PendingDungeonAssets += bDungeonAssetsPending ? 1 : 0;
			}
			bShapePending |= bShapeDecorationPending || bDungeonAssetsPending;
			Pending->bShapeMeshChecked = true;
			Pending->bMeshPassSawPending |= bShapePending;
			++Advanced;
		}
		// The cell's own statics, then the landblock statics standing in it (bounds for the light slots).
		while (Pending->NextStaticMeshCheckIndex < C->Statics.Num() + Pending->ContainedStatics.Num())
		{
			if (AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
				DeadlineSeconds, FPlatformTime::Seconds(), Advanced))
			{
				if (bProfile) { ++Profile.Yields; }
				return false;
			}
			bool bStaticPending = false;
			const int32 CheckIndex = Pending->NextStaticMeshCheckIndex++;
			const uint32 StaticModel = CheckIndex < C->Statics.Num() ? C->Statics[CheckIndex].ModelId
				: Pending->ContainedStatics[CheckIndex - C->Statics.Num()].ModelId;
			const UStaticMesh* StaticMesh = Assets->ResolveStreamedMesh(StaticModel, &bStaticPending);
			bStaticPending |= CheckIndex < C->Statics.Num() && IsDungeonFinishPending(StaticMesh, *C, FullCellId);
			const bool bAnimationPending = IsDefaultAnimationPending(StaticModel);
			const bool bDecorationPending = !EnsureTownDecorationAssets(FullCellId >> 16, StaticModel);
			if (bProfile)
			{
				++Profile.MeshChecks;
				Profile.PendingStaticMesh += bStaticPending ? 1 : 0;
				Profile.PendingAnimation += bAnimationPending ? 1 : 0;
				Profile.PendingDecoration += bDecorationPending ? 1 : 0;
			}
			bStaticPending |= bAnimationPending || bDecorationPending;
			Pending->bMeshPassSawPending |= bStaticPending;
			++Advanced;
		}
		if (Pending->bMeshPassSawPending)
		{
			if (bProfile) { ++Profile.MeshPassesPending; }
			Pending->RestartMeshPass(AcWorldStreamerPrivate::GetNextMeshPassSeconds());
			return false;
		}
		Pending->bMeshesReady = true;
	}
	// Both room shells and their statics use landblock-local frames. A static's frame
	// is stored verbatim and does not compose with the cell frame.
	const float LandblockX = static_cast<float>((FullCellId >> 24) & 0xFF);
	const float LandblockY = static_cast<float>((FullCellId >> 16) & 0xFF);
	// Terrain cutouts (ADR 0003) let surface-building floors sit at true Z without z-fighting.
	// SURFACE-BUILDING cells only (authored SeenOutside): retail's constant interior ambient is
	// restored for shops/basements/taverns, while dungeon cells keep their authored moody look
	// (a dungeon is exactly the place the art intends to stay dark). Unknown classification
	// counts as a dungeon -- conservative, no glow.
	bool bCellSeenOutside = false;
	const bool bSurfaceBuildingCell =
		C->TryGetSeenOutside(bCellSeenOutside) && bCellSeenOutside;
	auto PlacementTransform = [&](const FVector& AcPos, const FQuat& AcRot)
	{
		const FVector AcWorld(
			LandblockX * AcLandblockMeters + AcPos.X,
			LandblockY * AcLandblockMeters + AcPos.Y,
			AcPos.Z);
		return FTransform(FQuat(AcRot.X, -AcRot.Y, AcRot.Z, -AcRot.W),
			AcUtil::AcWorldToUe(AcWorld, World));
	};
	auto PlaceMesh = [&](UStaticMesh* MeshAsset, const FVector& AcPos, const FQuat& AcRot,
		bool bApplyDepthNudge = false, uint32 ModelId = 0) -> AActor*
	{
		if (MeshAsset == nullptr) { return nullptr; } // not imported -> skip (no placeholder)
		const FTransform SpawnTransform = PlacementTransform(AcPos, AcRot);
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		const bool bActorProfile = AcWorldStreamerPrivate::StreamProfileEnabled();
		const double ActorT0 = bActorProfile ? FPlatformTime::Seconds() : 0.0;
		AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), SpawnTransform, Params);
		const double ActorTSpawn = bActorProfile ? FPlatformTime::Seconds() : 0.0;
		if (Actor == nullptr) { return nullptr; }
		if (bSurfaceBuildingCell) { Actor->Tags.Add(UAcFireComponent::ShelteredActorTag); }
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		if (Mesh == nullptr)
		{
			Actor->Destroy();
			return nullptr;
		}
		Actor->SetRootComponent(Mesh);
		Actor->SetActorTransform(bApplyDepthNudge
			? AcEnvCellShrunkTransform(SpawnTransform, *MeshAsset,
				CVarEnvCellDepthNudgeMm.GetValueOnGameThread())
			: SpawnTransform);
		if (bApplyDepthNudge)
		{
			// Remember the UNSHRUNK transform so a live cvar change recomputes from the original
			// instead of compounding one shrink on top of another.
			RecordShellSpawnTransform(*Actor, SpawnTransform);
		}
		Mesh->SetMobility(EComponentMobility::Static);
		Mesh->SetStaticMesh(MeshAsset);
		// AC geometry is single-sided; without two-sided shadow casting its backfaces are
		// culled from shadow depths and interior/buried authored lights shine straight
		// through walls (the shadow-path twin of the DF bGenerateAsIfTwoSided fix).
		Mesh->bCastShadowAsTwoSided = true;
		Mesh->SetReceivesDecals(false);
		// Retail's constant per-cell interior light (see CVarInteriorCellAmbient above). Set
		// before registration; ReapplyEnvCellInteriorAmbient handles live cvar/exposure changes.
		const float InteriorAmbient =
			FMath::Max(0.0f, CVarInteriorCellAmbient.GetValueOnGameThread()) *
			UAcLightingController::GetGlowExposureCompensation();
		if (bSurfaceBuildingCell && InteriorAmbient > 0.0f)
		{
			Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, InteriorAmbient);
		}
		AcWorldStreamerPrivate::ConfigureCellReceiver(*Mesh, FullCellId, ModelId);
		const double ActorTConfigured = bActorProfile ? FPlatformTime::Seconds() : 0.0;
		Mesh->RegisterComponent();
		if (bActorProfile)
		{
			const double ActorTEnd = FPlatformTime::Seconds();
			const double TotalMs = (ActorTEnd - ActorT0) * 1000.0;
			if (TotalMs >= 1.0)
			{
				UE_LOG(LogAcWorldStream, Log,
					TEXT("[stream-prof] envcell actor cell=0x%08X mesh=%s total %.1fms = spawn %.1f + configure %.1f + register %.1f"),
					FullCellId, *MeshAsset->GetName(), TotalMs,
					(ActorTSpawn - ActorT0) * 1000.0,
					(ActorTConfigured - ActorTSpawn) * 1000.0,
					(ActorTEnd - ActorTConfigured) * 1000.0);
			}
		}
		return Actor;
	};

	if (!Pending->bGeometryComplete)
	{
		if (AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			DeadlineSeconds, FPlatformTime::Seconds(), Advanced))
		{
			if (bProfile) { ++Profile.Yields; }
			return false;
		}
		const double ShellStart = bProfile ? FPlatformTime::Seconds() : 0.0;
		ON_SCOPE_EXIT
		{
			if (bProfile)
			{
				Profile.Shells += Pending->bGeometryComplete ? 1 : 0;
				Profile.ShellSeconds += FPlatformTime::Seconds() - ShellStart;
			}
		};
		// Statics are placed only after geometry completes. The one pending actor here
		// is the native shell kept across retries while a fitted mesh compiles.
		AActor* Geometry = Pending->Actors.IsEmpty() ? nullptr : Pending->Actors[0].Get();
		const bool bPlaceGeometry = !Geometry;
		if (bPlaceGeometry)
		{
			Geometry = PlaceMesh(DatRoom ? DatRoom->GetMesh() : Assets->ResolveEnvCellMesh(C->ShapeKey), C->AcPos, C->AcRot,
				/*bApplyDepthNudge=*/true);
			Pending->Actors.Reset();
			if (Geometry)
			{
				Pending->Actors.Add(Geometry);
			}
			if (bProfile) { Profile.ShellPlaceSeconds += FPlatformTime::Seconds() - ShellStart; }
		}
		if (Geometry && !DatRoom)
		{
			// The shape mesh is baked with one representative surface per slot; retexture it to
			// THIS cell's tileset (shared per-surface MICs, slot map from envcell_shapes.json).
			if (UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Geometry->GetRootComponent()))
			{
				if (bPlaceGeometry)
				{
					if (C->TryGetSeenOutside(bCellSeenOutside) && !bCellSeenOutside)
					{
						Mesh->ComponentTags.Add(TEXT("MattekarDungeonShell"));
					}
					ApplyEnvCellSurfaces(Mesh, C->ShapeKey, C->Surfaces);
					if (bChamber)
					{
						if (const TMap<FName, int32>* Slots = Assets->EnvCellShapeSlots.Find(C->ShapeKey))
						{
							Pending->bFurnishedChamber = AcFurnishedChamber::AttachRoom(*Mesh, *C, ChamberPlan, *Slots);
						}
					}
				}
				const FName PassageRole = RiverstonePassageRole(*C, FullCellId);
				const TMap<FName, int32>* TombSlots = (!PassageRole.IsNone() || UAcTombRoomKit::MayHaveStoryFit(*C)) ?
					Assets->EnvCellShapeSlots.Find(C->ShapeKey) : nullptr;
				const auto FindSurveyCell = [this](uint16 Index) -> const FAcEnvCell*
				{
					return State().EnvCellsByCell.Find((UAcTombRoomKit::SurveyLandblock << 16) | Index);
				};
				using TombResult = UAcTombRoomKit::EAttachResult;
				const TombResult Tomb = TombSlots
					? UAcTombRoomKit::Attach(*Mesh, FullCellId, *C, *TombSlots, Assets, Effects, FindNeighbor, FindSurveyCell, PassageRole)
					: TombResult::Unmatched;
				if (Tomb == TombResult::PendingMesh)
				{
					return false;
				}
				if (Tomb == TombResult::Unmatched && DungeonDressing && (DungeonDressing->IsDressed(*C) || DungeonDressing->HasGeneratedFit(FullCellId) ||
					DungeonDressing->IsAwaitingGeneratedFit(FullCellId)))
				{
					// A room the furnished kit fits keeps its fitted modules; every other dressed
					// placement takes the generated foundation and its style's finish.
					if (const TMap<FName, int32>* Slots = Assets->EnvCellShapeSlots.Find(C->ShapeKey))
					{
						DungeonDressing->DressCell(*Mesh, *C, FullCellId, *Slots, FindNeighbor);
					}
				}
				AcAncientSanctuary::AttachRoom(*Mesh, C->ShapeKey);
				// Every copy of a shared town room's Environment, on a custom world one identical to retail (#7845).
				const bool bSharedRoom = bSurfaceBuildingCell && AcHoltburgInteriors::IsSharedRoom(C->ShapeKey) && CanDressSharedRoom(C->ShapeKey);
				if (bSharedRoom) { UAcHoltburgPresentationComponent::Attach(*Mesh, C->ShapeKey, false, FullCellId); }
				if (bSurfaceBuildingCell)
				{
					if (const TMap<FName, int32>* Slots = Assets->EnvCellShapeSlots.Find(C->ShapeKey))
					{
						AcGharundimBazaarInterior::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
						AcGharundimTerraceInterior::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
						AcGharundimSmith::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
						AcGharundimF38::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
						AcGharundimArcanum::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
						AcGharundimTowerHouse::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
						AcShoSmith::AttachRoom(*Mesh, C->ShapeKey);
						AcShoTrader::AttachRoom(*Mesh, C->ShapeKey);
						AcShoArchmage::AttachRoom(*Mesh, C->ShapeKey);
						AcShoInn::AttachRoom(*Mesh, C->ShapeKey);
						AcShoBlackSwan::AttachRoom(*Mesh, C->ShapeKey);
					AcShoGrocer::AttachRoom(*Mesh, C->ShapeKey);
						FTransform UnshrunkFrame = Mesh->GetComponentTransform();
						FindShellSpawnTransform(*Geometry, UnshrunkFrame);
						AcShoTower::AttachRoom(*Mesh, C->ShapeKey, UnshrunkFrame);
						AcShoArcanum::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces, UnshrunkFrame);
						AcShoArcanumB::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces, UnshrunkFrame);
						AcShoArcanumC::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces, UnshrunkFrame);
						AcShoJeweler::AttachRoom(*Mesh, C->ShapeKey);
						AcShoFletcher::AttachRoom(*Mesh, C->ShapeKey);
						AcShoScribe::AttachRoom(*Mesh, C->ShapeKey);
						AcGharundimCave::Attach(*Mesh, C->ShapeKey);
						if (CanDressSharedRoom(C->ShapeKey)) { AcGeneralStore::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces); AcCottageInterior::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces); }
						// A cottage room retail leaves without its lamp hangs the lantern from its beam (#7845).
						if (bSharedRoom && C->ShapeKey == 0x03480000 && !C->Statics.ContainsByPredicate([](const FAcScenePlacement& S) { return S.ModelId == 0x020001BC; }))
						{
							UAcHoltburgPresentationComponent::AddCottageLantern(*Mesh);
						}
						AcTowerHouse::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
						AcArcanum::AttachRoom(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
					}
				}
				if (bSharedRoom)
				{
					if (const TMap<FName, int32>* Slots = Assets->EnvCellShapeSlots.Find(C->ShapeKey))
					{
						AcHoltburgInteriors::AttachCell(*Mesh, C->ShapeKey, *Slots, C->Surfaces);
					}
				}
				if (bSurfaceBuildingCell) { AcTownWallTorches::Attach(*Mesh, C->ShapeKey); }
				ApplySurfaceWeatherMaterials(Mesh, FullCellId >> 16,
					0.0f, /*SnowBindingClass=*/2);
				if (bSharedRoom) { AcHoltburgBronze::Attach(*Mesh, C->ShapeKey); }
				if (bSurfaceBuildingCell) { AcTraderShack::Attach(*Mesh, C->ShapeKey); }
				if (bSurfaceBuildingCell) { AcDryreachCottage::Attach(*Mesh, C->ShapeKey); }
				if (bSurfaceBuildingCell) { AcLogCottage::Attach(*Mesh, C->ShapeKey); }
				if (bSurfaceBuildingCell) { AcCanvasPavilion::Attach(*Mesh, C->ShapeKey); }
				if (bSurfaceBuildingCell) { AcGharundimTent::Attach(*Mesh, C->ShapeKey); }
				if (bSurfaceBuildingCell) { FinishCragstoneStructure(*Mesh, C->ShapeKey, &C->Surfaces, FullCellId); }
				AcSandEntrance::Attach(*Mesh, C->ShapeKey, &C->Surfaces);
				if (bSurfaceBuildingCell) { AcSharedFortifications::Attach(*Mesh, C->ShapeKey); }
				if (bSurfaceBuildingCell) { AcCastleFortifications::Attach(*Mesh, C->ShapeKey); }
			}
		}
		Pending->bGeometryComplete = true;
		++Advanced;
	}
	while (Pending->NextStaticIndex < C->Statics.Num())
	{
		if (AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			DeadlineSeconds, FPlatformTime::Seconds(), Advanced))
		{
			if (bProfile) { ++Profile.Yields; }
			return false;
		}
		const double StaticStart = bProfile ? FPlatformTime::Seconds() : 0.0;
		ON_SCOPE_EXIT
		{
			if (bProfile) { Profile.StaticSeconds += FPlatformTime::Seconds() - StaticStart; }
		};
		const FAcScenePlacement& S = C->Statics[Pending->NextStaticIndex++];
		++Advanced;
		UStaticMesh* PropMesh = Assets->ResolveStreamedMesh(S.ModelId);
		if (PropMesh == nullptr)
		{
			if (bProfile) { ++Profile.MeshlessStatics; }
			// A mesh-less retail marker still carries its light (most dungeon lighting) and particles.
			if (AActor* Holder = AcWorldStreamerPrivate::SpawnMeshlessEffectsHolder(*World, *Assets,
				Effects, S.ModelId, PlacementTransform(S.AcPos, S.AcRot), /*bOutdoor*/ false,
				FullCellId, NAME_None, FullCellId))
			{
				DressMeshlessHolder(*Holder, FullCellId, S, bSurfaceBuildingCell, *C, State().EnvCellsByCell);
				Pending->Actors.Add(Holder);
			}
			continue;
		}
		FVector StaticPosition{EForceInit::ForceInit};
		if (!AcWorldStreamerPrivate::ResolveStaticPosition(S, *PropMesh, *C, *Assets, DatRoom ? DatRoom->GetMesh() : nullptr, StaticPosition)) { continue; }
		if (AcWorldStreamerPrivate::IsSkyScaleBuildingRoomStatic(bSurfaceBuildingCell, PropMesh->GetBounds().SphereRadius))
		{
			UE_LOG(LogAcWorldStream, Log, TEXT("envcells: cell 0x%08X static 0x%08X reaches %.0f m from its origin; a building room shows it only through its portals, so it is not drawn"),
				FullCellId, S.ModelId, PropMesh->GetBounds().SphereRadius * 0.01f);
			continue;
		}
		if (IsDefaultAnimationPending(S.ModelId))
		{
			--Pending->NextStaticIndex; // Retry once the rig rebuilds.
			return false;
		}
		const FQuat Presentation = AcHangingFacing::PresentationRotation(S, C, *PropMesh);
		AActor* Prop = PlaceMesh(PropMesh, StaticPosition, Presentation, /*bApplyDepthNudge=*/false, S.ModelId);
		if (bProfile)
		{
			++Profile.Statics;
			Profile.StaticPlaceSeconds += FPlatformTime::Seconds() - StaticStart;
		}
		if (Prop)
		{
			if (UStaticMeshComponent* Mesh = Prop->FindComponentByClass<UStaticMeshComponent>())
			{
				AcWorldStreamerPrivate::ConfigureStaticModel(*Mesh, S.ModelId);
				if (S.ModelId == 0x020001BC && C->ShapeKey == 0x034E0011 && bSurfaceBuildingCell && CanDressSharedRoom(C->ShapeKey)) { Prop->Tags.Add(AcFixtureLight::LongReachLampTag); }
				// Before any presenter: a dungeon's statics keep the dungeon's ambient policy.
				if (C->TryGetSeenOutside(bCellSeenOutside) && !bCellSeenOutside)
				{
					Mesh->ComponentTags.Add(AcDungeonAmbientChannels::DungeonCellTag);
				}
				UAcDefaultAnimatedSceneryComponent* Animated = PresentDefaultAnimation(*Mesh, S.ModelId);
				UMeshComponent& Presented = Animated != nullptr
					? static_cast<UMeshComponent&>(*Animated) : static_cast<UMeshComponent&>(*Mesh);
				AcWorldStreamerPrivate::SelectStaticAmbient(*PropMesh, S.ModelId, *Mesh, Presented,
					AcWorldStreamerPrivate::EStaticPlace::Room); // a dungeon cell is tagged above
				if (Animated != nullptr)
				{
					ApplySurfaceWeatherMaterials(Animated, FullCellId >> 16,
						0.0f, /*SnowBindingClass=*/2);
					Animated->RegisterComponent();
				}
				DressCellProp(Presented, S.ModelId, FullCellId, Pending->NextStaticIndex - 1, *C, Pending->Actors, State().ShellSpawnTransforms, [this, FullCellId](uint16 Cell)
					{ return static_cast<const FAcEnvCell*>(State().EnvCellsByCell.Find((FullCellId & 0xFFFF0000u) | Cell)); });
				UAcGiantMushroomLightComponent::Attach(*Mesh, *C, S, PlacementTransform);
				FinishCragstoneStructure(Presented, S.ModelId);
				AcGharundimBazaar::Attach(Presented, S.ModelId);
				AcGharundimTerrace::Attach(Presented, S.ModelId);
				AcGharundimSmith::AttachExterior(Presented, S.ModelId);
				AcGharundimF38::AttachExterior(Presented, S.ModelId);
				AcGharundimCave::Attach(*Mesh, S.ModelId);
				UAcHoltburgPresentationComponent::AttachPlacedAcidPool(*Mesh, S.ModelId);
					if ((Pending->bFurnishedChamber && ChamberPlan.bFloor) ||
						(DungeonDressing && DungeonDressing->HasStyledFloor(*C)))
				{
					AcFurnishedChamber::AttachFloorDecoration(*Mesh, PlacementTransform(C->AcPos, C->AcRot).GetLocation().Z);
				}
				UAcGharundimTerracePropComponent::Attach(Presented, S.ModelId);
				if (bSurfaceBuildingCell)
				{
					AcGharundimBazaarInterior::AttachProp(*Mesh, C->ShapeKey, S.ModelId, C->Surfaces);
					AcGharundimTerraceInterior::AttachProp(*Mesh, C->ShapeKey, S.ModelId, C->Surfaces);
					AcGharundimF38::AttachProp(*Mesh, C->ShapeKey, S.ModelId);
				}
				AcSharedFortifications::Attach(*Mesh, S.ModelId);
				AcCastleFortifications::Attach(*Mesh, S.ModelId);
				AcAncientSanctuary::AttachExterior(*Mesh, S.ModelId);
				// The stairs, and the town well that stands in dungeon halls too (the Underground City's great room).
				if (CanDressSharedBuilding(S.ModelId)) { AcGeneralStore::AttachStairs(*Mesh, S.ModelId); UAcHoltburgCommonPropComponent::AttachIfSupported(*Prop, S.ModelId); }
				if (AcHoltburgTradeProps::IsTradeProp(S.ModelId) && CanDressSharedBuilding(S.ModelId)) { AcHoltburgTradeProps::Attach(*Mesh, S.ModelId, C->Surfaces, S.AcPos); }
				if (CanDressSharedBuilding(S.ModelId)) { AcCottageInterior::AttachStructure(*Mesh, S.ModelId); }
				if (bSurfaceBuildingCell && CanDressSharedBuilding(S.ModelId)) { AcGeneralStore::AttachStructure(*Mesh, C->ShapeKey, S.ModelId); AcHoltburgInteriors::AttachStructure(*Mesh, S.ModelId); }
				// An item as a static (a smith's wall, a dungeon's) draws its item, yielding to the owners above (#4291, #9069).
				UAcItemReplacementComponent::AttachStatic(*Mesh, S.ModelId);
				ApplyCellStaticMaterials(*Mesh, *C, FullCellId);
			}
			if (Effects)
			{
				UAcStaticParticleComponent* Program = AcWorldStreamerPrivate::AttachPlacementEffects(*Effects, *Prop,
					S.ModelId, /*bOutdoor*/ false, FullCellId, FullCellId, Assets.Get());
				// Every placement of the hearth takes the remaster, not only those in a dressed room (#4088).
				if (Program) { UAcFurnishedChamberHearthComponent::Attach(*Program, S.ModelId); }
				if (Program && bSurfaceBuildingCell && AcGharundimTerraceInterior::Matches(C->ShapeKey, C->Surfaces))
				{
					UAcGharundimLanternComponent::Attach(*Program);
				}
			}
			Pending->Actors.Add(Prop);
		}
	}
	const double FinishStart = bProfile ? FPlatformTime::Seconds() : 0.0;
	FAcPendingEnvCellBuild Completed;
	State().PendingEnvCellBuilds.RemoveAndCopyValue(FullCellId, Completed);
	FinishEnvCell(FullCellId, *C, MoveTemp(Completed));
	if (bProfile)
	{
		++Profile.Completed;
		Profile.FinishSeconds += FPlatformTime::Seconds() - FinishStart;
	}
	return true;
}

void UAcWorldStreamer::LogEnvCellBuildProfile(int32 DesiredCells)
{
	FAcEnvCellBuildProfile& P = State().EnvCellBuildProfile;
	if (P.Calls == 0)
	{
		return;
	}
	auto Ms = [](double Seconds) { return Seconds * 1000.0; };
	UE_LOG(LogAcWorldStream, Log,
		TEXT("[envcell-prof] desired %d built %d pending %d | calls %d done %d yields %d | meshpass %d (%d pending) %d checks %.2fms; pending shape %d dungeon %d static %d anim %d deco %d | shell %d %.2fms (place %.2f) | statics %d+%d meshless %.2fms (place %.2f) | finish %.2fms | worst 0x%08X %.2fms"),
		DesiredCells, State().EnvCellActors.Num(), State().PendingEnvCellBuilds.Num(),
		P.Calls, P.Completed, P.Yields,
		P.MeshPasses, P.MeshPassesPending, P.MeshChecks, Ms(P.MeshPassSeconds),
		P.PendingShapeMesh, P.PendingDungeonAssets, P.PendingStaticMesh, P.PendingAnimation, P.PendingDecoration,
		P.Shells, Ms(P.ShellSeconds), Ms(P.ShellPlaceSeconds),
		P.Statics, P.MeshlessStatics, Ms(P.StaticSeconds), Ms(P.StaticPlaceSeconds),
		Ms(P.FinishSeconds), P.WorstCell, Ms(P.WorstCallSeconds));
	P = FAcEnvCellBuildProfile{};
}

void UAcWorldStreamer::FinishEnvCell(uint32 FullCellId, const FAcEnvCell& Cell, FAcPendingEnvCellBuild&& Completed)
{
	State().EnvCellActors.Add(FullCellId, MoveTemp(Completed.Actors));
	++State().EnvCellBuildCount;
	AActor* Shell = FindEnvCellShellActor(FullCellId);
	State().EnvCellRoomOverlap.Record(FullCellId, Cell, Shell, Shell ? State().ShellSpawnTransforms.Find(Shell) : nullptr);
	// Hangings clear the relief Remastered architecture adds to a flat retail wall (#3962); small props
	// settle onto the surface under them (#3966).
	for (const TWeakObjectPtr<AActor>& Weak : State().EnvCellActors[FullCellId])
	{
		if (AActor* Actor = Weak.Get())
		{
			TInlineComponentArray<UMeshComponent*> Meshes(Actor);
			for (UMeshComponent* Mesh : Meshes) { if (Mesh) { Mesh->SetReceivesDecals(false); } }
		}
	}
	if (Shell)
	{
		UAcWallMountClearanceComponent::AttachCell(*Shell, State().EnvCellActors[FullCellId]);
		UAcRestingPropSettleComponent::AttachCell(*Shell, State().EnvCellActors[FullCellId]);
		UAcWinterWindowLightComponent::AttachCell(FullCellId, Cell, *Shell);
		if (SeasonDrifts) { SeasonDrifts->NotifyEnvCellBuilt(*Shell); }
	}
	// The room's furniture is built: its light sources and bounds feed the prefab light slots,
	// with the landblock statics that stand in it (retail lists some room lamps there, #3088).
	// A dungeon cell is reported too: a finish room (#3356) may claim it.
	if (PrefabLights)
	{
		PrefabLights->OnEnvCellRealized(FullCellId, Cell, Completed.ContainedStatics, Shell, FPlatformTime::Seconds());
	}
	if (Assets && Effects)
	{
		UAcSanctuarySpireLightComponent::Attach(FullCellId, Cell.ShapeKey, State().EnvCellActors[FullCellId], *Assets, *Effects,
			PrefabLights);
		UAcSpireOrbLightComponent::Attach(FullCellId, Cell, State().EnvCellActors[FullCellId],
			[this](uint32 OtherCell) { return FindEnvCellData(OtherCell); }, *Assets, *Effects, PrefabLights);
	}
	if (Completed.ContainedStatics.IsEmpty()) { State().EnvCellContainedStatics.Remove(FullCellId); }
	else { State().EnvCellContainedStatics.Add(FullCellId, MoveTemp(Completed.ContainedStatics)); }
	AttachContainedStaticFits(FullCellId);
	State().EnvCellSetupMeshGenerations.Add(FullCellId, Completed.SetupMeshGeneration);
	State().EnvCellContextualMeshGenerations.Add(FullCellId, Completed.ContextualMeshGeneration);
}

void UAcWorldStreamer::AttachContainedStaticFits(uint32 FullCellId)
{
	const AActor* Shell = FindEnvCellShellActor(FullCellId);
	const TArray<FAcScenePlacement>* Contained = State().EnvCellContainedStatics.Find(FullCellId);
	const TArray<TWeakObjectPtr<AActor>>* Scene = State().SceneActors.Find(FullCellId >> 16);
	if (!Shell || !Shell->GetRootComponent() || !Contained || !Scene)
	{
		return;
	}
	// Exactly the landblock statics the room lists: each placement's own model at its own place, so a
	// copy of the same model in the next room is never claimed by this one.
	const FIntVector Origin = Shell->GetWorld() ? Shell->GetWorld()->OriginLocation : FIntVector::ZeroValue;
	TArray<TWeakObjectPtr<AActor>> Standing;
	for (const TWeakObjectPtr<AActor>& Weak : *Scene)
	{
		const AActor* Actor = Weak.Get();
		if (Actor && Contained->ContainsByPredicate([Actor, FullCellId, &Origin](const FAcScenePlacement& Static)
			{
				return AcWorldStreamerPrivate::HasSourceModel(*Actor, Static.ModelId) && Actor->GetActorLocation().Equals(
					AcUtil::PlacementWorldTransform(FullCellId >> 16, Static, Origin).GetLocation(), 1.0);
			}))
		{
			Standing.Add(Weak);
		}
	}
	for (const TWeakObjectPtr<AActor>& Weak : Standing)
	{
		if (AActor* Actor = Weak.Get())
		{
			TInlineComponentArray<UMeshComponent*> Meshes(Actor);
			for (UMeshComponent* Mesh : Meshes) { if (Mesh) { Mesh->SetReceivesDecals(false); } }
		}
	}
	UAcWallMountClearanceComponent::AttachCell(*Shell, Standing);
	UAcRestingPropSettleComponent::AttachCell(*Shell, Standing);
}

void UAcWorldStreamer::PrefetchDungeonDressing(uint32 LandblockWord)
{
	if (DungeonDressing)
	{
		DungeonDressing->Prefetch(LandblockWord & 0xFFFFu);
	}
}

bool UAcWorldStreamer::IsDungeonDressingReady(uint32 LandblockWord)
{
	return !DungeonDressing || DungeonDressing->IsLandblockReady(LandblockWord & 0xFFFFu);
}

bool UAcWorldStreamer::EnvCellMeshesReady(uint32 FullCellId, const FAcEnvCell& Cell)
{
	bool bAnyPending = false;
	bool bPending = false;
	Assets->ResolveEnvCellMesh(Cell.ShapeKey, &bPending);
	bAnyPending |= bPending;
	// The rebuild waits on the landblock statics standing in a surface cell too (AdvanceEnvCell).
	TArray<FAcScenePlacement> Statics(Cell.Statics);
	if (const TArray<FAcScenePlacement>* Contained = State().EnvCellContainedStatics.Find(FullCellId))
	{
		Statics.Append(*Contained);
	}
	for (const FAcScenePlacement& Static : Statics)
	{
		bPending = false;
		const UStaticMesh* Mesh = Assets->ResolveStreamedMesh(Static.ModelId, &bPending);
		bAnyPending |= bPending || IsDungeonFinishPending(Mesh, Cell, FullCellId) || IsDefaultAnimationPending(Static.ModelId);
	}
	return !bAnyPending;
}

// The player-cell interior classification drives the per-tick world presentation context the
// other domains read (overworld suppression, enclosed-interior knowledge).
FWorldPresentationContextV1 UAcWorldStreamer::PublishWorldPresentationContext(
	const FAcCoherentPresentationFrameV1& Presentation)
{
	FWorldPresentationContextV1 WorldContext;
	WorldContext.SourceEpoch = Presentation.SourceEpoch;
	WorldContext.SourceFrameIndex = Presentation.SourceFrameIndex;
	WorldContext.bCoherent = true;
	WorldContext.bInWorld = Presentation.bInWorld;
	WorldContext.bHavePlayerLandblock = Presentation.bHavePlayerLandblock;
	WorldContext.PlayerLandblock = Presentation.PlayerLandblock;
	WorldContext.PlayerCellId = Presentation.PlayerCellId;
	WorldContext.PlayerAcLocalOrigin = Presentation.PlayerAcLocalOrigin;
	WorldContext.bHavePlayerPose = Presentation.bHavePlayerPose;
	WorldContext.PlayerUeLocation = Presentation.PlayerUeLocation;
	WorldContext.PlayerUeYaw = Presentation.PlayerUeYaw;
	WorldContext.PlayerScale = Presentation.PlayerScale;
	WorldContext.SeenLandblocks = Presentation.SeenLandblocks;
	WorldContext.bInEnvCell = Presentation.bHavePlayerLandblock &&
		(Presentation.PlayerCellId & 0xFFFFu) >= 0x0100u;
	bool bCellSeenOutside = false;
	const bool bCellClassificationKnown = WorldContext.bInEnvCell &&
		TryGetCellSeenOutside(Presentation.PlayerCellId, bCellSeenOutside);
	const FAcInteriorClassification Interior = FAcInteriorClassification::Resolve(
		WorldContext.bInEnvCell, bCellClassificationKnown, bCellSeenOutside);
	WorldContext.bSuppressOverworld = Interior.bSuppressOverworld;
	WorldContext.bEnclosedInteriorKnown = Interior.bEnclosedInteriorKnown;
	if (PresentationFrame != nullptr)
	{
		PresentationFrame->PublishWorldPresentationContext(WorldContext);
	}
	return WorldContext;
}

void UAcWorldStreamer::GetLandblockEnvCellIds(uint32 LandblockWord, TArray<uint32>& OutCells) const
{
	for (const TPair<uint32, FAcEnvCell>& Pair : State().EnvCellsByCell)
	{
		if ((Pair.Key >> 16) == LandblockWord) { OutCells.Add(Pair.Key); }
	}
}

AActor* UAcWorldStreamer::FindEnvCellShellActor(uint32 FullCellId) const
{
	const TArray<TWeakObjectPtr<AActor>>* Actors = State().EnvCellActors.Find(FullCellId);
	if (Actors == nullptr) { return nullptr; }
	// The shell is the one actor PlaceMesh recorded a pre-nudge spawn transform for; the rest of
	// the list is the cell's furniture.
	for (const TWeakObjectPtr<AActor>& Weak : *Actors)
	{
		if (AActor* Actor = Weak.Get(); Actor && State().ShellSpawnTransforms.Contains(Actor)) { return Actor; }
	}
	// No recorded shell (its mesh failed to resolve): say so rather than hand back furniture.
	return nullptr;
}

void UAcWorldStreamer::FindEnvCellStaticActors(uint32 FullCellId, uint32 ModelId, TArray<AActor*>& OutActors) const
{
	const FAcEnvCell* Cell = State().EnvCellsByCell.Find(FullCellId);
	const TArray<TWeakObjectPtr<AActor>>* Actors = State().EnvCellActors.Find(FullCellId);
	if (!Cell || !Actors ||
		!Cell->Statics.ContainsByPredicate([ModelId](const FAcScenePlacement& Static) { return Static.ModelId == ModelId; }))
	{
		return;
	}
	// By the model each static's build stamped on it: several statics may share one spot (an
	// oven's fire, its retail fire bed, a light and the logs).
	for (const TWeakObjectPtr<AActor>& Weak : *Actors)
	{
		AActor* Actor = Weak.Get();
		if (Actor && !State().ShellSpawnTransforms.Contains(Actor) && AcWorldStreamerPrivate::HasSourceModel(*Actor, ModelId))
		{
			OutActors.AddUnique(Actor);
		}
	}
}

void UAcWorldStreamer::GetEnvCellShellActors(TArray<uint32>& OutCells, TArray<AActor*>& OutShells) const
{
	OutCells.Reset(); OutShells.Reset();
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : State().EnvCellActors)
	{
		if (AActor* Shell = FindEnvCellShellActor(P.Key)) { OutCells.Add(P.Key); OutShells.Add(Shell); }
	}
}

void UAcWorldStreamer::RecordShellSpawnTransform(AActor& Shell, const FTransform& SpawnTransform)
{
	if (const UWorld* World = Shell.GetWorld())
	{
		State().ShellSpawnTransforms.Add(&Shell, AcEnvCellFrameToAbsolute(SpawnTransform, *World));
	}
}

bool UAcWorldStreamer::FindShellSpawnTransform(AActor& Shell, FTransform& OutTransform) const
{
	const FTransform* Recorded = State().ShellSpawnTransforms.Find(&Shell);
	const UWorld* World = Shell.GetWorld();
	if (!Recorded || !World)
	{
		return false;
	}
	OutTransform = AcEnvCellFrameFromAbsolute(*Recorded, *World);
	return true;
}

void UAcWorldStreamer::ReapplyEnvCellDepthNudge()
{
	// Spawns fold the shrink into the actor transform once (PlaceMesh), so without this the cvar
	// only affects cells that stream in AFTER the change -- which makes the A/B it exists for
	// impossible without a PIE cycle. Cheap no-op when unchanged.
	const float Millimetres = FMath::Max(0.0f, CVarEnvCellDepthNudgeMm.GetValueOnGameThread());
	if (Millimetres == State().LastEnvCellDepthNudgeMm)
	{
		return;
	}
	State().LastEnvCellDepthNudgeMm = Millimetres;
	int32 Refused = 0;
	for (auto It = State().ShellSpawnTransforms.CreateIterator(); It; ++It)
	{
		AActor* Actor = It.Key().Get();
		if (Actor == nullptr) { It.RemoveCurrent(); continue; }   // retired cell: drop the record
		// The shell is the ROOT (PlaceMesh); authored additions attached to it are static mesh
		// components too, so a by-class search can hand back one of them instead.
		UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
		const UStaticMesh* MeshAsset = Mesh ? Mesh->GetStaticMesh() : nullptr;
		UWorld* World = Actor->GetWorld();
		if (!MeshAsset || !World) { continue; }
		// Always recompute from the recorded SPAWN transform: at 0 that restores the cell exactly,
		// with no drift from repeated tuning passes.
		const FTransform Unshrunk = AcEnvCellFrameFromAbsolute(It.Value(), *World);
		const FTransform Desired = AcEnvCellShrunkTransform(Unshrunk, *MeshAsset, Millimetres);
		// The shells are Static and registered by now, and a registered Static component REFUSES to
		// move (USceneComponent::CheckStaticMobilityAndWarn) -- while SetActorTransform still returns
		// true. Worse, it is a half-move: AActor::SetActorTransform routes scale through
		// SetWorldScale3D, which has no mobility check, so the scale lands and the translation does
		// not, and the cell shrinks about its COMPONENT ORIGIN (the floor) instead of its bounds
		// centre. That silently made this an A/B of the wrong thing. Caught by the engine's own
		// "has to be 'Movable' if you'd like to move" warning, one per shell per flip.
		// Go movable across the move and straight back: this runs only when the cvar changes.
		// Making the root Movable cascades to every attached part, while restoring it to Static
		// does not, so record and restore each part's own mobility as well.
		TArray<USceneComponent*> Parts;
		Mesh->GetChildrenComponents(/*bIncludeAllDescendants=*/true, Parts);
		Parts.Insert(Mesh, 0);
		TArray<EComponentMobility::Type> Restore;
		for (USceneComponent* Part : Parts) { Restore.Add(Part->GetMobility()); }
		Mesh->SetMobility(EComponentMobility::Movable);
		Actor->SetActorTransform(Desired);
		// The Sho Arcanum's authored joins share the unshrunk building frame, not the nudge (#3685).
		AcShoArcanum::ReposeRoom(*Mesh, Unshrunk);
		AcShoArcanumB::ReposeRoom(*Mesh, Unshrunk);
		AcShoArcanumC::ReposeRoom(*Mesh, Unshrunk);
		AcShoTower::ReposePagodaRoom(*Mesh, Unshrunk);
		for (int32 Index = 0; Index < Parts.Num(); ++Index) { Parts[Index]->SetMobility(Restore[Index]); }
		// Verify what LANDED, not what the setter claimed -- that return value is what hid this.
		if (!Actor->GetActorTransform().Equals(Desired, UE_KINDA_SMALL_NUMBER)) { ++Refused; }
	}
	if (Refused > 0)
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("ac.EnvCellDepthNudgeMm %.3f: %d cell shell(s) did not take the new transform"),
			Millimetres, Refused);
	}
}

void UAcWorldStreamer::ReapplyEnvCellInteriorAmbient()
{
	// Spawns read the cvar once (PlaceMesh); this catches live tuning flips -- the remaster
	// profile toggling on/off mid-session, and exposure changes (the glow is exposure-
	// compensated, so the day/night EV swing re-applies). Cheap no-op when unchanged.
	const float Ambient = FMath::Max(0.0f, CVarInteriorCellAmbient.GetValueOnGameThread()) *
		UAcLightingController::GetGlowExposureCompensation();
	if (Ambient == State().LastEnvCellInteriorAmbient)
	{
		return;
	}
	State().LastEnvCellInteriorAmbient = Ambient;
	auto ApplyToCellActors = [&](uint32 FullCellId, const TArray<TWeakObjectPtr<AActor>>& Actors)
	{
		// Same SURFACE-BUILDING gate as the spawn path: dungeon cells never glow. A cell
		// whose manifest entry is gone (or classification unknown) is skipped conservatively.
		const FAcEnvCell* CellData = State().EnvCellsByCell.Find(FullCellId);
		bool bCellSeenOutside = false;
		if (CellData == nullptr || !CellData->TryGetSeenOutside(bCellSeenOutside) ||
			!bCellSeenOutside)
		{
			return;
		}
		for (const TWeakObjectPtr<AActor>& Weak : Actors)
		{
			AActor* Actor = Weak.Get();
			if (Actor == nullptr) { continue; }
			// Mesh components, not just static ones: a default-animated prop draws through its rig.
			TInlineComponentArray<UMeshComponent*> Meshes(Actor);
			for (UMeshComponent* Mesh : Meshes)
			{
				// Static props also own particle primitives and effect volumes, whose custom
				// data is their own (AcOwnPrimitiveData): the ambient must not land in it.
				if (!Mesh || AcOwnPrimitiveData::IsOwned(*Mesh))
				{
					continue;
				}
				// Restore-to-0 only touches primitives a previous apply actually wrote (an
				// unset CPD slot already reads as the parameter's 0 default), so a zero
				// setting never dirties render state.
				const bool bWritten = Mesh->GetCustomPrimitiveData().Data.IsValidIndex(
					AcPrimitiveDataSlots::InteriorAmbient);
				if (Ambient > 0.0f || bWritten)
				{
					Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, Ambient);
				}
			}
		}
	};
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Cell : State().EnvCellActors)
	{
		ApplyToCellActors(Cell.Key, Cell.Value);
	}
	// Actors already spawned by an IN-FLIGHT incremental build would otherwise be skipped:
	// this pass advances the cache, and once the build completes into EnvCellActors nothing
	// re-fires for them, leaving stale glow values (review rv-40816-2 f3). Later spawns in
	// the same pending build read the cvar live at PlaceMesh, so covering the already-spawned
	// prefix here makes the whole cell consistent.
	for (const TPair<uint32, FAcPendingEnvCellBuild>& Pending : State().PendingEnvCellBuilds)
	{
		ApplyToCellActors(Pending.Key, Pending.Value.Actors);
	}
}

void UAcWorldStreamer::ReapplyMirroredOccupantLighting(const FAcCoherentPresentationFrameV1& Presentation)
{
	if (Mirror == nullptr)
	{
		return;
	}
	const float ObjectSetting = CVarInteriorObjectAmbient.GetValueOnGameThread();
	const float InteriorObjectGlow = FMath::Max(0.0f, ObjectSetting >= 0.0f
		? ObjectSetting : CVarInteriorCellAmbient.GetValueOnGameThread()) * UAcLightingController::GetGlowExposureCompensation();
	const float NightCharacterGlow = FMath::Max(0.0f, CVarNightCharacterAmbient.GetValueOnGameThread()) *
		FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f) * UAcLightingController::GetGlowExposureCompensation();
	// The same SURFACE-BUILDING gate as the cell geometry: only a building interior needs the glow
	// floor, while a dungeon's occupants take their own flat ambient (AcDungeonAmbientChannels).
	// Resident cell data only (never TryGetCellSeenOutside's on-demand parse): this runs every tick
	// for every object, and a block the streamer evicted would be re-read from disk each frame. A
	// building whose cells are not resident is not rendered either.
	auto CellFor = [&](uint32 FullCellId) -> AcOccupantLighting::ECell
	{
		if (FullCellId == 0) { return AcOccupantLighting::ECell::Unknown; }
		if ((FullCellId & 0xFFFFu) < 0x0100u) { return AcOccupantLighting::ECell::Outdoor; }
		const FAcEnvCell* Cell = State().EnvCellsByCell.Find(FullCellId);
		bool bSeenOutside = false;
		if (Cell == nullptr || !Cell->TryGetSeenOutside(bSeenOutside)) { return AcOccupantLighting::ECell::Unknown; }
		return bSeenOutside ? AcOccupantLighting::ECell::Building : AcOccupantLighting::ECell::Dungeon;
	};
	// A wielded or worn item is lit as its holder is (a character's sword takes the character's
	// night glow; a dropped one does not), found through the attachment list. A truncated list may
	// omit an item that is still carried (#4184): keep the last complete mapping under this frame's,
	// so the item does not drop to its own lighting until a complete list says it is no longer held.
	// An item first seen under a truncated list has no known holder and lights as a loose object
	// until a complete one arrives; UE cannot tell it apart yet (#4224).
	if (Presentation.bAttachmentsComplete)
	{
		State().OccupantLightingParentById.Reset();
	}
	for (const FAcObjectAttachmentV1& Attachment : Presentation.Attachments)
	{
		State().OccupantLightingParentById.Add(Attachment.ObjectId, Attachment.ParentId);
	}
	const TMap<uint32, TWeakObjectPtr<AActor>>& Actors = Mirror->GetMirroredActors();
	for (const FAcAnimatedObjectPresentationFrameV1& Row : Presentation.Objects)
	{
		const TWeakObjectPtr<AActor>* Weak = Actors.Find(Row.Object.object_id);
		AActor* Actor = Weak ? Weak->Get() : nullptr;
		if (Actor == nullptr)
		{
			continue;
		}
		const AcObject* Holder = &Row.Object;
		if (const uint32* ParentId = State().OccupantLightingParentById.Find(Row.Object.object_id))
		{
			if (const FAcAnimatedObjectPresentationFrameV1* Parent = Presentation.FindObject(*ParentId))
			{
				Holder = &Parent->Object;
			}
		}
		const uint32 CellId = Row.Object.cell_id != 0 ? Row.Object.cell_id : Holder->cell_id;
		const AcOccupantLighting::FTarget Target = AcOccupantLighting::Resolve(CellFor(CellId),
			AcOccupantLighting::IsOccupant(*Holder), InteriorObjectGlow, NightCharacterGlow);
		const bool bLit = Target.Glow > 0.0f || Target.bOccupantChannels;
		if (!bLit && !State().MirroredOccupantLightingActors.Contains(Actor))
		{
			continue; // never lit: nothing to write or restore
		}
		// Every tick, not on change: composition rebuilds part components (outfits, part swaps,
		// wielded items), and a fresh component starts with no custom data and default channels.
		// Writes happen only where a component is off target, so a steady room costs component reads.
		TInlineComponentArray<UMeshComponent*> Meshes(Actor);
		for (UMeshComponent* Mesh : Meshes)
		{
			if (Mesh == nullptr || AcOwnPrimitiveData::IsOwned(*Mesh))
			{
				continue;
			}
			const TArray<float>& Data = Mesh->GetCustomPrimitiveData().Data;
			const bool bWritten = Data.IsValidIndex(AcPrimitiveDataSlots::InteriorAmbient);
			const float Current = bWritten ? Data[AcPrimitiveDataSlots::InteriorAmbient] : 0.0f;
			if ((Target.Glow > 0.0f || bWritten) &&
				!FMath::IsNearlyEqual(Current, Target.Glow, 0.001f + Target.Glow * 0.005f))
			{
				Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, Target.Glow);
			}
			AcWallArtAmbient::SelectOccupant(*Mesh, Target.bOccupantChannels);
		}
		if (bLit)
		{
			State().MirroredOccupantLightingActors.Add(Actor);
		}
		else
		{
			State().MirroredOccupantLightingActors.Remove(Actor);
		}
	}
	for (auto It = State().MirroredOccupantLightingActors.CreateIterator(); It; ++It)
	{
		if (!It->IsValid()) { It.RemoveCurrent(); }
	}
}
