#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "AcBridgeLog.h"
#include "AcAssetLibrary.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcDatRoomSurface.h"
#include "AcFarTerrainMesh.h"
#include "AcOriginalViewDatSource.h"
#include "AcOriginalViewTerrain.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeTexture.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSpringAridity.h"
#include "Util/AcWinterShelter.h"

#include <algorithm>

static constexpr uint32 DatLandblock = 0xFFFF;
static constexpr uint32 DatLandblockInfo = 0xFFFE;
static constexpr uint32 DatRegion = 0x13000000;
static constexpr int32 DatTerrainVertices = 9;
static constexpr size_t MaximumLandRecordBytes = 4 * 1024 * 1024;

static bool ReadOutdoorRecord(const std::filesystem::path& CellDat, uint32 Id,
	AcCore::EDatOverlayRecord Overlay, std::vector<uint8>& OutBytes)
{
	return Overlay == AcCore::EDatOverlayRecord::Available ||
		(Overlay == AcCore::EDatOverlayRecord::Absent &&
			AcCore::FDatContainer::ReadInstalledRecord(CellDat, Id, OutBytes, MaximumLandRecordBytes));
}

static void AppendDatPlacement(TArray<FAcScenePlacement>& OutPlacements, uint32 Id,
	const AcCore::FDatFrame& Frame, bool bBuilding)
{
	const FVector Position(Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z);
	const FQuat Rotation(Frame.X, Frame.Y, Frame.Z, Frame.W);
	if (Id && !Position.ContainsNaN() && !Rotation.ContainsNaN() && Rotation.SizeSquared() > UE_SMALL_NUMBER)
	{
		FAcScenePlacement& Placement = OutPlacements.AddDefaulted_GetRef();
		Placement.PlacementId = (bBuilding ? 0u : 0x40000000u) | static_cast<uint32>(OutPlacements.Num());
		Placement.ModelId = Id;
		Placement.AcPos = Position;
		Placement.AcRot = Rotation.GetNormalized();
	}
}

bool UAcWorldStreamer::UsesDatOutdoors(uint32 Word) const
{
	return State().DatOutdoorBlocks.Contains(Word);
}

bool UAcWorldStreamer::UsesDatOutdoorTerrain(uint32 Word) const
{
	const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find(Word);
	return Block && Block->Terrain.IsSet();
}

uint64 UAcWorldStreamer::GetTerrainSourceStamp(uint32 LandblockWord) const
{
	return UsesDatOutdoorTerrain(LandblockWord) ? State().WorldDatOverlayGeneration : 0;
}

uint64 UAcWorldStreamer::GetTerrainSourceRevision() const
{
	return State().TerrainSourceRevision;
}

bool UAcWorldStreamer::CanRenderOutdoorTerrain(uint32 Word)
{
	PrepareDatOutdoorBlock(Word);
	return FindRenderTerrain(Word) || Assets->CanResolveLandblockMesh(Word);
}

void UAcWorldStreamer::LoadPreparedOverlay(const FString& SlotRoot)
{
	State().PreparedOverlay.Load(SlotRoot);
}

void UAcWorldStreamer::PrepareDatOutdoorBlock(uint32 Word)
{
	if (!State().WorldDatOverlayGeneration || State().CheckedDatOutdoorBlocks.Contains(Word))
	{
		return;
	}
	const FString* Directory = FindWorldDatDirectory();
	if (!Directory || Directory->IsEmpty())
	{
		return;
	}
	State().CheckedDatOutdoorBlocks.Add(Word);
	const uint32 HeightsId = (Word << 16) | DatLandblock;
	const uint32 InfoId = (Word << 16) | DatLandblockInfo;
	std::vector<uint8> HeightsBytes;
	std::vector<uint8> InfoBytes;
	const AcCore::EDatOverlayRecord HeightsOverlay = AcCore::ReadWorldDatOverlayRecord(HeightsId, HeightsBytes);
	const AcCore::EDatOverlayRecord InfoOverlay = AcCore::ReadWorldDatOverlayRecord(InfoId, InfoBytes);
	// Prepared content stands for a patched block whose records are still the ones it was prepared from (#10013).
	const bool bPatched = !State().PreparedOverlay.IsLandblockPrepared(Word);
	if (!bPatched && State().WorldTerrain.Contains(Word))
	{
		return;
	}
	const std::filesystem::path CellDat(*(*Directory / TEXT("client_cell_1.dat")));
	AcCore::FDatLandBlock Land;
	const bool bHasHeights = ReadOutdoorRecord(CellDat, HeightsId, HeightsOverlay, HeightsBytes) &&
		AcCore::DecodeDatLandBlock(HeightsBytes.data(), HeightsBytes.size(), Land) && Land.Id == HeightsId;
	if (!bPatched && !bHasHeights)
	{
		return;
	}
	if (State().DatOutdoorHeightTable.IsEmpty())
	{
		// A nonempty table is also the result of an attempted read. Keep the installed height
		// table as a fallback for older portal DATs without the region.
		State().DatOutdoorHeightTable = State().WorldHeightTable;
		std::vector<uint8> RegionBytes;
		std::array<float, 256> Heights{};
		if (AcDatRoom::ReadPortalRecord(std::filesystem::path(*(*Directory / TEXT("client_portal.dat"))), DatRegion, RegionBytes) &&
			AcCore::DecodeDatLandHeightTable(RegionBytes.data(), RegionBytes.size(), Heights) &&
			std::all_of(Heights.begin(), Heights.end(), [](float Height) { return FMath::IsFinite(Height); }))
		{
			State().DatOutdoorHeightTable.Reset();
			State().DatOutdoorHeightTable.Append(Heights.data(), static_cast<int32>(Heights.size()));
		}
	}
	FAcDatOutdoorBlock Block;
	if (bHasHeights && State().DatOutdoorHeightTable.Num() == 256)
	{
		FAcLandblockTerrain& Terrain = Block.Terrain.Emplace();
		Terrain.Height.Append(Land.Heights.data(), static_cast<int32>(Land.Heights.size()));
		Terrain.Terrain.Append(Land.Terrain.data(), static_cast<int32>(Land.Terrain.size()));
	}
	AcCore::FDatLandBlockInfo Info;
	if (ReadOutdoorRecord(CellDat, InfoId, InfoOverlay, InfoBytes) &&
		AcCore::DecodeDatLandBlockInfo(InfoBytes.data(), InfoBytes.size(), Info) && Info.Id == InfoId)
	{
		for (const AcCore::FDatStaticObject& Static : Info.Statics)
		{
			AppendDatPlacement(Block.Placements, Static.Id, Static.Position, false);
		}
		for (const AcCore::FDatBuilding& Building : Info.Buildings)
		{
			AppendDatPlacement(Block.Placements, Building.ModelId, Building.Position, true);
		}
	}
	RetireDatOutdoorBlock(Word);
	if (!State().LoggedDatOutdoorBlocks.Contains(Word))
	{
		State().LoggedDatOutdoorBlocks.Add(Word);
		UE_LOG(LogAcWorldStream, Log, TEXT("DAT landblock 0x%04X: plain runtime terrain=%d placements=%d"),
			Word, Block.Terrain.IsSet(), Block.Placements.Num());
	}
	State().DatOutdoorBlocks.Add(Word, MoveTemp(Block));
	++State().TerrainSourceRevision;
}

void UAcWorldStreamer::RetireDatTerrain(uint32 Word)
{
	TWeakObjectPtr<AActor> Actor;
	if (State().TerrainActors.RemoveAndCopyValue(Word, Actor))
	{
		const uint64 Generation = State().TerrainStreamGenerations.FindRef(Word);
		if (!PublishWaterLifecycle(EAcWaterLandblockLifecycleV1::Unrealizing, Word, Generation))
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("Water Unrealizing acknowledgement failed for 0x%04X"), Word);
		}
		if (AActor* Existing = Actor.Get())
		{
			State().QueuedTerrainDistanceFieldBytes += GetTerrainDistanceFieldBulkBytes(*Existing);
			RetireActor(*Existing);
		}
		State().TerrainStreamGenerations.Remove(Word);
		State().TerrainContextualMeshGenerations.Remove(Word);
		RemoveVolcanicThermalLightCandidates(Word);
		RemoveWaterOwnershipResources(Word);
		MarkResidencyChanged();
	}
	State().UnresolvableTerrain.Remove(Word);
}

void UAcWorldStreamer::RetireDatOutdoorBlock(uint32 Word)
{
	const int32 BlockX = Word >> 8;
	const int32 BlockY = Word & 0xFFu;
	for (int32 X = FMath::Max(0, BlockX - 1); X <= FMath::Min(255, BlockX + 1); ++X)
	{
		for (int32 Y = FMath::Max(0, BlockY - 1); Y <= FMath::Min(255, BlockY + 1); ++Y)
		{
			RetireDatTerrain((X << 8) | Y);
			if (State().SpringGroundBlocks.IsValidIndex(X * 256 + Y))
			{
				State().SpringGroundBlocks[X * 256 + Y] = FVector3f(-1.0f); // #8576: count its ground again
			}
		}
	}
	// #8111: the Spring aridity of every block within its windows (ReadRadius, #8576) read this block's old ground;
	// #8155: so did the Winter shelter, whose own window is no wider and which joins that aridity.
	static_assert(AcWinterShelter::Radius <= AcSpringAridity::ReadRadius);
	AcSpringAridity::ForgetAround(State().SpringAridityBlocks, BlockX, BlockY);
	AcSpringAridity::ForgetAround(State().WinterShelterBlocks, BlockX, BlockY);
	RetireDatOutdoorPlacements(Word);
}

void UAcWorldStreamer::RetireDatOutdoorPlacements(uint32 Word)
{
	CancelPendingSceneObjects(Word);
	State().SceneDistinctModels.Remove(Word);
	TArray<TWeakObjectPtr<AActor>> Actors;
	if (State().SceneActors.RemoveAndCopyValue(Word, Actors))
	{
		for (const TWeakObjectPtr<AActor>& Weak : Actors)
		{
			if (AActor* Actor = Weak.Get())
			{
				RetireActor(*Actor);
			}
		}
		State().SceneSetupMeshGenerations.Remove(Word);
		RemoveStaticSnowBindings(Word, EAcStaticSnowSpatialKindV1::StaticComponent);
		MarkResidencyChanged();
	}
	State().StreamSteadyKey = {};
}

void UAcWorldStreamer::ResetDatOutdoors()
{
	for (const TPair<uint32, FAcDatOutdoorBlock>& Block : State().DatOutdoorBlocks)
	{
		RetireDatOutdoorBlock(Block.Key);
	}
	ClearDatOutdoorCache();
}

void UAcWorldStreamer::ClearDatOutdoorCache()
{
	for (const TPair<uint32, FAcDatOutdoorBlock>& Block : State().DatOutdoorBlocks)
	{
		State().SceneDistinctModels.Remove(Block.Key);
	}
	State().DatOutdoorBlocks.Reset();
	++State().TerrainSourceRevision;
	State().DatOutdoorMeshes.Reset();
	State().CheckedDatOutdoorBlocks.Reset();
	State().RoomsSeenFromOutside.Reset();
	State().TerrainGroundCache.Reset(); // the open ground is read from the rooms and buildings in force
	State().TerrainGroundCacheOrder.Reset();
	State().StreamSteadyKey = {};
	State().LoggedDatOutdoorBlocks.Reset();
	State().DatOutdoorHeightTable.Reset();
	State().DatOutdoorTiles.Reset();
	State().SpringAridityBlocks.Reset();
	State().SpringGroundBlocks.Reset();
	State().WinterShelterBlocks.Reset();
}

void UAcWorldStreamer::RefreshDatOutdoorOverlay(const AcCore::FDatOverlayChanges& Changes)
{
	if (Changes.bReset)
	{
		ResetDatOutdoors();
		return;
	}
	TSet<uint32> Changed;
	for (uint32 Id : Changes.Ids)
	{
		// A room the content was prepared from takes its block's floor cuts with it.
		if ((Id & 0xFFFFu) >= DatLandblockInfo || State().PreparedOverlay.IsCellRecordListed(Id))
		{
			Changed.Add(Id >> 16);
		}
	}
	for (uint32 Word : Changed)
	{
		ForgetRoomsSeenFromOutside(Word);
		if (State().CheckedDatOutdoorBlocks.Remove(Word) || State().TerrainActors.Contains(Word) || State().SceneActors.Contains(Word))
		{
			State().DatOutdoorBlocks.Remove(Word);
			++State().TerrainSourceRevision;
			RetireDatOutdoorBlock(Word);
		}
	}
}

const TArray<FAcScenePlacement>* UAcWorldStreamer::ResolveScenePlacements(uint32 Word)
{
	if (const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find(Word))
	{
		return &Block->Placements;
	}
	return ResolvePlacementBlock(Word, State().SceneObjectsBin, State().LandblockScenePlacements);
}

const FAcLandblockTerrain* UAcWorldStreamer::FindRenderTerrain(uint32 Word) const
{
	if (const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find(Word); Block && Block->Terrain.IsSet())
	{
		return &Block->Terrain.GetValue();
	}
	return State().WorldTerrain.Find(Word);
}

float UAcWorldStreamer::RenderTerrainHeight(uint32 Word, int32 X, int32 Y, const FAcLandblockTerrain& Terrain) const
{
	using AcUtil::AcToUe;
	if (!State().DatOutdoorBlocks.IsEmpty() && (State().WorldVertexDim == DatTerrainVertices || State().WorldVertexDim == 0))
	{
		constexpr int32 Cells = DatTerrainVertices - 1;
		const int32 GlobalX = static_cast<int32>(Word >> 8) * Cells + X;
		const int32 GlobalY = static_cast<int32>(Word & 0xFFu) * Cells + Y;
		const int32 MaxBlockX = FMath::Min(255, GlobalX / Cells);
		const int32 MaxBlockY = FMath::Min(255, GlobalY / Cells);
		const int32 MinBlockX = FMath::Max(0, (GlobalX - 1) / Cells);
		const int32 MinBlockY = FMath::Max(0, (GlobalY - 1) / Cells);
		// All blocks incident to a shared vertex choose the same patched source.
		for (int32 BlockX = MinBlockX; BlockX <= MaxBlockX; ++BlockX)
		{
			for (int32 BlockY = MinBlockY; BlockY <= MaxBlockY; ++BlockY)
			{
				if (const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find((BlockX << 8) | BlockY);
					Block && Block->Terrain.IsSet())
				{
					const int32 Vertex = (GlobalX - BlockX * Cells) * DatTerrainVertices + GlobalY - BlockY * Cells;
					return State().DatOutdoorHeightTable[Block->Terrain->Height[Vertex]] * AcToUe;
				}
			}
		}
	}
	return State().WorldHeightTable[Terrain.Height[X * State().WorldVertexDim + Y]] * AcToUe;
}

bool UAcWorldStreamer::GetTerrainVertex(
	uint32 LandblockWord, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType) const
{
	uint16 Word = 0;
	if (!GetTerrainVertexWord(LandblockWord, VertexX, VertexY, OutHeightCm, Word))
	{
		return false;
	}
	OutType = static_cast<uint8>((Word >> 2) & 0x1f);
	return true;
}

bool UAcWorldStreamer::GetTerrainVertexWord(
	uint32 LandblockWord, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord) const
{
	const FAcLandblockTerrain* Terrain = FindRenderTerrain(LandblockWord);
	const int32 Dimension = State().WorldVertexDim > 1 ? State().WorldVertexDim : 9;
	const int32 Count = Dimension * Dimension;
	if (!Terrain || VertexX < 0 || VertexY < 0 || VertexX >= Dimension ||
		VertexY >= Dimension || Terrain->Height.Num() != Count || Terrain->Terrain.Num() != Count)
	{
		return false;
	}
	const int32 Index = VertexX * Dimension + VertexY;
	if (!UsesDatOutdoorTerrain(LandblockWord) && !State().WorldHeightTable.IsValidIndex(Terrain->Height[Index]))
	{
		return false;
	}
	OutHeightCm = RenderTerrainHeight(LandblockWord, VertexX, VertexY, *Terrain);
	OutWord = Terrain->Terrain[Index];
	return true;
}

bool UAcWorldStreamer::HasRealizedTerrainBlock(uint32 LandblockWord) const
{
	const TWeakObjectPtr<AActor>* Found = State().TerrainActors.Find(LandblockWord);
	return Found && Found->IsValid();
}

void UAcWorldStreamer::AppendTerrainBeyond(uint32 Landblock, int32 Radius, TArray<TWeakObjectPtr<UPrimitiveComponent>>& Out) const
{
	const AcFarTerrainMesh::FBlockRect Near =
		AcFarTerrainMesh::FBlockRect::Around((Landblock >> 8) & 0xFF, Landblock & 0xFF, Radius);
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Block : State().TerrainActors)
	{
		if (const AActor* Actor = Near.Contains((Block.Key >> 8) & 0xFF, Block.Key & 0xFF) ? nullptr : Block.Value.Get())
		{
			Actor->ForEachComponent<UPrimitiveComponent>(false, [&Out](UPrimitiveComponent* Component) { Out.Add(Component); });
		}
	}
}

void UAcWorldStreamer::ApplyDatTerrainMaterial(UStaticMeshComponent& Component, uint32 Word)
{
	if (!State().DatOutdoorTiles)
	{
		if (const FString* Directory = FindWorldDatDirectory())
		{
			State().DatOutdoorTiles = MakeShared<AcOriginalView::FTerrainTileGenerator>();
			State().DatOutdoorTiles->Open(AcOriginalView::FDatSource::Select(true, Directory, {}));
		}
	}
	constexpr int32 Cells = DatTerrainVertices - 1;
	constexpr int32 TileSize = 64;
	constexpr int32 AtlasSize = Cells * TileSize;
	const FColor DefaultGround(95, 92, 76);
	TArray<FColor> Pixels;
	Pixels.Init(DefaultGround, AtlasSize * AtlasSize);
	bool bHasTexture = false;
	if (State().DatOutdoorTiles)
	{
		TMap<uint32, AcOriginalView::FTerrainTileLevels> Tiles;
		for (int32 X = 0; X < Cells; ++X)
		{
			for (int32 Y = 0; Y < Cells; ++Y)
			{
				const uint32 Code = GetOriginalViewSurfaceCode(Word, X, Y, 1);
				AcOriginalView::FTerrainTileLevels* Tile = Tiles.Find(Code);
				if (!Tile)
				{
					Tile = &Tiles.Add(Code);
					State().DatOutdoorTiles->Compose(Code, 2, *Tile);
				}
				if (Tile->Size <= 0 || Tile->Bytes.Num() < Tile->Size * Tile->Size * static_cast<int32>(sizeof(FColor)))
				{
					continue;
				}
				bHasTexture = true;
				const FColor* Source = reinterpret_cast<const FColor*>(Tile->Bytes.GetData());
				// Terrain UVs run south to north; the runtime material flips V for the atlas.
				for (int32 Row = 0; Row < TileSize; ++Row)
				{
					const int32 Dest = ((Cells - 1 - Y) * TileSize + Row) * AtlasSize + X * TileSize;
					const int32 SourceRow = Row * Tile->Size / TileSize * Tile->Size;
					for (int32 Column = 0; Column < TileSize; ++Column)
					{
						Pixels[Dest + Column] = Source[SourceRow + Column * Tile->Size / TileSize];
					}
				}
			}
		}
	}
	FAcRuntimeTextureData Texture;
	if (bHasTexture)
	{
		Texture.Width = AtlasSize;
		Texture.Height = AtlasSize;
		Texture.bSrgb = true;
		Texture.bClampAddress = true;
		FAcRuntimeTextureMipData& Mip = Texture.Mips.AddDefaulted_GetRef();
		Mip.Width = AtlasSize;
		Mip.Height = AtlasSize;
		Mip.Bytes.Append(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FColor));
	}
	FAcRuntimeMaterialBindingData Binding;
	Binding.TextureSourceId = bHasTexture ? DatRegion : 0; // The atlas is generated from the region's TexMerge.
	Binding.SurfaceType = bHasTexture ? 2 : 1;
	Binding.ColorArgb = DefaultGround.ToPackedARGB();
	FAcRuntimeMaterialInstance Material;
	FString Error;
	if (FAcRuntimeMaterialBinding::CreateTransient(Binding, bHasTexture ? &Texture : nullptr, Material, Error))
	{
		Component.SetMaterial(0, Material.Material);
		// SetSnowAccumulationBuffer only rebinds when the window changes, so bind it at spawn as the
		// generated terrain does.
		if (SnowAccumulationTexture && Material.Material)
		{
			BindSnowAccumulation(*Material.Material);
		}
	}
}
