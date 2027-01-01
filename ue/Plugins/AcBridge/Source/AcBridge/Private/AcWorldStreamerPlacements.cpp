#include "AcHoltburgTrees.h"
#include "AcAncientSanctuary.h"
#include "AcInstancedLod.h"
#include "AcDungeonDressing.h"
#include "AcEnvCellBlock.h"
// Placement streaming: packed-bin parsing/caching plus scene-object and scenery realization for active landblocks.
#include "AcHoltburgInteriors.h"
#include "AcHoltburgFixtureComponent.h"

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcVissidalTrial.h"
#include "AcSeasonAssets.h"
#include "AcSeasonCollisionGuard.h"
#include "AcSeasonDomain.h"
#include "AcWinterFestiveDomain.h"
#include "AcWinterRoofSnow.h"
#include "AcWinterSpindrift.h"
#include "AcVegetationWind.h"
#include "AcVegetationWindDomain.h"
#include "AcDatMesh.h"
#include "AcCore/AcDatOverlay.h"
#include "AcWorldSet.h"
#include "AcPalisadeComponent.h"
#include "AcPlankDock.h"
#include "AcRiverBridge.h"
#include "AcFireComponent.h"
#include "AcGharundimBazaar.h"
#include "AcCragstoneStructures.h"
#include "AcGeneralStore.h"
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropCatalog.h"
#include "AcAuthoredPropPolicy.h"
#include "AcItemReplacementComponent.h"
#include "AcRestingPropSettleComponent.h"
#include "AcHoltburgTradeProps.h"
#include "AcGharundimF38.h"
#include "AcHoltburgCommonPropComponent.h"
#include "AcTownNetworkScrolls.h"
#include "AcWorldStreamerHelpers.h"
#include "AcHangingFacing.h"
#include "AcVolcanicPillarMesh.h"
#include "AcVolcanicDeadwood.h"
#include "AcVolcanicGeyser.h"
#include "AcSandstoneVariation.h"
#include "AcDarkDestinyScenery.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcTextureScroll.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRynthidPlains.h"
#include "AcEffectsDomain.h"
#include "AcParticlePrograms.h"
#include "AcStaticParticles.h"
#include "Util/AcAutumnGround.h"
#include "Util/AcWinterCap.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcSeasonVegetation.h" // float 2: the sandstone seed, or the winter cover on its disjoint models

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
#include "AcPrimitiveDataSlots.h"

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
// Seek-read one block's payload out of a .bin. The file stays open only while a tick holds it (FAcPlacementHold).
static bool ReadFileSpan(const FAcPlacementBin& Bin, const FAcPlacementBin::FSpan& Span, TArray<uint8>& Out)
{
	TSharedPtr<IFileHandle> File = Bin.File;
	if (!File)
	{
		File = MakeShareable(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Bin.Path, /*bAllowWrite*/ true));
	}
	Out.SetNumUninitialized(static_cast<int32>(Span.Bytes));
	const bool bRead = File && File->Seek(Span.Offset) && File->Read(Out.GetData(), Span.Bytes);
	Bin.File = bRead && Bin.bHoldFile ? File : nullptr;
	return bRead;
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
	Out.File.Reset();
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
		!ReadFileSpan(Bin, *Span, Bytes))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: failed to read block 0x%04X"), *Bin.Path, LandblockWord);
		return nullptr;
	}
	TArray<FAcScenePlacement>& List = Cache.Add(LandblockWord);
	AcEnvCellBlock::ParsePlacementRecords(Bytes.GetData(), Span->Count, Bin.bHasPlacementIds, List);
	return &List;
}

void UAcWorldStreamer::FindSceneObjectsInCell(uint32 FullCellId, TArray<FAcScenePlacement>& OutStatics)
{
	OutStatics.Reset();
	const uint32 Word = FullCellId >> 16;
	const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find(Word);
	if ((Block && Block->StandingPlacements.IsEmpty()) || State().SceneObjectCells.Num() == 0) { return; }
	TArray<FAcScenePlacement> Read;
	const TArray<FAcScenePlacement>* Statics = Block ? &Block->Placements : State().LandblockScenePlacements.Find(Word);
	if (!Statics)
	{
		// The scene-object window owns the cache's lifetime; a one-off read stays local.
		const FAcPlacementBin::FSpan* Span = State().SceneObjectsBin.Table.Find(Word);
		TArray<uint8> Bytes;
		if (!Span || State().SceneObjectsBin.PlacementRecordBytes == 0 ||
			Span->Bytes != Span->Count * State().SceneObjectsBin.PlacementRecordBytes ||
			!ReadFileSpan(State().SceneObjectsBin, *Span, Bytes))
		{
			return;
		}
		AcEnvCellBlock::ParsePlacementRecords(Bytes.GetData(), Span->Count, State().SceneObjectsBin.bHasPlacementIds, Read);
		Statics = &Read;
	}
	for (const FAcScenePlacement& Static : *Statics)
	{
		if (!IsPlacedFromDats(Word, Static) && State().SceneObjectCells.FindCell(Word, Static.PlacementId) == FullCellId) { OutStatics.Add(Static); }
	}
}

bool UAcWorldStreamer::ReadEnvCellBlock(uint32 LandblockWord, TArray<TPair<uint16, FAcEnvCell>>& OutCells,
	uint32& OutDeclared) const
{
	OutCells.Reset();
	OutDeclared = 0;
	const FAcPlacementBin::FSpan* Span = State().EnvCellsBin.Table.Find(LandblockWord);
	if (Span == nullptr)
	{
		return true; // no interiors here
	}
	OutDeclared = Span->Count;
	TArray<uint8> Bytes;
	if (!ReadFileSpan(State().EnvCellsBin, *Span, Bytes))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: failed to read block 0x%04X"), *State().EnvCellsBin.Path, LandblockWord);
		return false;
	}
	AcEnvCellBlock::Decode(Bytes, Span->Count, State().EnvCellsBin.PlacementRecordBytes, State().EnvCellsBin.bHasPlacementIds, OutCells);
	return true;
}

void UAcWorldStreamer::EnsureEnvCellBlockLoaded(uint32 LandblockWord)
{
	if (State().LoadedEnvCellBlocks.Contains(LandblockWord) || (!State().EnvCellsBin.IsBacked() && !State().WorldDatOverlayGeneration))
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
		if (Cell.Value.bSeenOutside) { State().BuildingCellsByBlock.FindOrAdd(LandblockWord).Add(Cell.Key); }
		State().EnvCellsByCell.Add((LandblockWord << 16) | Cell.Key, MoveTemp(Cell.Value));
	}
	if (Declared != 0)
	{
		State().EnvCellPortals->FillBlock(LandblockWord, State().EnvCellsByCell);
	}
	if (State().WorldDatOverlayGeneration)
	{
		for (const uint32 Id : State().PreparedOverlay.FindCellRecords(LandblockWord))
		{
			ApplyWorldDatEnvCell(Id);
		}
	}
	State().LoadedEnvCellBlocks.Add(LandblockWord); // only after a successful read+parse (failed reads retry)
	if (DungeonDressing)
	{
		// Its generated dressing asks for the whole block again once the first room is dressed: a worker reads it until then.
		DungeonDressing->PrepareBlock(LandblockWord);
	}
	if (static_cast<uint32>(Cells.Num()) != Declared)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: block 0x%04X truncated (%d/%u cells)"),
			*State().EnvCellsBin.Path, LandblockWord, Cells.Num(), Declared);
	}
	UE_LOG(LogAcWorldStream, Verbose, TEXT("envcells: parsed %d cells for landblock 0x%04X"), Cells.Num(), LandblockWord);
}

bool UAcWorldStreamer::VisitAllEnvCellBlocks(
	TFunctionRef<void(uint32 LandblockWord, const TMap<uint32, FAcEnvCell>& Cells)> Visit) const
{
	if (!State().EnvCellsBin.IsBacked())
	{
		return false;
	}
	for (const TPair<uint32, FAcPlacementBin::FSpan>& Block : State().EnvCellsBin.Table)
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
	else if (!State().SceneObjectCells.Parse(CellsBlob, CellsError))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: %s"), *CellsPath, *CellsError);
	}
	else
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("scene objects inside building cells: %d"), State().SceneObjectCells.Num());
	}
	// Prefer the packed whole-world blob (AcAssets root, like the terrain blobs); the JSON manifest
	// is the small-region fallback.
	if (LoadPlacementBinTable(AcUtil::AcLooseArtifactPath(TEXT("landblock_objects.bin")),
		"ACPL", 2, State().SceneObjectsBin, /*bEntryHasBuildingsFlag=*/false, /*LegacyVersion=*/1))
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("scene objects bin-backed: %d landblocks (payloads stream on entry)"),
			State().SceneObjectsBin.Table.Num());
		return;
	}
	const FString Path = AcUtil::AcManifestPath(TEXT("landblock_objects.json"));
	const int32 N = ParseLandblockManifest(Path, TEXT("landblock object"), State().LandblockScenePlacements);
	UE_LOG(LogAcWorldStream, Log, TEXT("loaded %d static scene placements across %d landblocks"),
		N, State().LandblockScenePlacements.Num());
}

void UAcWorldStreamer::LoadLandblockSceneryMap()
{
	if (LoadPlacementBinTable(AcUtil::AcLooseArtifactPath(TEXT("landblock_scenery.bin")),
		"ACPL", 2, State().SceneryBin, /*bEntryHasBuildingsFlag=*/false, /*LegacyVersion=*/1))
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("scenery bin-backed: %d landblocks (payloads stream on entry)"),
			State().SceneryBin.Table.Num());
		return;
	}
	const FString Path = AcUtil::AcManifestPath(TEXT("landblock_scenery.json"));
	const int32 N = ParseLandblockManifest(Path, TEXT("landblock scenery"), State().LandblockScenery);
	UE_LOG(LogAcWorldStream, Log, TEXT("loaded %d scenery placements across %d landblocks"),
		N, State().LandblockScenery.Num());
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
	PrepareGarden(Placements, nullptr, bAnyPending);
	for (const FAcScenePlacement& P : Placements)
	{
		bool bPending = false;
		if (IsBuildingPlacement(P))
		{
			// Before the first request: omit non-image/clipmap sections from render, collision
			// and distance-field/Lumen inputs; build the visible shell's representations for both sides.
			MarkBuildingShell(LandblockWord, P);
		}
		ResolvePlacedMesh(P.ModelId, PlacementVariant(LandblockWord, P), &bPending);
		bAnyPending |= bPending;
	}
	return !bAnyPending;
}

bool UAcWorldStreamer::SceneryAssetsReady(
	const TArray<FAcScenePlacement>& Placements, TSet<uint32>& OutAnimatedModels)
{
	OutAnimatedModels.Reset();
	bool bAnyPending = false;
	TSet<uint32> CheckedModels;
	for (const FAcScenePlacement& Placement : Placements)
	{
		if (CheckedModels.Contains(Placement.ModelId)) { continue; }
		CheckedModels.Add(Placement.ModelId);
		bool bPending = false;
		if (CharacterPresentation != nullptr && !IsChangedModel(Placement.ModelId) &&
			CharacterPresentation->HasRuntimeDefaultAnimation(Placement.ModelId))
		{
			// Avoid cooking a second, static copy of every ambient rig. Where a replacement
			// exists, wait for the active rendition before choosing the batch's motion owner.
			if (Assets->PlansRemasteredSetupMesh(Placement.ModelId))
			{
				UStaticMesh* ResolvedMesh = Assets->ResolveStreamedMesh(Placement.ModelId, &bPending);
				if (bPending)
				{
					bAnyPending = true;
					continue;
				}
				if (!UAcDefaultAnimatedSceneryComponent::AllowsDefaultAnimation(ResolvedMesh))
				{
					continue;
				}
			}
			USkeletalMesh* Mesh = nullptr;
			if (CharacterPresentation->ResolveRuntimeDefaultAnimation(
					Placement.ModelId, Mesh, &bPending) != nullptr)
			{
				OutAnimatedModels.Add(Placement.ModelId);
				continue;
			}
			if (bPending)
			{
				bAnyPending = true;
				continue;
			}
		}
		ResolveSceneryMesh(Placement.ModelId, {}, &bPending);
		bAnyPending |= bPending;
		if (Assets && !IsChangedModel(Placement.ModelId))
		{
			const uint32 VariantCount = Assets->GetStreamedSetupMeshVariantCount(Placement.ModelId);
			for (uint32 Variant = 1u; Variant < VariantCount; ++Variant)
			{
				bool bVariantPending = false;
				ResolveSceneryMesh(Placement.ModelId, TOptional<uint32>(Variant), &bVariantPending);
				bAnyPending |= bVariantPending;
			}
		}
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
	UAcDefaultAnimatedSceneryComponent* Animated = UAcDefaultAnimatedSceneryComponent::CreateForPlacement(
		CharacterPresentation, Static, ModelId);
	if (Animated)
	{
		State().AnimatedScenery.Add(Animated);
	}
	return Animated;
}

void UAcWorldStreamer::CancelPendingSceneObjects(uint32 LandblockWord)
{
	FAcPendingSceneBuild Pending;
	if (!State().PendingSceneBuilds.RemoveAndCopyValue(LandblockWord, Pending))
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
	if (Placements == nullptr || Placements->Num() == 0)
	{
		CancelPendingSceneObjects(LandblockWord);
		State().UncoveredFootprints.Remove(LandblockWord);
		// Empty block, or a bin span that failed to read: key it ANYWAY (spawn-attempted) so the
		// load-handshake readiness gate (IsLandblockRealized) treats it as complete rather than hanging
		// on a "has content but no key" block until the 30s fail-safe. A transient read failure
		// re-attempts on the next stream-in (stream-out drops the key). Returning realized here is safe:
		// there is nothing to load or spawn.
		State().SceneActors.FindOrAdd(LandblockWord);
		MarkResidencyChanged();
		State().SceneSetupMeshGenerations.Add(
			LandblockWord, Assets->GetSetupMeshGeneration());
		return true;
	}
	const uint64 SetupGeneration = Assets->GetSetupMeshGeneration();
	if (FAcPendingSceneBuild* Existing = State().PendingSceneBuilds.Find(LandblockWord);
		Existing && Existing->SetupMeshGeneration != SetupGeneration)
	{
		CancelPendingSceneObjects(LandblockWord);
	}
	FAcPendingSceneBuild* Pending = State().PendingSceneBuilds.Find(LandblockWord);
	if (Pending == nullptr)
	{
		FAcPendingSceneBuild& Added = State().PendingSceneBuilds.Add(LandblockWord);
		Added.SetupMeshGeneration = SetupGeneration;
		Added.Actors.Reserve(Placements->Num());
		Pending = &Added;
	}

	int32 Advanced = 0;
	if (!Pending->bMeshesReady)
	{
		if (FPlatformTime::Seconds() < Pending->NextMeshPassSeconds)
		{
			return false;
		}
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
			ResolvePlacedMesh(Placement.ModelId, PlacementVariant(LandblockWord, Placement), &bMeshPending);
			bMeshPending |= IsDefaultAnimationPending(Placement.ModelId);
			bMeshPending |= (!IsPlacedFromDats(LandblockWord, Placement) || AcAncientSanctuary::UsesHeadTrial(Placement.ModelId)) &&
				!EnsureTownDecorationAssets(LandblockWord, Placement.ModelId);
			Pending->bMeshPassSawPending |= bMeshPending;
			++Advanced;
		}
		PrepareGarden(*Placements, &Pending->GardenForms, Pending->bMeshPassSawPending);
		if (Pending->bMeshPassSawPending)
		{
			Pending->NextMeshCheckIndex = 0;
			Pending->bMeshPassSawPending = false;
			Pending->NextMeshPassSeconds = AcWorldStreamerPrivate::GetNextMeshPassSeconds();
			return false;
		}
		Pending->bMeshesReady = true;
	}

	const float LandblockX = static_cast<float>((LandblockWord >> 8) & 0xFF);
	const float LandblockY = static_cast<float>(LandblockWord & 0xFF);
	const bool bRynthidTrial = AcRynthidPlains::IsTrialBlock(LandblockWord) && Assets->GetRequestedWorldArtTerrainRendition() == 2;

	while (Pending->NextPlacementIndex < Placements->Num())
	{
		if (AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			DeadlineSeconds, FPlatformTime::Seconds(), Advanced))
		{
			return false;
		}
		const int32 PlacementIndex = Pending->NextPlacementIndex++;
		const FAcScenePlacement& P = (*Placements)[PlacementIndex];
		const bool bFromDats = IsPlacedFromDats(LandblockWord, P);
		const bool bDatPlacement = bFromDats || IsChangedModel(P.ModelId);
		++Advanced;
		// No cube fallback: a building/prop whose mesh hasn't been imported is left out rather
		// than dropping a placeholder cube into the town (matches terrain's no-placeholder policy).
		const bool bBuilding = IsBuildingPlacement(P);
		if (bBuilding)
		{
			MarkBuildingShell(LandblockWord, P);
		}
		bool bMeshPending = false;
		const FAcGardenForms* Forms = Pending->GardenForms.IsValidIndex(PlacementIndex) && !IsChangedModel(P.ModelId)
			? &Pending->GardenForms[PlacementIndex] : nullptr;
		const TOptional<uint32> Variant = PlacementVariant(LandblockWord, P, Forms);
		UStaticMesh* MeshAsset = ResolvePlacedMesh(P.ModelId, Variant, bDatPlacement || Forms ? &bMeshPending : nullptr);
		MeshAsset = AcAncientSanctuary::ResolveHead(P.ModelId, MeshAsset);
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
		// A static standing inside a building cell is an interior fixture (it keeps its light by
		// day); its particles still follow retail's outdoor parent cell below.
		const uint32 ObjectCell = bFromDats ? 0 : State().SceneObjectCells.FindCell(LandblockWord, P.PlacementId);
		const bool bOutdoor = ObjectCell == 0;
		if (bOutdoor && MeshAsset && AcWorldStreamerPrivate::IsBuriedOutdoorStain(*this, P.ModelId, *MeshAsset, AcWorld, P.Scale))
		{
			continue;
		}
		// In a surface building's cell the wind does not reach its fire; a dungeon's has its own breeze.
		bool bCellSeenOutside = false;
		const bool bFireSheltered = !bOutdoor && TryGetCellSeenOutside(ObjectCell, bCellSeenOutside) && bCellSeenOutside;
		const FQuat Presentation = !bOutdoor && MeshAsset
			? AcHangingFacing::PresentationRotation(P, FindEnvCellData(ObjectCell), *MeshAsset) : P.AcRot;
		const FQuat Rotation(Presentation.X, -Presentation.Y, Presentation.Z, -Presentation.W);
		const FTransform SpawnTransform(Rotation, Location, FVector(P.Scale));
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
		if (bOutdoor && !AcWorldSet::CoversObjects(LandblockWord) &&
			(bFromDats || !AcWorldSet::WasBakedWithObjectsOf(State().PreparedOverlay, LandblockWord)))
		{
			// A set over the same DATs was baked around their objects too, and left the grass under their crowns.
			if (!Pending->InstalledObjects)
			{
				Pending->InstalledObjects = ReadInstalledObjects(LandblockWord);
			}
			if (!Pending->InstalledObjects->ContainsByPredicate(
				[&P](const FAcScenePlacement& Installed) { return FAcDatOutdoorBlock::IsSameObject(Installed, P); }))
			{
				AddUncoveredFootprint(*Pending, P, *MeshAsset);
			}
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
#if WITH_EDITOR
		AcVissidalTrial::BindPigment(*Mesh, P.ModelId);
#endif
		AcSeasonVegetation::FitLargeTwinTrunk(*Mesh, P.ModelId);
		if (bOutdoor && !bDatPlacement && P.ModelId == 0x02001964) { AcSeasonVegetation::FitGardenLotus(*Mesh, LandblockWord, P.PlacementId, P.AcPos); }
		// Single-sided AC building shells must occlude from both sides or interior/buried
		// authored lights shine through them (see the EnvCell spawn note).
		Mesh->bCastShadowAsTwoSided = true;
		if (!bOutdoor) { Mesh->SetReceivesDecals(false); }
		AcWorldStreamerPrivate::ConfigureStaticModel(*Mesh, P.ModelId);
		if (Forms && P.ModelId == 0x02001966)
		{
			Mesh->ComponentTags.Add(TEXT("RecessedGardenBed"));
		}
		if (bOutdoor && !bBuilding && !AcSeasonCollisionGuard::ModelCollides(Subsystem, P.ModelId))
		{
			Mesh->ComponentTags.AddUnique(AcUtil::PassablePlacementTag);
		}
		if (bDatPlacement)
		{
			AttachHedgeSections(*Mesh, P, Forms, LandblockWord, bDatPlacement);
			AcUtil::EnableCameraCollision(Mesh);
			Mesh->RegisterComponent();
			Pending->Actors.Add(Actor);
			continue;
		}
		const uint32 PresentationModelId = AcDarkDestinyScenery::PresentationSetup(P.ModelId);
		AcSandstoneVariation::BindStatic(*Mesh, PresentationModelId, LandblockWord, P.AcPos);
		const FAcScenePlacement* DockRamp = AcPlankDock::Bind(*Mesh, P, *Placements);
		ApplyVolcanicPillarMaterial(Mesh, LandblockWord, PresentationModelId);
		// Before registration, so a hidden static never builds a render proxy.
		UAcDefaultAnimatedSceneryComponent* Animated = PresentDefaultAnimation(*Mesh, P.ModelId);
		UStaticMeshComponent* FloatingStone = Animated ? Animated->AttachFloatingStone(*MeshAsset, P.ModelId) : nullptr;
		UMeshComponent& Source = Animated
			? static_cast<UMeshComponent&>(*Animated) : static_cast<UMeshComponent&>(*Mesh);
		UMeshComponent& Presented = FloatingStone ? *FloatingStone : Source;
		if (!bOutdoor) { Presented.SetReceivesDecals(false); }
		AcWorldStreamerPrivate::SelectStaticAmbient(*MeshAsset, P.ModelId, *Mesh, Presented, AcWorldStreamerPrivate::StaticPlaceOf(bOutdoor, !bOutdoor && TryGetCellSeenOutside(ObjectCell, bCellSeenOutside) && !bCellSeenOutside));
		const bool bAirborneOrbiter = Animated != nullptr && Animated->IsAirborneOrbiter();
		// Airborne ambient orbiters never wear settled snow in any season (#8466).
		ApplySurfaceWeatherMaterials(&Presented, LandblockWord,
			DefaultObjectWeatherResponseStrength, bAirborneOrbiter ? /*SnowBindingClass=*/2 : 0);
		if (bOutdoor && bAirborneOrbiter && !IsWinterClimateProtected(LandblockWord))
		{
			Animated->ConfigureWinterHideForPlacement(Subsystem, LandblockWord, P.ModelId, P.PlacementId, P.AcPos);
		}
		const TOptional<FAcShoreSnowSite> ShoreSite = bOutdoor && !bAirborneOrbiter
			? FindShoreSnowSite(*Mesh, P.ModelId) : TOptional<FAcShoreSnowSite>();
		if (Animated == nullptr)
		{
			// Animated placements match animated scenery: no static snow binding on a moving rig.
			BindStaticSurfaceSnow(Mesh, LandblockWord, P.PlacementId, ShoreSite);
		}
		// Before the presentation owners below copy the shell's primitive data onto their pieces.
		float ShoreLoad = DockRamp && bOutdoor ? SampleWinterCover(LandblockWord, DockRamp->AcPos)
			: bOutdoor && UAcPalisadeComponent::IsPalisade(P.ModelId) ? AcWinterCap::WallLoad(
				[this, LandblockWord](const FVector& At) { return SampleWinterCover(LandblockWord, At); }, P.AcPos) : 0.0f;
		if (ShoreSite)
		{
			ShoreLoad = FMath::Max(ShoreLoad, SampleWinterCover(ShoreSite->LandblockWord, ShoreSite->AcLocalOrigin));
		}
		float WinterAffinity = bOutdoor && !bAirborneOrbiter ? BindWinterCapAffinity(*Mesh, ShoreLoad) : 0.0f;
		if (bOutdoor)
		{
			// Match the scenery batch at the fixed root. A roof sample at the mesh bounds
			// can instead measure the canopy overhead and leave a green crown in snow.
			const float Cover = AcWorldStreamerPrivate::StandaloneWinterCover(P, WinterAffinity,
				[this, LandblockWord](const FVector& Root) { return SampleWinterCover(LandblockWord, Root); });
			const float CrownCover = AcSeasonVegetation::OasisWinterCover(*this, LandblockWord, PresentationModelId, P.AcPos, Cover);
			if (AcWorldStreamerPrivate::IsWoodlandBroadleaf(P.ModelId))
			{
				UE_LOG(LogAcWorldStream, Verbose, TEXT("Woodland winter %04X/%08X (%.2f,%.2f) bounds=%.3f root=%.3f crown=%.3f"),
					LandblockWord, P.ModelId, P.AcPos.X, P.AcPos.Y, WinterAffinity, Cover, CrownCover);
			}
			if (CrownCover != WinterAffinity)
			{
				WinterAffinity = CrownCover;
				Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, CrownCover);
			}
			AcSeasonVegetation::BindAutumnCrown(*Mesh, *this, LandblockWord, PresentationModelId,
				AcSeasonVegetation::IsOasisDeciduous(*this, LandblockWord, PresentationModelId, P.AcPos));
		}
		if (WinterAffinity > 0.0f)
		{
			UAcWinterSpindrift::TagCrown(*Mesh, PresentationModelId);
			if (VegetationWind && !Animated) { VegetationWind->BindWinterTree(*Mesh, WinterAffinity); }
		}
		AttachHedgeSections(*Mesh, P, Forms, LandblockWord, bDatPlacement);
		AcUtil::EnableCameraCollision(Mesh);
		const double ActorTConfigured = bActorProfile ? FPlatformTime::Seconds() : 0.0;
		Mesh->RegisterComponent();
		if (Animated != nullptr)
		{
			Animated->RegisterComponent();
		}
		if (FloatingStone)
		{
			FloatingStone->RegisterComponent();
		}
		ShelterCeilingArt(*Pending, LandblockWord, P, *Mesh);
		const bool bHasTrialMesh = bRynthidTrial && bOutdoor && !Animated &&
			AcRynthidPlains::TryPresent(*this, LandblockWord, P, *Mesh);
		AcWorldStreamerPrivate::AttachPlacedProps(Presented, P, *Placements, bHasTrialMesh);
		AcCragstoneStructures::MarkStairOverlap(Presented, P, *Placements);
		if (!AcCragstoneStructures::IsExterior(P.ModelId)) { FinishCragstoneStructure(Presented, P.ModelId, nullptr, LandblockWord << 16); }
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
		// An item as a static (a weapon rack) draws its item, yielding to the owners above (#4291, #9069).
		UAcItemReplacementComponent::AttachStatic(*Mesh, P.ModelId);
		// A resting outdoor static settles onto the ground or the static under it. One standing in a
		// building cell settles when its room is built (AttachContainedStaticFits).
		if (bOutdoor)
		{
			UAcRestingPropSettleComponent::AttachOutdoor(*Actor, P.ModelId, LandblockWord);
			if (UAcWinterFestiveDomain* Festive = Subsystem->GetDomain<UAcWinterFestiveDomain>())
			{
				Actor->ForEachComponent<UStaticMeshComponent>(false, [Festive](UStaticMeshComponent* Part)
				{
					Festive->RegisterExteriorGlass(*Part);
				});
			}
		}
		// After every owner above has begun dressing it: the slab waits for the dressing to settle.
		if (WinterAffinity > 0.0f && WinterRoofSnow && !Animated && !UAcWinterRoofSnow::WearsNoSlab(P.ModelId, ObjectCell))
		{
			const float DockDistanceM = DockRamp ? static_cast<float>(FVector::Dist(P.AcPos, DockRamp->AcPos)) : -1.0f;
			const bool bBridge = AcRiverBridge::IsSupported(P.ModelId) ||
				AcAuthoredPropCatalog::IsTimberBridge(AcAuthoredProp::Role(P.ModelId));
			WinterRoofSnow->Register(*Actor, WinterAffinity, HashCombine(LandblockWord, GetTypeHash(P.AcPos)),
				DockDistanceM, bBridge, IsBuildingPlacement(P));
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
	if (bRynthidTrial)
	{
		AcRynthidPlains::DressGround(*this, LandblockWord, Pending->Actors);
	}
	FAcPendingSceneBuild Completed;
	State().PendingSceneBuilds.RemoveAndCopyValue(LandblockWord, Completed);
	State().UncoveredFootprints.Remove(LandblockWord);
	if (!Completed.Footprints.IsEmpty())
	{
		State().UncoveredFootprints.Add(LandblockWord, MoveTemp(Completed.Footprints));
	}
	TArray<TWeakObjectPtr<AActor>>& Spawned =
		State().SceneActors.Add(LandblockWord, MoveTemp(Completed.Actors));
	// Statics among them that stand in a finished room clear its relief or settle onto its surfaces.
	TArray<uint32> FinishedRooms;
	State().EnvCellContainedStatics.GetKeys(FinishedRooms);
	for (const uint32 Cell : FinishedRooms)
	{
		if ((Cell >> 16) == LandblockWord) { AttachContainedStaticFits(Cell); }
	}
	MarkResidencyChanged();
	UE_LOG(LogAcWorldStream, Verbose, TEXT("spawn %d scene objects for landblock 0x%04X"),
		Spawned.Num(), LandblockWord);
	State().SceneSetupMeshGenerations.Add(LandblockWord, SetupGeneration);
	return true;
}

void UAcWorldStreamer::CancelPendingScenery(uint32 LandblockWord)
{
	FAcPendingSceneryBuild Pending;
	if (!State().PendingSceneryBuilds.RemoveAndCopyValue(LandblockWord, Pending)) { return; }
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
			State().RetiredActors.Enqueue(Actor);
		}
	}
}

/** Whether a plant or a stone that the land scatters stays where Clearings keep the ground free. */
static bool IsSceneryKept(const TArray<FAcCharacterSceneClearing>& Clearings, const FAcScenePlacement& Placement)
{
	return AcCharacterSceneClearing::IsKept(Clearings, FVector2D(Placement.AcPos.X, -Placement.AcPos.Y) * AcUtil::AcToUe,
		static_cast<uint8>(GetTypeHash(Placement.AcPos)));
}

bool UAcWorldStreamer::HasOldClearing(uint32 LandblockWord)
{
	TArray<FAcCharacterSceneClearing> Now = AcCharacterSceneClearing::FindIn(LandblockWord);
	TArray<FAcCharacterSceneClearing>& Built = State().SceneryClearings.FindOrAdd(LandblockWord);
	if (Built == Now)
	{
		return false;
	}
	const TArray<FAcScenePlacement>* Placements = ResolveScenery(LandblockWord);
	if (Placements && Placements->ContainsByPredicate([&](const FAcScenePlacement& Placement)
		{ return IsSceneryKept(Built, Placement) != IsSceneryKept(Now, Placement); }))
	{
		return true;
	}
	// Nothing stands in what changed, so the block is as good as built with it.
	Built = MoveTemp(Now);
	return false;
}

bool UAcWorldStreamer::AdvanceScenery(uint32 LandblockWord, double DeadlineSeconds)
{
	if (!EnsureTownDecorationAssets(LandblockWord, 0)) { return false; }
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr)
	{
		return false; // no world -- retry
	}
	const TArray<FAcScenePlacement>* Placements = ResolveScenery(LandblockWord);
	if (Placements == nullptr || Placements->Num() == 0)
	{
		CancelPendingScenery(LandblockWord);
		State().SceneryActors.FindOrAdd(LandblockWord); // key empty/unreadable so it counts as realized (see scene path)
		MarkResidencyChanged();
		State().ScenerySetupMeshGenerations.Add(
			LandblockWord, Assets->GetSetupMeshGeneration());
		return true;
	}
	const uint64 SetupGeneration = Assets->GetSetupMeshGeneration();
	if (const FAcPendingSceneryBuild* Existing = State().PendingSceneryBuilds.Find(LandblockWord);
		Existing && (Existing->SetupMeshGeneration != SetupGeneration || !Existing->Actor.IsValid()))
	{
		CancelPendingScenery(LandblockWord);
	}
	// All meshes must be resident before building. Only the completed actor enters SceneryActors,
	// so a partial model batch cannot satisfy portal readiness or suppress a later retry.
	TSet<uint32> AnimatedModels;
	if (!State().PendingSceneryBuilds.Contains(LandblockWord) && !SceneryAssetsReady(*Placements, AnimatedModels))
	{
		return false;
	}

	// One actor per landblock holding per-model HISM components. Scenery is high-count (thousands per
	// region), so it's instanced rather than one actor each. Lifecycle matches TerrainActors: this
	// whole actor (and its HISMs) is destroyed when the block leaves range.
	FAcPendingSceneryBuild* Pending = State().PendingSceneryBuilds.Find(LandblockWord);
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
		Pending = &State().PendingSceneryBuilds.Add(LandblockWord);
		Pending->Actor = NewActor;
		Pending->SetupMeshGeneration = SetupGeneration;
		Pending->StaticSnowBindings.Reserve(Placements->Num());

		const TArray<FAcCharacterSceneClearing>& Clearings =
			State().SceneryClearings.Add(LandblockWord, AcCharacterSceneClearing::FindIn(LandblockWord));
		TArray<FAcScenePlacement> Cleared;
		if (!Clearings.IsEmpty())
		{
			Cleared = Placements->FilterByPredicate(
				[&Clearings](const FAcScenePlacement& Placement) { return IsSceneryKept(Clearings, Placement); });
		}
		TArray<AcWorldStreamerPrivate::FSceneryBatchGroup> Groups;
		AcWorldStreamerPrivate::BuildSceneryBatchGroups(LandblockWord, Clearings.IsEmpty() ? *Placements : Cleared,
			AnimatedModels,
			[this](uint32 ModelId)
			{
				return (Assets && !IsChangedModel(ModelId))
					? Assets->GetStreamedSetupMeshVariantCount(ModelId) : 1u;
			},
			[this](uint32 ModelId, TOptional<uint32> PlacementVariant)
			{
				const UStaticMesh* MeshAsset = Assets ? ResolveSceneryMesh(ModelId, PlacementVariant) : nullptr;
				return MeshAsset && AcSeasonAssets::BareTrees().Contains(MeshAsset->GetFName());
			},
			[this, LandblockWord](uint32 Model, const FVector& AcPos) { return AcSeasonVegetation::OasisWinterCover(
				*this, LandblockWord, Model, AcPos, SampleWinterCover(LandblockWord, AcPos)); },
			[this, LandblockWord](uint32 Model, const FVector& AcPos) { return IsWinterClimateProtected(LandblockWord) &&
				AcSeasonVegetation::IsOasisDeciduous(*this, LandblockWord, Model, AcPos); }, Groups);
		Pending->Batches.Reserve(Groups.Num());
		for (AcWorldStreamerPrivate::FSceneryBatchGroup& Group : Groups)
		{
			FAcPendingSceneryBatch& Batch = Pending->Batches.AddDefaulted_GetRef();
			Batch.ModelId = Group.ModelId;
			Batch.PlacementVariant = Group.PlacementVariant;
			Batch.bDefaultAnimated = Group.bDefaultAnimated;
			Batch.bLeafySplitBatch = Group.bLeafySplitBatch;
			Batch.StablePlacementCount = Group.StablePlacementCount;
			Batch.Placements = MoveTemp(Group.Placements);
		}
	}
	AActor* Actor = Pending->Actor.Get();
	USceneComponent* Root = Actor->GetRootComponent();

	int32 Advanced = 0;
	while (Pending->NextModelIndex < Pending->Batches.Num())
	{
		if (AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			DeadlineSeconds, FPlatformTime::Seconds(), Advanced)) { return false; }
		FAcPendingSceneryBatch& Batch = Pending->Batches[Pending->NextModelIndex];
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
					const bool bAirborneOrbiter = Component->IsAirborneOrbiter();
					// Airborne ambient orbiters never wear settled snow in any season (#8466).
					ApplySurfaceWeatherMaterials(Component, LandblockWord,
						DefaultObjectWeatherResponseStrength, bAirborneOrbiter ? /*SnowBindingClass=*/2 : 0);
					Component->OptOutOfSkinCache(); // before its render state exists
					if (bAirborneOrbiter && !IsWinterClimateProtected(LandblockWord))
					{
						Component->ConfigureWinterHideForPlacement(
							Subsystem, LandblockWord, Placement.ModelId, Placement.PlacementId, Placement.AcPos);
					}
					Component->RegisterComponent();
					Component->LimitAmbientDrawDistance();
					State().AnimatedScenery.Add(Component);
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
			Assets->ResolveStreamedMesh(Batch.ModelId, Batch.PlacementVariant, &bStaticMeshPending);
			if (bStaticMeshPending) { return false; }
			Batch.bDefaultAnimated = false;
		}
		// Dark Destiny's renumbered copy of a retail model takes that model's per-model presentation.
		const uint32 PresentationModelId = AcDarkDestinyScenery::PresentationSetup(Batch.ModelId);
		// #8578: a sheltered oasis batch holds only oasis trees, so its first placement names it (BuildSceneryBatchGroups).
		const bool bOasisBatch = !Batch.Placements.IsEmpty() && IsWinterClimateProtected(LandblockWord) &&
			AcSeasonVegetation::IsOasisDeciduous(*this, LandblockWord, PresentationModelId, Batch.Placements[0].AcPos);
		const uint64 VariantKeyBits = static_cast<uint64>(Batch.PlacementVariant.Get(0u) & 0x1FFFu) << 48;
		const uint64 StableGroupKey = (1ull << 63) |
			(Batch.bLeafySplitBatch ? (1ull << 62) : 0ull) | (bOasisBatch ? (1ull << 61) : 0ull) |
			VariantKeyBits | (static_cast<uint64>(LandblockWord) << 32) | Batch.ModelId;
		UInstancedStaticMeshComponent* Hism = Batch.Component.Get();
		if (Hism == nullptr)
		{
			UStaticMesh* MeshAsset = ResolveSceneryMesh(Batch.ModelId, Batch.PlacementVariant); // cached (incl. null)
			if (AcAncientSanctuary::UsesHeadTrial(Batch.ModelId))
			{
				if (!EnsureTownDecorationAssets(LandblockWord, Batch.ModelId)) { return false; }
				MeshAsset = AcAncientSanctuary::ResolveHead(Batch.ModelId, MeshAsset);
			}
			if (MeshAsset == nullptr)
			{
				++Pending->NextModelIndex;
				++Advanced;
				continue;
			}
			Hism = AcWorldStreamerPrivate::CreateSceneryInstancedComponent(
				*Actor, *Root, *MeshAsset, Batch.ModelId, Batch.Placements.Num(), StableGroupKey);
#if WITH_EDITOR
			AcVissidalTrial::BindPigment(*Hism, Batch.ModelId);
#endif
			Batch.bPlain = IsDatMesh(Batch.ModelId, *MeshAsset);
			const bool bSolid = AcSeasonCollisionGuard::ModelCollides(Subsystem, Batch.ModelId);
			if (!bSolid)
			{
				Hism->ComponentTags.AddUnique(AcUtil::PassablePlacementTag);
			}
			if (!Batch.bPlain) // what follows was fitted to the prepared mesh
			{
				ApplyVolcanicPillarMaterial(Hism, LandblockWord, PresentationModelId);
				AcVolcanicGeyser::Configure(*Hism, LandblockWord, PresentationModelId,
					Assets->GetRequestedWorldArtTerrainRendition());
				const bool bVolcanicDeadTree = Assets && ShouldUseVolcanicDeadTreeMaterial(
					LandblockWord, PresentationModelId, Assets->GetRequestedWorldArtTerrainRendition());
				ApplySurfaceWeatherMaterials(Hism, LandblockWord, 0.95f,
					/*SnowBindingClass=*/1, 0, 0, 0,
					/*InstanceKey=*/bVolcanicDeadTree ? PresentationModelId : 0);
				ApplyVolcanicDeadTreeMaterial(Hism, LandblockWord, PresentationModelId);
				AcSeasonVegetation::BindAutumnCrown(*Hism, *this, LandblockWord, PresentationModelId, bOasisBatch);
				// A season retires a whole placement (fern dieback, lily retire) only without retail collision (#8621).
				const bool bMayVanish = AcSeasonCollisionGuard::MayVanish(bSolid);
				AcSeasonCollisionGuard::BindVanishPermission(*Hism, bMayVanish);
				if (AcSeasonVegetation::IsGroundFlower(PresentationModelId) && bMayVanish)
				{
					Hism->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::GroundFlower, 1.0f);
					// Authored plants already participate in seasonal shadow refresh. The
					// runtime flower cards need the same refresh, without enabling wind.
					if (VegetationWind && !AcVegetationWind::IsWindFamily(MeshAsset->GetPathName()))
					{
						VegetationWind->AddGroundCover(*Hism, false);
					}
				}
			}
			// Scenery is presentation-only for character physics, but trees and other large
			// placements must occlude the third-person camera just as they do in acclient.
			// The camera trace rejects translucent faces, so transparent scenery sections do
			// not create the dungeon-style phantom collision this channel previously exposed.
			// A native tree stops the camera at its trunk, not its cut-out leaves (#8963): the component
			// takes its foliage core in CreateSceneryInstancedComponent.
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
		const bool bFern = PresentationModelId == AcSeasonVegetation::WorldFern;
		const AcAutumnGround::FGrassField Autumn(LandblockWord, bFern ? this : nullptr);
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
				AcWorldStreamerPrivate::AppendScenerySurfaceData(*this, LandblockWord,
					PresentationModelId, Placement.AcPos, Autumn, CustomData);
			}
		}
		TArray<FTransform> VisualTransforms = Transforms;
		if (PresentationModelId != Batch.ModelId && !Batch.bPlain)
		{
			AcDarkDestinyScenery::ApplySpringTree(Batch.ModelId, *Hism, VisualTransforms);
		}
		if (!Batch.bPlain)
		{
			AcVolcanicGeyser::FitInstances(*Hism, VisualTransforms);
		}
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
			if (!Batch.bPlain && AcWorldSet::IsRetailWorld() && AcHoltburgTrees::ReplaceCrown(*Hism, LandblockWord,
				Assets->GetRequestedWorldArtTerrainRendition()))
			{
				ApplySurfaceWeatherMaterials(Hism, LandblockWord, 0.95f, /*SnowBindingClass=*/1);
			}
			if (VegetationWind && !Batch.bPlain && AcSeasonVegetation::IsWinterResponsiveScenery(PresentationModelId))
			{
				VegetationWind->BindWinterTree(*Hism);
			}
			// After the crown swap, so the match reads the final mesh and its instance scales.
			AcInstancedLod::MatchComponentSwaps(*Hism);
			AcInstancedLod::BuildTree(*Hism);
			Hism->MarkRenderStateDirty();
			if (!Batch.bPlain)
			{
				UAcAuthoredPropComponent::Attach(*Hism, Batch.ModelId);
			}
			++Pending->NextModelIndex;
		}
	}
	FAcPendingSceneryBuild Completed;
	State().PendingSceneryBuilds.RemoveAndCopyValue(LandblockWord, Completed);
	CommitStaticSnowBindings(Completed.StaticSnowBindings);
	Actor->SetActorHiddenInGame(false);
	UE_LOG(LogAcWorldStream, Verbose, TEXT("scenery build complete from %d placement records (%d model IDs) for landblock 0x%04X"),
		Placements->Num(), Completed.Batches.Num(), LandblockWord);
	State().SceneryActors.Add(LandblockWord, Actor); // key on success (all models resident)
	MarkResidencyChanged();
	State().ScenerySetupMeshGenerations.Add(LandblockWord, SetupGeneration);
	State().PendingSceneryBuilds.Remove(LandblockWord);
	return true;
}
