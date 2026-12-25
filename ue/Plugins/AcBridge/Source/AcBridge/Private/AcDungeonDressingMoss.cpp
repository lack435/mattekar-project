#include "AcDungeonDressing.h"

#include "AcBridgeLog.h"
#include "AcDungeonRegionMesh.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcMeshTextureDensity.h"
#include "AcWorldStreamerTypes.h"
#include "Async/Async.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "Util/AcMeshCollision.h"

void UAcDungeonDressing::AttachMoss(UStaticMeshComponent& Shell, const TArray<TPair<int32, int32>>& Slots, UStaticMesh& Mesh,
	const TArray<FTransform>& Ferns)
{
	if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, &Mesh, EAcPresentationLighting::RetainSource))
	{
		NoteWorn(Mesh, &Shell);
		Addition->ComponentTags.Add(TEXT("MattekarMossGarden"));
		AcUtil::OptOutOfCameraCollision(*Addition);
		Addition->SetEvaluateWorldPositionOffset(true);
		// Rooted sway is capped at 8.4 cm. Keep its shadows cached rather than
		// invalidating the rigid room's VSM pages every frame for that small motion.
		Addition->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
		for (const TPair<int32, int32>& Slot : Slots)
		{
			UAcHoltburgPresentationComponent::AddSurface(Shell, Slot.Key, MossMaterials[Slot.Value]);
		}
		// The floor's ferns are the world's fern clump, each its own mesh with the forest fern's
		// surface and wind, so they sway in the dungeon breeze as the Academy's other ferns do.
		for (const FTransform& Fern : Ferns)
		{
			if (!MossFern) { break; }
			UStaticMeshComponent* Plant = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, MossFern,
				EAcPresentationLighting::RetainSource, NAME_None, Fern);
			if (!Plant) { continue; }
			Plant->ComponentTags.Add(TEXT("MattekarMossGardenFern"));
			AcUtil::OptOutOfCameraCollision(*Plant);
			Plant->SetEvaluateWorldPositionOffset(true);
			Plant->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
		}
	}
}

void UAcDungeonDressing::DressMoss(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const uint32 Mask = AcMossDungeon::StyledSlots(Cell);
	if (!Mask || Shell.ComponentHasTag(TEXT("MattekarMossGardenBound"))) { return; }
	uint16 Boundaries = 0;
	if (!AcMossDungeon::FindEarthBoundaries(Cell, FindCell, Boundaries)) { return; }
	if (!bMossRead)
	{
		bMossRead = true;
		AcMossDungeon::FModuleLods Read;
		const TArray<FSoftObjectPath> Paths = AcMossDungeon::AssetPaths();
		for (int32 Index = 0; Index < 8; ++Index)
		{
			UStaticMesh* Mesh = Cast<UStaticMesh>(Paths[Index].ResolveObject());
			if (!Mesh || Mesh->GetNumLODs() != 4 || !AcDungeonRegionMesh::Read(*Mesh, Read.AddDefaulted_GetRef())) { return; }
		}
		TArray<TObjectPtr<UMaterialInterface>> Materials;
		for (int32 Index = 8; Index < 12; ++Index)
		{
			Materials.Add(Cast<UMaterialInterface>(Paths[Index].ResolveObject()));
		}
		if (Materials.Contains(nullptr)) { return; }
		// Without the fern the garden still grows; its floors just stay without ferns.
		MossFern = Cast<UStaticMesh>(Paths[AcMossDungeon::FernAssetIndex].ResolveObject());
		MossMaterials = MoveTemp(Materials);
		MossModules = MakeShared<const AcMossDungeon::FModuleLods, ESPMode::ThreadSafe>(MoveTemp(Read));
	}
	if (!MossModules) { return; }
	TArray<TPair<int32, int32>> Bindings;
	for (const TPair<FName, int32>& Slot : Slots)
	{
		if (Slot.Value < 0 || Slot.Value >= 8 || !(Mask & (1u << Slot.Value))) { continue; }
		const int32 Index = Shell.GetMaterialIndex(Slot.Key);
		if (Index == INDEX_NONE || !Shell.GetMaterial(Index)) { return; }
		Bindings.Emplace(Index, Cell.Surfaces[Slot.Value] == 0x08000526u ? 0 : 1);
	}
	if (Bindings.IsEmpty()) { return; }
	const uint64 Key = AcMossDungeon::CacheKey(Cell, Boundaries);
	TArray<FTransform> Ferns = AcMossDungeon::FernPlacements(Cell, Mask, Boundaries);
	if (const TObjectPtr<UStaticMesh>* Mesh = MossMeshes.Find(Key))
	{
		if (*Mesh) { AttachMoss(Shell, Bindings, **Mesh, Ferns); }
		Shell.ComponentTags.Add(TEXT("MattekarMossGardenBound"));
		return;
	}
	const bool bBuilding = PendingMoss.Contains(Key);
	PendingMoss.FindOrAdd(Key).Add({&Shell, MoveTemp(Bindings), MoveTemp(Ferns)});
	Shell.ComponentTags.Add(TEXT("MattekarMossGardenBound"));
	if (bBuilding) { return; }
	TWeakObjectPtr<UAcDungeonDressing> WeakThis(this);
	Async(EAsyncExecution::ThreadPool, [WeakThis, Key, Cell, Mask, Boundaries, Source = MossModules, Generation = RegionGeneration]()
	{
		const double Begin = FPlatformTime::Seconds();
		TArray<FMeshDescription> Descriptions;
		Descriptions.SetNum(4);
		TArray<const FMeshDescription*> Lods;
		for (int32 Lod = 0; Lod < 4; ++Lod)
		{
			TArray<FProcMeshSection> Sections;
			if (!AcMossDungeon::Build(Cell, Mask, *Source, Lod, Sections, Boundaries) ||
				!AcHoltburgDetailMesh::BuildDescription(Sections, Descriptions[Lod])) { break; }
			Lods.Add(&Descriptions[Lod]);
		}
		TSharedRef<AcHoltburgDetailMesh::FRenderData> Data = MakeShared<AcHoltburgDetailMesh::FRenderData>();
		if (Lods.Num() == 4) { *Data = AcHoltburgDetailMesh::BuildRenderData(Lods, 4, AcHoltburgDetailMesh::ECpuCopy::Shape); }
		const double Seconds = FPlatformTime::Seconds() - Begin;
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Key, Data, Seconds, Generation]()
		{
			if (UAcDungeonDressing* This = WeakThis.Get(); This && This->RegionGeneration == Generation)
			{
				This->FinishMoss(Key, MoveTemp(*Data), Seconds);
			}
		});
	});
}

void UAcDungeonDressing::FinishMoss(uint64 Key, AcHoltburgDetailMesh::FRenderData RenderData, double Seconds)
{
	TArray<FMossWaiting> Waiting;
	if (!PendingMoss.RemoveAndCopyValue(Key, Waiting)) { return; }
	TArray<UMaterialInterface*> Materials;
	for (const TObjectPtr<UMaterialInterface>& Material : MossMaterials) { Materials.Add(Material); }
	if (RenderData.IsValid())
	{
		for (FMeshUVChannelInfo& Channel : RenderData.UVChannels) { Channel = AcMeshTextureDensity::Projected(80.0f); }
		// These are whole-cell batches in a heavily culled dungeon, not the small
		// imported donors. Keep their full growth across a room; thin only in long views.
		const float Screens[] = {1.0f, .25f, .10f, .035f};
		for (int32 Lod = 0; Lod < 4; ++Lod) { RenderData.Mesh->ScreenSize[Lod].Default = Screens[Lod]; }
	}
	UStaticMesh* Mesh = RenderData.IsValid() ? AcHoltburgDetailMesh::Create(this, MoveTemp(RenderData), Materials) : nullptr;
	MossMeshes.Add(Key, Mesh);
	if (!Mesh) { return; }
	NoteWorn(*Mesh, nullptr);
	Mesh->SetPositiveBoundsExtension(FVector(24));
	Mesh->SetNegativeBoundsExtension(FVector(24));
	for (const FMossWaiting& Entry : Waiting)
	{
		if (UStaticMeshComponent* Shell = Entry.Shell.Get()) { AttachMoss(*Shell, Entry.Slots, *Mesh, Entry.Ferns); }
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("MossGarden: shape %08X phase %u, four LODs %d/%d triangles, %u LOD0 vertices, worker %.1f ms"),
		static_cast<uint32>(Key >> 32), static_cast<uint32>((Key >> 8) & 0x3FF), Mesh->GetRenderData()->LODResources[0].GetNumTriangles(),
		Mesh->GetRenderData()->LODResources.Last().GetNumTriangles(),
		Mesh->GetRenderData()->LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices(), Seconds * 1000.0);
}
