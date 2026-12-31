#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcOccupantLighting.h"
#include "AcOwnPrimitiveData.h"
#include "AcPrimitiveDataSlots.h"
#include "AcWallArtAmbient.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerState.h"
#include "Components/MeshComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"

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
static TAutoConsoleVariable<float> CVarWornReflection(TEXT("ac.WornReflection"), 0.0f,
	TEXT("How strongly the metal of Remastered worn garments reflects varied surroundings, 0 to 1 (AcMetalReflection.ush).\n")
	TEXT("0 default: the flat ambient, one colour from every side; 1 on the test channel, with the garments in progress (ac.WornPreview). Nothing else in the world changes with it."));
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

float AcWorldStreamerPrivate::InteriorCellGlow()
{
	return FMath::Max(0.0f, CVarInteriorCellAmbient.GetValueOnGameThread()) *
		UAcLightingController::GetGlowExposureCompensation();
}

// The built cells of the building FirstCellId is in: rooms joined by their portals, whether or not they are built.
// OutReached takes every cell walked.
static TArray<uint32> AcBuiltRoomsOfBuilding(const FAcWorldStreamerState& State, uint32 FirstCellId, TSet<uint32>& OutReached)
{
	TArray<uint32> Building;
	TArray<uint32> Open{FirstCellId};
	OutReached.Add(FirstCellId);
	while (!Open.IsEmpty())
	{
		const uint32 CellId = Open.Pop(EAllowShrinking::No);
		if (State.EnvCellActors.Contains(CellId) || State.PendingEnvCellBuilds.Contains(CellId))
		{
			Building.Add(CellId);
		}
		const FAcEnvCell* Cell = State.EnvCellsByCell.Find(CellId);
		bool bSeenOutside = false;
		if (!Cell || !Cell->TryGetSeenOutside(bSeenOutside) || !bSeenOutside)
		{
			continue; // takes no glow, and a dungeon behind it is not walked
		}
		for (const FAcEnvCellPortal& Portal : Cell->Portals)
		{
			const uint32 OtherId = (CellId & 0xFFFF0000u) | Portal.OtherCell;
			if (Portal.OtherCell != 0xFFFF && !OutReached.Contains(OtherId))
			{
				OutReached.Add(OtherId);
				Open.Add(OtherId);
			}
		}
	}
	return Building;
}

int32 UAcWorldStreamer::WriteRoomGlow(uint32 FullCellId, float Ambient)
{
	// Same SURFACE-BUILDING gate as the spawn path: dungeon cells never glow. A cell
	// whose manifest entry is gone (or classification unknown) is skipped conservatively.
	const FAcEnvCell* CellData = State().EnvCellsByCell.Find(FullCellId);
	bool bCellSeenOutside = false;
	if (CellData == nullptr || !CellData->TryGetSeenOutside(bCellSeenOutside) ||
		!bCellSeenOutside)
	{
		return 0;
	}
	int32 Written = 0;
	const auto WriteActor = [&](const TWeakObjectPtr<AActor>& Weak)
	{
		AActor* Actor = Weak.Get();
		if (Actor == nullptr) { return; }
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
				++Written;
			}
		}
	};
	if (const TArray<TWeakObjectPtr<AActor>>* Actors = State().EnvCellActors.Find(FullCellId))
	{
		for (const TWeakObjectPtr<AActor>& Actor : *Actors) { WriteActor(Actor); }
	}
	// The part an IN-FLIGHT incremental build has already spawned too: its later spawns read the
	// value live at PlaceMesh, and nothing else brings the earlier ones up to it (review rv-40816-2 f3).
	if (const FAcPendingEnvCellBuild* Pending = State().PendingEnvCellBuilds.Find(FullCellId))
	{
		for (const TWeakObjectPtr<AActor>& Actor : Pending->Actors) { WriteActor(Actor); }
	}
	return Written;
}

void UAcWorldStreamer::ReapplyEnvCellInteriorAmbient()
{
	// Spawns read the cvar once (PlaceMesh); this catches live tuning flips -- the remaster
	// profile toggling on/off mid-session, and exposure changes (the glow is exposure-
	// compensated, so the day/night EV swing re-applies). Cheap no-op when unchanged.
	// Through dawn and dusk the exposure moves a hair every frame, and a town holds thousands of room
	// meshes (#9691), so a drift reaches a few buildings a tick, each whole so that no step shows between
	// its rooms, and every room ends on the exact value. A room that would trail further is written now.
	constexpr int32 MeshesPerTick = 128;
	constexpr float MaxTrail = 0.02f;
	const float Ambient = AcWorldStreamerPrivate::InteriorCellGlow();
	FAcRoomAmbientPass& Pass = State().RoomAmbient;
	if (Pass.Buildings.IsEmpty() && Pass.bSteady && Ambient == Pass.Oldest)
	{
		return;
	}
	const float Trail = FMath::Abs(Ambient - Pass.Oldest);
	const bool bAll = Pass.Oldest < 0.0f || Trail > MaxTrail * Pass.Oldest;
	if (bAll || Pass.Buildings.IsEmpty())
	{
		Pass.Buildings.Reset();
		TSet<uint32> Reached;
		const auto AddBuildingOf = [&](uint32 CellId)
		{
			if (!Reached.Contains(CellId)) { Pass.Buildings.Add(AcBuiltRoomsOfBuilding(State(), CellId, Reached)); }
		};
		for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Cell : State().EnvCellActors) { AddBuildingOf(Cell.Key); }
		for (const TPair<uint32, FAcPendingEnvCellBuild>& Pending : State().PendingEnvCellBuilds) { AddBuildingOf(Pending.Key); }
		Pass.Start = Ambient;
		Pass.bSteady = true;
	}
	Pass.bSteady &= Ambient == Pass.Start;
	int32 Written = 0;
	while (!Pass.Buildings.IsEmpty() && (bAll || Written < MeshesPerTick))
	{
		for (const uint32 CellId : Pass.Buildings.Pop(EAllowShrinking::No)) { Written += WriteRoomGlow(CellId, Ambient); }
	}
	if (Pass.Buildings.IsEmpty())
	{
		Pass.Oldest = Pass.Start;
	}
}

void UAcWorldStreamer::MatchJoinedRoomGlow()
{
	FAcRoomAmbientPass& Pass = State().RoomAmbient;
	if (Pass.Joined.IsEmpty())
	{
		return;
	}
	const float Ambient = AcWorldStreamerPrivate::InteriorCellGlow();
	if (!Pass.Buildings.IsEmpty() || !Pass.bSteady || Ambient != Pass.Oldest)
	{
		TSet<uint32> Reached;
		for (const uint32 Joined : Pass.Joined)
		{
			if (Reached.Contains(Joined)) { continue; }
			for (const uint32 CellId : AcBuiltRoomsOfBuilding(State(), Joined, Reached)) { WriteRoomGlow(CellId, Ambient); }
		}
	}
	Pass.Joined.Reset();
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
	const float ReflectionSetting = CVarWornReflection.GetValueOnGameThread();
	const UWorld* World = GetWorld();
	const float WornReflection = World && FMath::IsFinite(ReflectionSetting) && UAcLightingController::IsWorldArtRemastered(*World)
		? FMath::Clamp(ReflectionSetting, 0.0f, 1.0f) : 0.0f;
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
			AcOccupantLighting::IsOccupant(*Holder), InteriorObjectGlow, NightCharacterGlow, WornReflection);
		const bool bLit = Target.Glow > 0.0f || Target.bOccupantChannels || Target.WornReflection > 0.0f;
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
			const bool bReflected = Data.IsValidIndex(AcPrimitiveDataSlots::WornReflection);
			if ((Target.WornReflection > 0.0f || bReflected) &&
				(bReflected ? Data[AcPrimitiveDataSlots::WornReflection] : 0.0f) != Target.WornReflection)
			{
				Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WornReflection, Target.WornReflection);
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
