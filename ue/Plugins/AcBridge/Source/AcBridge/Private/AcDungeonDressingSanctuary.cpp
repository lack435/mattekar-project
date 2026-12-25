#include "AcDungeonDressing.h"

#include "AcBridgeLog.h"
#include "AcDungeonRegionMesh.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcMeshTextureDensity.h"
#include "AcTownDecorationAssets.h"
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

void UAcDungeonDressing::AttachSanctuary(UStaticMeshComponent& Shell, const TArray<int32>& Slots, UStaticMesh& Mesh)
{
	if (!SanctuaryHidden) { return; }
	if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, &Mesh, EAcPresentationLighting::RetainSource))
	{
		NoteWorn(Mesh, &Shell);
		Addition->ComponentTags.Add(TEXT("MattekarSanctuaryDungeon"));
		AcUtil::OptOutOfCameraCollision(*Addition);
		for (int32 Slot : Slots) { UAcHoltburgPresentationComponent::AddSurface(Shell, Slot, SanctuaryHidden); }
	}
}

void UAcDungeonDressing::DressSanctuary(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots)
{
	const uint32 Mask = AcSanctuaryDungeon::StyledSlots(Cell);
	if (!Mask || Shell.ComponentHasTag(TEXT("MattekarSanctuaryDungeonBound"))) { return; }
	if (!bSanctuaryRead)
	{
		bSanctuaryRead = true;
		AcSanctuaryDungeon::FModuleLods Read;
		const TArray<FSoftObjectPath> Paths = AcSanctuaryDungeon::AssetPaths();
		for (int32 Index = 0; Index < 7; ++Index)
		{
			UStaticMesh* Mesh = Cast<UStaticMesh>(Paths[Index].ResolveObject());
			TArray<TArray<FProcMeshSection>>& Lods = Read.AddDefaulted_GetRef();
			if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().Num() != 1 ||
				!Mesh->GetMaterial(0) || !AcDungeonRegionMesh::Read(*Mesh, Lods)) { return; }
			if (Index == 0) { SanctuaryMaterials.Add(nullptr); SanctuaryMaterials.Add(Mesh->GetMaterial(0)); }
			if (Index == 5) { SanctuaryMaterials.Add(Mesh->GetMaterial(0)); }
			if (Index == 6) { SanctuaryMaterials[0] = Mesh->GetMaterial(0); }
		}
		SanctuaryHidden = Cast<UMaterialInterface>(Paths.Last().ResolveObject());
		if (!SanctuaryHidden || SanctuaryMaterials.Contains(nullptr)) { return; }
		SanctuaryModules = MakeShared<const AcSanctuaryDungeon::FModuleLods, ESPMode::ThreadSafe>(MoveTemp(Read));
	}
	if (!SanctuaryModules || !SanctuaryHidden) { return; }
	TArray<int32> Materials;
	for (uint16 Surface = 0; Surface < FMath::Min(Cell.Surfaces.Num(), 32); ++Surface)
	{
		if (!(Mask & (1u << Surface))) { continue; }
		bool bFound = false;
		for (const TPair<FName, int32>& Slot : Slots)
		{
			if (Slot.Value != Surface) { continue; }
			const int32 Index = Shell.GetMaterialIndex(Slot.Key);
			if (Index == INDEX_NONE || !Shell.GetMaterial(Index)) { return; }
			Materials.AddUnique(Index); bFound = true;
		}
		if (!bFound) { return; }
	}
	const uint64 Key = (static_cast<uint64>(Cell.ShapeKey) << 32) | Mask;
	if (const TObjectPtr<UStaticMesh>* Mesh = SanctuaryMeshes.Find(Key))
	{
		if (*Mesh) { AttachSanctuary(Shell, Materials, **Mesh); }
		Shell.ComponentTags.Add(TEXT("MattekarSanctuaryDungeonBound"));
		return;
	}
	const bool bBuilding = PendingSanctuary.Contains(Key);
	PendingSanctuary.FindOrAdd(Key).Add({&Shell, MoveTemp(Materials)});
	Shell.ComponentTags.Add(TEXT("MattekarSanctuaryDungeonBound"));
	if (bBuilding) { return; }
	TWeakObjectPtr<UAcDungeonDressing> WeakThis(this);
	Async(EAsyncExecution::ThreadPool, [WeakThis, Key, Cell, Mask, Source = SanctuaryModules, Generation = RegionGeneration]()
	{
		const double Begin = FPlatformTime::Seconds();
		TArray<FMeshDescription> Descriptions;
		Descriptions.SetNum(4);
		TArray<const FMeshDescription*> Lods;
		for (int32 Lod = 0; Lod < 4; ++Lod)
		{
			TArray<FProcMeshSection> Sections;
			if (!AcSanctuaryDungeon::Build(Cell, Mask, *Source, Lod, Sections) ||
				!AcHoltburgDetailMesh::BuildDescription(Sections, Descriptions[Lod])) { break; }
			Lods.Add(&Descriptions[Lod]);
		}
		TSharedRef<AcHoltburgDetailMesh::FRenderData> Data = MakeShared<AcHoltburgDetailMesh::FRenderData>();
		if (Lods.Num() == 4) { *Data = AcHoltburgDetailMesh::BuildRenderData(Lods, 3, AcHoltburgDetailMesh::ECpuCopy::Shape); }
		const double Seconds = FPlatformTime::Seconds() - Begin;
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Key, Data, Seconds, Generation]()
		{
			if (UAcDungeonDressing* This = WeakThis.Get(); This && This->RegionGeneration == Generation)
			{
				This->FinishSanctuary(Key, MoveTemp(*Data), Seconds);
			}
		});
	});
}

void UAcDungeonDressing::FinishSanctuary(uint64 Key, AcHoltburgDetailMesh::FRenderData RenderData, double Seconds)
{
	TArray<FSanctuaryWaiting> Waiting;
	if (!PendingSanctuary.RemoveAndCopyValue(Key, Waiting)) { return; }
	TArray<UMaterialInterface*> Materials;
	for (const TObjectPtr<UMaterialInterface>& Material : SanctuaryMaterials) { Materials.Add(Material); }
	if (RenderData.IsValid())
	{
		for (FMeshUVChannelInfo& Channel : RenderData.UVChannels) { Channel = AcMeshTextureDensity::Projected(83.0f); }
		const float Screens[] = {1.0f,.48f,.20f,.08f};
		for (int32 Lod = 0; Lod < 4; ++Lod) { RenderData.Mesh->ScreenSize[Lod].Default = Screens[Lod]; }
	}
	UStaticMesh* Mesh = RenderData.IsValid() ? AcHoltburgDetailMesh::Create(this, MoveTemp(RenderData), Materials) : nullptr;
	SanctuaryMeshes.Add(Key, Mesh);
	if (!Mesh) { return; }
	NoteWorn(*Mesh, nullptr);
	for (const FSanctuaryWaiting& Entry : Waiting)
	{
		if (UStaticMeshComponent* Shell = Entry.Shell.Get()) { AttachSanctuary(*Shell, Entry.Slots, *Mesh); }
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("SanctuaryDungeon: shape %08X mask %08X, four LODs %d/%d triangles, worker %.1f ms"),
		static_cast<uint32>(Key >> 32), static_cast<uint32>(Key), Mesh->GetRenderData()->LODResources[0].GetNumTriangles(),
		Mesh->GetRenderData()->LODResources.Last().GetNumTriangles(), Seconds * 1000.0);
}
