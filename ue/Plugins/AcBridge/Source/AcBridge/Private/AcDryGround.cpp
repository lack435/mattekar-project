#include "AcDryGround.h"

#include "AcBridgeLog.h"
#include "AcGroundCards.h"
#include "AcGroundWindow.h"
#include "AcInstallRelease.h"
#include "AcRegionalScenery.h"
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"
#include "CoreGlobals.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MattekarGpuCrashDiagnostics.h"
#include "Misc/Paths.h"
#include "PSOPrecache.h"
#include "PSOPrecacheComponent.h"
#include "StaticMeshResources.h"
#include "Util/AcPlacePipelines.h"

static TAutoConsoleVariable<bool> CVarDryGround(TEXT("ac.Terrain.DryGround"), false,
	TEXT("Draw landblocks that show no water type with a ground that leaves out the water code (applies as blocks stream in; the test channel's default is on)."));
static TAutoConsoleVariable<bool> CVarDryGroundFill(TEXT("ac.Terrain.DryGroundFill"), false,
	TEXT("With ac.Terrain.DryGround: near water too, once nothing else compiles (the test channel's default is on)."));

/** A block gets a new scene proxy with its material: one at a time. */
static constexpr double SwapSeconds = 0.1;

// The eight that gain most. Each path goes on with the quality tier.
static const TCHAR* const DryFamilies[] = {
	TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_Common_"),
	TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_NoVolcanic_"),
	TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_"),
	TEXT("/Game/Mattekar/Rendition/WorldArt/BarrenMountains/Shared/MI_BarrenMountains_Common_"),
	TEXT("/Game/Mattekar/Rendition/WorldArt/BarrenMountains/Shared/MI_BarrenMountains_NoVolcanic_"),
	TEXT("/Game/Mattekar/Rendition/WorldArt/BarrenMountains/Shared/MI_BarrenMountains_Tundra_"),
	TEXT("/Game/Mattekar/Rendition/WorldArt/Tundra/Shared/MI_TundraTerrain_Common_"),
	TEXT("/Game/Mattekar/Rendition/WorldArt/Tundra/Shared/MI_TundraPaint_Common_")};

bool FAcDryGround::IsEnabled()
{
	return CVarDryGround.GetValueOnGameThread();
}

bool FAcDryGround::IsFillEnabled()
{
	return IsEnabled() && CVarDryGroundFill.GetValueOnGameThread();
}

void FAcDryGround::ApplyChannelDefaults(const FString& Channel)
{
	MattekarGpuCrashDiagnostics::ApplyTestChannelDefault(*CVarDryGround.AsVariable(), Channel);
	MattekarGpuCrashDiagnostics::ApplyTestChannelDefault(*CVarDryGroundFill.AsVariable(), Channel);
}

void FAcDryGround::ApplyStartupDefaults()
{
	if (const TOptional<FAcInstallRelease> Release = AcInstallRelease::Find(FPlatformProcess::ExecutablePath(), GIsEditor))
	{
		ApplyChannelDefaults(Release->Channel);
	}
	LogSwitches();
	// -ExecCmds comes later than this.
	CVarDryGround.AsVariable()->OnChangedDelegate().AddLambda([](IConsoleVariable*) { LogSwitches(); });
	CVarDryGroundFill.AsVariable()->OnChangedDelegate().AddLambda([](IConsoleVariable*) { LogSwitches(); });
}

void FAcDryGround::LogSwitches()
{
	UE_LOG(LogAcWorldStream, Log, TEXT("[dry-ground] %s, fill %s (#10274)"), IsEnabled() ? TEXT("on") : TEXT("off"),
		IsFillEnabled() ? TEXT("on") : TEXT("off"));
}

FSoftObjectPath FAcDryGround::FindVariantPath(const FSoftObjectPath& Ground)
{
	const FString Package = Ground.GetLongPackageName();
	for (const TCHAR* Family : DryFamilies)
	{
		FString Tier;
		if (Package.StartsWith(Family) && !(Tier = Package.RightChop(FCString::Strlen(Family))).Contains(TEXT("_")))
		{
			const FString Dry = FString(Family) + TEXT("Dry_") + Tier;
			return FSoftObjectPath(Dry + TEXT(".") + FPaths::GetBaseFilename(Dry));
		}
	}
	return FSoftObjectPath();
}

bool FAcDryGround::HasWaterType(TConstArrayView<uint8> Types)
{
	constexpr uint32 WaterTypes = 0x1Fu << 16 | 1u << 22;
	return Types.ContainsByPredicate([](uint8 Type) { return Type < 32 && ((WaterTypes >> Type) & 1u) != 0; });
}

void FAcDryGround::MoveToDrawnSlot(UStaticMesh& Mesh)
{
	FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	TArray<FStaticMaterial>& Slots = Mesh.GetStaticMaterials();
	if (!RenderData || Slots.IsEmpty())
	{
		return;
	}
	while (Slots.Num() <= DrawnSlot)
	{
		FStaticMaterial Slot = Slots[0];
		Slot.MaterialSlotName = Slots.Num() == DrawnSlot ? TEXT("terrain_drawn") : TEXT("terrain_quiet");
		Slots.Add(MoveTemp(Slot));
	}
	for (FStaticMeshLODResources& Lod : RenderData->LODResources)
	{
		for (FStaticMeshSection& Section : Lod.Sections)
		{
			Section.MaterialIndex = Section.MaterialIndex == 0 ? DrawnSlot : Section.MaterialIndex;
		}
	}
}

bool FAcDryGround::DrawsSlot(const UMeshComponent& Surface, int32 Slot)
{
	const UStaticMeshComponent* Block = Cast<UStaticMeshComponent>(&Surface);
	const UStaticMesh* Mesh = Block ? Block->GetStaticMesh() : nullptr;
	const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
	if (!RenderData)
	{
		return Slot < Surface.GetNumMaterials();
	}
	for (const FStaticMeshLODResources& Lod : RenderData->LODResources)
	{
		for (const FStaticMeshSection& Section : Lod.Sections)
		{
			if (Section.MaterialIndex == Slot)
			{
				return true;
			}
		}
	}
	return false;
}

void FAcDryGround::UpdateWindow(const UAcWorldStreamer& Streamer, uint32 PlayerLandblock)
{
	UAcRegionalScenerySubsystem* Regions = IsEnabled() ? Streamer.GetWorld()->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr;
	if (Regions)
	{
		Regions->GetDryGround().SetWindow(Streamer, PlayerLandblock);
	}
}

void FAcDryGround::RegisterBlock(const UAcWorldStreamer& Streamer, UMeshComponent& Surface, uint32 Landblock)
{
	UAcRegionalScenerySubsystem* Regions = Surface.GetNumMaterials() > DrawnSlot
		? Streamer.GetWorld()->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr;
	if (Regions)
	{
		Regions->GetDryGround().Register(Surface, Streamer.HasGroundWater(Landblock));
	}
}

void FAcDryGround::SetWindow(const UAcWorldStreamer& Streamer, uint32 PlayerLandblock)
{
	const FWindow Now{PlayerLandblock, AcGroundWindow::GetSceneRevision(), AcGroundWindow::GetRadius(),
		Streamer.GetTerrainSourceRevision(), Streamer.FindNativeGround(PlayerLandblock)};
	if (Now == Window)
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(AcDryGroundWindow);
	Window = Now;
	NeedWater.Reset();
	AcGroundWindow::ForEachLandblock(PlayerLandblock, [this, &Streamer](uint32 Landblock, int32)
	{
		const FSoftObjectPath Native(AcGroundWindow::WantsLandblock(Landblock) ? Streamer.FindNativeGround(Landblock) : nullptr);
		if (!Native.IsValid())
		{
			return;
		}
		const FSoftObjectPath Region = Scenery.FindGround(Landblock, Native);
		if (Streamer.HasGroundWater(Landblock))
		{
			NeedWater.Add(Region.IsValid() ? Region : Native);
		}
		for (const FSoftObjectPath& Ground : {Native, Region})
		{
			// Loaded before a block needs it: a block that waits for the load holds the frame up.
			if (const FSoftObjectPath Dry = FindVariantPath(Ground); Dry.IsValid() && !Loads.Contains(Dry))
			{
				Loads.Add(Dry, UAssetManager::GetStreamableManager().RequestAsyncLoad(Dry));
			}
		}
	});
}

void FAcDryGround::Register(UMeshComponent& Surface, bool bWet)
{
	Blocks.Add(&Surface, {bWet});
}

FAcDryGround::FGround& FAcDryGround::FindGround(UMaterialInterface& Full, UStaticMeshComponent& Surface)
{
	TUniquePtr<FGround>& Ground = Grounds.FindOrAdd(&Full);
	if (!Ground)
	{
		Ground = MakeUnique<FGround>();
		Ground->Path = FSoftObjectPath(&Full);
		Ground->Water.Material = &Full;
		if (const FSoftObjectPath Path = FindVariantPath(Ground->Path); Path.IsValid())
		{
			Ground->Loaded.Reset(LoadObject<UMaterialInterface>(nullptr, *Path.ToString(), nullptr, LOAD_NoWarn | LOAD_Quiet));
			Ground->Dry.Material = Ground->Loaded.Get();
			UE_CLOG(!Ground->Loaded, LogAcWorldStream, Warning, TEXT("[dry-ground] %s is missing"), *Path.ToString());
		}
	}
	if (!Ground->Surface.IsValid())
	{
		Ground->Surface = &Surface;
	}
	return *Ground;
}

void FAcDryGround::Ask(FVersion& Version, const UStaticMeshComponent& Surface, bool bInBackground)
{
	UMaterialInterface* Material = Version.Material.Get();
	if (!Material || (Version.bAsked && (bInBackground || !Version.bInBackground)))
	{
		return;
	}
	// The lowest the engine takes; the background step waits until nothing else compiles.
	Version.bAsked = true;
	Version.bInBackground = bInBackground;
	Version.Compiling = UAcRegionalScenerySubsystem::RequestGroundPipelines(
		*Material, &Surface, bInBackground ? EPSOPrecachePriority::Medium : EPSOPrecachePriority::High, /*bLumenCards=*/false);
	Version.bReady = !PipelineStateCache::IsPSOPrecachingEnabled() ||
		GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::AlwaysCreate ||
		(Version.Compiling.IsEmpty() && UAcRegionalScenerySubsystem::HasGroundShaders(*Material));
	UE_LOG(LogAcWorldStream, Verbose, TEXT("[dry-ground] %s asked for%s%s"), *Material->GetName(),
		bInBackground ? TEXT(" in the background") : TEXT(""), Version.bReady ? TEXT(", ready") : TEXT(""));
}

void FAcDryGround::Poll(FVersion& Version, const UStaticMeshComponent& Surface)
{
	UMaterialInterface* Material = Version.Material.Get();
	if (!Material || !Version.bAsked || Version.bReady || AcUtil::CountCompiling(Version.Compiling) > 0 ||
		!UAcRegionalScenerySubsystem::HasGroundShaders(*Material))
	{
		return;
	}
	// Asked again until nothing compiles: the first answer may name only the gathering of the pipelines.
	Version.Compiling = UAcRegionalScenerySubsystem::RequestGroundPipelines(*Material, &Surface,
		Version.bInBackground ? EPSOPrecachePriority::Medium : EPSOPrecachePriority::High, /*bLumenCards=*/false);
	Version.bReady = Version.Compiling.IsEmpty();
	UE_CLOG(Version.bReady, LogAcWorldStream, Verbose, TEXT("[dry-ground] %s ready"), *Material->GetName());
}

FAcDryGround::FVersion& FAcDryGround::ChooseVersion(const FBlock& Block, FGround& Ground, UStaticMeshComponent& Surface)
{
	if (!Ground.Dry.Material.IsValid() || !IsEnabled())
	{
		Ask(Ground.Water, Surface, /*bInBackground=*/false);
		return Ground.Water;
	}
	// Never the dry one meanwhile: without the bank's water a dark band shows along the shore.
	if (Block.bWet)
	{
		Ask(Ground.Water, Surface, /*bInBackground=*/false);
		return Ground.Water;
	}
	if (!Ground.Dry.bReady && !NeedWater.Contains(Ground.Path))
	{
		Ask(Ground.Dry, Surface, /*bInBackground=*/false);
	}
	if (Ground.Dry.bReady || (Ground.Dry.bAsked && !Ground.Dry.bInBackground && !Ground.Water.bReady))
	{
		return Ground.Dry;
	}
	Ask(Ground.Water, Surface, /*bInBackground=*/false);
	return Ground.Water;
}

UMaterialInterface* FAcDryGround::Choose(UMeshComponent& Surface, UMaterialInstanceDynamic& Full)
{
	const FBlock* Block = Blocks.Find(&Surface);
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(&Surface);
	if (!Block || !Mesh || !Full.Parent)
	{
		return Full.Parent;
	}
	FVersion& Version = ChooseVersion(*Block, FindGround(*Full.Parent, *Mesh), *Mesh);
	// In a package a version still compiling can be bound: the engine makes no proxy of a block until its pipelines are
	// there (r.PSOPrecache.ProxyCreationStrategy 1), as for the full ground.
#if WITH_EDITOR
	// In the editor a block keeps the ground it shows until its next one is ready (IsGroundMaterialReady); Update moves it.
	const UMaterialInstanceDynamic* Worn = Cast<UMaterialInstanceDynamic>(Surface.GetMaterial(DrawnSlot));
	if (!Version.bReady && Worn)
	{
		return nullptr;
	}
#endif
	return Version.Material.Get();
}

UMaterialInterface* FAcDryGround::FindShared(const UMeshComponent& Surface) const
{
	const FBlock* Block = Blocks.Find(const_cast<UMeshComponent*>(&Surface));
	UMaterialInterface* Drawn = Block && !Block->bWet ? Surface.GetMaterial(DrawnSlot) : nullptr;
	return Drawn ? Drawn : Surface.GetMaterial(0);
}

void FAcDryGround::Swap(UStaticMeshComponent& Surface, UMaterialInstanceDynamic& Full, UMaterialInterface& Parent)
{
	UMaterialInstanceDynamic* Worn = &Full;
	if (Full.Parent != &Parent)
	{
		Worn = UMaterialInstanceDynamic::Create(&Parent, Full.GetOuter());
		Worn->CopyMaterialUniformParameters(&Full);
	}
	Surface.SetMaterial(DrawnSlot, Worn);
}

void FAcDryGround::Update(const FVector& Camera, double NowSeconds)
{
	if (Blocks.IsEmpty())
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(AcDryGroundUpdate);
	for (auto It = Grounds.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
		else if (const UStaticMeshComponent* Surface = It.Value()->Surface.Get())
		{
			Poll(It.Value()->Water, *Surface);
			Poll(It.Value()->Dry, *Surface);
		}
	}
	const bool bAll = IsEnabled() != bWasEnabled;
	bool bAllReady = true;
	const bool bFill = IsFillEnabled();
	const bool bIdle = bFill && !FAcOtherPipelinesHold::IsHeld() && PipelineStateCache::NumActivePrecacheRequests() == 0;
	UStaticMeshComponent* Farthest = nullptr;
	FVersion* FarthestVersion = nullptr;
	double FarthestDistance = -1.0;
	FGround* Fill = nullptr;
	FIntVector Counts = FIntVector::ZeroValue; // dry, with water code, still to change
	for (auto It = Blocks.CreateIterator(); It; ++It)
	{
		UStaticMeshComponent* Surface = Cast<UStaticMeshComponent>(It.Key().Get());
		if (!Surface)
		{
			It.RemoveCurrent();
			continue;
		}
		const UMaterialInstanceDynamic* Full = Cast<UMaterialInstanceDynamic>(Surface->GetMaterial(0));
		const UMaterialInstanceDynamic* Worn = Cast<UMaterialInstanceDynamic>(Surface->GetMaterial(DrawnSlot));
		if (!Full || !Full->Parent || !Worn)
		{
			continue;
		}
		FGround& Ground = FindGround(*Full->Parent, *Surface);
		FVersion& Wanted = ChooseVersion(It.Value(), Ground, *Surface);
		const bool bWearsDry = Worn->Parent && Worn->Parent == Ground.Dry.Material.Get();
		++(bWearsDry ? Counts.X : Counts.Y);
		if (bIdle && !Fill && !It.Value().bWet && Ground.Dry.Material.IsValid() && !Ground.Dry.bAsked)
		{
			Fill = &Ground;
		}
		if (Worn->Parent == Wanted.Material.Get())
		{
			continue;
		}
		// Without the background step a block keeps the water version it stands with.
		if (&Wanted == &Ground.Dry && Worn->Parent == Full->Parent && Ground.Water.bReady && !bFill && !bAll)
		{
			continue;
		}
		++Counts.Z;
		// A block in Lumen's scene also waits for the pipelines of its cards.
		const auto CanWear = [this, Surface, &Wanted]()
		{
			return !Surface->bAffectDynamicIndirectLighting || Scenery.GetGroundCards().Prepare(*Wanted.Material, *Surface);
		};
		if (bAll)
		{
			const bool bReady = Wanted.bReady && CanWear();
			bAllReady &= bReady;
			if (bReady)
			{
				Swap(*Surface, *CastChecked<UMaterialInstanceDynamic>(Surface->GetMaterial(0)), *Wanted.Material);
			}
			continue;
		}
		const double Distance = FAcGroundCards::FindDistanceSquared(*Surface, Camera);
		if (Wanted.bReady && Distance > FarthestDistance && CanWear())
		{
			Farthest = Surface;
			FarthestVersion = &Wanted;
			FarthestDistance = Distance;
		}
	}
	bWasEnabled = bAll && !bAllReady ? bWasEnabled : IsEnabled();
	if (Fill)
	{
		Ask(Fill->Dry, *Fill->Surface, /*bInBackground=*/true);
	}
	// The farthest first, so what is underfoot comes last.
	if (Farthest && NowSeconds - SwappedSeconds >= SwapSeconds)
	{
		SwappedSeconds = NowSeconds;
		Swap(*Farthest, *CastChecked<UMaterialInstanceDynamic>(Farthest->GetMaterial(0)), *FarthestVersion->Material);
	}
	if (Counts != Logged && NowSeconds - LoggedSeconds > 1.0)
	{
		Logged = Counts;
		LoggedSeconds = NowSeconds;
		UE_LOG(LogAcWorldStream, Log, TEXT("[dry-ground] %d blocks dry, %d with water code, %d to change"), Counts.X, Counts.Y, Counts.Z);
	}
}
