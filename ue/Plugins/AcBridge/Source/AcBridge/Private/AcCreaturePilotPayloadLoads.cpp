#include "AcCreaturePilotPayloadLoads.h"
#include "AcBridgeLog.h"
#include "AcCharacterLod.h"
#include "AcCreaturePilotFaces.h"
#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotFx.h"
#include "AcCreaturePilotMeshBin.h"
#include "AcCreaturePilotPayload.h"
#include "AcCreatureVariantTint.h"
#include "AcDomainProfile.h"
#include "AcVideoMemory.h"
#include "Algo/AnyOf.h"
#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

bool AcCreaturePilotPayload::ReadMeshSource(const FString& Directory, FAcCreaturePilotBakedMesh& Out, FString& OutError)
{
	Out = FAcCreaturePilotBakedMesh();
	FAcRuntimeSkeletalMeshData Mesh;
	FString Json;
	if (!FFileHelper::LoadFileToString(Json,*FPaths::Combine(Directory,TEXT("mesh.json"))))
	{ OutError = TEXT("cannot read authored mesh.json"); return false; }
	if (!AcReadCreaturePilotPayload(Json,Mesh,OutError)) { return false; }
	// The text is the largest thing a read holds; the parsed mesh is all the rest needs.
	Json.Empty();
	TOptional<FAcCreaturePilotBoneMap> BoneMap;
	if (!AcLoadCreaturePilotBoneMap(Directory,Mesh.Bones,BoneMap,OutError)) { return false; }
	// What the fit reads from the authored surface; the authored vertices themselves are not kept (ADR 0057).
	Out.Surface = FAcCreaturePilotSurface::Measure(Mesh, BoneMap ? TConstArrayView<int32>(BoneMap->PartOfBone) : TConstArrayView<int32>());
	// Coarser levels of detail (#4527): lod1/mesh.json onward, on the detail level's bones (the split checks them).
	TArray<FAcRuntimeSkeletalMeshData> Coarser;
	for (int32 Level = 1; ; ++Level)
	{
		const FString LevelPath = FPaths::Combine(Directory,FString::Printf(TEXT("lod%d"),Level),TEXT("mesh.json"));
		if (!FPaths::FileExists(LevelPath)) { break; }
		FString LevelJson;
		if (!FFileHelper::LoadFileToString(LevelJson,*LevelPath) || !AcReadCreaturePilotPayload(LevelJson,Coarser.AddDefaulted_GetRef(),OutError))
		{ OutError = FString::Printf(TEXT("authored lod%d/mesh.json rejected: %s"),Level,*OutError); return false; }
	}
	// The measured floor each level may draw at (lods.json, tools/creature_pilot/lods.py). Levels without it draw
	// whole at the detail level rather than risk a coarse one too near.
	FAcCharacterLodRule LodRule;
	if (!Coarser.IsEmpty())
	{
		FString LodsJson, LodsError;
		if (!FFileHelper::LoadFileToString(LodsJson,*FPaths::Combine(Directory,TEXT("lods.json"))) ||
			!AcCharacterLod::ReadRule(LodsJson,Coarser.Num(),LodRule,LodsError))
		{
			UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT %s draws its detail level only: %s"),*Directory,
				LodsError.IsEmpty() ? TEXT("lods.json is missing") : *LodsError);
			Coarser.Reset();
		}
	}
	// Cut the drawn body at its retail joints, so parts retail carries out of their sockets come away whole (#4491).
	// A payload that keeps every joint closed (bones-2 keep_parts_attached) never detaches a part, so draw it whole
	// without seam cuts or stump-cap fans (which otherwise span hollow openings such as a wide-open jaw/throat).
	// A humanoid's bones group by the role they play, which names the same parts in either Local part order.
	const bool bKeepWhole = BoneMap && BoneMap->bKeepPartsAttached;
	FString SplitError;
	bool bDidSplit = false;
	if (!bKeepWhole)
	{
		TArray<int32> GroupOfBone;
		for (int32 Bone = 0; Bone < Mesh.Bones.Num(); ++Bone)
		{
			GroupOfBone.Add(BoneMap ? BoneMap->PartOfBone[Bone] : FAcCreaturePilotFit::HumanoidRole(Mesh.Bones[Bone].Name));
		}
		bDidSplit = AcCreaturePilotSeams::Split(Mesh, Coarser, GroupOfBone, Out.Split, SplitError);
		if (!bDidSplit)
		{
			// A humanoid bone the fit cannot map is refused when the fit binds; anything else draws whole, as before seams.
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT %s draws without seams: %s"), *Directory, *SplitError);
		}
	}
	if (!bDidSplit)
	{
		Out.Split = {};
		Out.Split.CapStarts.Add(Mesh.Vertices.Num());
		for (const FAcRuntimeSkeletalMeshData& Level : Coarser) { Out.Split.CapStarts.Add(Level.Vertices.Num()); }
		Out.Split.Render = Mesh;
		Out.Split.Coarser = MoveTemp(Coarser);
		Out.Split.AuthoredBones = Mesh.Bones.Num();
	}
	Out.Bones = MoveTemp(Mesh.Bones);
	Out.Split.Lods = LodRule;
	Out.BoundsBasis = FAcRuntimeSkeletalMesh::MakeBoundsBasis(Out.Split.Render);
	return true;
}

/** A baked mesh was measured under this payload's bone groups (bones.json, or the humanoid roles): its surface facts are
 *  the rigid fit's, measured under this very bone map, exactly when it has one, and each seam ghost is the one AcCreaturePilotSeams::Split makes
 *  under those groups: render bone AuthoredBones + K is "<source bone>_Seam<group>" under the root, Ghosts[K].Y is the
 *  first bone of that group, and the source bone is in another group. */
static bool AcBakedMatchesBoneGroups(const FAcCreaturePilotAuthored& Authored, FString& OutError)
{
	const FAcCreaturePilotSplit& Split = Authored.Split;
	// The rigid fit's surface facts were measured under this bones.json exactly, a humanoid's without one.
	const TArray<int32> NoMap;
	if (Authored.Surface.PartOfBone != (Authored.BoneMap ? Authored.BoneMap->PartOfBone : NoMap) ||
		Authored.Surface.Skinned.Num() != Authored.Surface.PartOfBone.Num())
	{
		OutError = TEXT("mesh.bin surface was measured for another bone map; bake again");
		return false;
	}
	if (Split.Ghosts.IsEmpty()) { return true; }
	TArray<int32> GroupOfBone;
	for (int32 Bone = 0; Bone < Authored.Bones.Num(); ++Bone)
	{
		GroupOfBone.Add(Authored.BoneMap ? Authored.BoneMap->PartOfBone[Bone] : FAcCreaturePilotFit::HumanoidRole(Authored.Bones[Bone].Name));
	}
	for (int32 Ghost = 0; Ghost < Split.Ghosts.Num(); ++Ghost)
	{
		const FIntPoint& Pair = Split.Ghosts[Ghost];
		const int32 Group = GroupOfBone[Pair.Y];
		const FAcRuntimeSkeletalBone& Render = Split.Render.Bones[Split.AuthoredBones + Ghost];
		const FName Expected(*FString::Printf(TEXT("%s_Seam%d"), *Authored.Bones[Pair.X].Name.ToString(), Group));
		if (Group < 0 || GroupOfBone.IndexOfByKey(Group) != Pair.Y || GroupOfBone[Pair.X] == Group ||
			Render.Name != Expected || Render.ParentIndex != 0)
		{
			OutError = TEXT("mesh.bin seam ghosts do not match this payload's bone groups; bake again");
			return false;
		}
	}
	return true;
}

bool AcCreaturePilotPayload::Read(const FString& Directory, FAcCreaturePilotPayloadRead& OutRead, FString& OutError,
	EAcCreaturePayloadTier Tier)
{
	OutRead = FAcCreaturePilotPayloadRead();
	FAcCreaturePilotAuthored& Out = OutRead.Authored;
	Out.Directory = Directory;
	Out.Tier = Tier;
	const bool bFar = Tier == EAcCreaturePayloadTier::Far;
	// The baked mesh (ADR 0057) when this build reads it: no JSON, no seam split. A game build ships only mesh.bin; the
	// editor falls back to mesh.json for a payload not baked, or baked by another reader version.
	FAcCreaturePilotBakedMesh Baked;
	const FString BinPath = FPaths::Combine(Directory,AcCreaturePilotMeshBin::FileName);
	if (FPaths::FileExists(BinPath))
	{
		FString BinError;
		OutRead.bBakedMesh = AcCreaturePilotMeshBin::ReadFile(BinPath,bFar,Baked,BinError);
		if (!OutRead.bBakedMesh)
		{
			if (!FPaths::FileExists(FPaths::Combine(Directory,TEXT("mesh.json")))) { OutError = BinError; return false; }
			UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT %s: %s; reading mesh.json"),*Directory,*BinError);
		}
	}
	if (!OutRead.bBakedMesh)
	{
		if (!ReadMeshSource(Directory,Baked,OutError)) { return false; }
		// Far keeps the coarsest level alone, as mesh.bin's Far read does.
		FAcCreaturePilotSplit& Split = Baked.Split;
		if (bFar && !Split.Coarser.IsEmpty())
		{
			Split.Render = Split.Coarser.Pop();
			Split.Coarser.Reset();
			Split.CapStarts = {Split.CapStarts.Last()};
		}
	}
	Out.Bones = MoveTemp(Baked.Bones);
	Out.Surface = MoveTemp(Baked.Surface);
	Out.Split = MoveTemp(Baked.Split);
	Out.BoundsBasis = MoveTemp(Baked.BoundsBasis);
	if (!AcLoadCreaturePilotBoneMap(Directory,Out.Bones,Out.BoneMap,OutError)) { return false; }
	if (OutRead.bBakedMesh && !AcBakedMatchesBoneGroups(Out,OutError)) { return false; }
	// Optional authored grip corrections (issue #1504). A present but malformed file is a
	// rejected payload, not a silent identity: the creator must see the intake fail.
	const FString GripsPath = FPaths::Combine(Directory,TEXT("grips.json"));
	if (FPaths::FileExists(GripsPath))
	{
		FString GripsJson;
		if (!FFileHelper::LoadFileToString(GripsJson,*GripsPath) || !AcReadCreaturePilotGrips(GripsJson,Out.Grips,OutError))
		{ OutError = TEXT("authored grips.json rejected"); return false; }
	}
	if (!AcLoadCreaturePilotFitSettings(Directory,Out.Fit,OutError)) { return false; }
	// Validated here so a malformed palette rejects the payload; each pilot reads it for its tint.
	TOptional<FAcCreaturePilotPalette> Palette;
	if (!AcLoadCreaturePilotPalette(Directory,Palette,OutError)) { return false; }
	TOptional<FAcCreaturePilotFaces> Faces;
	if (!AcLoadCreaturePilotFaces(Directory,Faces,OutError)) { return false; }
	TArray<FName> BoneNames;
	for (const FAcRuntimeSkeletalBone& Bone : Out.Bones) { BoneNames.Add(Bone.Name); }
	TOptional<FAcCreaturePilotFx> Fx;
	if (!AcLoadCreaturePilotFx(Directory,BoneNames,Fx,OutError)) { return false; }
	if (Fx && Fx->FurSwayCm > 0 && !Out.Split.Render.bVertexColors)
	{ OutError = TEXT("fx.json fur_sway_cm needs the mesh's per-vertex sway weights"); return false; }
	// A pulse or cloth-tinted glow operates on emissive.png; wet_coat operates on wet.png.
	if (Fx && (Fx->GlowPulsePeriod > 0 || Fx->bEmissiveTintCloth || Fx->GlowWaveSpeed > 0 || Fx->MagmaFlow > 0) &&
		!AcPayloadMapExists(Directory,TEXT("emissive.png")))
	{ OutError = TEXT("fx.json glow_pulse, glow_wave_speed, magma_flow and emissive_tint_cloth need emissive.png"); return false; }
	if (Fx && Fx->WetStrength > 0 && !AcPayloadMapExists(Directory,TEXT("wet.png")))
	{ OutError = TEXT("fx.json wet_coat needs wet.png"); return false; }
	if (Fx && Fx->CrystalOptical > 0 && Fx->Translucency <= 0)
	{ OutError = TEXT("fx.json crystal_optical needs translucency above 0"); return false; }
	if (Fx && Fx->WaterOptical > 0 && Fx->Translucency <= 0)
	{ OutError = TEXT("fx.json water_optical needs translucency above 0"); return false; }
	if (Fx)
	{
		OutRead.bFx = true;
		// fx-3's translucency picks the see-through master; the pilot then writes custom depth (InitializePilot).
		OutRead.Translucency = Fx->Translucency;
		OutRead.FurSwayCm = Fx->FurSwayCm;
		OutRead.MarkingGlow = Fx->MarkingGlow;
		OutRead.GlowPulsePeriod = Fx->GlowPulsePeriod;
		OutRead.GlowPulseDepth = Fx->GlowPulseDepth;
		OutRead.SurfaceSpecular = Fx->SurfaceSpecular;
		OutRead.GlowWaveSpeed = Fx->GlowWaveSpeed;
		OutRead.MagmaFlow = Fx->MagmaFlow;
		OutRead.CrystalOptical = Fx->CrystalOptical;
		OutRead.WaterOptical = Fx->WaterOptical;
		OutRead.WetStrength = Fx->WetStrength;
		OutRead.WetFlowSpeed = Fx->WetFlowSpeed;
		OutRead.WetDarkening = Fx->WetDarkening;
		OutRead.bEmissiveTintCloth = Fx->bEmissiveTintCloth;
	}
	if (!AcReadCreaturePilotMaterialMaps(Directory,OutRead.Maps,OutError,bFar ? FarMapEdge : 0)) { return false; }
	if (OutRead.SurfaceSpecular > 0.0f && !OutRead.Maps.bPbr)
	{
		OutError = TEXT("fx.json surface_specular needs the normal/roughness/metallic trio");
		return false;
	}
	return true;
}

bool AcCreaturePilotPayload::Prepare(FAcCreaturePilotPayloadRead& Read, FString& OutError)
{
	if (Read.Mesh) { return true; }
	if (!AcPrepareCreaturePilotMaterialMaps(Read.Maps,OutError)) { return false; }
	const FAcCreaturePilotSplit& Split = Read.Authored.Split;
	// Only the editor's review tools read a drawn body's geometry: the game's markings use the split it was made from.
	Read.Mesh = AcCharacterLod::PrepareMesh(Split.Render,Split.Coarser,Split.Lods,OutError,GIsEditor);
	return Read.Mesh.IsValid();
}

USkeletalMesh* AcCreaturePilotPayload::Build(FAcCreaturePilotPayloadRead& Read, FString& OutError)
{
	check(IsInGameThread());
	if (!Prepare(Read,OutError)) { return nullptr; }
	UMaterialInstanceDynamic* Material = AcCreateCreaturePilotMaterial(Read.Maps,OutError,Read.Translucency);
	if (!Material) { return nullptr; }
	// The textures have the baked maps' pixels; what is left of the maps goes with the read.
	Read.Maps = FAcCreaturePilotMaterialMaps();
	if (Read.bFx)
	{
		Material->SetScalarParameterValue(TEXT("FurSway"),Read.FurSwayCm);
		Material->SetScalarParameterValue(TEXT("MarkingsGlow"),Read.MarkingGlow);
		// fx-5: the glow breathes where emissive.png's alpha is below 1 (the material's CreatureGlow).
		if (Read.GlowPulseDepth > 0.0f)
		{
			Material->SetScalarParameterValue(TEXT("GlowPulsePeriod"),Read.GlowPulsePeriod);
			Material->SetScalarParameterValue(TEXT("GlowPulseDepth"),Read.GlowPulseDepth);
		}
		// fx-6: dielectric specular + glossy chitin Fresnel, traveling pulse wave, cloth-tinted emissive, wet ichor coat.
		if (Read.SurfaceSpecular > 0.0f)
		{
			Material->SetScalarParameterValue(TEXT("SurfaceSpecular"),Read.SurfaceSpecular);
		}
		if (Read.GlowWaveSpeed > 0.0f)
		{
			Material->SetScalarParameterValue(TEXT("GlowWaveSpeed"),Read.GlowWaveSpeed);
		}
		if (Read.MagmaFlow > 0.0f)
		{
			Material->SetScalarParameterValue(TEXT("MagmaFlow"),Read.MagmaFlow);
		}
		if (Read.CrystalOptical > 0.0f)
		{
			Material->SetScalarParameterValue(TEXT("CrystalOptical"),Read.CrystalOptical);
		}
		if (Read.WaterOptical > 0.0f)
		{
			Material->SetScalarParameterValue(TEXT("WaterOptical"),Read.WaterOptical);
		}
		if (Read.bEmissiveTintCloth)
		{
			Material->SetScalarParameterValue(TEXT("EmissiveTintCloth"),1.0f);
		}
		if (Read.WetStrength > 0.0f)
		{
			Material->SetScalarParameterValue(TEXT("WetStrength"),Read.WetStrength);
			Material->SetScalarParameterValue(TEXT("WetFlowSpeed"),Read.WetFlowSpeed);
			Material->SetScalarParameterValue(TEXT("WetDarkening"),Read.WetDarkening);
		}
	}
	TArray<UMaterialInterface*> Materials = {Material};
	const TSharedPtr<FAcRuntimeSkeletalPrepared> Prepared = MoveTemp(Read.Mesh);
	return AcCharacterLod::BuildPreparedMesh(Read.Authored.Split.Render,*Prepared,Materials,nullptr,OutError);
}

FAcCreaturePilotPayloadLoads::FReadResult FAcCreaturePilotPayloadLoads::ReadDirectory(const FString& Directory,
	EAcCreaturePayloadTier Tier)
{
	FReadResult Result;
	const double Start = FPlatformTime::Seconds();
	TSharedRef<FAcCreaturePilotPayloadRead> Read = MakeShared<FAcCreaturePilotPayloadRead>();
	if (AcCreaturePilotPayload::Read(Directory,*Read,Result.Error,Tier) &&
		AcCreaturePilotPayload::Prepare(*Read,Result.Error)) { Result.Read = Read; }
	Result.Milliseconds = (FPlatformTime::Seconds() - Start) * 1000.0;
	return Result;
}

TSharedPtr<const FAcCreaturePilotAuthored> FAcCreaturePilotPayloadLoads::Load(const FString& Directory, FString& OutError)
{
	FReadResult Result = ReadDirectory(Directory, EAcCreaturePayloadTier::Near);
	if (!Result.Read) { OutError = Result.Error; return nullptr; }
	USkeletalMesh* Mesh = AcCreaturePilotPayload::Build(*Result.Read,OutError);
	if (!Mesh) { return nullptr; }
	TSharedRef<FAcCreaturePilotAuthored> Authored = MakeShared<FAcCreaturePilotAuthored>(MoveTemp(Result.Read->Authored));
	Authored->SkeletalMesh = Mesh;
	return Authored;
}

FString FAcCreaturePilotPayloadLoads::LoadKey(const FString& Directory, EAcCreaturePayloadTier Tier)
{
	return Tier == EAcCreaturePayloadTier::Far ? Directory + TEXT("|far") : Directory;
}

TSharedPtr<const FAcCreaturePilotAuthored> FAcCreaturePilotPayloadLoads::FindLoaded(const FString& Key) const
{
	// A load whose mesh has been collected (nothing drew it) is loaded again rather than shared.
	const TWeakPtr<const FAcCreaturePilotAuthored>* Existing = Loaded.Find(Key);
	TSharedPtr<const FAcCreaturePilotAuthored> Authored = Existing ? Existing->Pin() : nullptr;
	return Authored && Authored->SkeletalMesh.IsValid() ? Authored : nullptr;
}

TSharedPtr<const FAcCreaturePilotAuthored> FAcCreaturePilotPayloadLoads::Finish(const FString& Key,
	FReadResult&& Result, FString& OutError)
{
	if (!Result.Read)
	{
		OutError = Result.Error;
		Failed.Add(Key,OutError);
		return nullptr;
	}
	const double Start = FPlatformTime::Seconds();
	USkeletalMesh* Mesh = AcCreaturePilotPayload::Build(*Result.Read,OutError);
	if (!Mesh)
	{
		Failed.Add(Key,OutError);
		return nullptr;
	}
	TSharedRef<FAcCreaturePilotAuthored> Authored = MakeShared<FAcCreaturePilotAuthored>(MoveTemp(Result.Read->Authored));
	Authored->SkeletalMesh = Mesh;
	Loaded.Add(Key,Authored);
	UE_LOG(LogAcCharacter,Display,TEXT("AC_CREATURE_PILOT payload loaded %s (%s): read %.0f ms (%s), built %.0f ms on the game thread"),
		*FPaths::GetCleanFilename(Authored->Directory),Authored->Tier == EAcCreaturePayloadTier::Far ? TEXT("far") : TEXT("near"),
		Result.Milliseconds,Result.Read->bBakedMesh ? TEXT("mesh.bin") : TEXT("mesh.json"),(FPlatformTime::Seconds() - Start) * 1000.0);
	return Authored;
}

TSharedPtr<const FAcCreaturePilotAuthored> FAcCreaturePilotPayloadLoads::Find(const FString& Directory, FString& OutError)
{
	check(IsInGameThread());
	const FString Key = LoadKey(Directory, EAcCreaturePayloadTier::Near);
	if (TSharedPtr<const FAcCreaturePilotAuthored> Authored = FindLoaded(Key)) { return Authored; }
	// A directory that failed is refused again without reloading: a late failure (fx.json, say)
	// comes after its maps were decoded, and every row naming it would decode them again.
	if (const FString* Failure = Failed.Find(Key))
	{
		OutError = *Failure;
		return nullptr;
	}
	FReadResult Result;
	// A read still waiting for a slot is done here and now, as one never requested is.
	FPendingRead* Running = Reading.Find(Key);
	if (Running && Running->Task.IsValid()) { Result = MoveTemp(Running->Task.GetResult()); }
	else { Result = ReadDirectory(Directory, EAcCreaturePayloadTier::Near); }
	Reading.Remove(Key);
	return Finish(Key,MoveTemp(Result),OutError);
}

TSharedPtr<const FAcCreaturePilotAuthored> FAcCreaturePilotPayloadLoads::Request(const FString& Directory,
	EAcCreaturePayloadTier Tier, bool& bOutPending, FString& OutError)
{
	check(IsInGameThread());
	bOutPending = false;
	const FString Key = LoadKey(Directory, Tier);
	if (TSharedPtr<const FAcCreaturePilotAuthored> Authored = FindLoaded(Key)) { return Authored; }
	if (const FString* Failure = Failed.Find(Key))
	{
		OutError = *Failure;
		return nullptr;
	}
	const double Now = FPlatformTime::Seconds();
	FPendingRead* Running = Reading.Find(Key);
	if (!Running)
	{
		// Straight to a worker when a slot is free and nothing waits ahead of it; otherwise Update starts it in turn.
		const bool bNoneQueued = !Algo::AnyOf(Reading, [](const TPair<FString,FPendingRead>& Entry) { return !Entry.Value.Task.IsValid(); });
		FPendingRead& Added = Reading.Add(Key);
		Added.Directory = Directory;
		Added.Tier = Tier;
		Added.LastRequestSeconds = Now;
		Added.Order = NextReadOrder++;
		if (bNoneQueued && RunningReads() < MaxReads) { StartRead(Added); }
		bOutPending = true;
		return nullptr;
	}
	Running->LastRequestSeconds = Now;
	if (!Running->Task.IsValid() || !Running->Task.IsCompleted())
	{
		bOutPending = true;
		return nullptr;
	}
	// Building makes the textures and the mesh on the game thread: one a frame keeps a crowd's first sighting from
	// stacking every build into one hitch. A read that failed has nothing to build.
	if (Running->Task.GetResult().Read)
	{
		if (LastBuildFrame == GFrameCounter)
		{
			bOutPending = true;
			return nullptr;
		}
		LastBuildFrame = GFrameCounter;
	}
	FReadResult Result = MoveTemp(Running->Task.GetResult());
	Reading.Remove(Key);
	return Finish(Key,MoveTemp(Result),OutError);
}

void FAcCreaturePilotPayloadLoads::NoteNearWanted(const FString& Directory, double NowSeconds, double Prominence)
{
	FNearWish& Wish = NearWishes.FindOrAdd(Directory);
	// Several registrations can draw one payload: within a frame its most prominent creature counts.
	Wish.Prominence = Wish.Frame == GFrameCounter ? FMath::Max(Wish.Prominence, Prominence) : Prominence;
	Wish.Seconds = NowSeconds;
	Wish.Frame = GFrameCounter;
}

void FAcCreaturePilotPayloadLoads::HoldNear(const FString& Directory, double UntilSeconds)
{
	FNearWish& Wish = NearWishes.FindOrAdd(Directory);
	Wish.HeldUntilSeconds = FMath::Max(Wish.HeldUntilSeconds, UntilSeconds);
}

EAcCreaturePayloadTier FAcCreaturePilotPayloadLoads::WantedTier(const FString& Directory) const
{
	return NearGranted.Contains(Directory) ? EAcCreaturePayloadTier::Near : EAcCreaturePayloadTier::Far;
}

int64 FAcCreaturePilotPayloadLoads::NearBytes(const FString& Directory)
{
	if (const int64* Known = NearCosts.Find(Directory)) { return *Known; }
	AcDomainProfile::FStep Step(TEXT("near sizes"));
	return NearCosts.Add(Directory, AcCreaturePilotPayload::EstimateNearBytes(Directory));
}

TMap<FString,int64> FAcCreaturePilotPayloadLoads::ResidentNear()
{
	TMap<FString,int64> Resident;
	for (const TPair<FString,TWeakPtr<const FAcCreaturePilotAuthored>>& Entry : Loaded)
	{
		const TSharedPtr<const FAcCreaturePilotAuthored> Authored = Entry.Value.Pin();
		if (!Authored || Authored->Tier != EAcCreaturePayloadTier::Near || !Authored->SkeletalMesh.IsValid()) { continue; }
		Resident.Add(Authored->Directory, NearBytes(Authored->Directory));
	}
	return Resident;
}

int64 FAcCreaturePilotPayloadLoads::ResidentNearBytes()
{
	int64 Bytes = 0;
	for (const TPair<FString,int64>& Entry : ResidentNear()) { Bytes += Entry.Value; }
	return Bytes;
}

void FAcCreaturePilotPayloadLoads::Update(double NowSeconds, int64 NearBudgetBytes)
{
	check(IsInGameThread());
	struct FCandidate
	{
		FString Directory;
		double Rank = 0.0;
		bool bHeld = false;
	};
	TArray<FCandidate> Candidates;
	for (auto It = NearWishes.CreateIterator(); It; ++It)
	{
		const bool bHeld = NowSeconds < It.Value().HeldUntilSeconds;
		if (!bHeld && NowSeconds - It.Value().Seconds > NearHoldSeconds) { It.RemoveCurrent(); continue; }
		// One whose Near load failed draws Far whatever it is granted, so it takes no room.
		if (Failed.Contains(LoadKey(It.Key(), EAcCreaturePayloadTier::Near))) { continue; }
		Candidates.Add({It.Key(), It.Value().Prominence * (NearGranted.Contains(It.Key()) ? GrantKeepFactor : 1.0), bHeld});
	}
	Candidates.StableSort([](const FCandidate& A, const FCandidate& B)
	{
		return A.bHeld != B.bHeld ? A.bHeld : A.Rank > B.Rank;
	});
	// The payloads that should be Near: the least prominent go Far first, and once one does not fit, none after it does.
	TArray<const FCandidate*> Wanted;
	int64 WantedBytes = 0;
	for (const FCandidate& Candidate : Candidates)
	{
		const int64 Cost = NearBytes(Candidate.Directory);
		if (!Candidate.bHeld && WantedBytes + Cost > NearBudgetBytes) { break; }
		WantedBytes += Cost;
		Wanted.Add(&Candidate);
	}
	// A payload that loses its grant stays loaded until its creatures have their Far load, so every Near load still held
	// counts against the budget: one that is resident keeps its grant, and a new one is granted only into the room the
	// others leave (it waits for a demoted one to go).
	const TMap<FString,int64> Resident = ResidentNear();
	int64 Occupied = 0;
	for (const TPair<FString,int64>& Entry : Resident) { Occupied += Entry.Value; }
	TSet<FString> Granted;
	for (const FCandidate* Candidate : Wanted)
	{
		const FString& Directory = Candidate->Directory;
		if (!Resident.Contains(Directory))
		{
			const int64 Cost = NearBytes(Directory);
			if (!Candidate->bHeld && Occupied + Cost > NearBudgetBytes) { break; }
			Occupied += Cost;
		}
		Granted.Add(Directory);
	}
	if (Granted.Num() != NearGranted.Num() || !Granted.Includes(NearGranted))
	{
		UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT near budget %lld MB: %d of %d wanted payloads near (%lld MB held or granted)"),
			NearBudgetBytes >> 20, Granted.Num(), Candidates.Num(), Occupied >> 20);
	}
	NearGranted = MoveTemp(Granted);

	// Queued reads into the free slots: Far first (a crowd coming into range is recognisable at once), in request order,
	// then Near, the most prominent first.
	for (int32 Free = MaxReads - RunningReads(); Free > 0; --Free)
	{
		FPendingRead* Next = nullptr;
		double NextProminence = 0.0;
		for (TPair<FString,FPendingRead>& Entry : Reading)
		{
			FPendingRead& Pending = Entry.Value;
			if (Pending.Task.IsValid()) { continue; }
			const FNearWish* Wish = Pending.Tier == EAcCreaturePayloadTier::Near ? NearWishes.Find(Pending.Directory) : nullptr;
			const double Prominence = Wish ? Wish->Prominence : 0.0;
			bool bBetter = !Next;
			if (Next && Pending.Tier != Next->Tier) { bBetter = Pending.Tier == EAcCreaturePayloadTier::Far; }
			else if (Next && Prominence != NextProminence) { bBetter = Prominence > NextProminence; }
			else if (Next) { bBetter = Pending.Order < Next->Order; }
			if (bBetter)
			{
				Next = &Pending;
				NextProminence = Prominence;
			}
		}
		if (!Next) { break; }
		StartRead(*Next);
	}
}

int32 FAcCreaturePilotPayloadLoads::RunningReads() const
{
	int32 Running = 0;
	for (const TPair<FString,FPendingRead>& Entry : Reading)
	{
		Running += Entry.Value.Task.IsValid() && !Entry.Value.Task.IsCompleted() ? 1 : 0;
	}
	return Running;
}

void FAcCreaturePilotPayloadLoads::StartRead(FPendingRead& Pending)
{
	Pending.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Directory = Pending.Directory, Tier = Pending.Tier]()
	{
		return ReadDirectory(Directory, Tier);
	});
}

void FAcCreaturePilotPayloadLoads::DropUnrequestedReads(double NowSeconds, double IdleSeconds)
{
	check(IsInGameThread());
	for (auto It = Reading.CreateIterator(); It; ++It)
	{
		if (NowSeconds - It.Value().LastRequestSeconds <= IdleSeconds) { continue; }
		// Dropping the handle frees a finished read's result now and a running one's when it finishes; a queued one never
		// starts.
		UE_LOG(LogAcCharacter,Display,TEXT("AC_CREATURE_PILOT payload read dropped %s: not requested for %.0f s"),
			*FPaths::GetCleanFilename(It.Key()),IdleSeconds);
		It.RemoveCurrent();
	}
}

int64 AcCreaturePilotPayload::EstimateNearBytes(const FString& Directory)
{
	IFileManager& Files = IFileManager::Get();
	int64 Bytes = 0;
	TArray<FString> Maps;
	Files.FindFiles(Maps, *FPaths::Combine(Directory, TEXT("*.dds")), true, false);
	for (const FString& Map : Maps) { Bytes += FMath::Max<int64>(Files.FileSize(*FPaths::Combine(Directory, Map)), 0); }
	Bytes += FMath::Max<int64>(Files.FileSize(*FPaths::Combine(Directory, AcCreaturePilotMeshBin::FileName)), 0);
	constexpr int64 MeasuredNearBytes = 45ll << 20;
	return Bytes > 0 ? Bytes : MeasuredNearBytes;
}

int64 AcCreaturePilotPayload::NearBudgetBytes(int64 TierBytes, const FAcVideoMemoryReading& Live, int64 ResidentNearBytes)
{
	const int64 Tier = FMath::Max<int64>(TierBytes, 0);
	if (!Live.IsValid()) { return Tier; }
	// The rest of the game's use stays put as Near payloads come and go; they share what is left under the line.
	const int64 Others = static_cast<int64>(Live.UsageBytes) - FMath::Max<int64>(ResidentNearBytes, 0);
	const int64 Line = static_cast<int64>(static_cast<double>(Live.BudgetBytes) * NearVideoMemoryShare);
	return FMath::Clamp<int64>(Line - Others, 0, Tier);
}
