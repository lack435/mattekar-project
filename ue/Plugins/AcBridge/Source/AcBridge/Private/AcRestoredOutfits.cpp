#include "AcRestoredOutfits.h"
#include "AcCharacterReads.h"
#include "AcCharacterTextureRemaps.h"
#include "AcRuntimeTexture.h"

#include "AcBridgeLog.h"
#include "AcCharacterLod.h"
#include "AcCreaturePilotSeams.h"
#include "AcDomainProfile.h"
#include "AcGarmentSeams.h"
#include "AcHoldPacing.h"
#include "AcItemRecolor.h"
#include "AcRestoredPartRounding.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcWornGarments.h"
#include "Algo/Count.h"
#include "ImageCore.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Util/AcManifest.h"

// Colour groups a garment's recolour unifies its authored colours into (cloth, trim, belt, lining, ...).
static constexpr int32 AcWornColorClusterCount = 6;
// Built outfits kept before rigs that went away are pruned and the oldest are dropped.
static constexpr int32 AcRestoredOutfitBudget = 256;
// Outfit meshes built per frame, once a worker has put them together; the rest wait a frame. Behind a loading hold
// one a frame: the outfits are ready well before the destination's streaming window, so the tunnel's frame
// rate matters more than their pace (#8607).
static constexpr int32 AcRestoredOutfitBuildsPerFrame = 2;
static constexpr int32 AcRestoredOutfitBuildsPerHoldFrame = 1;
// A finished outfit nobody asked for in this many frames (its wearer left or changed again) is dropped.
static constexpr uint64 AcOutfitJobKeepFrames = 600;

// A/B for the garment widening (#4892), development builds only: off draws garments fitted by their joints only. Run
// ac.WornReload after a change so built outfits rebuild.
#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<bool> CVarWornWiden(TEXT("ac.WornWiden"), true,
	TEXT("Widen remastered garments to the bulk of the body they are drawn on (#4892); ac.WornReload after a change."));
#endif

static bool AcWornWidenEnabled()
{
#if !UE_BUILD_SHIPPING
	return CVarWornWiden.GetValueOnGameThread();
#else
	return true;
#endif
}

// A/B for placing a garment on the body's own frame (#4892), development builds only: its arms remapped onto the body's
// arm joints, and each part shifted to where this body's retail piece sits against the reference's.
#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<bool> CVarWornPlace(TEXT("ac.WornPlace"), true,
	TEXT("Remap remastered garments' arms onto the body's joints and shift each part to where the body's retail piece sits ")
	TEXT("(#4892); ac.WornReload after a change."));
#endif

static bool AcWornPlaceEnabled()
{
#if !UE_BUILD_SHIPPING
	return CVarWornPlace.GetValueOnGameThread();
#else
	return true;
#endif
}

// Each part a garment's fit moved on this body (verbose): its widening slice by slice from the part's start (its bottom
// for the trunk, its joint for a limb), its shift, and whether its arm was remapped.
static void AcLogGarmentFit(const FString& Directory, uint32 SetupId, TConstArrayView<FAcWornPartWidening> Widening)
{
	for (int32 Part = 0; Part < Widening.Num(); ++Part)
	{
		if (Widening[Part].IsIdentity())
		{
			continue;
		}
		FString Wide, Deep;
		for (const FVector2D& Slice : Widening[Part].Scale)
		{
			Wide += FString::Printf(TEXT("%s%.2f"), Wide.IsEmpty() ? TEXT("") : TEXT(" "), Slice.X);
			Deep += FString::Printf(TEXT("%s%.2f"), Deep.IsEmpty() ? TEXT("") : TEXT(" "), Slice.Y);
		}
		UE_LOG(LogAcCharacter, Verbose, TEXT("AC_WORN garment %s fits part %d on setup 0x%08X: wide %s, deep %s; shifted %s cm%s"),
			*Directory, Part, SetupId, *Wide, *Deep, *Widening[Part].Shift.ToCompactString(),
			Widening[Part].bRemap ? TEXT("; arm remapped to the body's joints") : TEXT(""));
	}
}

#if !UE_BUILD_SHIPPING
// Fit review (#4892): every outfit triangle drawn in a flat colour per body part (its first corner's heaviest bone),
// garments and retail pieces alike, so where a garment part sits shows against the retail piece it replaces (with
// Characters Restored, or ac.WornReload after a wear clear). ac.WornReload after a change.
static TAutoConsoleVariable<bool> CVarWornDebugParts(TEXT("ac.WornDebugParts"), false,
	TEXT("Draw Restored outfits and garments in one flat colour per body part (#4892); ac.WornReload after a change."));

// Mesh's triangles regrouped into one section per part, each drawing slot FirstSlot + part.
static void AcRegroupOutfitParts(FAcRuntimeSkeletalMeshData& Mesh, int32 FirstSlot)
{
	TMap<int32, TArray<uint32>> ByPart;
	for (int32 Corner = 0; Corner + 2 < Mesh.Indices.Num(); Corner += 3)
	{
		const FAcRuntimeSkinnedVertex& Vertex = Mesh.Vertices[Mesh.Indices[Corner]];
		int32 Heaviest = 0;
		for (int32 Influence = 1; Influence < 4; ++Influence)
		{
			if (Vertex.BoneWeights[Influence] > Vertex.BoneWeights[Heaviest])
			{
				Heaviest = Influence;
			}
		}
		const int32 Part = FMath::Max(Vertex.InfluenceBone(Heaviest) - 1, 0);
		ByPart.FindOrAdd(Part).Append({Mesh.Indices[Corner], Mesh.Indices[Corner + 1], Mesh.Indices[Corner + 2]});
	}
	ByPart.KeySort(TLess<int32>());
	Mesh.Indices.Reset();
	Mesh.Sections.Reset();
	for (const TPair<int32, TArray<uint32>>& Part : ByPart)
	{
		Mesh.Sections.Add({0u, static_cast<uint32>(Mesh.Indices.Num()), static_cast<uint32>(Part.Value.Num()), FirstSlot + Part.Key,
			Part.Key});
		Mesh.Indices.Append(Part.Value);
	}
}

// The outfit (and its coarser levels) drawn in one flat colour per part: the garment master (it draws on skeletal meshes)
// with a one-texel base colour each, appended to SlotMaterials and rooted in OutRooted (a UPROPERTY) until the outfit
// mesh holds them.
static void AcPaintOutfitParts(UObject& Outer, FAcRuntimeSkeletalMeshData& Mesh, TArrayView<FAcRuntimeSkeletalMeshData> Coarser,
	TArray<UMaterialInterface*>& SlotMaterials, TArray<TObjectPtr<UObject>>& OutRooted)
{
	UMaterialInterface* Flat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr.M_CreaturePilotPbr"));
	const int32 FirstSlot = SlotMaterials.Num();
	for (int32 Part = 0; Part < Mesh.Bones.Num(); ++Part)
	{
		UMaterialInstanceDynamic* Painted = Flat ? UMaterialInstanceDynamic::Create(Flat, &Outer) : nullptr;
		if (Painted)
		{
			OutRooted.Add(Painted);
		}
		UTexture2D* Texel = Painted ? UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8) : nullptr;
		if (Texel)
		{
			OutRooted.Add(Texel);
			// Neighbouring parts far apart in hue; the arms (10-15 on the human order) read at a glance.
			const FColor Color = FLinearColor::MakeFromHSV8(static_cast<uint8>((Part * 71) % 256), 220, 255).ToFColor(true);
			FColor* Data = static_cast<FColor*>(Texel->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
			*Data = Color;
			Texel->GetPlatformData()->Mips[0].BulkData.Unlock();
			FAcRuntimeTexture::FreeMipsOnUpload(*Texel->GetPlatformData());
			Texel->UpdateResource();
			Painted->SetTextureParameterValue(TEXT("BaseColor"), Texel);
		}
		SlotMaterials.Add(Painted);
	}
	AcRegroupOutfitParts(Mesh, FirstSlot);
	for (FAcRuntimeSkeletalMeshData& Level : Coarser)
	{
		AcRegroupOutfitParts(Level, FirstSlot);
	}
}
#endif

bool UAcRestoredOutfits::EnsureArchive()
{
	if (!bArchiveTried)
	{
		bArchiveTried = true;
		FString Path;
		if (!FParse::Value(FCommandLine::Get(), TEXT("AcRestoredPartArchive="), Path) || Path.IsEmpty())
		{
			Path = AcUtil::AcLooseArtifactPath(TEXT("runtime-restored-parts.accontent"));
		}
		FString Error;
		Archive = Path.IsEmpty() ? nullptr : FAcRuntimeContentArchive::Load(Path, Error);
		if (!Archive.IsValid())
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("Restored part archive unavailable (%s): %s"), *Path, *Error);
		}
	}
	return Archive.IsValid();
}

const FAcRestoredPartJoints* UAcRestoredOutfits::FindJoints(uint32 SetupId, bool* bOutPending)
{
	if (bOutPending)
	{
		*bOutPending = false;
	}
	if (const FAcRestoredPartJoints* Found = Joints.Find(SetupId))
	{
		return Found;
	}
	if (!CoversSetup(SetupId))
	{
		return nullptr;
	}
	UE::Tasks::TTask<TOptional<FAcRestoredPartJoints>>* Pending = PendingJoints.Find(SetupId);
	if (!Pending)
	{
		// Off the game thread, like the pieces: a slow or busy disk held the frame for it (#9434).
		Pending = &PendingJoints.Add(SetupId, UE::Tasks::Launch(TEXT("AcRestoredJoints"), [Source = Archive, SetupId]
		{
			TArray<uint8> Payload;
			FString Error;
			TOptional<FAcRestoredPartJoints> Table;
			if (!Source->Read(EAcRuntimeContentKind::Skeleton, SetupId, 1, Payload, Error) ||
				!FAcRestoredPartJoints::Decode(Payload, SetupId, Table.Emplace(), Error))
			{
				UE_LOG(LogAcCharacter, Warning, TEXT("Restored part joints for setup 0x%08X invalid: %s"), SetupId, *Error);
				Table.Reset();
			}
			return Table;
		}, UE::Tasks::ETaskPriority::High));
		AcCharacterReads::Add(*Pending);
	}
	if (!Pending->IsCompleted())
	{
		if (bOutPending)
		{
			*bOutPending = true;
		}
		return nullptr;
	}
	TOptional<FAcRestoredPartJoints> Table = MoveTemp(Pending->GetResult());
	PendingJoints.Remove(SetupId);
	if (!Table)
	{
		MissingJoints.Add(SetupId);
		return nullptr;
	}
	return &Joints.Add(SetupId, MoveTemp(*Table));
}

const FAcRuntimeStaticMeshData* UAcRestoredOutfits::FindPiece(uint32 Gfx, EPiece& OutState)
{
	OutState = EPiece::Ready;
	if (const TUniquePtr<FAcRuntimeStaticMeshData>* Found = Pieces.Find(Gfx))
	{
		return Found->Get();
	}
	if (const TSharedPtr<FPieceJob, ESPMode::ThreadSafe> Job = PendingPieces.FindRef(Gfx))
	{
		OutState = Job->State;
		if (OutState != EPiece::Ready)
		{
			return nullptr;
		}
		PendingPieces.Remove(Gfx);
		if (Job->Result)
		{
			if (Job->bRounded)
			{
				RoundedPieces.Add(Gfx);
			}
			return Pieces.Add(Gfx, MakeUnique<FAcRuntimeStaticMeshData>(MoveTemp(*Job->Result))).Get();
		}
		MissingPieces.Add(Gfx);
	}
	OutState = EPiece::Missing;
	if (MissingPieces.Contains(Gfx))
	{
		return nullptr;
	}
	if (!bClassicArchiveTried)
	{
		bClassicArchiveTried = true;
		FString Error;
		const FString Path = AcUtil::AcLooseArtifactPath(TEXT("runtime-bound-mesh-corpus.accontent"));
		ClassicArchive = Path.IsEmpty() ? nullptr : FAcRuntimeContentArchive::Load(Path, Error);
	}
	if (!ClassicArchive.IsValid() || !ClassicArchive->Contains(EAcRuntimeContentKind::StaticMesh, Gfx, 0))
	{
		MissingPieces.Add(Gfx);
		return nullptr;
	}
	// Read and rounded off the game thread. Reading here held the frame a character came into view for as long as the
	// disk took over 17 records (#9434). The read goes ahead of the world's streaming, whose backlog would keep the
	// character unseen; the rounding takes its turn.
	TSharedPtr<FPieceJob, ESPMode::ThreadSafe> NewJob = MakeShared<FPieceJob, ESPMode::ThreadSafe>();
	AcCharacterReads::Add(UE::Tasks::Launch(TEXT("AcRestoredPart"), [Job = NewJob.ToSharedRef(), Source = ClassicArchive, Gfx]
	{
		TArray<uint8> Payload;
		FString Error;
		FAcRuntimeStaticMeshData Classic;
		const bool bDecoded = Source->Read(EAcRuntimeContentKind::StaticMesh, Gfx, 0, Payload, Error) &&
			FAcRuntimeStaticMesh::Decode(Payload, Classic, Error);
		const int32 Level = bDecoded ? AcRestoredPartRounding::LevelFor(Classic.Indices.Num() / 3) : 0;
		if (Level < 2)
		{
			if (bDecoded)
			{
				// Too dense to round within budget: the Classic mesh is the piece.
				Job->Result = MoveTemp(Classic);
			}
			Job->State = EPiece::Ready;
			return;
		}
		Job->State = EPiece::Rounding;
		UE::Tasks::Launch(TEXT("AcRestoredPartRound"), [Job, Classic = MoveTemp(Classic), Level]
		{
			AcRestoredPartRounding::Round(Classic, Level, Job->Result.Emplace());
			Job->bRounded = true;
			Job->State = EPiece::Ready;
		});
	}, UE::Tasks::ETaskPriority::High));
	PendingPieces.Add(Gfx, MoveTemp(NewJob));
	OutState = EPiece::Reading;
	return nullptr;
}

void UAcRestoredOutfits::PrewarmWornGarments()
{
	if (!WornGarments)
	{
		WornGarments = NewObject<UAcWornGarments>(this);
	}
	WornGarments->Prewarm();
}

void UAcRestoredOutfits::RequestPieces(
	TConstArrayView<uint32> PartGfx, const TBitArray<>& Covered, bool& bOutReading, bool& bOutRounding)
{
	for (int32 Part = 0; Part < PartGfx.Num(); ++Part)
	{
		if (PartGfx[Part] != 0 && !Covered[Part])
		{
			AcDomainProfile::FStep Step(TEXT("pieces"));
			EPiece State = EPiece::Missing;
			FindPiece(PartGfx[Part], State);
			bReadingPieces |= State == EPiece::Reading;
			bOutReading |= State == EPiece::Reading;
			bOutRounding |= State == EPiece::Rounding;
		}
		else if (PartGfx[Part] != 0)
		{
			AcDomainProfile::FStep Step(TEXT("covered parts"));
			bOutReading |= !AcItemReplacement::PrepareClassicMesh(PartGfx[Part]);
		}
	}
}

bool UAcRestoredOutfits::HasRoundedPiece(TConstArrayView<uint32> PartGfx) const
{
	return PartGfx.ContainsByPredicate([this](uint32 Gfx) { return RoundedPieces.Contains(Gfx); });
}

void UAcRestoredOutfits::Prefetch(uint32 SetupId, TConstArrayView<uint32> PartGfx)
{
	FindJoints(SetupId);
	for (const uint32 Gfx : PartGfx)
	{
		if (Gfx != 0)
		{
			EPiece State = EPiece::Missing;
			FindPiece(Gfx, State);
		}
	}
}

bool UAcRestoredOutfits::CoversSetup(uint32 SetupId)
{
	return Joints.Contains(SetupId) || (!MissingJoints.Contains(SetupId) && EnsureArchive() &&
		Archive->Contains(EAcRuntimeContentKind::Skeleton, SetupId, 1));
}

const FAcRestoredOutfitCompose* UAcRestoredOutfits::FindCompose(const USkeletalMesh* Mesh) const
{
	return Mesh ? ComposeByMesh.Find(FObjectKey(Mesh)) : nullptr;
}

const FAcRuntimeSkeletalBoundsBasis* UAcRestoredOutfits::FindBoundsBasis(const USkeletalMesh& Mesh) const
{
	return BoundsBasisByMesh.Find(FObjectKey(&Mesh));
}

static uint32 AcWornTextureHash(uint32 Seed, const TMap<uint32, uint32>* Retarget,
	TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges)
{
	if (!PartTextureChanges.IsEmpty())
	{
		Seed = FAcCharacterTextureRemaps::PartSignature(PartTextureChanges, Seed);
	}
	else if (Retarget)
	{
		TArray<TPair<uint32, uint32>> Sorted = Retarget->Array();
		Sorted.Sort([](const TPair<uint32, uint32>& Left, const TPair<uint32, uint32>& Right) { return Left.Key < Right.Key; });
		for (const TPair<uint32, uint32>& Override : Sorted)
		{
			Seed = HashCombine(Seed, HashCombine(Override.Key, Override.Value));
		}
	}
	return HashCombine(Seed, 0x50494543u);
}

// A garment recolours through the retail GfxObjs of the parts it covers (their palette index buffers). Whether any is
// still on its way. The recolour is optional: a part whose mesh request the cache refuses (a recorded failure, or no
// cache) goes without. All are asked for together: one after the other held a new robe back for seconds.
static bool AcRequestCoveredParts(TConstArrayView<uint32> PartGfx, const TBitArray<>& Covered,
	UAcRuntimeContentCacheDomain& Content)
{
	AcDomainProfile::FStep Step(TEXT("covered parts"));
	bool bAwaiting = false;
	for (int32 Part = 0; Part < PartGfx.Num(); ++Part)
	{
		if (Covered[Part] && PartGfx[Part] != 0 && AcItemReplacement::FindClassicMesh(PartGfx[Part]) &&
			!Content.FindBoundStaticMeshCompose(PartGfx[Part]))
		{
			bAwaiting |= Content.RequestBoundStaticMesh(PartGfx[Part]);
		}
	}
	return bAwaiting;
}

EAcRestoredOutfitResult UAcRestoredOutfits::FindOrBuild(uint32 SetupId, const FAcRuntimeSkeletalCompose& Compose,
	USkeletalMesh& RigidMesh, TConstArrayView<uint32> PartGfx, UAcRuntimeContentCacheDomain& Content,
	USkeletalMesh*& OutMesh, bool bWornGarments, const TMap<uint32, uint32>* Retarget,
	TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges, bool bKeepGeometry,
	TFunctionRef<TConstArrayView<uint32>(int32 Part)> PaletteFor)
{
	bReadingInputs = false;
	bReadingPieces = false;
	const FAcCharacterTextureRemaps Remaps(Retarget, PartTextureChanges);
	const bool bOverridesKnown = Retarget || !PartTextureChanges.IsEmpty();
	OutMesh = nullptr;
	// Remastered worn garments (ADR 0056) take over the parts they replace; every other part stays Restored.
	TArray<FAcWornGarmentDraw> Garments;
	if (bWornGarments)
	{
		if (!WornGarments)
		{
			WornGarments = NewObject<UAcWornGarments>(this);
		}
		AcDomainProfile::FStep Step(TEXT("garment resolve"));
		WornGarments->Resolve(SetupId, RigidMesh, PartGfx, {bOverridesKnown ? &Remaps : nullptr, PaletteFor}, Garments);
	}
	TBitArray<> Covered(false, PartGfx.Num());
	uint32 WornHash = 0;
	for (const FAcWornGarmentDraw& Garment : Garments)
	{
		WornHash = HashCombine(WornHash, GetTypeHash(Garment.Directory));
		Covered.CombineWithBitwiseOR(Garment.Covered, EBitwiseOperatorFlags::MaintainSize);
	}
	// Which piece a part takes depends on the object's texture overrides, so they are part of the key whenever a
	// piece could apply.
	bool bAnyPieces = false;
	for (int32 Part = 0; bWornGarments && bOverridesKnown && Part < PartGfx.Num() && !bAnyPieces; ++Part)
	{
		bAnyPieces = PartGfx[Part] != 0 && !Covered[Part] && WornGarments->HasPieces(PartGfx[Part]);
	}
	if (bAnyPieces || (bOverridesKnown && !Garments.IsEmpty()))
	{
		WornHash = AcWornTextureHash(WornHash, Retarget, PartTextureChanges);
	}
	FOutfitKey Key{SetupId, FObjectKey(&RigidMesh), TArray<uint32>(PartGfx), WornHash};
	if (const TWeakObjectPtr<USkeletalMesh>* Existing = OutfitsByKey.Find(Key))
	{
		if (USkeletalMesh* Mesh = Existing->Get())
		{
			OutMesh = Mesh;
			return EAcRestoredOutfitResult::Built;
		}
	}
	if (FailedOutfits.Contains(Key))
	{
		return EAcRestoredOutfitResult::Unavailable;
	}
	TSharedPtr<FOutfitJob, ESPMode::ThreadSafe> Job = OutfitJobs.FindRef(Key);
	if (Job)
	{
		Job->LastAskedFrame = GFrameCounter;
		if (!Job->Task.IsCompleted())
		{
			return EAcRestoredOutfitResult::Building;
		}
	}
	bool bReading = false;
	const FAcRestoredPartJoints* SetupJoints = FindJoints(SetupId, &bReading);
	USkeleton* Skeleton = RigidMesh.GetSkeleton();
	if ((!SetupJoints && !bReading) || !Skeleton)
	{
		return EAcRestoredOutfitResult::Unavailable;
	}
	bool bAnyPending = false;
	RequestPieces(PartGfx, Covered, bReading, bAnyPending);
	bReadingInputs = bReading;
	if (bReading)
	{
		return EAcRestoredOutfitResult::Building;
	}
	if (bAnyPending)
	{
		return EAcRestoredOutfitResult::Pending;
	}
	if (!Garments.IsEmpty() && AcRequestCoveredParts(PartGfx, Covered, Content))
	{
		return EAcRestoredOutfitResult::Pending;
	}
	// A crowd arriving at once spreads its mesh builds over frames. Only an outfit a worker has finished spends the
	// allowance (charged below); starting one costs the game thread little.
	if (BuildFrame != GFrameCounter)
	{
		BuildFrame = GFrameCounter;
		BuildsThisFrame = 0;
	}
	if (Job && BuildsThisFrame >= AcHoldPacing::ScaleCount(
			bHolding ? AcRestoredOutfitBuildsPerHoldFrame : AcRestoredOutfitBuildsPerFrame, BuildBudgetScale))
	{
		return EAcRestoredOutfitResult::Building;
	}
	auto Fail = [this, &Key, SetupId](const FString& Reason)
	{
		FailedOutfits.Add(Key);
		OutfitJobs.Remove(Key);
		UE_LOG(LogAcCharacter, Log, TEXT("Restored outfit for setup 0x%08X unavailable; presenting Classic: %s"),
			SetupId, *Reason);
		return EAcRestoredOutfitResult::Unavailable;
	};

	// One outfit slot per distinct (source compose, source slot): the rig's slots for unswapped
	// parts (shared by surface, as on the Classic rig), the follower mesh's for swapped ones.
	FAcRestoredOutfitCompose OutfitCompose;
	TArray<UMaterialInterface*> SlotMaterials;
	TMap<TPair<const void*, int32>, int32> OutfitSlotBySource;
	TMap<const void*, int32> IndexMapBase;
	const TArray<FSkeletalMaterial>& RigMaterials = RigidMesh.GetMaterials();
	TArray<FAcRestoredOutfitPiece> OutfitPieces;
	// Remastered pieces' materials, slotted after the default-material slot; a piece section's slot is held as
	// -(2 + its index here) until every Classic slot is known.
	TArray<UMaterialInterface*> WornMaterials;
	for (int32 Part = 0; Part < PartGfx.Num(); ++Part)
	{
		const uint32 Gfx = PartGfx[Part];
		if (Gfx == 0 || Covered[Part])
		{
			continue;
		}
		EPiece PieceState = EPiece::Missing;
		const FAcRuntimeStaticMeshData* Piece = FindPiece(Gfx, PieceState);
		if (!Piece)
		{
			continue;   // no geometry (an empty placeholder GfxObj): the part draws nothing, as in Classic
		}
		const bool bSwapped = !Compose.PartGfx.IsValidIndex(Part) || Compose.PartGfx[Part] != Gfx;
		const TArray<FAcRuntimeSkeletalMaterialSlot>* SourceSlots = &Compose.Slots;
		const TArray<FAcRuntimePaletteIndexMap>* SourceMaps = &Compose.IndexMaps;
		const void* SourceKey = &Compose;
		UStaticMesh* Follower = nullptr;
		if (bSwapped)
		{
			Follower = Content.FindBoundStaticMesh(Gfx);
			const FAcRuntimeStaticMeshCompose* FollowerCompose = Content.FindBoundStaticMeshCompose(Gfx);
			if (!Follower || !FollowerCompose)
			{
				// Still loading is pending; refused for good is Classic, so portal space never waits
				// on a mesh that will not arrive.
				EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
				FString Reason;
				if (!Content.RequestBoundStaticMesh(Gfx) && Content.GetRequestFailure(Gfx, 0u, Failure, Reason) &&
					Failure != EAcRuntimeContentRequestFailure::BudgetPressure)
				{
					return Fail(FString::Printf(TEXT("follower 0x%08X unavailable: %s"), Gfx, *Reason));
				}
				return EAcRestoredOutfitResult::Pending;
			}
			SourceSlots = &FollowerCompose->Slots;
			SourceMaps = &FollowerCompose->IndexMaps;
			SourceKey = FollowerCompose;
			FAcWornPieceDraw Worn;
			if (bAnyPieces && WornGarments->HasPieces(Gfx))
			{
				TArray<uint32, TInlineAllocator<8>> PartTextures;
				for (const FAcRuntimeSkeletalMaterialSlot& Slot : FollowerCompose->Slots)
				{
					PartTextures.AddUnique(Slot.Binding.TextureSourceId);
				}
				bool bPiecePending = false;
				AcDomainProfile::FStep Step(TEXT("piece resolve"));
				const bool bPiece = WornGarments->ResolvePiece(
					Gfx, PartTextures, Remaps.BuildPartTargets(Part), Worn, bPiecePending);
				// A piece's mesh is prepared off the game thread on first sight (#4526): the outfit waits for it.
				if (bPiecePending)
				{
					return EAcRestoredOutfitResult::Pending;
				}
				if (bPiece)
				{
					OutfitCompose.WornParts |= Part < 64 ? uint64(1) << Part : 0;
					int32 LodFirstSlot = 0, LodSlotCount = 0;
					AcItemReplacement::FindLodSlots(Worn.Directory, 0, LodFirstSlot, LodSlotCount);
					FAcRestoredWornRecolor& Recolor = OutfitCompose.WornRecolors.AddDefaulted_GetRef();
					Recolor.Directory = Worn.Directory;
					Recolor.Part = Part;
					Recolor.FirstSlot = -2 - WornMaterials.Num();
					Recolor.SlotCount = Worn.Materials.Num();
					Recolor.GfxObj = Gfx;
					Recolor.LodFirstSlot = LodFirstSlot;
					FAcRestoredOutfitPiece& OutfitPiece = OutfitPieces.AddDefaulted_GetRef();
					OutfitPiece.PartIndex = Part;
					OutfitPiece.Mesh = Worn.Mesh;
					OutfitPiece.Scale = Compose.PartScales.IsValidIndex(Part) ? Compose.PartScales[Part] : FVector3f(1.0f);
					for (UMaterialInterface* Material : Worn.Materials)
					{
						OutfitPiece.SectionSlots.Add(-2 - WornMaterials.Add(Material));
					}
					continue;
				}
			}
		}
		FAcRestoredOutfitPiece& OutfitPiece = OutfitPieces.AddDefaulted_GetRef();
		OutfitPiece.PartIndex = Part;
		OutfitPiece.Mesh = Piece;
		OutfitPiece.Scale = Compose.PartScales.IsValidIndex(Part) ? Compose.PartScales[Part] : FVector3f(1.0f);
		for (const FAcRuntimeStaticMeshSection& Section : Piece->Sections)
		{
			const int32 SourceSlot = SourceSlots->IndexOfByPredicate(
				[&Section](const FAcRuntimeSkeletalMaterialSlot& Slot) { return Slot.Binding.SurfaceId == Section.SurfaceId; });
			int32 OutfitSlot = INDEX_NONE;
			if (SourceSlot != INDEX_NONE)
			{
				// The base parts share a slot by surface, but one part's texture may tile where another's ends (#9501).
				const FAcTextureBorderClamp PartClamp = FAcRuntimeSkeletalMaterialSlot::FindSharedBorderClamp(
					*SourceSlots, Section.SurfaceId, bSwapped ? INDEX_NONE : Part);
				if (const int32* Existing = OutfitSlotBySource.Find({SourceKey, SourceSlot}))
				{
					OutfitSlot = *Existing;
					FAcTextureBorderClamp& SlotClamp = OutfitCompose.Slots[OutfitSlot].BorderClamp;
					SlotClamp = SlotClamp.Combine(PartClamp);
				}
				else
				{
					// Carry the slot's palette index map into the outfit's own map list.
					if (!IndexMapBase.Contains(SourceKey))
					{
						IndexMapBase.Add(SourceKey, OutfitCompose.IndexMaps.Num());
						OutfitCompose.IndexMaps.Append(*SourceMaps);
					}
					FAcRuntimeSkeletalMaterialSlot Slot = (*SourceSlots)[SourceSlot];
					Slot.PartIndex = Part;
					Slot.BorderClamp = PartClamp;
					if (Slot.PaletteIndexMap != INDEX_NONE)
					{
						Slot.PaletteIndexMap += IndexMapBase[SourceKey];
					}
					OutfitSlot = OutfitCompose.Slots.Add(Slot);
					OutfitSlotBySource.Add({SourceKey, SourceSlot}, OutfitSlot);
					UMaterialInterface* Material = nullptr;
					if (bSwapped)
					{
						const TArray<FStaticMaterial>& Static = Follower->GetStaticMaterials();
						Material = Static.IsValidIndex(SourceSlot) ? Static[SourceSlot].MaterialInterface.Get() : nullptr;
					}
					else
					{
						Material = RigMaterials.IsValidIndex(SourceSlot) ? RigMaterials[SourceSlot].MaterialInterface.Get() : nullptr;
					}
					SlotMaterials.Add(Material);
				}
				OutfitCompose.PartToSlots.FindOrAdd(Part).AddUnique(OutfitSlot);
			}
			// A surface with no Classic slot draws with the default material, after every outfit slot.
			OutfitPiece.SectionSlots.Add(OutfitSlot);
		}
	}
	for (FAcRestoredOutfitPiece& Piece : OutfitPieces)
	{
		for (int32& Slot : Piece.SectionSlots)
		{
			if (Slot == INDEX_NONE)
			{
				Slot = OutfitCompose.Slots.Num();
			}
			else if (Slot < INDEX_NONE)
			{
				Slot = OutfitCompose.Slots.Num() + 1 + (-2 - Slot);
			}
		}
	}
	for (FAcRestoredWornRecolor& Recolor : OutfitCompose.WornRecolors)
	{
		Recolor.FirstSlot = OutfitCompose.Slots.Num() + 1 + (-2 - Recolor.FirstSlot);
	}
	for (int32 Part = 0; Part < PartGfx.Num(); ++Part)
	{
		OutfitCompose.GarmentParts |= Covered[Part] && Part < 64 ? uint64(1) << Part : 0;
	}
	OutfitCompose.WornParts |= OutfitCompose.GarmentParts;
	for (int32 Part = 0; Part < PartGfx.Num(); ++Part)
	{
		const bool bSwapped = !Compose.PartGfx.IsValidIndex(Part) || Compose.PartGfx[Part] != PartGfx[Part];
		OutfitCompose.bEverySwapWorn &= !bSwapped || (Part < 64 && (OutfitCompose.WornParts & (uint64(1) << Part)) != 0);
	}
	if (!WornMaterials.IsEmpty() || !Garments.IsEmpty())
	{
		OutfitCompose.FirstWornSlot = OutfitCompose.Slots.Num() + 1;
	}
	if (!WornMaterials.IsEmpty() || !Garments.IsEmpty())
	{
		// Pieces' then garments' slots follow the default-material slot a surface with no Classic slot draws with.
		SlotMaterials.SetNum(OutfitCompose.Slots.Num() + 1);
		SlotMaterials.Append(WornMaterials);
	}
	const int32 FirstGarmentSlot = SlotMaterials.Num();
	OutfitCompose.FirstGarmentSlot = Garments.IsEmpty() ? INDEX_NONE : FirstGarmentSlot;
	for (const FAcWornGarmentDraw& Garment : Garments)
	{
		SlotMaterials.Add(Garment.Material);
	}
	if (!Job)
	{
		AcDomainProfile::FStep Step(TEXT("outfit start"));
		Job = MakeShared<FOutfitJob, ESPMode::ThreadSafe>();
		Job->RigBones = RigidMesh.GetRefSkeleton();
		Job->Joints = *SetupJoints;
		Job->Pieces = MoveTemp(OutfitPieces);
		SetGarmentInputs(*Job, Garments, RigidMesh.GetRefSkeleton().GetRefBonePose(), Compose.PartScales, PartGfx, Covered);
		Job->FirstGarmentSlot = FirstGarmentSlot;
		Job->bKeepGeometry = bKeepGeometry;
		bool bPaintParts = false;
#if !UE_BUILD_SHIPPING
		bPaintParts = CVarWornDebugParts.GetValueOnGameThread();
#endif
		if (!bPaintParts)
		{
			DropUnaskedJobs();
			Job->LastAskedFrame = GFrameCounter;
			Job->Task = UE::Tasks::Launch(TEXT("AcRestoredOutfit"), [Work = Job.Get()]
			{
				AssemblePieces(*Work);
				FitGarments(*Work);
				CutJoints(*Work);
				FillBuffers(*Work);
			});
			OutfitJobs.Add(MoveTemp(Key), MoveTemp(Job));
			return EAcRestoredOutfitResult::Building;
		}
		AssemblePieces(*Job);
		FitGarments(*Job);
#if !UE_BUILD_SHIPPING
		if (Job->Error.IsEmpty())
		{
			AcPaintOutfitParts(*this, Job->Mesh, Job->Coarser, SlotMaterials, DebugPartObjects);
		}
#endif
		CutJoints(*Job);
		FillBuffers(*Job);
	}
	++BuildsThisFrame;
	if (!Job->Error.IsEmpty())
	{
		return Fail(Job->Error);
	}
	const FAcRuntimeSkeletalMeshData& MeshData = Job->Mesh;
	const TSharedPtr<const FAcGarmentSeams>& Seams = Job->Seams;
	if (!Job->SplitError.IsEmpty())
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("Restored outfit for setup 0x%08X draws whole (its parts stay attached): %s"), SetupId, *Job->SplitError);
	}
	const FAcRuntimeSkeletalMeshData& Uncut = Seams ? Job->Uncut : Job->Mesh;
	for (int32 Index = 0; Index < Garments.Num(); ++Index)
	{
		const FAcWornGarmentDraw& Garment = Garments[Index];
		MeasuredWidths.Add({Garment.Directory, SetupId}, Job->Widths[Index]);   // kept for ac.WornWriteWidths
		AcLogGarmentFit(Garment.Directory, SetupId, Job->Widening[Index]);
		// Each garment baked one section, after the pieces' own. Painted parts have none: they keep their flat colours.
		const int32 Section = Uncut.Sections.Num() - Garments.Num() + Index;
		AcDomainProfile::FStep Step(TEXT("garment recolour regions"));
		if (DebugPartObjects.IsEmpty() && Uncut.Sections.IsValidIndex(Section))
		{
			AddGarmentRecolor(Garment, Uncut, Uncut.Sections[Section], RigidMesh.GetRefSkeleton(), Compose, PartGfx, Remaps, Content,
				FirstGarmentSlot + Index, OutfitCompose);
		}
	}
	FString Error;
	USkeletalMesh* Mesh = nullptr;
	{
		AcDomainProfile::FStep Step(TEXT("outfit mesh"));
		Mesh = FAcRuntimeSkeletalMesh::BuildPrepared(MeshData, *Job->Prepared, SlotMaterials, *Skeleton, Error);
	}
	DebugPartObjects.Reset();   // the mesh holds its debug materials now, and each material its texel
	if (!Mesh)
	{
		return Fail(Error);
	}
	FAcRuntimeSkeletalMesh::IncludeBounds(*Mesh, RigidMesh.GetBounds().GetBox());
	if (Seams)
	{
		UAcGarmentSeamData* SeamData = NewObject<UAcGarmentSeamData>(Mesh, NAME_None, RF_Transient);
		SeamData->SetSeams(Seams);
		Mesh->AddAssetUserData(SeamData);
	}
	OutfitJobs.Remove(Key);
	PruneOutfits();
	OutfitMeshes.Add(Mesh);
	OutfitsByKey.Add(MoveTemp(Key), Mesh);
	ComposeByMesh.Add(FObjectKey(Mesh), MoveTemp(OutfitCompose));
	BoundsBasisByMesh.Add(FObjectKey(Mesh), MoveTemp(Job->BoundsBasis));
	UE_LOG(LogAcCharacter, Verbose, TEXT("Restored outfit for setup 0x%08X: %d pieces, %d vertices, %d triangles; %d kept, %d in memory"),
		SetupId, Job->Pieces.Num(), MeshData.Vertices.Num(), MeshData.Indices.Num() / 3, OutfitMeshes.Num(), ComposeByMesh.Num());
	OutMesh = Mesh;
	return EAcRestoredOutfitResult::Built;
}

void UAcRestoredOutfits::SetGarmentInputs(FOutfitJob& Job, TConstArrayView<FAcWornGarmentDraw> Garments,
	TConstArrayView<FTransform> RigPose, TConstArrayView<FVector3f> PartScales, TConstArrayView<uint32> PartGfx,
	const TBitArray<>& Covered)
{
	Job.Garments = Garments;
	Job.PartScales = PartScales;
	Job.bWiden = AcWornWidenEnabled();
	Job.bPlace = AcWornPlaceEnabled();
	// The garments' coarser levels draw far away, over the same body parts; one with fewer draws its last there.
	int32 Coarser = 0;
	for (const FAcWornGarmentDraw& Garment : Garments)
	{
		Coarser = FMath::Max(Coarser, Garment.Coarser.Num());
	}
	Job.Coarser.SetNum(Coarser);
	// The parts' binds in the fit's space (under the rig root) and the retail meshes a garment covers, which it widens
	// to (#4892).
	Job.RootBind = RigPose[0];
	for (int32 Part = 0; !Garments.IsEmpty() && Part < PartGfx.Num() && Part + 1 < RigPose.Num(); ++Part)
	{
		Job.PartBinds.Add(RigPose[Part + 1]);
		const FAcRuntimeStaticMeshData* Retail =
			Covered[Part] && PartGfx[Part] != 0 ? AcItemReplacement::FindClassicMesh(PartGfx[Part]) : nullptr;
		Job.RetailParts.Add(Retail ? TOptional<FAcRuntimeStaticMeshData>(*Retail) : TOptional<FAcRuntimeStaticMeshData>());
	}
}

void UAcRestoredOutfits::AssemblePieces(FOutfitJob& Job)
{
	// Garments may cover every part that has geometry; they supply the mesh then.
	FString Error;
	if (!AcRestoredCharacterParts::MakeOutfitMeshData(Job.RigBones, Job.Joints, Job.Pieces, Job.Mesh, Error, !Job.Garments.IsEmpty()))
	{
		Job.Error = Error.IsEmpty() ? FString(TEXT("its pieces could not be put together")) : Error;
	}
}

void UAcRestoredOutfits::FitGarments(FOutfitJob& Job)
{
	if (!Job.Error.IsEmpty())
	{
		return;
	}
	TArray<TArray<FAcWornHingeBone>> HingeOfBone;
	for (const FAcWornGarmentDraw& Garment : Job.Garments)
	{
		HingeOfBone.Add(AcWornGarments::PlaceHinges(Garment, Job.Mesh, Job.Hinges));
	}
	for (FAcRuntimeSkeletalMeshData& Level : Job.Coarser)
	{
		Level = Job.Mesh;
	}
	TArray<const FAcRuntimeStaticMeshData*> RetailParts;
	for (const TOptional<FAcRuntimeStaticMeshData>& Retail : Job.RetailParts)
	{
		RetailParts.Add(Retail.GetPtrOrNull());
	}
	for (int32 Index = 0; Index < Job.Garments.Num(); ++Index)
	{
		const FAcWornGarmentDraw& Garment = Job.Garments[Index];
		const int32 Slot = Job.FirstGarmentSlot + Index;
		// This body's widths against the body the garment was made on. Measured on the detail level and used for all, so
		// the levels keep one silhouette.
		const TArray<FAcWornPartWidths>& Widths = Job.Widths.Add_GetRef(
			AcWornGarments::MeasureRetailWidths(Garment.Covered, Job.PartBinds, Job.PartScales, RetailParts));
		// The arm remap needs no reference: a garment without widths.json still takes it.
		const TConstArrayView<FAcWornPartWidths> Reference = Garment.ReferenceWidths
			? TConstArrayView<FAcWornPartWidths>(*Garment.ReferenceWidths) : TConstArrayView<FAcWornPartWidths>();
		const TArray<FAcWornPartWidening>& Widening = Job.Widening.Add_GetRef(Job.bWiden || Job.bPlace
			? AcWornGarments::MeasureWidening(*Garment.Authored, *Garment.AuthoredRest, *Garment.Fitted, *Garment.BoneParts,
				Job.PartBinds, Widths, Reference, Job.bWiden, Job.bPlace)
			: TArray<FAcWornPartWidening>());
		FString Error;
		const auto BakeLevel = [&](const FAcRuntimeSkeletalMeshData& Authored, FAcRuntimeSkeletalMeshData& Outfit)
		{
			return AcWornGarments::Bake(Authored, *Garment.AuthoredRest, *Garment.Fitted, *Garment.BoneParts, Garment.Covered,
				Widening, Job.RootBind, Slot, Outfit, Error, HingeOfBone[Index]);
		};
		bool bBaked = BakeLevel(*Garment.Authored, Job.Mesh);
		for (int32 Level = 0; bBaked && Level < Job.Coarser.Num(); ++Level)
		{
			bBaked = BakeLevel(Garment.Coarser.IsEmpty() ? *Garment.Authored
				: *Garment.Coarser[FMath::Min(Level, Garment.Coarser.Num() - 1)], Job.Coarser[Level]);
		}
		if (!bBaked)
		{
			Job.Error = FString::Printf(TEXT("garment %s: %s"), *Garment.Directory, *Error);
			return;
		}
	}
	if (Job.Mesh.Indices.IsEmpty())
	{
		Job.Error = TEXT("outfit has no geometry");
	}
}

void UAcRestoredOutfits::CutJoints(FOutfitJob& Job)
{
	if (!Job.Error.IsEmpty())
	{
		return;
	}
	// Cut the outfit at the retail parts it blends across -- each garment, and each body piece's band at its joints --
	// so a part retail carries out of its socket takes its own piece with it rather than stretching across the gap
	// (#4520). While every joint holds the outfit draws exactly as before.
	TArray<int32> GroupOfBone;
	for (int32 Bone = 0; Bone < Job.Mesh.Bones.Num(); ++Bone)
	{
		GroupOfBone.Add(Bone);
	}
	for (const FAcGarmentHinge& Hinge : Job.Hinges)
	{
		GroupOfBone[Hinge.Bone] = Hinge.PelvisBone;   // a plate stays with the piece of the part it rides
	}
	FAcCreaturePilotSplit Split;
	if (AcCreaturePilotSeams::Split(Job.Mesh, Job.Coarser, GroupOfBone, Split, Job.SplitError, false))
	{
		Job.SplitError.Reset();
		Job.Seams = FAcGarmentSeams::Build(Job.Mesh, Split, Job.Hinges);
		if (Job.Seams)
		{
			Job.Uncut = MoveTemp(Job.Mesh);
			Job.Mesh = MoveTemp(Split.Render);
			Job.Coarser = MoveTemp(Split.Coarser);
		}
	}
	else
	{
		if (Job.SplitError.IsEmpty())
		{
			Job.SplitError = TEXT("its joints could not be cut");
		}
		// Uncut, its plates still need posing.
		Job.Seams = FAcGarmentSeams::Build(Job.Mesh, FAcCreaturePilotSplit(), Job.Hinges);
		if (Job.Seams)
		{
			Job.Uncut = Job.Mesh;
		}
	}
	Job.BoundsBasis = FAcRuntimeSkeletalMesh::MakeBoundsBasis(Job.Mesh);
}

void UAcRestoredOutfits::FillBuffers(FOutfitJob& Job)
{
	if (!Job.Error.IsEmpty())
	{
		return;
	}
	FString Error;
	Job.Prepared = AcCharacterLod::PrepareMesh(Job.Mesh, Job.Coarser, FAcCharacterLodRule(), Error, Job.bKeepGeometry);
	if (!Job.Prepared)
	{
		Job.Error = Error.IsEmpty() ? FString(TEXT("its buffers could not be filled")) : Error;
	}
}

void UAcRestoredOutfits::DropUnaskedJobs()
{
	for (auto It = OutfitJobs.CreateIterator(); It; ++It)
	{
		if (It.Value()->Task.IsCompleted() && GFrameCounter - It.Value()->LastAskedFrame > AcOutfitJobKeepFrames)
		{
			It.RemoveCurrent();
		}
	}
}

void UAcRestoredOutfits::WaitForOutfitJobs()
{
	for (const TPair<FOutfitKey, TSharedPtr<FOutfitJob, ESPMode::ThreadSafe>>& Entry : OutfitJobs)
	{
		Entry.Value->Task.Wait();
	}
	OutfitJobs.Reset();
}

void UAcRestoredOutfits::BeginDestroy()
{
	// The pieces and payloads a job reads are this object's and WornGarments', freed only once every collected object has begun its destruction.
	WaitForOutfitJobs();
	Super::BeginDestroy();
}

void UAcRestoredOutfits::AddGarmentRecolor(const FAcWornGarmentDraw& Garment, const FAcRuntimeSkeletalMeshData& MeshData,
	const FAcRuntimeSkeletalMeshSection& Section, const FReferenceSkeleton& RigBones, const FAcRuntimeSkeletalCompose& Compose, TConstArrayView<uint32> PartGfx,
	const FAcCharacterTextureRemaps& Remaps, UAcRuntimeContentCacheDomain& Content, int32 Slot, FAcRestoredOutfitCompose& Out)
{
	using FRegionMap = AcItemReplacement::FRegionMap;
	// A payload with palette.json tints its authored regions as a creature does: no projection onto retail's shape.
	TOptional<FAcCreaturePilotPalette> TintPalette;
	FString TintError;
	if (!AcLoadCreaturePilotPalette(Garment.Directory, TintPalette, TintError))
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN garment %s keeps its authored colours: %s"), *Garment.Directory, *TintError);
		return;
	}
	if (TintPalette.IsSet())
	{
		if (!AddGarmentTint(Garment, MoveTemp(TintPalette.GetValue()), PartGfx, Remaps, Content, Slot, Out))
		{
			UE_LOG(LogAcCharacter, Log, TEXT("AC_WORN garment %s keeps its authored colours (no palette-indexed surface)"),
				*Garment.Directory);
		}
		return;
	}
	const FImage* BaseColor = AcItemReplacement::FindPayloadBaseColor(Garment.Directory, 0);
	if (!BaseColor)
	{
		return;
	}
	TArray<FRegionMap> Maps;
	TArray<int32> MapParts;
	for (int32 Part = 0; Part < PartGfx.Num(); ++Part)
	{
		const FAcRuntimeStaticMeshData* Classic =
			Garment.Covered[Part] && PartGfx[Part] != 0 ? AcItemReplacement::FindClassicMesh(PartGfx[Part]) : nullptr;
		const FAcRuntimeStaticMeshCompose* PartCompose = Classic ? Content.FindBoundStaticMeshCompose(PartGfx[Part]) : nullptr;
		if (!PartCompose || Classic->Sections.Num() != PartCompose->Slots.Num())
		{
			continue;
		}
		const FVector3f Scale = Compose.PartScales.IsValidIndex(Part) ? Compose.PartScales[Part] : FVector3f(1.0f);
		const FAcRuntimeStaticMeshData Sub =
			AcWornGarments::PartSubMesh(MeshData, Section, Part,
				RigBones.GetRefBonePose()[Part + 1] * RigBones.GetRefBonePose()[0], Scale);
		if (Sub.Indices.IsEmpty())
		{
			continue;
		}
		// Each section's palette index buffer is its current texture's: an override's own buffer, as items read it.
		TArray<FAcRuntimePaletteIndexMap> OverrideMaps;
		OverrideMaps.Reserve(PartCompose->Slots.Num());
		TArray<const FAcRuntimePaletteIndexMap*> SectionMaps;
		for (const FAcRuntimeSkeletalMaterialSlot& PartSlot : PartCompose->Slots)
		{
			const FAcRuntimePaletteIndexMap* Map = PartCompose->IndexMaps.IsValidIndex(PartSlot.PaletteIndexMap)
				? &PartCompose->IndexMaps[PartSlot.PaletteIndexMap] : nullptr;
			if (const uint32 Override = Remaps.FindTarget(Part, PartSlot.Binding.TextureSourceId))
			{
				const FAcRuntimePaletteIndexMap* OverrideMap = Content.FindRuntimePaletteIndexMap(Override);
				Map = OverrideMap ? &OverrideMaps.Add_GetRef(*OverrideMap) : nullptr;
			}
			SectionMaps.Add(Map);
		}
		FRegionMap& Map = Maps.AddDefaulted_GetRef();
		// A worn payload is painted in its own colours, not the default palette's: each texel keeps its nearest index.
		if (!AcItemReplacement::BuildRegionMap(Sub, *Classic, SectionMaps, {}, 256, Map, nullptr, nullptr))
		{
			Maps.Pop();
			continue;
		}
		MapParts.Add(Part);
	}
	TSharedPtr<FRegionMap> Merged = MakeShared<FRegionMap>();
	// The live palette is the part whose map set the merge's default palette (the first indexing map).
	int32 PalettePart = INDEX_NONE;
	if (AcWornGarments::MergeRegionMaps(Maps, *Merged))
	{
		for (int32 Index = 0; Index < Maps.Num() && PalettePart == INDEX_NONE; ++Index)
		{
			if (Maps[Index].BasePaletteId == Merged->BasePaletteId &&
				Maps[Index].Indices.ContainsByPredicate([](uint16 Texel) { return Texel != FRegionMap::NoIndex; }))
			{
				PalettePart = MapParts[Index];
			}
		}
	}
	if (PalettePart == INDEX_NONE)
	{
		UE_LOG(LogAcCharacter, Log, TEXT("AC_WORN garment %s keeps its authored colours (no palette regions)"), *Garment.Directory);
		return;
	}
	const TArrayView64<const FColor> Pixels = BaseColor->AsBGRA8();
	*Merged = AcWornGarments::UnifyRegionsByColor(TConstArrayView<FColor>(Pixels.GetData(), static_cast<int32>(Pixels.Num())),
		static_cast<int32>(BaseColor->SizeX), static_cast<int32>(BaseColor->SizeY), *Merged, AcWornColorClusterCount);
	UE_LOG(LogAcCharacter, Verbose, TEXT("AC_WORN garment %s recolours from part %d: %d of %d texels on palette 0x%08X (%d part maps)"),
		*Garment.Directory, PalettePart, static_cast<int32>(Algo::CountIf(Merged->Indices,
			[](uint16 Index) { return Index != FRegionMap::NoIndex; })), Merged->Indices.Num(), Merged->BasePaletteId, Maps.Num());
	// The palette tint draws on the GPU over the garment's own base colour (#4408): its regions, smoothed once here.
	TSharedPtr<AcItemRecolor::FRegions> Regions = MakeShared<AcItemRecolor::FRegions>();
	if (!AcItemRecolor::BuildRegions(*Merged, TConstArrayView<FColor>(Pixels.GetData(), static_cast<int32>(Pixels.Num())),
		static_cast<int32>(BaseColor->SizeX), static_cast<int32>(BaseColor->SizeY), *Regions))
	{
		UE_LOG(LogAcCharacter, Log, TEXT("AC_WORN garment %s keeps its authored colours (no palette regions)"), *Garment.Directory);
		return;
	}
	FAcRestoredWornRecolor& Recolor = Out.WornRecolors.AddDefaulted_GetRef();
	Recolor.Directory = Garment.Directory;
	Recolor.Part = PalettePart;
	Recolor.FirstSlot = Slot;
	Recolor.SlotCount = 1;
	Recolor.Regions = Regions;
	Recolor.Material = Garment.Material;
}

bool UAcRestoredOutfits::AddGarmentTint(const FAcWornGarmentDraw& Garment, FAcCreaturePilotPalette&& Palette,
	TConstArrayView<uint32> PartGfx, const FAcCharacterTextureRemaps& Remaps, UAcRuntimeContentCacheDomain& Content,
	int32 Slot, FAcRestoredOutfitCompose& Out)
{
	TArray<FAcWornTintSurface> Surfaces;
	for (int32 Part = 0; Part < PartGfx.Num(); ++Part)
	{
		const FAcRuntimeStaticMeshCompose* PartCompose =
			Garment.Covered[Part] && PartGfx[Part] != 0 ? Content.FindBoundStaticMeshCompose(PartGfx[Part]) : nullptr;
		if (!PartCompose)
		{
			continue;
		}
		for (const FAcRuntimeSkeletalMaterialSlot& PartSlot : PartCompose->Slots)
		{
			// The current texture's index buffer: an override's own, as the retail part draws it.
			const FAcRuntimePaletteIndexMap* Map = PartCompose->IndexMaps.IsValidIndex(PartSlot.PaletteIndexMap)
				? &PartCompose->IndexMaps[PartSlot.PaletteIndexMap] : nullptr;
			if (const uint32 Override = Remaps.FindTarget(Part, PartSlot.Binding.TextureSourceId))
			{
				Map = Content.FindRuntimePaletteIndexMap(Override);
			}
			if (!Map || Map->Indices.IsEmpty())
			{
				continue;
			}
			FAcWornTintSurface& Surface = Surfaces.AddDefaulted_GetRef();
			Surface.Part = Part;
			Surface.BasePaletteId = Map->BasePaletteId;
			AcCountPaletteIndices(*Map, (PartSlot.Binding.TextureVariant & (1u << 30)) != 0, Surface.Counts);
		}
	}
	if (Surfaces.IsEmpty())
	{
		return false;
	}
	FAcRestoredWornRecolor& Recolor = Out.WornRecolors.AddDefaulted_GetRef();
	Recolor.Directory = Garment.Directory;
	Recolor.Part = Surfaces[0].Part;
	Recolor.FirstSlot = Slot;
	Recolor.SlotCount = 1;
	Recolor.Material = Garment.Material;
	Recolor.Tint = MakeShared<const FAcCreaturePilotPalette>(MoveTemp(Palette));
	Recolor.TintSurfaces = MoveTemp(Surfaces);
	UE_LOG(LogAcCharacter, Verbose, TEXT("AC_WORN garment %s tints from %d retail surfaces (palette.json)"),
		*Garment.Directory, Recolor.TintSurfaces.Num());
	return true;
}

void UAcRestoredOutfits::PruneOutfits()
{
	// An outfit whose Classic rig went away can never be asked for again.
	for (auto It = OutfitsByKey.CreateIterator(); It; ++It)
	{
		if (!It.Key().RigidMesh.ResolveObjectPtr() || !It.Value().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	TSet<FObjectKey> Live;
	for (const TPair<FOutfitKey, TWeakObjectPtr<USkeletalMesh>>& Entry : OutfitsByKey)
	{
		Live.Add(FObjectKey(Entry.Value.Get()));
	}
	OutfitMeshes.RemoveAll([&Live](const TObjectPtr<USkeletalMesh>& Mesh) { return !Live.Contains(FObjectKey(Mesh)); });
	// Past the budget, unroot the oldest. Its weak lookup stays, so a component still drawing it
	// (which keeps it alive) is found again instead of rebuilt; it drops once the mesh is collected.
	while (OutfitMeshes.Num() >= AcRestoredOutfitBudget)
	{
		OutfitMeshes.RemoveAt(0);
	}
	for (auto It = ComposeByMesh.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = BoundsBasisByMesh.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
	}
}

TArray<FString> UAcRestoredOutfits::ReloadWorn()
{
	++Reloads;
	WaitForOutfitJobs();
	TArray<FString> Directories;
	if (WornGarments)
	{
		Directories = WornGarments->GetDirectories();
		WornGarments->Reset();
	}
	FailedOutfits.Reset();
	OutfitsByKey.Reset();
	ComposeByMesh.Reset();
	BoundsBasisByMesh.Reset();
	OutfitMeshes.Reset();
	MeasuredWidths.Reset();
	return Directories;
}

int32 UAcRestoredOutfits::WriteWornWidths(uint32 SetupId)
{
	int32 Written = 0;
	for (const TPair<TPair<FString, uint32>, TArray<FAcWornPartWidths>>& Measured : MeasuredWidths)
	{
		if (Measured.Key.Value != SetupId)
		{
			continue;
		}
		const FString Path = FPaths::Combine(Measured.Key.Key, TEXT("widths.json"));
		if (FFileHelper::SaveStringToFile(AcWornGarments::WriteWidths(SetupId, Measured.Value), *Path))
		{
			UE_LOG(LogAcCharacter, Display, TEXT("AC_WORN wrote %s (setup 0x%08X): ac.WornReload to widen to it"), *Path, SetupId);
			++Written;
		}
		else
		{
			UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN could not write %s"), *Path);
		}
	}
	return Written;
}

void UAcRestoredOutfits::Reset()
{
	++Reloads;
	WaitForOutfitJobs();
	if (WornGarments)
	{
		WornGarments->Reset();
	}
	Archive.Reset();
	bArchiveTried = false;
	Joints.Reset();
	MissingJoints.Reset();
	PendingJoints.Reset();
	Pieces.Reset();
	RoundedPieces.Reset();
	MissingPieces.Reset();
	PendingPieces.Reset();   // a running job owns its data and finishes harmlessly
	ClassicArchive.Reset();
	bClassicArchiveTried = false;
	FailedOutfits.Reset();
	OutfitsByKey.Reset();
	ComposeByMesh.Reset();
	BoundsBasisByMesh.Reset();
	OutfitMeshes.Reset();
	MeasuredWidths.Reset();
}
