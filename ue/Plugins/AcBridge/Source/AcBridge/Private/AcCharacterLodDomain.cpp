#include "AcCharacterLodDomain.h"
#include "Components/SkeletalMeshComponent.h"
#include "HAL/PlatformTime.h"
#include "AcCharacterPresentationDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterLod.h"
#include "AcCreaturePilotComponent.h"
#include "AcDomainProfile.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/SkeletalMeshRenderData.h"

static TAutoConsoleVariable<int32> CVarCharacterLod(
	TEXT("ac.CharacterLod"),
	1,
	TEXT("Characters (remastered creatures, players and NPCs with coarser levels) draw their levels of detail by screen size under a crowd budget (#4527, #4534): 1 on (default), ")
	TEXT("0 off (the engine picks by screen size alone, for A/B)."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarCharacterLodTriangleBudget(
	TEXT("ac.CharacterLod.TriangleBudget"),
	-1,
	TEXT("Triangles all budgeted characters may draw together before the least prominent step down a level (#4527); ")
	TEXT("-1 (default) the Character Detail tier's (#4534), 0 for no budget (screen size alone)."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarCharacterLodDistanceScale(
	TEXT("ac.CharacterLod.DistanceScale"),
	-1.0f,
	TEXT("How much sooner than its comfort thresholds a character steps down (below 1: sooner), as foliage.LODDistanceScale ")
	TEXT("does for instanced meshes; -1 (default) the Character Detail tier's (#4534). For tuning the tiers."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarCharacterLodFloorScale(
	TEXT("ac.CharacterLod.FloorScale"),
	-1.0f,
	TEXT("How far remastered creatures' measured LOD floors relax: their 2 px at 4K budget times this (1 exact); -1 (default) the ")
	TEXT("Character Detail tier's (#4534). For tuning the tiers."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarCharacterLodForce(
	TEXT("ac.CharacterLod.Force"),
	-1,
	TEXT("Draw every budgeted character at this level of detail (0 the detail mesh, 1..3 coarser), to judge the levels ")
	TEXT("(#4527); -1 (default) chooses by screen size and the crowd budget."),
	ECVF_Default);

bool AcCharacterLod::IsLevelForced()
{
	return CVarCharacterLodForce.GetValueOnGameThread() >= 0;
}

void UAcCharacterLodDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Characters = Owner.GetDomain<UAcCharacterPresentationDomain>();
	CharacterDetail = UMattekarPlayerSettings::Get()->GetCharacterDetail();
}

void UAcCharacterLodDomain::Register(UAcCreaturePilotComponent& Pilot)
{
	Pilots.AddUnique(&Pilot);
}

void UAcCharacterLodDomain::Release()
{
	for (const FTracked& Entry : Tracked)
	{
		if (Entry.Level != INDEX_NONE && Entry.Component.IsValid()) { Entry.Component->SetForcedLOD(0); }
	}
	Tracked.Reset();
}

void UAcCharacterLodDomain::OnBridgeLost()
{
	Release();
	Pilots.Reset();
}

UAcCharacterLodDomain::FTracked& UAcCharacterLodDomain::Track(USkinnedMeshComponent& Component, UAcCreaturePilotComponent* Pilot)
{
	FTracked* Entry = Tracked.FindByPredicate([&Component](const FTracked& Each) { return Each.Component.Get() == &Component; });
	if (!Entry) { Entry = &Tracked.Add_GetRef({&Component}); }
	Entry->Pilot = Pilot;
	Entry->bSeen = true;
	return *Entry;
}

void UAcCharacterLodDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	Pilots.RemoveAll([](const TWeakObjectPtr<UAcCreaturePilotComponent>& Pilot) { return !Pilot.IsValid(); });
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (CVarCharacterLod.GetValueOnGameThread() == 0 || !Ctx.bInWorld || !Camera)
	{
		Release();
		return;
	}
	// This tick's characters: the remastered creatures, then every presented player and NPC whose mesh has coarser
	// levels to step down to. The local player is never placed. One that left is handed back to the engine.
	for (FTracked& Entry : Tracked) { Entry.bSeen = false; }
	for (const TWeakObjectPtr<UAcCreaturePilotComponent>& Pilot : Pilots) { Track(*Pilot, Pilot.Get()); }
	if (Characters)
	{
		Characters->ForEachPresentedCharacter([this, &Ctx](USkeletalMeshComponent& Component, uint32 ObjectId)
		{
			const USkinnedAsset* Mesh = Component.GetSkinnedAsset();
			const FSkeletalMeshRenderData* RenderData = Mesh ? Mesh->GetResourceForRendering() : nullptr;
			if (ObjectId != Ctx.PlayerGuid && RenderData && RenderData->LODRenderData.Num() > 1) { Track(Component, nullptr); }
		});
	}
	for (int32 Index = Tracked.Num() - 1; Index >= 0; --Index)
	{
		const FTracked& Entry = Tracked[Index];
		if (!Entry.bSeen || !Entry.Component.IsValid())
		{
			if (Entry.Component.IsValid() && Entry.Level != INDEX_NONE) { Entry.Component->SetForcedLOD(0); }
			Tracked.RemoveAtSwap(Index);
		}
	}
	if (Tracked.IsEmpty())
	{
		return;
	}
	// UE's bounds-sphere screen size, as the engine picks a mesh's level (ComputeBoundsScreenSize).
	const FMinimalViewInfo& View = Camera->GetCameraCacheView();
	const double HalfFov = FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(View.FOV), 1.0, 170.0)) * 0.5;
	const double ScreenMultiple = 0.5 * FMath::Max(1.0, static_cast<double>(View.AspectRatio)) / FMath::Tan(HalfFov);
	// The Character Detail tier, each value overridable for tuning.
	FAcCharacterLodTier Tier = AcCharacterLod::TierFor(CharacterDetail);
	if (const int32 Budget = CVarCharacterLodTriangleBudget.GetValueOnGameThread(); Budget >= 0) { Tier.TriangleBudget = Budget; }
	if (const float Scale = CVarCharacterLodDistanceScale.GetValueOnGameThread(); Scale > 0) { Tier.DistanceScale = Scale; }
	if (const float Scale = CVarCharacterLodFloorScale.GetValueOnGameThread(); Scale > 0) { Tier.FloorScale = Scale; }
	const double Now = FPlatformTime::Seconds();
	TArray<FAcCharacterLodCandidate> Candidates;
	Candidates.Reserve(Tracked.Num());
	for (const FTracked& Entry : Tracked)
	{
		const USkinnedMeshComponent& Component = *Entry.Component;
		FAcCharacterLodCandidate& Candidate = Candidates.AddDefaulted_GetRef();
		Candidate.Previous = Entry.Level;
		// A remastered creature carries its payload's measured floors and rest radius. An outfit is put together from many
		// payloads and has neither: the crowd budget takes it one level past the one its size asks for, no further.
		const FAcCharacterLodRule* Rule = Entry.Pilot.IsValid() ? &Entry.Pilot->GetLodRule() : nullptr;
		if (Rule) { Candidate.Floors.Append(Rule->MinScreenSizes); }
		else { Candidate.Floors = {TNumericLimits<double>::Max(), AcCharacterLod::ScreenSizes[0], AcCharacterLod::ScreenSizes[1]}; }
		const USkinnedAsset* Mesh = Component.GetSkinnedAsset();
		const FSkeletalMeshRenderData* RenderData = Mesh ? Mesh->GetResourceForRendering() : nullptr;
		if (RenderData)
		{
			for (const FSkeletalMeshLODRenderData& Level : RenderData->LODRenderData) { Candidate.Triangles.Add(Level.GetTotalFaces()); }
		}
		// One not drawn lately (behind the camera, occluded, hidden) still skins and rebuilds for ray tracing each
		// frame: it takes the coarsest level until it is seen again.
		if (Component.IsVisible() && Component.WasRecentlyRendered(0.2f))
		{
			// A creature is measured against the rest radius its floors were measured with; the drawn bounds only grow.
			const double Radius = Rule && Rule->RadiusCm > 0 ? Rule->RadiusCm * Component.GetComponentScale().GetMax()
				: Component.Bounds.SphereRadius;
			const double Distance = FVector::Dist(Component.Bounds.Origin, View.Location);
			Candidate.ScreenSize = 2.0 * ScreenMultiple * Radius / FMath::Max(1.0, Distance);
		}
		// Its payload's residency follows the same measure (ADR 0057).
		if (Rule)
		{
			Entry.Pilot->NoteDetailScreenSize(Candidate.ScreenSize, AcCharacterLod::CoarsestScreenSize(*Rule, Tier), Now);
			Entry.Pilot->NotePoseLevel(AcCharacterLod::ComfortLevel(Candidate.ScreenSize * Tier.DistanceScale));
		}
	}
	TArray<int32> Levels = AcCharacterLod::Choose(Candidates, Tier);
	if (const int32 Forced = CVarCharacterLodForce.GetValueOnGameThread(); Forced >= 0)
	{
		for (int32 Index = 0; Index < Levels.Num(); ++Index)
		{
			Levels[Index] = FMath::Clamp(Forced, 0, FMath::Max(Candidates[Index].Triangles.Num() - 1, 0));
		}
	}
	int64 Triangles = 0;
	int32 Counts[4] = {}, Creatures = 0;
	for (int32 Index = 0; Index < Tracked.Num(); ++Index)
	{
		FTracked& Entry = Tracked[Index];
		if (Entry.Level != Levels[Index]) { Entry.Component->SetForcedLOD(Levels[Index] + 1); }
		Entry.Level = Levels[Index];
		Triangles += Candidates[Index].Triangles.IsValidIndex(Levels[Index]) ? Candidates[Index].Triangles[Levels[Index]] : 0;
		++Counts[FMath::Min(Levels[Index], 3)];
		Creatures += Entry.Pilot.IsValid() ? 1 : 0;
	}
	if (AcDomainProfile::IsEnabled())
	{
		UE_LOG(LogAcCharacter,Display,TEXT("[character-lod] characters=%d creatures=%d levels=%d/%d/%d/%d triangles=%lld budget=%lld distance=%.2f floor=%.2f detail=%d"),
			Tracked.Num(),Creatures,Counts[0],Counts[1],Counts[2],Counts[3],Triangles,Tier.TriangleBudget,Tier.DistanceScale,
			Tier.FloorScale,static_cast<int32>(CharacterDetail));
	}
}
