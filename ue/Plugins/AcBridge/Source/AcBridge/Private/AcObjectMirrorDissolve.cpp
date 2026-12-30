// Camera-proximity, portal/recall and steady-translucency dissolves for UAcEffectsDomain: a portal or
// script ramp draws through a masked dither twin, a camera fade or the client's own translucency through
// a front-surface translucent twin (#4750).
#include "AcEffectsDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcBridgeReader.h"
#include "AcObjectMirror.h"
#include "AcParticlePresentation.h"
#include "AcBridgeLog.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcWeaponElementDomain.h"

#include "Algo/AnyOf.h"
#include "Animation/SkeletalMeshActor.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

int32 UAcEffectsDomain::AcquireFrontSurfaceStencil(uint32 ObjectId)
{
	// Every component of a fading object shares one custom-stencil value, so the twin's front test
	// treats them as one surface; two fading objects never share one, or the nearer would clip the
	// farther. 0 is the default every other custom-depth writer uses.
	if (const int32* Held = FrontSurfaceStencils.Find(ObjectId))
	{
		return *Held;
	}
	// An object whose fade tracking was dropped without a restore (despawned mid-fade) frees its value.
	for (auto It = FrontSurfaceStencils.CreateIterator(); It; ++It)
	{
		if (!DissolveOverrides.Contains(It.Key())) { It.RemoveCurrent(); }
	}
	TBitArray<> Taken(false, 256);
	for (const TPair<uint32, int32>& Entry : FrontSurfaceStencils)
	{
		Taken[Entry.Value] = true;
	}
	int32 Stencil = Taken.FindFrom(false, 1);
	if (Stencil == INDEX_NONE)
	{
		// More than 255 objects fading at once: share, as a last resort.
		Stencil = 1 + static_cast<int32>(ObjectId % 255u);
	}
	FrontSurfaceStencils.Add(ObjectId, Stencil);
	return Stencil;
}

bool UAcEffectsDomain::WantsFrontSurface(uint32 ObjectId) const
{
	return !ActorDissolveHold.Contains(ObjectId) &&
		(CameraDissolveHold.Contains(ObjectId) || TranslucencyHold.Contains(ObjectId));
}

UMaterialInterface* UAcEffectsDomain::FindFrontSurfaceTwin(UMaterialInterface& DitherMaster)
{
	if (const TObjectPtr<UMaterialInterface>* Found = FrontSurfaceTwins.Find(&DitherMaster))
	{
		return *Found;
	}
	// ue/Tools/front_surface_twin.py saves <master>Front beside each dither master. An authored masked
	// surface that fades itself (a door) has none and keeps its own dither.
	const FString Name = DitherMaster.GetName() + TEXT("Front");
	UMaterialInterface* Twin = LoadObject<UMaterialInterface>(nullptr,
		*FString::Printf(TEXT("%sFront.%s"), *DitherMaster.GetPackage()->GetName(), *Name), nullptr,
		LOAD_NoWarn | LOAD_Quiet);
	FrontSurfaceTwins.Add(&DitherMaster, Twin);
	return Twin;
}

void UAcEffectsDomain::EnterFrontSurface(UMeshComponent& Component, int32 Stencil)
{
	if (!FrontSurfaceComponents.Contains(&Component))
	{
		FAcFrontSurfaceComponentState Saved;
		Saved.bRenderCustomDepth = Component.bRenderCustomDepth;
		Saved.Stencil = Component.CustomDepthStencilValue;
		FrontSurfaceComponents.Add(&Component, Saved);
	}
	if (!Component.bRenderCustomDepth)
	{
		Component.SetRenderCustomDepth(true);
	}
	if (Component.CustomDepthStencilValue != Stencil)
	{
		Component.SetCustomDepthStencilValue(Stencil);
	}
}

void UAcEffectsDomain::LeaveFrontSurface(UMeshComponent& Component)
{
	FAcFrontSurfaceComponentState Saved;
	if (!FrontSurfaceComponents.RemoveAndCopyValue(&Component, Saved))
	{
		return;
	}
	Component.SetRenderCustomDepth(Saved.bRenderCustomDepth);
	Component.SetCustomDepthStencilValue(Saved.Stencil);
}

void UAcEffectsDomain::TickDissolves()
{
	if (ActorDissolveHold.IsEmpty() && TranslucencyHold.IsEmpty() && PartDissolveHold.IsEmpty())
	{
		return;
	}
	// Advance any in-flight ramps into the held value.
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const float Dt = World ? World->GetDeltaSeconds() : 0.0f;
	for (int32 i = ActiveDissolves.Num() - 1; i >= 0; --i)
	{
		FAcActiveDissolve& D = ActiveDissolves[i];
		D.Elapsed += Dt;
		const float Alpha = D.Duration > 0.0f ? FMath::Clamp(D.Elapsed / D.Duration, 0.0f, 1.0f) : 1.0f;
		ActorDissolveHold.Add(D.ObjectId, FMath::Lerp(D.From, D.To, Alpha));
		if (Alpha >= 1.0f)
		{
			ActiveDissolves.RemoveAtSwap(i);
		}
	}
	// Re-apply every held value each frame -- wins over the mirror's own per-object visibility writer
	// and any MID rebuild, so the player stays hidden across the whole transition, not just the ramp.
	// Prune once fully reformed (opaque) with no ramp still driving it.
	// Fail-safe: force a reform if the mesh has been held hidden this long with no ramp bringing it
	// back -- a dropped 0x...32F reform event must never strand the player invisible. The reform is
	// SERVER-paced (the client's ~5-6s portal space / UnHide) and arrives INDEPENDENT of UE's 30s
	// loadgate (which delays destination streaming, not the reform message), so 20s clears the real
	// hold with margin (matching the particles' 20s cap). Do NOT raise it toward 30+~6: that band
	// would start masking genuinely-lost reforms rather than covering the legitimate hold.
	constexpr float kDissolveFailSafeSeconds = 20.0f;
	for (auto It = ActorDissolveHold.CreateIterator(); It; ++It)
	{
		AActor* Actor = FindMirroredActor(It.Key());
		if (Actor == nullptr)
		{
			DropDissolveOverrides(It.Key());
			DissolveStuckSeconds.Remove(It.Key());
			It.RemoveCurrent();
			continue;
		}
		ApplyMeshDissolve(It.Key(), Actor, CombinedDissolve(It.Key()));
		const bool bRamping = ActiveDissolves.ContainsByPredicate(
			[Id = It.Key()](const FAcActiveDissolve& D) { return D.ObjectId == Id; });
		if (!bRamping && It.Value() <= KINDA_SMALL_NUMBER)
		{
			DissolveStuckSeconds.Remove(It.Key());
			It.RemoveCurrent(); // fully reformed -- mesh is opaque again, stop re-applying
			continue;
		}
		if (bRamping)
		{
			DissolveStuckSeconds.Remove(It.Key()); // actively fading -- not stuck
			continue;
		}
		// Held at a non-zero dissolve with nothing ramping it down: run the fail-safe clock.
		float& Stuck = DissolveStuckSeconds.FindOrAdd(It.Key());
		Stuck += Dt;
		if (Stuck > kDissolveFailSafeSeconds)
		{
			FAcActiveDissolve D;
			D.ObjectId = It.Key(); D.From = It.Value(); D.To = 0.0f; D.Duration = 0.75f; D.Elapsed = 0.0f;
			ActiveDissolves.Add(D);
			Stuck = 0.0f;
			UE_LOG(LogAcObjectMirror, Warning,
				TEXT("dissolve fail-safe: force-reforming 0x%08X after %.0fs held (reform event lost?)"),
				It.Key(), kDissolveFailSafeSeconds);
		}
	}
	// Client-driven translucency holds need the SAME per-frame re-application, and cannot rely
	// on their own producer for it: ConsumeTranslucency deliberately applies only on CHANGE, and
	// the client parks a fade at one unchanging value for as long as the door stays open. Without
	// this loop a hold whose actor had not spawned yet at the moment of change would never be
	// applied, and a later MID rebind (mesh swap, part swap, palette shift) would silently drop
	// the dissolve with nothing to restore it. The camera hold has no such gap because
	// UAcCameraDomain re-pushes its value every tick.
	//
	// Unlike the script-ramp holds above these are NOT pruned here -- the client owns their
	// lifetime and ConsumeTranslucency releases them the frame the object goes opaque -- and a
	// missing actor is skipped rather than dropped, so the hold still applies once it spawns.
	for (const TPair<uint32, float>& Held : TranslucencyHold)
	{
		if (ActorDissolveHold.Contains(Held.Key))
		{
			continue; // already re-applied above, at the same combined value
		}
		if (AActor* Actor = FindMirroredActor(Held.Key))
		{
			ApplyMeshDissolve(Held.Key, Actor, CombinedDissolve(Held.Key));
		}
		else
		{
			// The actor is gone (retired/despawned). Drop the slot bookkeeping so a respawn
			// enrolls fresh materials instead of chasing dead weak pointers.
			DropDissolveOverrides(Held.Key);
		}
	}
	for (const TPair<uint32, FAcPartDissolve>& Held : PartDissolveHold)
	{
		if (!ActorDissolveHold.Contains(Held.Key) && !TranslucencyHold.Contains(Held.Key))
		{
			if (AActor* Actor = FindMirroredActor(Held.Key))
			{
				ApplyMeshDissolve(Held.Key, Actor, CombinedDissolve(Held.Key));
			}
		}
	}
}

void UAcEffectsDomain::SetCameraDissolve(uint32 ObjectId, float Dissolve)
{
	Dissolve = FMath::Clamp(Dissolve, 0.0f, 1.0f);
	HoldCameraDissolve(ObjectId, Dissolve);

	// What the character holds fades with it, as retail's CPhysicsObj::SetTranslucencyHierarchical takes the
	// children along: a bow or shield is its own object here, and stayed solid in front of a faded body.
	TArray<uint32> Held;
	if (Mirror && Dissolve > KINDA_SMALL_NUMBER)
	{
		Mirror->GetHeldObjects(ObjectId, Held);
	}
	for (const uint32 Faded : CameraFadedHeldItems)
	{
		if (!Held.Contains(Faded))
		{
			HoldCameraDissolve(Faded, 0.0f);
		}
	}
	for (const uint32 Item : Held)
	{
		HoldCameraDissolve(Item, Dissolve);
	}
	CameraFadedHeldItems = MoveTemp(Held);
}

void UAcEffectsDomain::HoldCameraDissolve(uint32 ObjectId, float Dissolve)
{
	if (Dissolve > KINDA_SMALL_NUMBER)
	{
		CameraDissolveHold.Add(ObjectId, Dissolve);
	}
	else
	{
		CameraDissolveHold.Remove(ObjectId);
	}

	if (AActor* Actor = FindMirroredActor(ObjectId))
	{
		ApplyMeshDissolve(ObjectId, Actor, CombinedDissolve(ObjectId));
	}
}

float UAcEffectsDomain::BodyEffectOpacity(uint32 ObjectId, uint32 ScriptId, uint32 DefaultScriptId) const
{
	const float* Dissolve = ScriptId && ScriptId == DefaultScriptId ? CameraDissolveHold.Find(ObjectId) : nullptr;
	return Dissolve ? 1.0f - *Dissolve : 1.0f;
}

float UAcEffectsDomain::CombinedDissolve(uint32 ObjectId) const
{
	return FMath::Max3(ActorDissolveHold.FindRef(ObjectId), CameraDissolveHold.FindRef(ObjectId),
		TranslucencyHold.FindRef(ObjectId));
}

void UAcEffectsDomain::ConsumeTranslucency(const FAcFrameContextV2& Ctx)
{
	// The client's own per-part translucency (v93): the TransparentPart hook ramp that fades
	// the Holtburg monument door 0 -> ~0.95 over ~0.27 s before its part is parked at
	// NODRAW_DS (issue #1416). AC translucency 0 = opaque, 1 = invisible -- the same scale as
	// AcDissolve, so the value drives the dissolve MIDs directly. Only whole-object fades
	// (every live part translucent) are adopted, matching the whole-object collapse the
	// script-event TransparentPart ramps already make; a partial set stays opaque here.
	// The frame is paired to Ctx.Frame by frame_index; a stale or absent frame drops every
	// hold rather than freezing a fade, since an opaque object simply has no record.
	//
	// This owns the hold SET only. TickDissolves owns APPLYING it, every frame, so a hold
	// parked at one unchanging value still survives a late actor spawn or a MID rebind.
	TMap<uint32, float> Next;
	const AcTranslucencyFrame* Frame = Ctx.Translucency;
	if (Ctx.bInWorld && Ctx.Frame != nullptr && Frame != nullptr &&
		Frame->frame_index == Ctx.Frame->header.frame_index)
	{
		const uint32 Count = FMath::Min<uint32>(Frame->count, AC_TRANSLUCENCY_MAX_OBJECTS);
		for (uint32 i = 0; i < Count; ++i)
		{
			const AcObjectTranslucency& Record = Frame->objects[i];
			// Whole-object fades only (bridge/src/draw_suppression.h AcIsWholeObjectFade):
			// a partial set is published for diagnostics but must not dissolve the actor.
			if (Record.live_parts == 0 || Record.translucent_parts != Record.live_parts)
			{
				continue;
			}
			const float Value = FMath::Clamp(Record.min_translucency, 0.0f, 1.0f);
			if (Value > KINDA_SMALL_NUMBER)
			{
				Next.Add(Record.object_id, Value);
			}
		}
		// A Remastered element effect may draw its weapon see-through where the client does not (the Hollow
		// Staff, #3370); a frame behind, as its light tint is.
		if (WeaponElements)
		{
			WeaponElements->RaiseWeaponTranslucency(Next);
		}
	}
	// Release first, so an object that just went opaque re-applies with the remaining holds
	// (restoring its original materials when nothing else dissolves it).
	for (auto It = TranslucencyHold.CreateIterator(); It; ++It)
	{
		if (!Next.Contains(It.Key()))
		{
			const uint32 ObjectId = It.Key();
			It.RemoveCurrent();
			if (AActor* Actor = FindMirroredActor(ObjectId))
			{
				ApplyMeshDissolve(ObjectId, Actor, CombinedDissolve(ObjectId));
			}
		}
	}
	// Adopt this frame's values wholesale. No change detection: TickDissolves re-applies
	// every held value each frame regardless, so skipping an unchanged one here would only
	// have created the gap it looked like it was avoiding.
	TranslucencyHold = MoveTemp(Next);
}

void UAcEffectsDomain::ConsumePartTranslucency(const FAcFrameContextV2& Context)
{
	const FAcNativeOriginalViewFrame* Native = Context.bInWorld && Context.Frame && Context.Reader
		? Context.Reader->ReadNativePresentation(Context.Frame->header.frame_index) : nullptr;
	const UAcRuntimeSkeletalCacheDomain* Rigs = Native && Subsystem
		? Subsystem->GetDomain<UAcRuntimeSkeletalCacheDomain>() : nullptr;
	TMap<uint32, FAcPartDissolve> Previous = MoveTemp(PartDissolveHold);
	if (Rigs)
	{
		for (uint32 Index = 0; Index < Context.Frame->header.object_count; ++Index)
		{
			const AcObject& Object = Context.Frame->objects[Index];
			const FAcNativeOriginalViewAppearance* Appearance = Native->Appearance.Find(Object.object_id);
			if (!Appearance || Appearance->PartTranslucency.empty())
			{
				continue;
			}
			const ASkeletalMeshActor* Actor = Cast<ASkeletalMeshActor>(FindMirroredActor(Object.object_id));
			USkeletalMeshComponent* Component = Actor ? Actor->GetSkeletalMeshComponent() : nullptr;
			const USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
			const FAcRuntimeSkeletalCompose* Compose = Mesh ? Rigs->FindSetupCompose(Object.setup_id, Mesh) : nullptr;
			if (!Compose)
			{
				continue;
			}
			FAcPartDissolve PartDissolve;
			PartDissolve.Component = Component;
			for (const AcCore::FPartTranslucencyDrawOverride& Part : Appearance->PartTranslucency)
			{
				if (const TArray<int32>* Slots = Compose->PartToSlots.Find(static_cast<int32>(Part.PartIndex)))
				{
					for (const int32 Slot : *Slots)
					{
						PartDissolve.Slots.Add(Slot, FMath::Clamp(Part.Translucency, 0.0f, 1.0f));
					}
				}
			}
			if (!PartDissolve.Slots.IsEmpty())
			{
				PartDissolveHold.Add(Object.object_id, MoveTemp(PartDissolve));
			}
		}
	}
	for (const TPair<uint32, FAcPartDissolve>& Held : Previous)
	{
		if (!PartDissolveHold.Contains(Held.Key))
		{
			ReconcileHiddenDissolveSections(Held.Key, nullptr);
			if (AActor* Actor = FindMirroredActor(Held.Key))
			{
				ApplyMeshDissolve(Held.Key, Actor, CombinedDissolve(Held.Key));
			}
			else
			{
				DropDissolveOverrides(Held.Key);
			}
		}
	}
}

void UAcEffectsDomain::ReconcileHiddenDissolveSections(uint32 ObjectId, const FAcPartDissolve* PartDissolve)
{
	USkeletalMeshComponent* Component = PartDissolve ? PartDissolve->Component.Get() : nullptr;
	const USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
	FAcHiddenDissolveSections* Hidden = HiddenDissolveSections.Find(ObjectId);
	if (Hidden)
	{
		USkeletalMeshComponent* Previous = Hidden->Component.Get();
		if (const USkeletalMesh* PreviousMesh = Previous ? Previous->GetSkeletalMeshAsset() : nullptr)
		{
			Hidden->SlotsByLod.RemoveAll([&](const TPair<int32, int32>& Entry)
			{
				if (Previous == Component && Hidden->Mesh.Get() == PreviousMesh &&
					PartDissolve->Slots.FindRef(Entry.Key) >= 1.0f)
				{
					return false;
				}
				// The component can retain hidden material bits when a mesh swap keeps its LOD count.
				if (PreviousMesh->GetMaterials().IsValidIndex(Entry.Key) && Entry.Value < PreviousMesh->GetLODNum())
				{
					Previous->ShowMaterialSection(Entry.Key, INDEX_NONE, true, Entry.Value);
				}
				return true;
			});
		}
		else
		{
			Hidden->SlotsByLod.Reset();
		}
		if (Hidden->SlotsByLod.IsEmpty())
		{
			HiddenDissolveSections.Remove(ObjectId);
			Hidden = nullptr;
		}
	}
	if (!Mesh)
	{
		return;
	}
	// A fully transparent part has no draw at all, including depth and shadows. Only restore slots we hid.
	for (const TPair<int32, float>& Slot : PartDissolve->Slots)
	{
		if (Slot.Value < 1.0f)
		{
			continue;
		}
		for (int32 Lod = 0; Lod < Mesh->GetLODNum(); ++Lod)
		{
			if (Component->IsMaterialSectionShown(Slot.Key, Lod))
			{
				Component->ShowMaterialSection(Slot.Key, INDEX_NONE, false, Lod);
				if (!Hidden)
				{
					Hidden = &HiddenDissolveSections.Add(ObjectId, {Component, Component->GetSkeletalMeshAsset(), {}});
				}
				Hidden->SlotsByLod.AddUnique({Slot.Key, Lod});
			}
		}
	}
}

bool UAcEffectsDomain::IsDissolveOverride(UMaterialInterface* Bound) const
{
	UMaterialInstanceDynamic* AsMid = Cast<UMaterialInstanceDynamic>(Bound);
	return AsMid != nullptr && DissolveMidSources.Contains(AsMid);
}

UMaterialInterface* UAcEffectsDomain::ResolveDissolveOriginal(UMaterialInterface* Bound) const
{
	// A slot can already be carrying one of OUR fade materials when we enroll it: a hold whose
	// tracking was dropped without a restore (RevokeObject on an identity change mid-fade leaves
	// every slot the mirror had rebound), or a rebind observed while the fade was running. Recording
	// that fade material as the slot's Original is what made the portal drop leave the character
	// nearly invisible: the reform's restore put the stale dissolve MID -- frozen at its last
	// AcDissolve -- straight back onto the mesh. Wrapping one also picks the wrong master family
	// (its base IS a dissolve master), so CopyParameterOverrides finds no albedo and the body
	// flashes white. Unwrap back to the real material.
	//
	// NULLPTR MEANS "ours, but I no longer know what it replaced" -- not "not ours". Returning the
	// fade itself there would hand a caller the very material this exists to keep out of a lasting
	// binding, and the wrapper it built would not even be one of ours for the reform to reclaim.
	// Every caller must leave such a slot alone and retry once the fade resolves or ends.
	for (int32 Guard = 0; Bound != nullptr && Guard < 8; ++Guard)
	{
		UMaterialInstanceDynamic* AsMid = Cast<UMaterialInstanceDynamic>(Bound);
		if (AsMid == nullptr)
		{
			return Bound; // a real material
		}
		const TWeakObjectPtr<UMaterialInterface>* Source = DissolveMidSources.Find(AsMid);
		if (Source == nullptr)
		{
			return Bound; // a MID, but not one of ours (a weather wrapper, a compose MID)
		}
		if (!Source->IsValid())
		{
			return nullptr; // ours, source collected or reset away
		}
		Bound = Source->Get();
	}
	// Ours, but the chain did not terminate in the guard: treat it as unresolved rather than
	// handing back a fade material.
	return nullptr;
}

UMaterialInterface* UAcEffectsDomain::ResolveStableMaterial(
	const UObject* WorldContext, UMaterialInterface* Bound)
{
	// Only a dynamic instance can be one of our fades. Presentation owners ask for every slot every
	// tick, so a plain material skips the world and domain lookups (#4568).
	if (!Cast<UMaterialInstanceDynamic>(Bound))
	{
		return Bound;
	}
	const UWorld* World = WorldContext != nullptr ? WorldContext->GetWorld() : nullptr;
	UAcBridgeSubsystem* Bridge = World != nullptr
		? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcEffectsDomain* Effects = Bridge != nullptr ? Bridge->GetDomain<UAcEffectsDomain>() : nullptr;
	return Effects != nullptr ? Effects->ResolveDissolveOriginal(Bound) : Bound;
}

bool UAcEffectsDomain::RebaseDissolveOriginal(
	UMeshComponent& Component, int32 SlotIndex, UMaterialInstanceDynamic& NewOriginal)
{
	if (SlotIndex < 0 || SlotIndex >= Component.GetNumMaterials())
	{
		return false;
	}
	UMaterialInterface* Bound = Component.GetMaterial(SlotIndex);
	if (!IsDissolveOverride(Bound))
	{
		return false;
	}
	for (TPair<uint32, TArray<FAcDissolveSlot>>& Entry : DissolveOverrides)
	{
		for (FAcDissolveSlot& Slot : Entry.Value)
		{
			if (Slot.Comp.Get() != &Component || Slot.Index != SlotIndex)
			{
				continue;
			}
			UMaterialInstanceDynamic* Mid = Slot.Mid.Get();
			if (!Mid || Mid != Bound)
			{
				continue;
			}
			// CopyParameterOverrides resets overrides before copying, so preserve the active
			// dissolve controls across the parameter sync.
			float AcDissolve = 0.0f;
			const bool bHasAcDissolve = Mid->GetScalarParameterValue(TEXT("AcDissolve"), AcDissolve);
			float FadeStencil = 0.0f;
			const bool bHasFadeStencil = Slot.bFrontSurface &&
				Mid->GetScalarParameterValue(TEXT("FadeStencil"), FadeStencil);
			float ShadowDissolve = 0.0f;
			const bool bHasShadowDissolve = Slot.bFrontSurface &&
				Mid->GetScalarParameterValue(TEXT("ShadowDissolve"), ShadowDissolve);

			Slot.Original = &NewOriginal;
			DissolveMidSources.Add(Mid, &NewOriginal);
			RebuildDissolveSourceRoots();
			Mid->CopyParameterOverrides(&NewOriginal);
			if (bHasAcDissolve)
			{
				Mid->SetScalarParameterValue(TEXT("AcDissolve"), AcDissolve);
			}
			if (bHasFadeStencil)
			{
				Mid->SetScalarParameterValue(TEXT("FadeStencil"), FadeStencil);
			}
			if (bHasShadowDissolve)
			{
				Mid->SetScalarParameterValue(TEXT("ShadowDissolve"), ShadowDissolve);
			}
			return true;
		}
	}
	return false;
}

void UAcEffectsDomain::RebuildDissolveSourceRoots()
{
	// Prune only collected fade MIDs; a live MID standing in for a null original slot must stay
	// registered in DissolveMidSources so IsDissolveOverride and RestoreDissolveSlot still recognize it.
	for (auto It = DissolveMidSources.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	DissolveSourceRoots.Reset(DissolveMidSources.Num());
	TSet<UMaterialInterface*> UniqueSources;
	UniqueSources.Reserve(DissolveMidSources.Num());
	for (const TPair<TWeakObjectPtr<UMaterialInstanceDynamic>, TWeakObjectPtr<UMaterialInterface>>& Pair :
		DissolveMidSources)
	{
		if (UMaterialInterface* Source = Pair.Value.Get())
		{
			bool bAlreadyPresent = false;
			UniqueSources.Add(Source, &bAlreadyPresent);
			if (!bAlreadyPresent)
			{
				DissolveSourceRoots.Add(Source);
			}
		}
	}
}

void UAcEffectsDomain::DropDissolveOverrides(uint32 ObjectId)
{
	TArray<FAcDissolveSlot> Removed;
	if (!DissolveOverrides.RemoveAndCopyValue(ObjectId, Removed))
	{
		return;
	}
	bool bForgotAny = false;
	for (const FAcDissolveSlot& Slot : Removed)
	{
		// Forget MIDs that are no longer bound (e.g. despawned actor) so their source roots drop
		// immediately, while preserving mapping for a fade MID that still outlives tracking on a
		// live component (RevokeObject on an identity change mid-fade).
		UMeshComponent* Component = Slot.Comp.Get();
		UMaterialInstanceDynamic* Mid = Slot.Mid.Get();
		if (!Component || !Mid || Slot.Index >= Component->GetNumMaterials() ||
			Component->GetMaterial(Slot.Index) != Mid)
		{
			if (Mid)
			{
				DissolveMidSources.Remove(Mid);
				bForgotAny = true;
			}
		}
	}
	if (bForgotAny)
	{
		RebuildDissolveSourceRoots();
	}
}

void UAcEffectsDomain::ForgetDissolveMid(UMaterialInstanceDynamic* Mid)
{
	if (Mid != nullptr)
	{
		DissolveMidSources.Remove(Mid);
	}
	// Entries whose MID has been collected can never be looked up again.
	RebuildDissolveSourceRoots();
}

void UAcEffectsDomain::RestoreDissolveSlot(const FAcDissolveSlot& Slot)
{
	UMeshComponent* Component = Slot.Comp.Get();
	if (!Component || Slot.Index >= Component->GetNumMaterials())
	{
		ForgetDissolveMid(Slot.Mid.Get());
		return;
	}
	// A rebind can leave an earlier fade MID on the slot. If composition already rebound
	// a real material, keep its choice.
	UMaterialInterface* Bound = Component->GetMaterial(Slot.Index);
	if (!Bound || (Bound != Slot.Mid.Get() && !IsDissolveOverride(Bound)))
	{
		ForgetDissolveMid(Slot.Mid.Get());
		return;
	}
	UMaterialInterface* Original = ResolveDissolveOriginal(Bound);
	Component->SetMaterial(Slot.Index, Original ? Original : Slot.Original.Get());
	ForgetDissolveMid(Cast<UMaterialInstanceDynamic>(Bound));
	if (UMaterialInstanceDynamic* SlotMid = Slot.Mid.Get(); SlotMid && SlotMid != Bound)
	{
		ForgetDissolveMid(SlotMid);
	}
}

void UAcEffectsDomain::ApplyMeshDissolve(uint32 ObjectId, AActor* Actor, float Dissolve)
{
	if (Actor == nullptr)
	{
		return;
	}
	const FAcPartDissolve* Parts = PartDissolveHold.Find(ObjectId);
	ReconcileHiddenDissolveSections(ObjectId, Parts);
	const UMeshComponent* PartMesh = Parts ? Parts->Component.Get() : nullptr;
	const auto SlotDissolve = [=](const UMeshComponent* Component, int32 Slot)
	{
		const float Part = PartMesh && Component == PartMesh ? Parts->Slots.FindRef(Slot) : 0.0f;
		// Hidden sections already drop every pass. Keep their unfaded material ready for the next draw.
		return Part >= 1.0f ? 0.0f : FMath::Max(Dissolve, Part);
	};
	const bool bWantDissolve = Dissolve > KINDA_SMALL_NUMBER ||
		(PartMesh && Algo::AnyOf(Parts->Slots, [](const TPair<int32, float>& Slot)
		{
			return Slot.Value > KINDA_SMALL_NUMBER && Slot.Value < 1.0f;
		}));
	TArray<FAcDissolveSlot>* Slots = DissolveOverrides.Find(ObjectId);

	if (!bWantDissolve)
	{
		if (Slots != nullptr)
		{
			for (const FAcDissolveSlot& S : *Slots)
			{
				RestoreDissolveSlot(S);
			}
			for (const FAcDissolveSlot& S : *Slots)
			{
				if (UMeshComponent* MC = S.Comp.Get())
				{
					LeaveFrontSurface(*MC);
				}
			}
			DissolveOverrides.Remove(ObjectId);
		}
		FrontSurfaceStencils.Remove(ObjectId);
		// Components destroyed mid-fade can never be restored; forget them.
		for (auto It = FrontSurfaceComponents.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid()) { It.RemoveCurrent(); }
		}
		return;
	}

	// Lazily resolve the masked dissolve master; without it there is no faithful fade, so no-op (the
	// mesh stays opaque) rather than fall back to a pop.
	if (BodyDissolveMaster == nullptr)
	{
		BodyDissolveMaster = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/M_AcBodyDissolve.M_AcBodyDissolve"));
		if (BodyDissolveMaster == nullptr)
		{
			UE_LOG(LogAcObjectMirror, Warning,
				TEXT("dissolve: M_AcBodyDissolve missing; player mesh will not crossfade (reimport portalspace)"));
			return;
		}
	}
	// Classic runtime-only characters render through runtime-compose MIDs (M_RuntimeContent* masters,
	// albedo on a "BaseColor" param) rather than the imported BaseColorTexture / palette-LUT families.
	// Resolve the masked dissolve twin that shares those parameter names. Tolerate its absence:
	// imported-asset builds don't ship it and use the two masters above instead.
	if (RuntimeSurfaceDissolveMaster == nullptr && !bTriedRuntimeSurfaceDissolveMaster)
	{
		bTriedRuntimeSurfaceDissolveMaster = true;
		RuntimeSurfaceDissolveMaster = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurfaceDissolve.M_RuntimeContentSurfaceDissolve"));
	}
	if (PilotPbrDissolveMaster == nullptr && !bTriedPilotPbrDissolveMaster)
	{
		bTriedPilotPbrDissolveMaster = true;
		PilotPbrDissolveMaster = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbrDissolve.M_CreaturePilotPbrDissolve"));
	}

	// Build a masked-dissolve MID reproducing a source slot's exact look. Slots come from FOUR material
	// families: the cookless runtime-content masters (M_RuntimeContent*, albedo on "BaseColor"),
	// imported paletted ones (skin / hair / dyed clothing -- the LUT master's IndexTex + composed LUT),
	// the authored PBR master of Remastered items and creatures (M_CreaturePilotPbr, #3462), and the
	// rest through the plain BaseColorTexture surface. Pick the dissolve
	// twin of the SAME family so CopyParameterOverrides -- which copies by param name -- carries
	// every texture/param
	// across; then AcDissolve fades opacity. (Copying only BaseColorTexture, as a first cut did, lost
	// the palette and showed the raw tan base; wrapping a runtime-content slot with the BaseColorTexture
	// master left its "BaseColor" unbound and flashed the body white.)
	// A camera fade or a steady translucency then takes that dither twin's front-surface twin (#4750):
	// smooth transparency of the object's nearest surface instead of the dither's grain.
	const bool bFront = WantsFrontSurface(ObjectId);
	if (!bFront)
	{
		FrontSurfaceStencils.Remove(ObjectId);
	}
	// The shadow follows the object's own translucency, never the camera fade.
	const float ShadowDissolve = TranslucencyHold.FindRef(ObjectId);
	auto MakeDissolveMid = [this, bFront](UMaterialInterface* Source, bool& bOutFront) -> UMaterialInstanceDynamic*
	{
		bOutFront = false;
		UMaterialInterface* Variant = BodyDissolveMaster;
		if (Source != nullptr)
		{
			UMaterialInterface* Base = Source->GetBaseMaterial();
			float ExistingDissolve = 0.0f;
			const bool bOwnDissolve = Source->GetBlendMode() == BLEND_Masked &&
				Source->GetScalarParameterValue(FMaterialParameterInfo(TEXT("AcDissolve")), ExistingDissolve);
			const bool bRuntimeContent = Base != nullptr && Base != RuntimeSurfaceDissolveMaster
				&& Base->GetFName().ToString().StartsWith(TEXT("M_RuntimeContent"));
			// Remastered items and creatures (#3462): their authored PBR master has its own twin, which also fades a
			// see-through creature body (M_CreaturePilotPbrTranslucent shares the master's parameters).
			const bool bPilotPbr = Base != nullptr && (Base->GetFName() == TEXT("M_CreaturePilotPbr") ||
				Base->GetFName() == TEXT("M_CreaturePilotPbrTranslucent"));
			if (bOwnDissolve)
			{
				// Authored masked surfaces can implement the same fade contract directly.
				// Preserve their graph (and vertex data) instead of substituting a texture master.
				// Dynamic instances cannot parent another dynamic instance. Rebuild from
				// the authored base, then copy the live instance's parameters below.
				Variant = Base;
			}
			else if (bRuntimeContent)
			{
				// No matching twin (imported-asset build, or the asset not yet reimported): skip this
				// slot rather than wrap it with a foreign master, which samples the white default.
				if (RuntimeSurfaceDissolveMaster == nullptr)
				{
					return nullptr;
				}
				Variant = RuntimeSurfaceDissolveMaster;
			}
			else if (bPilotPbr)
			{
				// Without the twin, skip the slot rather than wrap it with a master that drops its textures.
				if (PilotPbrDissolveMaster == nullptr)
				{
					return nullptr;
				}
				Variant = PilotPbrDissolveMaster;
			}
			else if (Assets && Assets->GetPaletteDissolveMaster() != nullptr
				&& Assets->GetPaletteMaster() != nullptr
				&& Base == Assets->GetPaletteMaster()->GetBaseMaterial())
			{
				Variant = Assets->GetPaletteDissolveMaster();
			}
		}
		if (Variant == nullptr)
		{
			return nullptr;
		}
		if (UMaterialInterface* FrontTwin = bFront ? FindFrontSurfaceTwin(*Variant) : nullptr)
		{
			Variant = FrontTwin;
			bOutFront = true;
		}
		// The fade master at the player's surface shader tier, so a crossfade keeps the wet
		// response the surface it stands in for shows (issue #2701).
		if (Assets)
		{
			Variant = Assets->ResolveSurfaceShaderVariant(Variant);
		}
		UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Variant, this);
		if (UMaterialInstance* SrcInst = Cast<UMaterialInstance>(Source))
		{
			Mid->CopyParameterOverrides(SrcInst); // BaseColor, BaseColorTexture, or IndexTex + composed LUT
		}
		// Remember what this fade material stands in for, so a later enrollment that finds it still
		// bound resolves the REAL slot material instead of treating the fade as the original.
		DissolveMidSources.Add(Mid, Source);
		if (Source != nullptr)
		{
			DissolveSourceRoots.AddUnique(Source);
		}
		return Mid;
	};

	if (Slots == nullptr)
	{
		Slots = &DissolveOverrides.Add(ObjectId);
	}
	TMap<UMeshComponent*, bool> ComponentFront;
	Slots->RemoveAll([&](const FAcDissolveSlot& Slot)
	{
		UMeshComponent* Component = Slot.Comp.Get();
		if (!Component || Slot.Index >= Component->GetNumMaterials())
		{
			ForgetDissolveMid(Slot.Mid.Get());
			return true;
		}
		if (SlotDissolve(Component, Slot.Index) > KINDA_SMALL_NUMBER)
		{
			return false;
		}
		RestoreDissolveSlot(Slot);
		ComponentFront.FindOrAdd(Component) = false;
		return true;
	});

	// Reconcile every active apply, not only ENTER. Equipment and part-swap followers can be
	// attached while a camera fade is already held; enrolling only the initial component set
	// left newly equipped armor opaque until the player exited and re-entered the fade zone.
	Actor->ForEachComponent<UMeshComponent>(/*bIncludeFromChildActors*/ false,
		[&](UMeshComponent* MC)
		{
			if (MC->IsA<UInstancedStaticMeshComponent>() || MC->IsA<UAcParticlePrimitive>())
			{
				return;
			}
			const int32 Num = MC->GetNumMaterials();
			for (int32 i = 0; i < Num; ++i)
			{
				if (SlotDissolve(MC, i) <= KINDA_SMALL_NUMBER)
				{
					continue;
				}
				const bool bAlreadyTracked = Slots->ContainsByPredicate(
					[MC, i](const FAcDissolveSlot& S)
				{
					return S.Comp.Get() == MC && S.Index == i;
				});
				if (bAlreadyTracked)
				{
					continue;
				}
				UMaterialInterface* Bound = MC->GetMaterial(i);
				UMaterialInterface* Orig = ResolveDissolveOriginal(Bound);
				if (Orig == nullptr && Bound != nullptr)
				{
					// One of our fades whose source we no longer know. Wrapping it would pick the
					// wrong master family (white) and record the fade as this slot's restore
					// target; leave it untracked so a later apply retries.
					continue;
				}
				bool bSlotFront = false;
				UMaterialInstanceDynamic* Mid = MakeDissolveMid(Orig, bSlotFront);
				if (Mid == nullptr)
				{
					// No faithful dissolve twin for this slot's family (e.g. a runtime-content build
					// missing M_RuntimeContentSurfaceDissolve): leave it opaque and untracked so a
					// later apply retries.
					continue;
				}
				MC->SetMaterial(i, Mid);
				FAcDissolveSlot S;
				S.Comp = MC; S.Index = i; S.Original = Orig; S.Mid = Mid;
				S.bWantedFrontSurface = bFront;
				S.bFrontSurface = bSlotFront;
				Slots->Add(S);
			}
		});

	// Drive AcDissolve on every override MID each frame. If the mirror rebound a slot (a palette
	// shift / part swap during the dissolve), rebuild our MID from its NEW material so the fade keeps
	// the current look and the restore target stays correct -- our override wins the frame. A slot
	// built for the other mode (a portal ramp starting on a steady-translucent weapon) rebuilds too.
	const int32 FadeStencil = bFront ? AcquireFrontSurfaceStencil(ObjectId) : 0;
	for (FAcDissolveSlot& S : *Slots)
	{
		UMeshComponent* MC = S.Comp.Get();
		if (MC == nullptr)
		{
			continue;
		}
		UMaterialInstanceDynamic* Mid = S.Mid.Get();
		if (Mid == nullptr || MC->GetMaterial(S.Index) != Mid || S.bWantedFrontSurface != bFront)
		{
			UMaterialInterface* Bound = MC->GetMaterial(S.Index);
			UMaterialInterface* Now = ResolveDissolveOriginal(Bound);
			if (Now == nullptr && Bound != nullptr)
			{
				continue; // unresolved fade -- see the enrollment guard above
			}
			ForgetDissolveMid(Mid);
			S.Original = Now;
			bool bSlotFront = false;
			Mid = MakeDissolveMid(Now, bSlotFront);
			if (Mid != nullptr) { MC->SetMaterial(S.Index, Mid); }
			S.Mid = Mid;
			S.bWantedFrontSurface = bFront;
			S.bFrontSurface = Mid != nullptr && bSlotFront;
		}
		if (Mid != nullptr)
		{
			Mid->SetScalarParameterValue(TEXT("AcDissolve"), SlotDissolve(MC, S.Index));
		}
		if (Mid != nullptr && S.bFrontSurface)
		{
			Mid->SetScalarParameterValue(TEXT("FadeStencil"), static_cast<float>(FadeStencil));
			const float Part = MC == PartMesh ? Parts->Slots.FindRef(S.Index) : 0.0f;
			Mid->SetScalarParameterValue(TEXT("ShadowDissolve"), FMath::Max(ShadowDissolve, Part));
		}
		ComponentFront.FindOrAdd(MC) |= S.bFrontSurface;
	}
	// Every component of the object shares the object's stencil, so its body, armour, hair and held
	// items keep only their nearest surface together. A mesh kept out of the main pass draws nothing,
	// so it writes no custom depth either: a Remastered creature hides its Local driver that way, and the
	// driver's surface poking in front of the authored body cut holes in a see-through one's front surface.
	for (const TPair<UMeshComponent*, bool>& Component : ComponentFront)
	{
		if (Component.Value && Component.Key->bRenderInMainPass)
		{
			EnterFrontSurface(*Component.Key, FadeStencil);
		}
		else
		{
			LeaveFrontSurface(*Component.Key);
		}
	}
}
