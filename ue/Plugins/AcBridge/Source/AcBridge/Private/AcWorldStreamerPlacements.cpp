#include "AcHoltburgTrees.h"
#include "AcInstancedLod.h"
// Placement streaming: packed-bin parsing/caching plus scene-object and scenery realization for active landblocks.
#include "AcHoltburgInteriors.h"

#include "AcWorldStreamer.h"
#include "AcDatMesh.h"
#include "AcCore/AcDatOverlay.h"
#include "AcWorldSet.h"
#include "AcPlankDock.h"
#include "AcFireComponent.h"
#include "AcGharundimBazaar.h"
#include "AcGharundimTerracePropComponent.h"
#include "AcShoSmith.h"
#include "AcShoTrader.h"
#include "AcShoArchmage.h"
#include "AcShoJeweler.h"
#include "AcShoInn.h"
#include "AcShoSmithPropComponent.h"
#include "AcCragstoneStructures.h"
#include "AcGeneralStore.h"
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcItemReplacementComponent.h"
#include "AcRestingPropSettleComponent.h"
#include "AcHoltburgTradeProps.h"
#include "AcGharundimF38.h"
#include "AcHoltburgCommonPropComponent.h"
#include "AcTownNetworkScrolls.h"
#include "AcWorldStreamerHelpers.h"
#include "AcVolcanicPillarMesh.h"
#include "AcVolcanicDeadwood.h"
#include "AcVolcanicGeyser.h"
#include "AcSandstoneVariation.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcTextureScroll.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcRuntimeAnimSequence.h"
#include "AcEffectsDomain.h"
#include "AcParticlePrograms.h"
#include "AcStaticParticles.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"
#include "Util/AcMeshCollision.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationAsset.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

#include "AcBridgeLog.h"

using AcUtil::AcToUe;             // AC meters -> UE centimeters (Util/AcFrameMath.h)
using AcUtil::AcLandblockMeters;  // a landblock is 8x8 cells of 24m

// Bound the indivisible AddInstances/custom-data slice. A dense single-model batch can contain
// thousands of trees, so model-level yielding alone still produces a visible game-thread spike.
static constexpr int32 MaxSceneryInstancesPerStep = 256;

namespace
{
	bool ShouldUseVolcanicPillarMaterial(
		uint32 LandblockWord, uint32 SetupId, uint8 RequestedWorldArt)
	{
		if (RequestedWorldArt != 2 ||
			(SetupId != 0x02000D66 && SetupId != 0x02000D67 && SetupId != 0x02000D68))
		{
			return false;
		}
		return AcWorldStreamerPrivate::IsVolcanicStudyLandblock(LandblockWord);
	}

	bool ShouldUseVolcanicDeadTreeMaterial(
		uint32 LandblockWord, uint32 SetupId, uint8 RequestedWorldArt)
	{
		if (RequestedWorldArt != 2 ||
			(SetupId != 0x020004C7 && SetupId != 0x0200071F && SetupId != 0x02000847))
		{
			return false;
		}
		return AcWorldStreamerPrivate::IsVolcanicStudyLandblock(LandblockWord);
	}
}

UInstancedStaticMeshComponent* AcWorldStreamerPrivate::CreateSceneryInstancedComponent(
	AActor& Actor, USceneComponent& Root, UStaticMesh& MeshAsset, uint32 ModelId, int32 PlacementCount)
{
	UInstancedStaticMeshComponent* Hism = AcInstancedLod::NewComponent(Actor);
	Hism->SetStaticMesh(&MeshAsset);
	Hism->SetupAttachment(&Root);
	Hism->SetMobility(EComponentMobility::Static);
	Hism->SetGenerateOverlapEvents(false);
	Hism->SetCanEverAffectNavigation(false);
	// Terrain-generated scenery leaves the terrain as its GI proxy (#4109, #7330). On the
	// GPU-scene ISM path (AcInstancedLod::NewComponent), keeping the defaults adds tens of
	// thousands of instances to FLumenSceneData and fragments the surface-cache atlas (#7618).
	Hism->SetAffectDistanceFieldLighting(false);
	Hism->SetAffectDynamicIndirectLighting(false);
	Hism->NumCustomDataFloats = AcSandstoneVariation::IsSupported(ModelId) ? 3 : 2;
	Hism->PreAllocateInstancesMemory(PlacementCount);
	AcInstancedLod::DeferTreeBuild(*Hism);
	AcWorldStreamerPrivate::TagSourceModel(*Hism, ModelId);
	return Hism;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcVolcanicPillarMaterialScopeTest,
	"Mattekar.WorldArt.VolcanicPillarMaterialScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVolcanicPillarMaterialScopeTest::RunTest(const FString&)
{
	TestTrue(TEXT("admitted family in study"),
		ShouldUseVolcanicPillarMaterial(0xB9EE, 0x02000D66, 2));
	TestFalse(TEXT("Classic remains unchanged"),
		ShouldUseVolcanicPillarMaterial(0xB9EE, 0x02000D66, 0));
	TestFalse(TEXT("other setup remains unchanged"),
		ShouldUseVolcanicPillarMaterial(0xB9EE, 0x02000D65, 2));
	TestFalse(TEXT("family remains unchanged outside study"),
		ShouldUseVolcanicPillarMaterial(0xB2EE, 0x02000D66, 2));
	TestTrue(TEXT("opposite study corner is admitted"),
		ShouldUseVolcanicPillarMaterial(0xBAEF, 0x02000D68, 2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcVolcanicDeadTreeMaterialScopeTest,
	"Mattekar.WorldArt.VolcanicDeadTreeMaterialScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVolcanicDeadTreeMaterialScopeTest::RunTest(const FString&)
{
	TestTrue(TEXT("first inventoried dead-tree setup admitted"),
		ShouldUseVolcanicDeadTreeMaterial(0xB8ED, 0x020004C7, 2));
	TestTrue(TEXT("middle inventoried dead-tree setup admitted"),
		ShouldUseVolcanicDeadTreeMaterial(0xB9EE, 0x0200071F, 2));
	TestTrue(TEXT("tall inventoried dead-tree setup admitted"),
		ShouldUseVolcanicDeadTreeMaterial(0xBAEF, 0x02000847, 2));
	TestFalse(TEXT("Classic remains untouched"),
		ShouldUseVolcanicDeadTreeMaterial(0xB9EE, 0x02000847, 0));
	TestFalse(TEXT("unrelated setup remains untouched"),
		ShouldUseVolcanicDeadTreeMaterial(0xB9EE, 0x02000496, 2));
	TestFalse(TEXT("outside the study remains untouched"),
		ShouldUseVolcanicDeadTreeMaterial(0xB2EE, 0x02000847, 2));
	return true;
}
#endif

void UAcWorldStreamer::ApplyVolcanicPillarMaterial(
	UMeshComponent* Mesh, uint32 LandblockWord, uint32 SetupId)
{
	// Authored replacement meshes already carry their fitted atlas and weather material.
	const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Mesh);
	if (Static && AcWorldStreamerPrivate::IsCrystallinePillarMesh(Static->GetStaticMesh()))
	{
		return;
	}
	if (!Mesh || !Assets || !VolcanicPillarMaterial ||
		!ShouldUseVolcanicPillarMaterial(
			LandblockWord, SetupId, Assets->GetRequestedWorldArtTerrainRendition()))
	{
		return;
	}
	for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
	{
		Mesh->SetMaterial(Slot, VolcanicPillarMaterial);
	}
}

void UAcWorldStreamer::ApplyVolcanicDeadTreeMaterial(
	UMeshComponent* Mesh, uint32 LandblockWord, uint32 SetupId)
{
	const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Mesh);
	if (Static && AcVolcanicDeadwood::IsAuthoredMesh(Static->GetStaticMesh()))
	{
		return;
	}
	if (!Mesh || !Assets || !ShouldUseVolcanicDeadTreeMaterial(
		LandblockWord, SetupId, Assets->GetRequestedWorldArtTerrainRendition()))
	{
		return;
	}

	// Preserve the retained setup's source textures and every geometry/collision property. The
	// existing surface-weather wrapper already exposes the authored biome tint seam, so this is a
	// bounded color treatment rather than a replacement material or a second weather path.
	const FLinearColor DeadwoodTint = SetupId == 0x02000847
		? FLinearColor(0.48f, 0.43f, 0.39f, 1.0f)
		: (SetupId == 0x0200071F
			? FLinearColor(0.58f, 0.51f, 0.45f, 1.0f)
			: FLinearColor(0.53f, 0.46f, 0.41f, 1.0f));
	for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
	{
		if (UMaterialInstanceDynamic* MID =
			Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot)))
		{
			MID->SetVectorParameterValue(TEXT("BiomeColorTint"), DeadwoodTint);
			MID->SetScalarParameterValue(TEXT("BiomeSnowDusting"), 0.06f);
		}
	}
}


// Packed placement blobs (datpipe PlacementBin.cs) are byte-packed little-endian whole-world
// manifests. Parse field-by-field with Memcpy; never copy a C struct over the stream.
// Seek-read one block's payload out of a .bin. Opens per call -- blocks stream in a few at a time.
static bool ReadFileSpan(const FString& Path, int64 Offset, uint32 Bytes, TArray<uint8>& Out)
{
	IPlatformFile& PF = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> File(PF.OpenRead(*Path));
	if (!File.IsValid() || !File->Seek(Offset))
	{
		return false;
	}
	Out.SetNumUninitialized(static_cast<int32>(Bytes));
	return File->Read(Out.GetData(), Bytes);
}

static FName SourceModelTag(uint32 ModelId)
{
	return FName(*FString::Printf(TEXT("AcSource_0x%08X"), ModelId));
}

void AcWorldStreamerPrivate::TagSourceModel(USceneComponent& Component, uint32 ModelId)
{
	Component.ComponentTags.AddUnique(SourceModelTag(ModelId));
}

bool AcWorldStreamerPrivate::HasSourceModel(const AActor& Actor, uint32 ModelId)
{
	const FName Tag = SourceModelTag(ModelId);
	TInlineComponentArray<USceneComponent*> Components(&Actor);
	return Components.ContainsByPredicate([&Tag](const USceneComponent* Component) { return Component->ComponentHasTag(Tag); });
}

AActor* AcWorldStreamerPrivate::SpawnMeshlessEffectsHolder(UWorld& World,
	const UAcAssetLibrary& Assets, UAcEffectsDomain* Effects, uint32 SetupId,
	const FTransform& SpawnTransform, bool bOutdoor, uint32 ParticleCellId, FName LightTag, uint32 SourceCellId)
{
	// Missing or failed art is NOT a marker: only a setup the corpus marks empty by design, and
	// that owns lights or a default particle script, gets a holder -- anything else stays skipped.
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets.GetParticlePrograms();
	const FAcParticleSetupProgram* Program = Programs ? Programs->Setups.Find(SetupId) : nullptr;
	const bool bCarriesEffects = Assets.SetupLightDefs.Contains(SetupId) ||
		(Program && Program->DefaultScript != 0);
	if (!Effects || !bCarriesEffects || !Assets.IsSetupMeshEmptyByDesign(SetupId))
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* Actor = World.SpawnActor<AActor>(AActor::StaticClass(), SpawnTransform, Params);
	if (Actor == nullptr)
	{
		return nullptr;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(Root);
	Actor->SetActorTransform(SpawnTransform);
	Root->SetMobility(EComponentMobility::Static);
	TagSourceModel(*Root, SetupId);
	Root->RegisterComponent();
	// No housing mesh to treat, so no fixture treatment.
	if (!LightTag.IsNone()) Actor->Tags.Add(LightTag);
	Effects->AttachSetupLights(Actor, SetupId, /*bActive*/ true, /*OutComponents*/ nullptr,
		bOutdoor, /*bFixtureHousing*/ false, /*bCreatureLight*/ false, SourceCellId);
	Effects->AttachStaticParticleProgram(Actor, SetupId, ParticleCellId);
	return Actor;
}

UAcStaticParticleComponent* AcWorldStreamerPrivate::AttachPlacementEffects(UAcEffectsDomain& Effects, AActor& Actor,
	uint32 ModelId, bool bOutdoor, uint32 SourceCellId, uint32 ParticleCellId, const UAcAssetLibrary* Assets)
{
	const uint32 SetupId = AcAuthoredProp::EffectsSetup(ModelId);
	// A placed lava or acid floor slides its texture as retail's script sets it to (the Mag-Ma! sheet's twins).
	if (Assets)
	{
		const FVector2f Rate = Assets->FindSetupTextureVelocity(ModelId);
		if (!Rate.IsZero()) { AcTextureScroll::ApplyToActor(Actor, Rate); }
	}
	Effects.AttachSetupLights(&Actor, SetupId, /*bActive*/ true, /*OutComponents*/ nullptr, bOutdoor,
		/*bFixtureHousing*/ true, /*bCreatureLight*/ false, SourceCellId, ModelId);
	UAcStaticParticleComponent* Program = Effects.AttachStaticParticleProgram(&Actor, SetupId, ParticleCellId);
	if (Program && SetupId != ModelId) { Program->SetRelativeTransform(UAcAuthoredPropComponent::RestingMount(ModelId)); }
	return Program;
}

static void ParsePlacementRecords(const uint8* P, uint32 Count, bool bHasPlacementIds,
	TArray<FAcScenePlacement>& Out)
{
	const uint32 RecordBytes = bHasPlacementIds ? 40 : 36;
	Out.Reserve(Out.Num() + static_cast<int32>(Count));
	for (uint32 i = 0; i < Count; ++i, P += RecordBytes)
	{
		uint32 PlacementId = 0, Model = 0;
		float V[8]; // pos x,y,z then rot w,x,y,z then scale
		const uint32 ModelOffset = bHasPlacementIds ? 4 : 0;
		if (bHasPlacementIds) { FMemory::Memcpy(&PlacementId, P, 4); }
		FMemory::Memcpy(&Model, P + ModelOffset, 4);
		FMemory::Memcpy(V, P + ModelOffset + 4, 32);
		FAcScenePlacement R;
		R.PlacementId = PlacementId;
		R.ModelId = Model;
		R.AcPos = FVector(V[0], V[1], V[2]);
		R.AcRot = FQuat(V[4], V[5], V[6], V[3]); // stored (w,x,y,z); FQuat ctor is (x,y,z,w)
		R.Scale = V[7];
		Out.Add(R);
	}
}

bool UAcWorldStreamer::LoadPlacementBinTable(const FString& Path, const char* Magic, uint32 ExpectedVersion,
	FAcPlacementBin& Out, bool bEntryHasBuildingsFlag, uint32 LegacyVersion)
{
	IPlatformFile& PF = FPlatformFileManager::Get().GetPlatformFile();
	const int64 FileSize = PF.FileSize(*Path);
	if (FileSize < 12)
	{
		return false; // absent (or trivially truncated) -> caller falls back to JSON
	}
	TUniquePtr<IFileHandle> File(PF.OpenRead(*Path));
	if (!File.IsValid())
	{
		return false;
	}
	uint8 Hdr[12];
	if (!File->Read(Hdr, 12) || FMemory::Memcmp(Hdr, Magic, 4) != 0)
	{
		UE_LOG(LogAcWorldStream, Error, TEXT("%s: bad magic (want %hs)"), *Path, Magic);
		return false;
	}
	uint32 Version = 0, Count = 0;
	FMemory::Memcpy(&Version, Hdr + 4, 4);
	FMemory::Memcpy(&Count, Hdr + 8, 4);
	const uint32 TableEntryBytes = bEntryHasBuildingsFlag ? (2 + 4 + 8 + 1) : (2 + 4 + 8);
	const bool bCurrentVersion = Version == ExpectedVersion;
	const bool bLegacyVersion = LegacyVersion != 0 && Version == LegacyVersion;
	if ((!bCurrentVersion && !bLegacyVersion) || 12 + static_cast<int64>(Count) * TableEntryBytes > FileSize)
	{
		UE_LOG(LogAcWorldStream, Error, TEXT("%s: unsupported version %u (want %u, legacy %u) / truncated table -- re-export with datpipe"),
			*Path, Version, ExpectedVersion, LegacyVersion);
		return false;
	}
	TArray<uint8> TableBytes;
	TableBytes.SetNumUninitialized(static_cast<int32>(Count * TableEntryBytes));
	if (Count > 0 && !File->Read(TableBytes.GetData(), TableBytes.Num()))
	{
		return false;
	}
	// Payload byte length = distance to the next block's offset (blocks are written in table order;
	// the last one runs to EOF).
	struct FEntry { uint32 Word; uint32 Count; int64 Offset; bool bHasBuildings; };
	TArray<FEntry> Entries;
	Entries.Reserve(Count);
	const uint8* P = TableBytes.GetData();
	for (uint32 i = 0; i < Count; ++i, P += TableEntryBytes)
	{
		uint16 Word = 0; uint32 N = 0; uint64 Offset = 0;
		FMemory::Memcpy(&Word, P, 2);
		FMemory::Memcpy(&N, P + 2, 4);
		FMemory::Memcpy(&Offset, P + 6, 8);
		const bool bHasBuildings = bEntryHasBuildingsFlag && P[14] != 0;
		Entries.Add({ Word, N, static_cast<int64>(Offset), bHasBuildings });
	}
	Out.Path = Path;
	Out.Version = Version;
	Out.bHasPlacementIds = bCurrentVersion;
	Out.PlacementRecordBytes = bCurrentVersion ? 40 : 36;
	Out.Table.Reset();
	Out.Table.Reserve(Count);
	for (int32 i = 0; i < Entries.Num(); ++i)
	{
		const int64 End = (i + 1 < Entries.Num()) ? Entries[i + 1].Offset : FileSize;
		if (Entries[i].Offset < 0 || End < Entries[i].Offset || End > FileSize)
		{
			UE_LOG(LogAcWorldStream, Error, TEXT("%s: bad offsets at table entry %d"), *Path, i);
			Out.Table.Reset();
			return false;
		}
		FAcPlacementBin::FSpan Span;
		Span.Offset = Entries[i].Offset;
		Span.Count = Entries[i].Count;
		Span.Bytes = static_cast<uint32>(End - Entries[i].Offset);
		Span.bHasBuildings = Entries[i].bHasBuildings;
		Out.Table.Add(Entries[i].Word, Span);
	}
	return true;
}

const TArray<FAcScenePlacement>* UAcWorldStreamer::ResolvePlacementBlock(uint32 LandblockWord,
	const FAcPlacementBin& Bin, TMap<uint32, TArray<FAcScenePlacement>>& Cache)
{
	// JSON mode: the cache IS the full map. Bin mode: cache hit = block already in the window.
	if (const TArray<FAcScenePlacement>* Found = Cache.Find(LandblockWord))
	{
		return Found;
	}
	const FAcPlacementBin::FSpan* Span = Bin.Table.Find(LandblockWord);
	if (Span == nullptr)
	{
		return nullptr;
	}
	TArray<uint8> Bytes;
	if (Bin.PlacementRecordBytes == 0 || Span->Bytes != Span->Count * Bin.PlacementRecordBytes ||
		!ReadFileSpan(Bin.Path, Span->Offset, Span->Bytes, Bytes))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: failed to read block 0x%04X"), *Bin.Path, LandblockWord);
		return nullptr;
	}
	TArray<FAcScenePlacement>& List = Cache.Add(LandblockWord);
	ParsePlacementRecords(Bytes.GetData(), Span->Count, Bin.bHasPlacementIds, List);
	return &List;
}

void UAcWorldStreamer::FindSceneObjectsInCell(uint32 FullCellId, TArray<FAcScenePlacement>& OutStatics)
{
	OutStatics.Reset();
	const uint32 Word = FullCellId >> 16;
	if (UsesDatOutdoors(Word) || SceneObjectCells.Num() == 0) { return; }
	TArray<FAcScenePlacement> Read;
	const TArray<FAcScenePlacement>* Statics = LandblockScenePlacements.Find(Word);
	if (!Statics)
	{
		// The scene-object window owns the cache's lifetime; a one-off read stays local.
		const FAcPlacementBin::FSpan* Span = SceneObjectsBin.Table.Find(Word);
		TArray<uint8> Bytes;
		if (!Span || SceneObjectsBin.PlacementRecordBytes == 0 ||
			Span->Bytes != Span->Count * SceneObjectsBin.PlacementRecordBytes ||
			!ReadFileSpan(SceneObjectsBin.Path, Span->Offset, Span->Bytes, Bytes))
		{
			return;
		}
		ParsePlacementRecords(Bytes.GetData(), Span->Count, SceneObjectsBin.bHasPlacementIds, Read);
		Statics = &Read;
	}
	for (const FAcScenePlacement& Static : *Statics)
	{
		if (SceneObjectCells.FindCell(Word, Static.PlacementId) == FullCellId) { OutStatics.Add(Static); }
	}
}

bool UAcWorldStreamer::ReadEnvCellBlock(uint32 LandblockWord, TArray<TPair<uint16, FAcEnvCell>>& OutCells,
	uint32& OutDeclared) const
{
	OutCells.Reset();
	OutDeclared = 0;
	const FAcPlacementBin::FSpan* Span = EnvCellsBin.Table.Find(LandblockWord);
	if (Span == nullptr)
	{
		return true; // no interiors here
	}
	OutDeclared = Span->Count;
	TArray<uint8> Bytes;
	if (!ReadFileSpan(EnvCellsBin.Path, Span->Offset, Span->Bytes, Bytes))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: failed to read block 0x%04X"), *EnvCellsBin.Path, LandblockWord);
		return false;
	}
	// Variable-length cells (ACEC v5/current or v4/legacy): cellIdx u16, shapeKey u32,
	// pos f32[3], rot f32[4] (w,x,y,z), staticCount u16, visibleCount u16, seenOutside u8, then
	// statics (40B current, 36B legacy), visible (u16 each), surfaceCount u16, surfaces (u32 each).
	const uint8* P = Bytes.GetData();
	const uint8* End = P + Bytes.Num();
	for (uint32 i = 0; i < Span->Count; ++i)
	{
		constexpr int32 CellHeaderBytes = 2 + 4 + 12 + 16 + 2 + 2 + 1; // 39 (v4: + seenOutside u8)
		if (P + CellHeaderBytes > End)
		{
			break;
		}
		uint16 CellIdx = 0, NumStatics = 0, NumVisible = 0;
		uint32 ShapeKey = 0;
		float V[7]; // pos x,y,z then rot w,x,y,z
		FMemory::Memcpy(&CellIdx, P, 2);
		FMemory::Memcpy(&ShapeKey, P + 2, 4);
		FMemory::Memcpy(V, P + 6, 28);
		FMemory::Memcpy(&NumStatics, P + 34, 2);
		FMemory::Memcpy(&NumVisible, P + 36, 2);
		const uint8 SeenOutsideByte = P[38];
		P += CellHeaderBytes;
		if (EnvCellsBin.PlacementRecordBytes == 0 ||
			P + NumStatics * EnvCellsBin.PlacementRecordBytes + NumVisible * 2 + 2 > End) // +2: surfaceCount
		{
			break;
		}
		FAcEnvCell C;
		C.ShapeKey = ShapeKey;
		C.AcPos = FVector(V[0], V[1], V[2]);
		C.AcRot = FQuat(V[4], V[5], V[6], V[3]); // stored (w,x,y,z); FQuat ctor is (x,y,z,w)
		C.bSeenOutsideKnown = true;
		C.bSeenOutside = SeenOutsideByte != 0;
		ParsePlacementRecords(P, NumStatics, EnvCellsBin.bHasPlacementIds, C.Statics);
		P += NumStatics * EnvCellsBin.PlacementRecordBytes;
		C.Visible.Reserve(NumVisible);
		for (uint16 v = 0; v < NumVisible; ++v)
		{
			uint16 VisIdx = 0;
			FMemory::Memcpy(&VisIdx, P, 2);
			P += 2;
			C.Visible.Add(VisIdx);
		}
		uint16 NumSurfaces = 0;
		FMemory::Memcpy(&NumSurfaces, P, 2);
		P += 2;
		if (P + NumSurfaces * 4 > End)
		{
			break;
		}
		C.Surfaces.Reserve(NumSurfaces);
		for (uint16 s = 0; s < NumSurfaces; ++s)
		{
			uint32 SurfaceId = 0;
			FMemory::Memcpy(&SurfaceId, P, 4);
			P += 4;
			C.Surfaces.Add(SurfaceId);
		}
		OutCells.Emplace(CellIdx, MoveTemp(C));
	}
	return true;
}

void UAcWorldStreamer::EnsureEnvCellBlockLoaded(uint32 LandblockWord)
{
	if (LoadedEnvCellBlocks.Contains(LandblockWord) || (!EnvCellsBin.IsBacked() && !WorldDatOverlayGeneration))
	{
		return; // JSON mode (everything already resident) or already parsed
	}
	// The resident set is bounded by TickDomain, which evicts blocks that leave the streaming window
	// (the player's block + in-range surface-building blocks). This just parses one block additively.
	TArray<TPair<uint16, FAcEnvCell>> Cells;
	uint32 Declared = 0;
	if (!ReadEnvCellBlock(LandblockWord, Cells, Declared))
	{
		// Do NOT mark loaded: a transient I/O failure should retry next tick, not leave the player
		// standing in a geometry-less dungeon until the block happens to be evicted.
		return;
	}
	for (TPair<uint16, FAcEnvCell>& Cell : Cells)
	{
		if (Cell.Value.bSeenOutside) { BuildingCellsByBlock.FindOrAdd(LandblockWord).Add(Cell.Key); }
		EnvCellsByCell.Add((LandblockWord << 16) | Cell.Key, MoveTemp(Cell.Value));
	}
	if (Declared != 0)
	{
		EnvCellPortals.FillBlock(LandblockWord, EnvCellsByCell);
	}
	if (WorldDatOverlayGeneration)
	{
		for (uint32 Id : AcCore::GetWorldDatOverlayIds(LandblockWord << 16))
		{
			ApplyWorldDatEnvCell(Id);
		}
	}
	LoadedEnvCellBlocks.Add(LandblockWord); // only after a successful read+parse (failed reads retry)
	if (static_cast<uint32>(Cells.Num()) != Declared)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: block 0x%04X truncated (%d/%u cells)"),
			*EnvCellsBin.Path, LandblockWord, Cells.Num(), Declared);
	}
	UE_LOG(LogAcWorldStream, Verbose, TEXT("envcells: parsed %d cells for landblock 0x%04X"), Cells.Num(), LandblockWord);
}

bool UAcWorldStreamer::VisitAllEnvCellBlocks(
	TFunctionRef<void(uint32 LandblockWord, const TMap<uint32, FAcEnvCell>& Cells)> Visit) const
{
	if (!EnvCellsBin.IsBacked())
	{
		return false;
	}
	for (const TPair<uint32, FAcPlacementBin::FSpan>& Block : EnvCellsBin.Table)
	{
		TMap<uint32, FAcEnvCell> ByCell;
		if (!ReadEnvCellBlockWithSidecars(Block.Key, ByCell) || ByCell.IsEmpty())
		{
			continue;
		}
		Visit(Block.Key, ByCell);
	}
	return true;
}

// Parse a datpipe placement manifest (landblock_objects.json / landblock_scenery.json) into a
// word -> placements map. Shared by the building and scenery loaders. Returns the placement count.
// Schema: { "objects": { "0xWWWW": [ {"placement_id":n,"model":"0x..",...}, ... ] } }.
static int32 ParseLandblockManifest(const FString& Path, const TCHAR* Label,
	TMap<uint32, TArray<FAcScenePlacement>>& OutMap)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("no %s manifest at %s"), Label, *Path);
		return 0;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(JsonReader, Root) || !Root.IsValid())
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("failed to parse %s manifest %s"), Label, *Path);
		return 0;
	}
	const TSharedPtr<FJsonObject>* Objects = nullptr;
	if (!Root->TryGetObjectField(TEXT("objects"), Objects))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s manifest %s has no 'objects' block"), Label, *Path);
		return 0;
	}

	int32 Total = 0;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& BlockPair : (*Objects)->Values)
	{
		FString Key = BlockPair.Key; // "0xA9B4"
		Key.RemoveFromStart(TEXT("0x"));
		const uint32 Word = static_cast<uint32>(FCString::Strtoui64(*Key, nullptr, 16));

		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (!BlockPair.Value->TryGetArray(Arr))
		{
			continue;
		}
		TArray<FAcScenePlacement>& Placements = OutMap.FindOrAdd(Word);
		Placements.Reserve(Arr->Num());
		for (const TSharedPtr<FJsonValue>& Val : *Arr)
		{
			const TSharedPtr<FJsonObject>* Ob = nullptr;
			if (!Val->TryGetObject(Ob))
			{
				continue;
			}
			FString ModelStr;
			const TArray<TSharedPtr<FJsonValue>>* Pos = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Rot = nullptr;
			if (!(*Ob)->TryGetStringField(TEXT("model"), ModelStr) ||
				!(*Ob)->TryGetArrayField(TEXT("pos"), Pos) || Pos->Num() != 3 ||
				!(*Ob)->TryGetArrayField(TEXT("rot"), Rot) || Rot->Num() != 4)
			{
				continue;
			}
			FString ModelHex = ModelStr;
			ModelHex.RemoveFromStart(TEXT("0x"));
			FAcScenePlacement P;
			double PlacementId = 0.0;
			(*Ob)->TryGetNumberField(TEXT("placement_id"), PlacementId);
			P.PlacementId = static_cast<uint32>(FMath::Max(PlacementId, 0.0));
			P.ModelId = static_cast<uint32>(FCString::Strtoui64(*ModelHex, nullptr, 16));
			P.AcPos = FVector((*Pos)[0]->AsNumber(), (*Pos)[1]->AsNumber(), (*Pos)[2]->AsNumber());
			// rot is stored (w, x, y, z); FQuat ctor is (x, y, z, w).
			P.AcRot = FQuat((*Rot)[1]->AsNumber(), (*Rot)[2]->AsNumber(), (*Rot)[3]->AsNumber(), (*Rot)[0]->AsNumber());
			double ScaleVal = 1.0;
			(*Ob)->TryGetNumberField(TEXT("scale"), ScaleVal); // optional; buildings omit / use 1
			P.Scale = static_cast<float>(ScaleVal);
			Placements.Add(P);
			++Total;
		}
	}
	return Total;
}

void UAcWorldStreamer::LoadLandblockObjectMap()
{
	// Retail lists some interior lamps among the landblock's statics; this says which (#3080).
	// Without it every scene object is lit as an outdoor fixture, as before the export carried it.
	const FString CellsPath = AcUtil::AcLooseArtifactPath(TEXT("landblock_object_cells.bin"));
	TArray<uint8> CellsBlob;
	FString CellsError;
	if (!FFileHelper::LoadFileToArray(CellsBlob, *CellsPath, FILEREAD_Silent))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("no %s: lamps inside buildings light as outdoor fixtures ")
			TEXT("(re-run datpipe export-objects)"), *CellsPath);
	}
	else if (!SceneObjectCells.Parse(CellsBlob, CellsError))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: %s"), *CellsPath, *CellsError);
	}
	else
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("scene objects inside building cells: %d"), SceneObjectCells.Num());
	}
	// Prefer the packed whole-world blob (AcAssets root, like the terrain blobs); the JSON manifest
	// is the small-region fallback.
	if (LoadPlacementBinTable(AcUtil::AcLooseArtifactPath(TEXT("landblock_objects.bin")),
		"ACPL", 2, SceneObjectsBin, /*bEntryHasBuildingsFlag=*/false, /*LegacyVersion=*/1))
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("scene objects bin-backed: %d landblocks (payloads stream on entry)"),
			SceneObjectsBin.Table.Num());
		return;
	}
	const FString Path = AcUtil::AcManifestPath(TEXT("landblock_objects.json"));
	const int32 N = ParseLandblockManifest(Path, TEXT("landblock object"), LandblockScenePlacements);
	UE_LOG(LogAcWorldStream, Log, TEXT("loaded %d static scene placements across %d landblocks"),
		N, LandblockScenePlacements.Num());
}

void UAcWorldStreamer::LoadLandblockSceneryMap()
{
	if (LoadPlacementBinTable(AcUtil::AcLooseArtifactPath(TEXT("landblock_scenery.bin")),
		"ACPL", 2, SceneryBin, /*bEntryHasBuildingsFlag=*/false, /*LegacyVersion=*/1))
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("scenery bin-backed: %d landblocks (payloads stream on entry)"),
			SceneryBin.Table.Num());
		return;
	}
	const FString Path = AcUtil::AcManifestPath(TEXT("landblock_scenery.json"));
	const int32 N = ParseLandblockManifest(Path, TEXT("landblock scenery"), LandblockScenery);
	UE_LOG(LogAcWorldStream, Log, TEXT("loaded %d scenery placements across %d landblocks"),
		N, LandblockScenery.Num());
}

// Kick the async load of every placement's mesh and report whether they are ALL resident (or absent) --
// i.e. none still loading. Gating a block's spawn on this (ADR 0014 P2b) makes it appear complete in one
// go rather than half-built, and keeps "spawned == resident" so IsLandblockRealized stays honest.
namespace
{
	// datpipe (PlacementBin.cs) packs the placement's source kind into the top two bits of its
	// id: 0 = LandblockInfo.Buildings (the structures), 1 = Objects (props). A legacy manifest
	// without ids reads as kind 0 for every placement, so props also lose solid-colour
	// sections (all-solid props fail to load). The shipped bin no longer produces that data.
	bool IsBuildingPlacement(const FAcScenePlacement& P)
	{
		return (P.PlacementId >> 30) == 0;
	}
}

bool UAcWorldStreamer::PlacementMeshesReady(uint32 LandblockWord, const TArray<FAcScenePlacement>& Placements)
{
	bool bAnyPending = false;
	for (const FAcScenePlacement& P : Placements)
	{
		bool bPending = false;
		if (IsBuildingPlacement(P))
		{
			// Before the first request: omit non-image/clipmap sections from render, collision
			// and distance-field/Lumen inputs; build the visible shell's representations for both sides.
			MarkBuildingShell(LandblockWord, P);
		}
		Assets->ResolveStreamedMesh(P.ModelId, &bPending); // kicks the async load; the value is used at spawn
		bAnyPending |= bPending;
	}
	return !bAnyPending;
}

const TArray<uint32>& UAcWorldStreamer::DistinctPlacementModels(uint32 CacheKey,
	const TArray<FAcScenePlacement>& Placements, TMap<uint32, FAcDistinctPlacementModels>& Cache)
{
	FAcDistinctPlacementModels* Entry = Cache.Find(CacheKey);
	if (Entry != nullptr && Entry->PlacementCount == Placements.Num())
	{
		return Entry->Models;
	}
	// Entries are a few words each; bound the map so a long wander cannot grow it without limit
	// (a rebuild is one pass over the block's placements).
	if (Entry == nullptr && Cache.Num() >= 4096) { Cache.Reset(); }
	Entry = &Cache.FindOrAdd(CacheKey);
	Entry->PlacementCount = Placements.Num();
	Entry->Models.Reset();
	TSet<uint32> Seen;
	for (const FAcScenePlacement& Placement : Placements)
	{
		bool bAlreadySeen = false;
		Seen.Add(Placement.ModelId, &bAlreadySeen);
		if (!bAlreadySeen) { Entry->Models.Add(Placement.ModelId); }
	}
	return Entry->Models;
}

void UAcWorldStreamer::TouchPlacementMeshResidency(uint32 CacheKey,
	const TArray<FAcScenePlacement>& Placements, TMap<uint32, FAcDistinctPlacementModels>& Cache)
{
	for (const uint32 ModelId : DistinctPlacementModels(CacheKey, Placements, Cache))
	{
		Assets->TouchStreamedSetupMeshResidency(ModelId);
	}
}

bool UAcWorldStreamer::SceneryAssetsReady(const TArray<FAcScenePlacement>& Placements)
{
	bool bAnyPending = false;
	TSet<uint32> CheckedModels;
	for (const FAcScenePlacement& Placement : Placements)
	{
		if (CheckedModels.Contains(Placement.ModelId)) { continue; }
		CheckedModels.Add(Placement.ModelId);
		bool bPending = false;
		if (CharacterPresentation != nullptr &&
			CharacterPresentation->HasRuntimeDefaultAnimation(Placement.ModelId))
		{
			USkeletalMesh* Mesh = nullptr;
			if (CharacterPresentation->ResolveRuntimeDefaultAnimation(
					Placement.ModelId, Mesh, &bPending) != nullptr)
			{
				continue;
			}
			if (bPending)
			{
				bAnyPending = true;
				continue;
			}
		}
		Assets->ResolveStreamedMesh(Placement.ModelId, &bPending);
		bAnyPending |= bPending;
	}
	return !bAnyPending;
}

bool UAcWorldStreamer::IsDefaultAnimationPending(uint32 ModelId)
{
	FVector3f AngularVelocity = FVector3f::ZeroVector;
	bool bPending = false;
	if (CharacterPresentation != nullptr)
	{
		UAcDefaultAnimatedSceneryComponent::ResolveDefaultAnimation(
			*CharacterPresentation, ModelId, AngularVelocity, bPending);
	}
	return bPending;
}

UAcDefaultAnimatedSceneryComponent* UAcWorldStreamer::PresentDefaultAnimation(
	UStaticMeshComponent& Static, uint32 ModelId)
{
	FVector3f AngularVelocity = FVector3f::ZeroVector;
	bool bPending = false;
	AActor* Owner = Static.GetOwner();
	if (CharacterPresentation == nullptr || Owner == nullptr ||
		!UAcDefaultAnimatedSceneryComponent::ResolveDefaultAnimation(
			*CharacterPresentation, ModelId, AngularVelocity, bPending))
	{
		return nullptr;
	}
	UAcDefaultAnimatedSceneryComponent* Animated = UAcDefaultAnimatedSceneryComponent::CreateBound(
		*CharacterPresentation, *Owner, ModelId, AngularVelocity);
	if (Animated != nullptr)
	{
		Animated->PresentOver(Static);
		AnimatedScenery.Add(Animated);
	}
	return Animated;
}

void UAcWorldStreamer::WakeAnimatedScenery()
{
	// Slices: each sleeping rig is looked at about every this many ticks (about a quarter second),
	// the same wake latency as the tick interval it replaces (#3816).
	constexpr int32 WakeSlices = 8;
	const int32 Budget = FMath::DivideAndRoundUp(AnimatedScenery.Num(), WakeSlices);
	for (int32 Checked = 0; Checked < Budget && AnimatedScenery.Num() > 0; ++Checked)
	{
		if (AnimatedSceneryWakeCursor >= AnimatedScenery.Num())
		{
			AnimatedSceneryWakeCursor = 0;
		}
		UAcDefaultAnimatedSceneryComponent* Rig = AnimatedScenery[AnimatedSceneryWakeCursor].Get();
		if (Rig == nullptr)
		{
			AnimatedScenery.RemoveAtSwap(AnimatedSceneryWakeCursor);  // destroyed with its block
			continue;
		}
		if (!Rig->IsComponentTickEnabled() && Rig->IsRegistered() && Rig->WasDrawnRecently())
		{
			Rig->SetComponentTickEnabled(true);
		}
		++AnimatedSceneryWakeCursor;
	}
}

bool UAcWorldStreamer::TouchStreamedResidencyWindow(const TSet<uint32>& DesiredScene,
	const TArray<uint32>& OrderedDesiredScenery, const TSet<uint32>& DesiredEnvCells)
{
	bool bComplete = true;
	for (const uint32 Word : DesiredScene)
	{
		if (const TArray<FAcScenePlacement>* Placements = ResolveScenePlacements(Word))
		{
			TouchPlacementMeshResidency(Word, *Placements, SceneDistinctModels);
		}
		else { bComplete = false; }
	}
	for (const uint32 Word : OrderedDesiredScenery)
	{
		if (const TArray<FAcScenePlacement>* Placements =
				ResolvePlacementBlock(Word, SceneryBin, LandblockScenery))
		{
			TouchSceneryMeshResidency(Word, *Placements);
		}
		else { bComplete = false; }
	}
	// A desired cell absent from the table (a PVS index with no record) has nothing to keep.
	for (const uint32 FullId : DesiredEnvCells)
	{
		if (const FAcEnvCell* Cell = EnvCellsByCell.Find(FullId))
		{
			TouchPlacementMeshResidency(FullId, Cell->Statics, EnvCellDistinctModels);
		}
	}
	return bComplete;
}

void UAcWorldStreamer::TouchSceneryMeshResidency(uint32 LandblockWord,
	const TArray<FAcScenePlacement>& Placements)
{
	for (const uint32 ModelId : DistinctPlacementModels(LandblockWord, Placements, SceneryDistinctModels))
	{
		if (CharacterPresentation != nullptr &&
			CharacterPresentation->HasRuntimeDefaultAnimation(ModelId))
		{
			continue;
		}
		Assets->TouchStreamedSetupMeshResidency(ModelId);
	}
}

void UAcWorldStreamer::CancelPendingSceneObjects(uint32 LandblockWord)
{
	FPendingSceneBuild Pending;
	if (!PendingSceneBuilds.RemoveAndCopyValue(LandblockWord, Pending))
	{
		return;
	}
	for (TWeakObjectPtr<AActor>& Weak : Pending.Actors)
	{
		if (AActor* Actor = Weak.Get()) { AcWorldTeardown::DestroyActorUnlessTearingDown(Actor); }
	}
	// A block cannot have both SceneActors and PendingSceneBuilds: refresh destroys/removes the
	// realized entry before it creates a pending replacement. Therefore every static binding here
	// belongs to the cancelled partial build.
	RemoveStaticSnowBindings(LandblockWord, EAcStaticSnowSpatialKindV1::StaticComponent);
}

bool UAcWorldStreamer::AdvanceSceneObjects(uint32 LandblockWord, double DeadlineSeconds)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr)
	{
		return false; // no world -- spawned nothing, want a real retry
	}
	const TArray<FAcScenePlacement>* Placements = ResolveScenePlacements(LandblockWord);
	const bool bDatPlacement = UsesDatOutdoors(LandblockWord);
	if (Placements == nullptr || Placements->Num() == 0)
	{
		CancelPendingSceneObjects(LandblockWord);
		// Empty block, or a bin span that failed to read: key it ANYWAY (spawn-attempted) so the
		// load-handshake readiness gate (IsLandblockRealized) treats it as complete rather than hanging
		// on a "has content but no key" block until the 30s fail-safe. A transient read failure
		// re-attempts on the next stream-in (stream-out drops the key). Returning realized here is safe:
		// there is nothing to load or spawn.
		SceneActors.FindOrAdd(LandblockWord);
		MarkResidencyChanged();
		SceneSetupMeshGenerations.Add(
			LandblockWord, Assets->GetSetupMeshGeneration());
		return true;
	}
	const uint64 SetupGeneration = Assets->GetSetupMeshGeneration();
	if (FPendingSceneBuild* Existing = PendingSceneBuilds.Find(LandblockWord);
		Existing && Existing->SetupMeshGeneration != SetupGeneration)
	{
		CancelPendingSceneObjects(LandblockWord);
	}
	FPendingSceneBuild* Pending = PendingSceneBuilds.Find(LandblockWord);
	if (Pending == nullptr)
	{
		FPendingSceneBuild& Added = PendingSceneBuilds.Add(LandblockWord);
		Added.SetupMeshGeneration = SetupGeneration;
		Added.Actors.Reserve(Placements->Num());
		Pending = &Added;
	}

	int32 Advanced = 0;
	if (!Pending->bMeshesReady)
	{
		while (Pending->NextMeshCheckIndex < Placements->Num())
		{
			if (AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
				DeadlineSeconds, FPlatformTime::Seconds(), Advanced))
			{
				return false;
			}
			bool bMeshPending = false;
			const FAcScenePlacement& Placement = (*Placements)[Pending->NextMeshCheckIndex++];
			if (IsBuildingPlacement(Placement))
			{
				// This is the block's FIRST request for the shell: mark it before resolving.
				MarkBuildingShell(LandblockWord, Placement);
			}
			Assets->ResolveStreamedMesh(Placement.ModelId, &bMeshPending);
			bMeshPending |= IsDefaultAnimationPending(Placement.ModelId);
			bMeshPending |= !bDatPlacement && !EnsureTownDecorationAssets(LandblockWord, Placement.ModelId);
			Pending->bMeshPassSawPending |= bMeshPending;
			++Advanced;
		}
		if (Pending->bMeshPassSawPending)
		{
			Pending->NextMeshCheckIndex = 0;
			Pending->bMeshPassSawPending = false;
			return false;
		}
		Pending->bMeshesReady = true;
	}

	const float LandblockX = static_cast<float>((LandblockWord >> 8) & 0xFF);
	const float LandblockY = static_cast<float>(LandblockWord & 0xFF);

	while (Pending->NextPlacementIndex < Placements->Num())
	{
		if (AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			DeadlineSeconds, FPlatformTime::Seconds(), Advanced))
		{
			return false;
		}
		const FAcScenePlacement& P = (*Placements)[Pending->NextPlacementIndex++];
		++Advanced;
		// No cube fallback: a building/prop whose mesh hasn't been imported is left out rather
		// than dropping a placeholder cube into the town (matches terrain's no-placeholder policy).
		if (IsBuildingPlacement(P))
		{
			MarkBuildingShell(LandblockWord, P);
		}
		bool bMeshPending = false;
		UStaticMesh* MeshAsset = Assets->ResolveStreamedMesh(P.ModelId, bDatPlacement ? &bMeshPending : nullptr);
		if (!MeshAsset && bMeshPending)
		{
			--Pending->NextPlacementIndex;
			return false;
		}
		if (!MeshAsset && bDatPlacement && !Assets->IsSetupMeshEmptyByDesign(P.ModelId))
		{
			if (const FAcDatMesh* DatMesh = ResolveDatOutdoorMesh(P.ModelId))
			{
				MeshAsset = DatMesh->GetMesh();
			}
		}

		// Same AC->UE placement as live objects: world = landblock offset + local pos; C=(x,-y,z)*100;
		// rotation = AcQuat conjugated by C, i.e. FQuat(x,-y,z,-w).
		const FVector AcWorld(
			LandblockX * AcLandblockMeters + P.AcPos.X,
			LandblockY * AcLandblockMeters + P.AcPos.Y,
			P.AcPos.Z);
		const FVector Location = AcUtil::AcWorldToUe(AcWorld, World);
		const FQuat Rotation(P.AcRot.X, -P.AcRot.Y, P.AcRot.Z, -P.AcRot.W);
		const FTransform SpawnTransform(Rotation, Location);
		// A static standing inside a building cell is an interior fixture (it keeps its light by
		// day); its particles still follow retail's outdoor parent cell below.
		const uint32 ObjectCell = bDatPlacement ? 0 : SceneObjectCells.FindCell(LandblockWord, P.PlacementId);
		const bool bOutdoor = ObjectCell == 0;
		// In a surface building's cell the wind does not reach its fire; a dungeon's has its own breeze.
		bool bCellSeenOutside = false;
		const bool bFireSheltered = !bOutdoor && TryGetCellSeenOutside(ObjectCell, bCellSeenOutside) && bCellSeenOutside;
		const bool bBasementLight = bOutdoor && Assets->SetupLightDefs.Contains(P.ModelId) &&
			Placements->ContainsByPredicate([&P](const FAcScenePlacement& Building)
				{ return AcGeneralStore::IsLightAboveBasement(P, Building); });
		if (MeshAsset == nullptr)
		{
			// A mesh-less retail marker still carries its light and particles.
			if (AActor* Holder = AcWorldStreamerPrivate::SpawnMeshlessEffectsHolder(*World, *Assets,
				Effects, P.ModelId, SpawnTransform, bOutdoor,
				FAcParticleCells::OutdoorParentCell(LandblockWord, P.AcPos),
				bBasementLight ? AcGeneralStore::BasementLightTag : NAME_None, ObjectCell))
			{
				if (bFireSheltered) { Holder->Tags.Add(UAcFireComponent::ShelteredActorTag); }
				Pending->Actors.Add(Holder);
			}
			continue;
		}
		if (IsDefaultAnimationPending(P.ModelId))
		{
			// The rig left residency after the readiness pass; spawn this placement once it rebuilds.
			--Pending->NextPlacementIndex;
			return false;
		}

		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		const bool bActorProfile = AcWorldStreamerPrivate::StreamProfileEnabled();
		const double ActorT0 = bActorProfile ? FPlatformTime::Seconds() : 0.0;
		AActor* Actor = World->SpawnActor<AActor>(
			AActor::StaticClass(), SpawnTransform, Params);
		const double ActorTSpawn = bActorProfile ? FPlatformTime::Seconds() : 0.0;
		if (Actor == nullptr)
		{
			continue;
		}
		if (bFireSheltered) { Actor->Tags.Add(UAcFireComponent::ShelteredActorTag); }
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		if (Mesh == nullptr)
		{
			Actor->Destroy();
			continue;
		}
		Actor->SetRootComponent(Mesh);
		Actor->SetActorTransform(SpawnTransform);
		Mesh->SetMobility(EComponentMobility::Static);
		Mesh->SetStaticMesh(MeshAsset);
		// Single-sided AC building shells must occlude from both sides or interior/buried
		// authored lights shine through them (see the EnvCell spawn note).
		Mesh->bCastShadowAsTwoSided = true;
		AcWorldStreamerPrivate::TagSourceModel(*Mesh, P.ModelId);
		if (bDatPlacement)
		{
			AcUtil::EnableCameraCollision(Mesh);
			Mesh->RegisterComponent();
			Pending->Actors.Add(Actor);
			continue;
		}
		AcSandstoneVariation::BindStatic(*Mesh, P.ModelId, LandblockWord, P.AcPos);
		AcPlankDock::Bind(*Mesh, P, *Placements);
		ApplyVolcanicPillarMaterial(Mesh, LandblockWord, P.ModelId);
		// Before registration, so a hidden static never builds a render proxy.
		UAcDefaultAnimatedSceneryComponent* Animated = PresentDefaultAnimation(*Mesh, P.ModelId);
		UMeshComponent& Presented = Animated != nullptr
			? static_cast<UMeshComponent&>(*Animated) : static_cast<UMeshComponent&>(*Mesh);
		ApplySurfaceWeatherMaterials(&Presented, LandblockWord);
		if (Animated == nullptr)
		{
			// Animated placements match animated scenery: no static snow binding on a moving rig.
			BindStaticSurfaceSnow(Mesh, LandblockWord, P.PlacementId);
		}
		AcUtil::EnableCameraCollision(Mesh);
		const double ActorTConfigured = bActorProfile ? FPlatformTime::Seconds() : 0.0;
		Mesh->RegisterComponent();
		if (Animated != nullptr)
		{
			Animated->RegisterComponent();
		}
		UAcAuthoredPropComponent::Attach(Presented, P.ModelId);
		UAcGharundimTerracePropComponent::Attach(Presented, P.ModelId);
		if (AcShoSmith::IsSmithCorner(P, *Placements) || AcShoTrader::IsTraderCorner(P, *Placements) ||
			AcShoArchmage::IsArchmageCorner(P, *Placements) || AcShoInn::IsInnCorner(P, *Placements) ||
			AcShoJeweler::IsJewelerCorner(P, *Placements))
		{
			UAcShoSmithPropComponent::Attach(Presented, P.ModelId);
		}
		if (!AcCragstoneStructures::IsExterior(P.ModelId)) { FinishCragstoneStructure(Presented, P.ModelId); }
		if (P.ModelId != AcGharundimBazaar::ExteriorId) { AcGharundimBazaar::Attach(Presented, P.ModelId); }
		if (CanDressSharedBuilding(P.ModelId)) { AcGeneralStore::AttachStairs(*Mesh, P.ModelId); }
		AcGharundimF38::AttachRoofBench(*Mesh, P, *Placements);
		if (CanDressSharedBuilding(P.ModelId)) // trade props and the well, on a custom world only as retail (#7845)
		{
			AcHoltburgTradeProps::Attach(*Mesh, P.ModelId);
			UAcHoltburgCommonPropComponent::AttachIfSupported(*Actor, P.ModelId);
		}
		AcTownSigns::Attach(Presented, P.ModelId);
		if (AcHoltburgInteriors::IsMageDoorBrace(P, *Placements)) { Mesh->ComponentTags.Add(AcHoltburgInteriors::MageDoorBraceTag); }
		// Generated detail for shared shells arrives on a later tick, and their dressing with it; the rest runs now.
		if (!RequestHoltburgDetail(*Mesh, P.ModelId, LandblockWord))
		{
			FinishHoltburgBuilding(*Mesh, P.ModelId, LandblockWord);
		}
		// An item's world Setup as a static (a weapon rack) draws its item, yielding to the owners above (#4291).
		UAcItemReplacementComponent::Attach(*Mesh, P.ModelId, 0, false, false);
		// A small static outdoors settles onto the ground or the static under it (#4426); one standing in a
		// building cell settles when its room is built (AttachContainedStaticFits).
		if (bOutdoor)
		{
			UAcRestingPropSettleComponent::AttachOutdoor(*Actor);
		}
		const double ActorTRegistered = bActorProfile ? FPlatformTime::Seconds() : 0.0;
		if (Effects)
		{
			// Landscape building/scenery setups are the outdoor light population, less the
			// statics that stand inside a building.
			if (bBasementLight)
			{
				Actor->Tags.Add(AcGeneralStore::BasementLightTag);
			}
			AcWorldStreamerPrivate::AttachPlacementEffects(*Effects, *Actor, P.ModelId, bOutdoor, ObjectCell,
				FAcParticleCells::OutdoorParentCell(LandblockWord, P.AcPos), Assets.Get());
		}
		if (bActorProfile)
		{
			const double ActorTEnd = FPlatformTime::Seconds();
			const double TotalMs = (ActorTEnd - ActorT0) * 1000.0;
			if (TotalMs >= 1.0)
			{
				UE_LOG(LogAcWorldStream, Log,
					TEXT("[stream-prof] scene actor lb=0x%04X model=0x%08X total %.1fms = spawn %.1f + configure %.1f + register %.1f + effects %.1f"),
					LandblockWord, P.ModelId, TotalMs,
					(ActorTSpawn - ActorT0) * 1000.0,
					(ActorTConfigured - ActorTSpawn) * 1000.0,
					(ActorTRegistered - ActorTConfigured) * 1000.0,
					(ActorTEnd - ActorTRegistered) * 1000.0);
			}
		}
		Pending->Actors.Add(Actor);
	}
	FPendingSceneBuild Completed;
	PendingSceneBuilds.RemoveAndCopyValue(LandblockWord, Completed);
	TArray<TWeakObjectPtr<AActor>>& Spawned =
		SceneActors.Add(LandblockWord, MoveTemp(Completed.Actors));
	// Statics among them that stand in a finished room clear its relief or settle onto its surfaces.
	TArray<uint32> FinishedRooms;
	EnvCellContainedStatics.GetKeys(FinishedRooms);
	for (const uint32 Cell : FinishedRooms)
	{
		if ((Cell >> 16) == LandblockWord) { AttachContainedStaticFits(Cell); }
	}
	MarkResidencyChanged();
	UE_LOG(LogAcWorldStream, Verbose, TEXT("spawn %d scene objects for landblock 0x%04X"),
		Spawned.Num(), LandblockWord);
	SceneSetupMeshGenerations.Add(LandblockWord, SetupGeneration);
	return true;
}

void UAcWorldStreamer::CancelPendingScenery(uint32 LandblockWord)
{
	FPendingSceneryBuild Pending;
	if (!PendingSceneryBuilds.RemoveAndCopyValue(LandblockWord, Pending)) { return; }
	RemoveStaticSnowBindings(LandblockWord, EAcStaticSnowSpatialKindV1::HismGroup);
	if (AActor* Actor = Pending.Actor.Get())
	{
		if (!AcWorldTeardown::IsWorldTearingDown(Actor->GetWorld()))
		{
			// A partial scenery actor can already own large HISM batches. Unlike the
			// small pending scene-object actors, defer its expensive component teardown.
			Actor->SetActorHiddenInGame(true);
			Actor->SetActorEnableCollision(false);
			Actor->SetActorTickEnabled(false);
			RetiredActors.Enqueue(Actor);
		}
	}
}

bool UAcWorldStreamer::AdvanceScenery(uint32 LandblockWord, double DeadlineSeconds)
{
	if (!EnsureTownDecorationAssets(LandblockWord, 0)) { return false; }
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr)
	{
		return false; // no world -- retry
	}
	const TArray<FAcScenePlacement>* Placements =
		ResolvePlacementBlock(LandblockWord, SceneryBin, LandblockScenery);
	if (Placements == nullptr || Placements->Num() == 0)
	{
		CancelPendingScenery(LandblockWord);
		SceneryActors.FindOrAdd(LandblockWord); // key empty/unreadable so it counts as realized (see scene path)
		MarkResidencyChanged();
		ScenerySetupMeshGenerations.Add(
			LandblockWord, Assets->GetSetupMeshGeneration());
		return true;
	}
	const uint64 SetupGeneration = Assets->GetSetupMeshGeneration();
	if (const FPendingSceneryBuild* Existing = PendingSceneryBuilds.Find(LandblockWord);
		Existing && (Existing->SetupMeshGeneration != SetupGeneration || !Existing->Actor.IsValid()))
	{
		CancelPendingScenery(LandblockWord);
	}
	// All meshes must be resident before building. Only the completed actor enters SceneryActors,
	// so a partial model batch cannot satisfy portal readiness or suppress a later retry.
	if (!PendingSceneryBuilds.Contains(LandblockWord) && !SceneryAssetsReady(*Placements))
	{
		return false;
	}

	// One actor per landblock holding per-model HISM components. Scenery is high-count (thousands per
	// region), so it's instanced rather than one actor each. Lifecycle matches TerrainActors: this
	// whole actor (and its HISMs) is destroyed when the block leaves range.
	FPendingSceneryBuild* Pending = PendingSceneryBuilds.Find(LandblockWord);
	if (!Pending)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		AActor* NewActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (!NewActor) { return false; }
		NewActor->SetActorHiddenInGame(true);
		USceneComponent* NewRoot = NewObject<USceneComponent>(NewActor);
		NewActor->SetRootComponent(NewRoot);
		NewRoot->SetMobility(EComponentMobility::Static);
		NewRoot->RegisterComponent();
		Pending = &PendingSceneryBuilds.Add(LandblockWord);
		Pending->Actor = NewActor;
		Pending->SetupMeshGeneration = SetupGeneration;
		Pending->StaticSnowBindings.Reserve(Placements->Num());

		TMap<uint32, TArray<FAcScenePlacement>> PlacementsByModel;
		for (const FAcScenePlacement& Placement : *Placements)
		{
			PlacementsByModel.FindOrAdd(Placement.ModelId).Add(Placement);
		}
		TArray<uint32> ModelIds;
		PlacementsByModel.GetKeys(ModelIds);
		ModelIds.Sort();
		Pending->Batches.Reserve(ModelIds.Num());
		for (const uint32 ModelId : ModelIds)
		{
			FPendingSceneryBatch& Batch = Pending->Batches.AddDefaulted_GetRef();
			Batch.ModelId = ModelId;
			Batch.bDefaultAnimated = CharacterPresentation != nullptr &&
				CharacterPresentation->HasRuntimeDefaultAnimation(ModelId);
			Batch.Placements = MoveTemp(PlacementsByModel.FindChecked(ModelId));
			for (const FAcScenePlacement& Placement : Batch.Placements)
			{
				Batch.StablePlacementCount += Placement.PlacementId != 0 ? 1u : 0u;
			}
		}
	}
	AActor* Actor = Pending->Actor.Get();
	USceneComponent* Root = Actor->GetRootComponent();

	int32 Advanced = 0;
	while (Pending->NextModelIndex < Pending->Batches.Num())
	{
		if (AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			DeadlineSeconds, FPlatformTime::Seconds(), Advanced)) { return false; }
		FPendingSceneryBatch& Batch = Pending->Batches[Pending->NextModelIndex];
		if (Batch.bDefaultAnimated)
		{
			bool bPending = false;
			FVector3f StaticAngularVelocity = FVector3f::ZeroVector;
			const bool bResolved = CharacterPresentation != nullptr &&
				UAcDefaultAnimatedSceneryComponent::ResolveDefaultAnimation(
					*CharacterPresentation, Batch.ModelId, StaticAngularVelocity, bPending);
			if (bPending) { return false; }
			if (bResolved)
			{
				const int32 BatchCount = FMath::Min(MaxSceneryInstancesPerStep,
					Batch.Placements.Num() - Batch.NextPlacementIndex);
				for (int32 Offset = 0; Offset < BatchCount; ++Offset)
				{
					const FAcScenePlacement& Placement =
						Batch.Placements[Batch.NextPlacementIndex + Offset];
					UAcDefaultAnimatedSceneryComponent* Component =
						UAcDefaultAnimatedSceneryComponent::CreateBound(
							*CharacterPresentation, *Actor, Batch.ModelId, StaticAngularVelocity);
					if (Component == nullptr) { continue; }
					Component->SetupAttachment(Root);
					Component->SetWorldTransform(AcUtil::PlacementWorldTransform(
						LandblockWord, Placement, World->OriginLocation));
					ApplySurfaceWeatherMaterials(Component, LandblockWord);
					Component->OptOutOfSkinCache(); // before its render state exists
					Component->RegisterComponent();
					Component->LimitAmbientDrawDistance();
					AnimatedScenery.Add(Component);
					UAcAuthoredPropComponent::Attach(*Component, Batch.ModelId);
				}
				Batch.NextPlacementIndex += BatchCount;
				++Advanced;
				if (Batch.NextPlacementIndex == Batch.Placements.Num())
				{
					++Pending->NextModelIndex;
				}
				continue;
			}

			// A terminal runtime-route rejection must not strand the landblock. Fall back to the existing
			// static scenery representation. The route can flip after the readiness pass (for example after
			// a renderer-capability change), so warm the fallback mesh before leaving the animated branch.
			bool bStaticMeshPending = false;
			Assets->ResolveStreamedMesh(Batch.ModelId, &bStaticMeshPending);
			if (bStaticMeshPending) { return false; }
			Batch.bDefaultAnimated = false;
		}
		UInstancedStaticMeshComponent* Hism = Batch.Component.Get();
		if (Hism == nullptr)
		{
			UStaticMesh* MeshAsset = Assets->ResolveStreamedMesh(Batch.ModelId); // cached (incl. null)
			if (MeshAsset == nullptr)
			{
				++Pending->NextModelIndex;
				++Advanced;
				continue;
			}
			Hism = AcWorldStreamerPrivate::CreateSceneryInstancedComponent(
				*Actor, *Root, *MeshAsset, Batch.ModelId, Batch.Placements.Num());
			ApplyVolcanicPillarMaterial(Hism, LandblockWord, Batch.ModelId);
			AcVolcanicGeyser::Configure(*Hism, LandblockWord, Batch.ModelId,
				Assets->GetRequestedWorldArtTerrainRendition());
			const bool bVolcanicDeadTree = Assets && ShouldUseVolcanicDeadTreeMaterial(
				LandblockWord, Batch.ModelId, Assets->GetRequestedWorldArtTerrainRendition());
			ApplySurfaceWeatherMaterials(Hism, LandblockWord, 0.95f,
				/*SnowBindingClass=*/1, 0, 0, 0,
				/*InstanceKey=*/bVolcanicDeadTree ? Batch.ModelId : 0);
			ApplyVolcanicDeadTreeMaterial(Hism, LandblockWord, Batch.ModelId);
			// Scenery is presentation-only for character physics, but trees and other large
			// placements must occlude the third-person camera just as they do in acclient.
			// The camera trace rejects translucent faces, so transparent scenery sections do
			// not create the dungeon-style phantom collision this channel previously exposed.
			AcUtil::EnableCameraCollision(Hism);
			// Single-sided AC scenery must occlude local lights from both sides (see EnvCell note).
			Hism->bCastShadowAsTwoSided = true;
			Hism->RegisterComponent();
			Batch.Component = Hism;
			Batch.StreamGeneration = AllocateStaticSnowStreamGeneration();
		}

		const int32 BatchCount = FMath::Min(MaxSceneryInstancesPerStep,
			Batch.Placements.Num() - Batch.NextPlacementIndex);
		const int32 FirstInstanceIndex = Hism->GetInstanceCount();
		TArray<FTransform> Transforms;
		TArray<float> CustomData;
		Transforms.Reserve(BatchCount);
		CustomData.Reserve(BatchCount * Hism->NumCustomDataFloats);
		for (int32 Offset = 0; Offset < BatchCount; ++Offset)
		{
			const FAcScenePlacement& Placement =
				Batch.Placements[Batch.NextPlacementIndex + Offset];
			// Recompute against the current origin for every chunk. Registered components receive
			// ApplyWorldOffset; uncommitted transforms must not retain an earlier origin.
			// Retain source anchors for particle programs and placement history.
			Transforms.Add(AcUtil::PlacementWorldTransform(
				LandblockWord, Placement, World->OriginLocation));
			CustomData.Add(0.0f);
			CustomData.Add(Placement.PlacementId != 0 ? 1.0f : 0.0f);
			if (Hism->NumCustomDataFloats > AcSandstoneVariation::InstanceDataIndex)
			{
				CustomData.Add(static_cast<float>(AcSandstoneVariation::PlacementSeed(Batch.ModelId,
					AcSandstoneVariation::NativeAbsoluteCentimetres(LandblockWord, Placement.AcPos))));
			}
		}
		TArray<FTransform> VisualTransforms = Transforms;
		AcVolcanicGeyser::FitInstances(*Hism, VisualTransforms);
		Hism->AddInstances(VisualTransforms, /*bShouldReturnIndices=*/false,
			/*bWorldSpace=*/true, /*bUpdateNavigation=*/false);
		const int32 LastInstanceIndex = Hism->GetInstanceCount() - 1;
		if (LastInstanceIndex - FirstInstanceIndex + 1 != BatchCount ||
			!static_cast<UInstancedStaticMeshComponent*>(Hism)->SetCustomData(
				FirstInstanceIndex, LastInstanceIndex, CustomData, false))
		{
			CancelPendingScenery(LandblockWord);
			return false;
		}
		const uint64 StableGroupKey =
			(1ull << 63) | (static_cast<uint64>(LandblockWord) << 32) | Batch.ModelId;
		for (int32 Offset = 0; Offset < BatchCount; ++Offset)
		{
			const FAcScenePlacement& Placement =
				Batch.Placements[Batch.NextPlacementIndex + Offset];
			const uint32 PlacementId = Placement.PlacementId;
			if (Effects)
			{
				// Instancing the mound does not execute its setup script. Each placement
				// needs its own transformed queue and emitter IDs, owned by this block.
				Effects->AttachStaticParticleProgram(Actor, Batch.ModelId,
					FAcParticleCells::OutdoorParentCell(LandblockWord, Placement.AcPos),
					false, &Transforms[Offset]);
			}
			if (PlacementId != 0)
			{
				FAcStaticSnowBinding Binding;
				Binding.Component = Hism;
				Binding.InstanceIndex = FirstInstanceIndex + Offset;
				Binding.History = 0.0f;
				Binding.Mode = 1;
				Binding.StableGroupKey = StableGroupKey;
				Binding.StreamGeneration = Batch.StreamGeneration;
				Binding.GroupPlacementCount = Batch.StablePlacementCount;
				Binding.SpatialKind = EAcStaticSnowSpatialKindV1::HismGroup;
				PopulateStaticSnowPlacement(Binding, LandblockWord, Transforms[Offset]);
				Pending->StaticSnowBindings.Add(
					StaticSnowKey(LandblockWord, PlacementId), MoveTemp(Binding));
			}
		}
		Batch.NextPlacementIndex += BatchCount;
		++Advanced;
		if (Batch.NextPlacementIndex == Batch.Placements.Num())
		{
			if (AcWorldSet::IsRetailWorld() && AcHoltburgTrees::ReplaceCrown(*Hism, LandblockWord,
				Assets->GetRequestedWorldArtTerrainRendition()))
			{
				ApplySurfaceWeatherMaterials(Hism, LandblockWord, 0.95f, /*SnowBindingClass=*/1);
			}
			// After the crown swap, so the match reads the final mesh and its instance scales.
			AcInstancedLod::MatchComponentSwaps(*Hism);
			AcInstancedLod::BuildTree(*Hism);
			Hism->MarkRenderStateDirty();
			UAcAuthoredPropComponent::Attach(*Hism, Batch.ModelId);
			++Pending->NextModelIndex;
		}
	}
	FPendingSceneryBuild Completed;
	PendingSceneryBuilds.RemoveAndCopyValue(LandblockWord, Completed);
	CommitStaticSnowBindings(Completed.StaticSnowBindings);
	Actor->SetActorHiddenInGame(false);
	UE_LOG(LogAcWorldStream, Verbose, TEXT("scenery build complete from %d placement records (%d model IDs) for landblock 0x%04X"),
		Placements->Num(), Completed.Batches.Num(), LandblockWord);
	SceneryActors.Add(LandblockWord, Actor); // key on success (all models resident)
	MarkResidencyChanged();
	ScenerySetupMeshGenerations.Add(LandblockWord, SetupGeneration);
	PendingSceneryBuilds.Remove(LandblockWord);
	return true;
}
