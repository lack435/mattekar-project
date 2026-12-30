#include "AcDungeonDressing.h"
#include "AcDrudgeArmory.h"

#include "AcBridgeLog.h"
#include "AcDrudgeCitadel.h"
#include "AcDrudgeGallery.h"
#include "AcDrudgeHall.h"
#include "AcDrudgePassageFit.h"
#include "AcDungeonArch.h"
#include "AcDungeonGenerationService.h"
#include "AcDungeonFrame.h"
#include "AcDungeonRecipe.h"
#include "AcDungeonRecipeFamily.h"
#include "AcEarthTunnel.h"
#include "AcExcavatedPassage.h"
#include "AcEarthDoorReducer.h"
#include "AcMossDungeon.h"
#include "AcOlthoiHive.h"
#include "AcOlthoiWideRooms.h"
#include "AcFurnishedChamber.h"
#include "AcHoltburgDetailMesh.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcWorldStreamerTypes.h"
#include "AssetRegistry/AssetData.h"
#include "Async/Async.h"
#include "Components/StaticMeshComponent.h"
#include "CoreGlobals.h"
#include "Engine/StaticMesh.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Misc/OutputDevice.h"
#include "HAL/IConsoleManager.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/IAssetRegistry.h"

// Every saved recipe below here is a recipe family (docs/dungeon-generation.md "Recipes"); the folder is always cooked.
static const TCHAR* RecipeRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons");

// Keep every room with this wall on its retail dressing and lighting until the grey masonry set is fitted.
// This applies across dungeons and recipe families. Follow the room's open bays because floors and upper
// pieces can share the Tomb palette even where the room's walls belong to the grey set.
bool UAcDungeonDressing::RoomUsesGreyMasonry(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	constexpr uint32 GreyWall = 0x08000175;
	TArray<const FAcEnvCell*, TInlineAllocator<16>> Pending{ &Cell };
	TSet<const FAcEnvCell*> Visited{ &Cell };
	while (!Pending.IsEmpty())
	{
		const FAcEnvCell& Bay = *Pending.Pop(EAllowShrinking::No);
		if (Bay.Surfaces.Contains(GreyWall) && (Bay.Patches.IsEmpty() ||
			Bay.Patches.ContainsByPredicate([&Bay, GreyWall](const FAcEnvCellPatch& Patch)
			{
				return FMath::Abs(Patch.Normal.Z) < 0.7 && Bay.Surfaces.IsValidIndex(Patch.Slot) &&
					Bay.Surfaces[Patch.Slot] == GreyWall;
			})))
		{
			return true;
		}
		for (const FAcEnvCellPortal& Portal : Bay.Portals)
		{
			if (!Portal.bHasBounds || Portal.OtherCell == 0xffff)
			{
				continue;
			}
			const FAcEnvCell* Neighbor = FindCell(Portal.OtherCell);
			if (!Neighbor || Visited.Contains(Neighbor))
			{
				continue;
			}
			const FVector Extent = Portal.Max - Portal.Min;
			const bool bSameTile = (Bay.ShapeKey >> 16) == (Neighbor->ShapeKey >> 16) &&
				Bay.AcPos.Equals(Neighbor->AcPos, 0.01) && Bay.AcRot.Equals(Neighbor->AcRot, 0.001);
			if (bSameTile || Extent.Z < 0.05 || Extent.SizeSquared2D() >= FMath::Square(9.9))
			{
				Visited.Add(Neighbor);
				Pending.Add(Neighbor);
			}
		}
	}
	return false;
}

bool UAcDungeonDressing::IsDressed(const FAcEnvCell& Cell) const
{
	if (AcDungeonFrame::FindKit(RecipeKits, Cell)) { return true; }
	return Cell.Surfaces.ContainsByPredicate([this](uint32 Surface) { return FindWallKit(Surface) != nullptr; }) || AcDungeonArch::IsStyled(Cell) || AcEarthTunnel::IsStyled(Cell) ||
		AcDrudgeCitadel::IsStyled(Cell) || AcDrudgeGallery::IsStyled(Cell) || AcDrudgeHall::StyledSlots(Cell) || AcDrudgeHall::CitadelPanels(Cell).Slots ||
		AcSanctuaryDungeon::StyledSlots(Cell) || AcMossDungeon::StyledSlots(Cell) || AcOlthoiHive::IsStyled(Cell) || Cell.Regions.ContainsByPredicate([this, &Cell](const FAcEnvCellRegion& Region) { return FindRegionKit(Cell, Region) != nullptr; });
}

void UAcDungeonDressing::Initialize(UAcWorldStreamer& InStreamer)
{
	Streamer = &InStreamer;
	TWeakObjectPtr<UAcDungeonDressing> WeakThis(this);
	const auto Redress = [WeakThis](UStaticMeshComponent& Shell, uint32 FullCellId, const TMap<FName, int32>& Slots)
	{
		UAcDungeonDressing* This = WeakThis.Get();
		const UAcWorldStreamer* Source = This ? This->Streamer.Get() : nullptr;
		const FAcEnvCell* Cell = Source ? Source->FindEnvCellData(FullCellId) : nullptr;
		if (!Cell) { return; }
		This->DressCell(Shell, *Cell, FullCellId, Slots, [Source, FullCellId](uint16 Other)
		{
			return Source->FindEnvCellData((FullCellId & 0xFFFF0000u) | Other);
		});
	};
	FamilyBlocks = MakeShared<FAcDungeonBlockSource>();
	// The families in claim order.
	UAcDungeonGenerationService* OlthoiWideRooms = GeneratedFamilies.Add_GetRef(NewObject<UAcDungeonGenerationService>(this));
	OlthoiWideRooms->Initialize(InStreamer, MakeUnique<FAcOlthoiWideRoomFamily>(), FamilyBlocks);
	GeneratedFamilies.Add_GetRef(NewObject<UAcDungeonGenerationService>(this))->Initialize(InStreamer, MakeUnique<FAcExcavatedPassage>(), FamilyBlocks);
	// The recipe families (docs/dungeon-generation.md "Recipes"): every saved UAcDungeonRecipe, one generic family each.
	RecipePaths = FindRecipes();
	for (const FSoftObjectPath& Path : RecipePaths)
	{
		GeneratedFamilies.Add_GetRef(NewObject<UAcDungeonGenerationService>(this))->Initialize(InStreamer, MakeUnique<FAcDungeonRecipeFamily>(Path), FamilyBlocks);
	}
	LoadRecipeKits();
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { Family->SetRedress(Redress); }
#if WITH_EDITOR
	RecipeEditHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UAcDungeonDressing::OnRecipeEdited);
#endif
}

bool UAcDungeonDressing::ReloadGenerated(const FString& Name)
{
	bool bFound = false;
	for (UAcDungeonGenerationService* Family : GeneratedFamilies)
	{
		if (Name == TEXT("all") || Name == Family->GetFamilyName())
		{
			Family->Regenerate();
			bFound = true;
		}
	}
	if (!bFound) { return false; }
	// A recipe edit can change the finish or ceiling the kits lay too.
	LoadRecipeKits();
	UE_LOG(LogAcWorldStream, Log, TEXT("DungeonGeneration: regenerating %s; rebuilding the streamed cells"), *Name);
	if (Streamer) { Streamer->RebuildEnvCells(); }
	return true;
}

// ac.DungeonRecipeReload [name|all]: regenerate a family in every running world's dressing, as an edit does in
// the editor. A packaged build has it too, e.g. to time a regeneration.
static void ReloadDungeonRecipe(const TArray<FString>& Arguments, FOutputDevice& Output)
{
	const FString Name = Arguments.IsEmpty() ? FString(TEXT("all")) : Arguments[0];
	int32 Reloaded = 0;
	for (TObjectIterator<UAcDungeonDressing> It; It; ++It)
	{
		Reloaded += It->ReloadGenerated(Name) ? 1 : 0;
	}
	Output.Logf(TEXT("DungeonRecipeReload %s: %d dressing(s) regenerated"), *Name, Reloaded);
}

static FAutoConsoleCommandWithArgsAndOutputDevice GDungeonRecipeReload(
	TEXT("ac.DungeonRecipeReload"),
	TEXT("Regenerate a generated dungeon family (its log name, e.g. AcademyCorridors; default all) and rebuild the streamed cells (#4449)."),
	FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic(&ReloadDungeonRecipe));

#if WITH_EDITOR
void UAcDungeonDressing::OnRecipeEdited(UObject* Object, FPropertyChangedEvent& Event)
{
	// A recipe family logs under its asset's name without the DA_ prefix (FAcDungeonRecipeFamily).
	if (const UAcDungeonRecipe* Recipe = Cast<UAcDungeonRecipe>(Object))
	{
		FString Name = Recipe->GetName();
		Name.RemoveFromStart(TEXT("DA_"));
		EditedRecipes.Add(Name);
	}
}
#endif

TArray<FSoftObjectPath> UAcDungeonDressing::FindRecipes()
{
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	// A packaged build reads its cooked registry, which can still be loading.
	Registry.WaitForPremadeAssetRegistry();
#if WITH_EDITOR
	// Uncooked, the registry may still be gathering, or under -game not have started, which IsLoadingAssets does not say.
	// Scanning a folder it already has costs little.
	Registry.ScanPathsSynchronous({RecipeRoot});
#endif
	FARFilter Filter;
	Filter.PackagePaths.Add(FName(RecipeRoot));
	Filter.bRecursivePaths = true;
	Filter.ClassPaths.Add(UAcDungeonRecipe::StaticClass()->GetClassPathName());
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	TArray<FSoftObjectPath> Paths;
	for (const FAssetData& Asset : Assets) { Paths.Add(Asset.GetSoftObjectPath()); }
	// Path order is the claim order between recipes.
	Paths.Sort([](const FSoftObjectPath& A, const FSoftObjectPath& B) { return A.ToString() < B.ToString(); });
	return Paths;
}

void UAcDungeonDressing::LoadRecipeKits()
{
	// A recipe is a small data asset (its art is soft), so it loads at once; the kits' art loads async.
	RecipeKits.Reset();
	TArray<FSoftObjectPath> Art;
	TArray<FString> Names;
	for (const FSoftObjectPath& Path : RecipePaths)
	{
		const UAcDungeonRecipe* Recipe = Cast<UAcDungeonRecipe>(Path.TryLoad());
		if (!Recipe)
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("DungeonDressing: recipe %s did not load"), *Path.ToString());
			continue;
		}
		FAcDungeonRecipeKit& Kit = RecipeKits.Add_GetRef(Recipe->Kit());
		for (const FSoftObjectPath& Piece : Kit.Paths()) { Art.AddUnique(Piece); }
		Names.Add(Kit.Name);
	}
	RecipeKitLoad = Art.IsEmpty() ? nullptr : UAssetManager::GetStreamableManager().RequestAsyncLoad(Art, FStreamableDelegate());
	UE_LOG(LogAcWorldStream, Log, TEXT("DungeonDressing: %d recipe(s): %s"), RecipeKits.Num(), *FString::Join(Names, TEXT(", ")));
	// The recipes' finish rooms join the slot table; the streamed rooms regroup on the table as it is now.
	TArray<FAcLightRoom> Rooms;
	for (const FAcDungeonRecipeKit& Kit : RecipeKits)
	{
		if (Kit.Lighting) { Rooms.Append(AcDungeonLightRules::FinishRooms(*Kit.Lighting)); }
	}
	FAcPrefabLightTable::SetRecipeRooms(MoveTemp(Rooms));
	UAcWorldStreamer::OnAnyPrefabLightTableChanged();
}

TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>> UAcDungeonDressing::GetLightRules() const
{
	TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>> Rules;
	for (const FAcDungeonRecipeKit& Kit : RecipeKits)
	{
		if (Kit.Lighting) { Rules.Add(Kit.Lighting); }
	}
	return Rules;
}

bool UAcDungeonDressing::AreRecipeKitsLoaded() const
{
	return !RecipeKitLoad.IsValid() || RecipeKitLoad->HasLoadCompleted() || RecipeKitLoad->WasCanceled();
}

const FAcDungeonRecipeKit* UAcDungeonDressing::FindWallKit(uint32 Surface) const
{
	return RecipeKits.FindByPredicate([Surface](const FAcDungeonRecipeKit& Kit) { return !Kit.WallFinish.IsNull() && Kit.WallSurfaces.Contains(Surface); });
}

bool UAcDungeonDressing::HasGeneratedFit(uint32 FullCellId) const
{
	return GeneratedFamilies.ContainsByPredicate([FullCellId](const UAcDungeonGenerationService* Family) { return Family->HasFit(FullCellId); });
}

bool UAcDungeonDressing::IsAwaitingGeneratedFit(uint32 FullCellId)
{
	// Ask every family: asking starts the block's generation.
	bool bAwaiting = false;
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { bAwaiting |= Family->IsAwaiting(FullCellId); }
	return bAwaiting;
}

void UAcDungeonDressing::Reset()
{
	PassageFits.Reset();
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { Family->Reset(); }
	if (FamilyBlocks) { FamilyBlocks->Reset(); }
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(RecipeEditHandle);
	EditedRecipes.Reset();
#endif
	RecipeKitLoad.Reset();
	ForgetShapeMeshes();
}

void UAcDungeonDressing::Hibernate()
{
	PassageFits.Reset();
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { Family->Reset(); }
	if (FamilyBlocks) { FamilyBlocks->Reset(); }
	RecipeKitLoad.Reset();
	ForgetShapeMeshes();
	MossMaterials.Reset();
	MossFern = nullptr;
	bMossRead = false;
	SanctuaryMaterials.Reset();
	SanctuaryHidden = nullptr;
	bSanctuaryRead = false;
	DrudgeHallDonor = nullptr;
	bDrudgeHallRead = false;
}

void UAcDungeonDressing::Wake()
{
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { Family->Regenerate(); }
	LoadRecipeKits();
}

bool UAcDungeonDressing::EnsurePassageFit(const FAcEnvCell& Cell, uint32 FullCellId, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	TArray<FString> Names = AcDrudgeArmory::Meshes(Cell, FindCell);
	if (Names.IsEmpty())
	{
		Names = AcDrudgePassageFit::LiningMeshes(Cell, FindCell);
		if (!Names.IsEmpty() && Cell.Statics.ContainsByPredicate([](const FAcScenePlacement& Placement)
		{
			return Placement.ModelId == AcDrudgeCitadel::DoorFrameSetup;
		}))
		{
			Names.Add(TEXT("door_frame"));
		}
		if (AcDrudgePassageFit::ForkPostQuarter(Cell, FindCell) != INDEX_NONE) { Names.Add(TEXT("passage_end_posts")); }
	}
	bool bReady = true;
	if (Names.IsEmpty() && AcDrudgeHall::CitadelPanels(Cell).Slots && Streamer)
	{
		return Streamer->EnsureTownDecorationSet(AcTownDecorationAssets::ESet::DrudgeCitadel, FullCellId >> 16);
	}
	for (const FString& Name : Names)
	{
		TSharedPtr<FStreamableHandle>* Handle = PassageFits.Find(Name);
		if (!Handle)
		{
			const FSoftObjectPath Path = AcTownDecorationAssets::ObjectPath(FString(AcDrudgeCitadel::AssetRoot) + TEXT("SM_") + Name);
			Handle = &PassageFits.Add(Name, UAssetManager::GetStreamableManager().RequestAsyncLoad(Path, FStreamableDelegate()));
		}
		bReady &= !Handle->IsValid() || (*Handle)->HasLoadCompleted() || (*Handle)->WasCanceled();
	}
	return bReady;
}

void UAcDungeonDressing::DressCell(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId,
	const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (RoomUsesGreyMasonry(Cell, FindCell))
	{
		return;
	}
	// In claim order: a cell of a block still generating a family's dressing waits, native, for that fit
	// (the family dresses it again, all of DressCell, once the block is ready); a family whose fit binds
	// the cell dresses it, so a later family never postpones an earlier one's claim. A family that owns
	// its cells ends here; a recipe family dresses alongside the kits (finish, ceilings, arches, rooms).
	for (UAcDungeonGenerationService* Family : GeneratedFamilies)
	{
		if (Family->Defer(Shell, FullCellId, Slots)) { return; }
		if (Family->HasFit(FullCellId))
		{
			Family->Dress(Shell, Cell, FullCellId, Slots, FindCell);
			if (Family->OwnsCell()) { return; }
			break;
		}
	}
	if (AcOlthoiHive::IsStyled(Cell)) { AcOlthoiHive::Attach(Shell,Cell,Slots,FindCell); return; }
	if (AcDrudgeCitadel::IsStyled(Cell))
	{
		if (AcDrudgeCitadel::Attach(Shell, Cell, FindCell) || (!AcDrudgeArmory::IsCandidate(Cell) && !AcDrudgeHall::CitadelPanels(Cell).Slots))
		{
			return;
		}
	}
	// The gallery overlay shares its native shell with the hall floor and wall dressing.
	const bool bGallery = AcDrudgeGallery::IsStyled(Cell);
	if (bGallery)
	{
		AcDrudgeGallery::Attach(Shell, Cell, FindCell);
	}
	if ((AcDrudgeHall::StyledSlots(Cell) && AcDrudgeHall::MatchesSurroundings(Cell, FindCell)) || AcDrudgeHall::CitadelPanels(Cell).Slots)
	{
		DressDrudgeHall(Shell, Cell);
		return;
	}
	if (bGallery) { return; }
	if (AcMossDungeon::StyledSlots(Cell))
	{
		DressMoss(Shell, Cell, Slots, FindCell);
		return;
	}
	if (AcSanctuaryDungeon::StyledSlots(Cell))
	{
		DressSanctuary(Shell, Cell, Slots);
		return;
	}
	if (AcEarthTunnel::IsStyled(Cell))
	{
		if (AcEarthTunnel::Attach(Shell, Cell, Slots, FindCell) || !AcEarthDoorReducer::IsCandidate(Cell))
		{
			return;
		}
		// Reducer prefetch is a finish-only candidate. An unrecognized native
		// profile must still reach any existing generic room treatment below.
	}
	// The streamer holds a dressed cell until the chamber set has loaded (EnsureDungeonCellAssets).
	if (!IsDressed(Cell) || !AreRecipeKitsLoaded() ||
		(Streamer && !Streamer->EnsureTownDecorationSet(AcTownDecorationAssets::ESet::FurnishedChamber, FullCellId >> 16)))
	{
		return;
	}
	if (Shell.ComponentHasTag(AcFurnishedChamber::RoomTag))
	{
		DressCeilings(Shell, Cell, Slots);
		return;
	}
	if (const FAcDungeonRecipeKit* Frame = AcDungeonFrame::FindKit(RecipeKits, Cell);
		Frame && AcDungeonFrame::MatchesStack(*Frame, Cell, FindCell))
	{
		AcDungeonFrame::Attach(*Frame, Shell, Cell, FullCellId, Slots, FindCell);
		return;
	}
	// Surface ownership is first-wins. The complete arch claims its skin before the
	// general wall finish, so a styled shoulder cannot uncover the old facets again.
	AcDungeonArch::Attach(Shell, Cell, Slots);
	DressCeilings(Shell, Cell, Slots);
	// A recipe's wall surfaces take its finish: the courses' bedding band sits in front of it.
	for (const TPair<FName, int32>& Slot : Slots)
	{
		const int32 MaterialIndex = Shell.GetMaterialIndex(Slot.Key);
		if (MaterialIndex == INDEX_NONE || !Cell.Surfaces.IsValidIndex(Slot.Value))
		{
			continue;
		}
		if (const FAcDungeonRecipeKit* Kit = FindWallKit(Cell.Surfaces[Slot.Value]))
		{
			if (UMaterialInterface* Material = Cast<UMaterialInterface>(Kit->WallFinish.ResolveObject()))
			{
				UAcHoltburgPresentationComponent::AddSurface(Shell, MaterialIndex, Material);
			}
		}
	}
}

void UAcDungeonDressing::Maintain(const TSet<uint32>& DesiredEnvCells)
{
#if WITH_EDITOR
	// The recipe script sets several fields at once: one regeneration for all of them.
	for (const FString& Name : EditedRecipes) { ReloadGenerated(Name); }
	EditedRecipes.Reset();
#endif
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { Family->Maintain(); }
	if (FamilyBlocks) { FamilyBlocks->Release([this](uint32 Word) { return HaveFamiliesStarted(Word); }); }
	ReleaseUnused(DesiredEnvCells);
}

void UAcDungeonDressing::ReleaseUnused(const TSet<uint32>& DesiredEnvCells)
{
	const double Now = FPlatformTime::Seconds();
	if (Now < NextReleaseCheck) { return; }
	NextReleaseCheck = Now + 1.0;
	ReleaseUnworn(Now);
	if (GeneratedFamilies.IsEmpty() || !Streamer) { return; }
	TSet<uint32> Streamed;
	for (const uint32 FullId : DesiredEnvCells) { Streamed.Add(FullId >> 16); }
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Built : Streamer->State().EnvCellActors) { Streamed.Add(Built.Key >> 16); }
	for (const TPair<uint32, FAcPendingEnvCellBuild>& Building : Streamer->State().PendingEnvCellBuilds) { Streamed.Add(Building.Key >> 16); }
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { Family->ReleaseUnused(Streamed, Now); }
}

// A moss or hall mesh takes a worker up to seconds to rebuild, which can show as rooms dressing late. Long
// enough for a trip to town and back to the same dungeon.
static constexpr double UnwornMeshSeconds = 600.0;

void UAcDungeonDressing::NoteWorn(UStaticMesh& Mesh, UStaticMeshComponent* Shell)
{
	FWornMesh& Worn = WornMeshes.FindOrAdd(&Mesh);
	Worn.LastWornSeconds = FPlatformTime::Seconds();
	if (Shell) { Worn.Shells.AddUnique(Shell); }
}

int32 UAcDungeonDressing::ReleaseUnworn(double Now)
{
	TSet<TObjectKey<UStaticMesh>> Unworn;
	for (auto It = WornMeshes.CreateIterator(); It; ++It)
	{
		FWornMesh& Worn = It.Value();
		Worn.Shells.RemoveAllSwap([](const TWeakObjectPtr<UStaticMeshComponent>& Shell) { return !Shell.IsValid(); });
		if (!Worn.Shells.IsEmpty()) { Worn.LastWornSeconds = Now; }
		else if (Now - Worn.LastWornSeconds >= UnwornMeshSeconds)
		{
			Unworn.Add(It.Key());
			It.RemoveCurrent();
		}
	}
	if (Unworn.IsEmpty()) { return 0; }
	int32 Released = 0;
	uint64 Bytes = 0;
	const auto Release = [&Unworn, &Released, &Bytes](auto& Meshes)
	{
		for (auto It = Meshes.CreateIterator(); It; ++It)
		{
			if (UStaticMesh* Mesh = It.Value(); Mesh && Unworn.Contains(Mesh))
			{
				Bytes += Mesh->GetResourceSizeBytes(EResourceSizeMode::Exclusive);
				++Released;
				It.RemoveCurrent();
			}
		}
	};
	Release(SanctuaryMeshes);
	Release(MossMeshes);
	Release(DrudgeHallMeshes);
	UE_LOG(LogAcWorldStream, Log, TEXT("Dungeon dressing: released %d unworn room meshes, %.0f MB"),
		Released, static_cast<double>(Bytes) / (1024.0 * 1024.0));
	return Released;
}

void UAcDungeonDressing::FinishBuilt(const FVector& PlayerLocation, bool bCovered)
{
	// The families share one frame's time: take turns at being first, so a busy one cannot keep it from the others.
	const int32 Count = GeneratedFamilies.Num();
	for (int32 Turn = 0; Turn < Count; ++Turn)
	{
		GeneratedFamilies[static_cast<int32>((GFrameCounter + Turn) % Count)]->FinishBuilt(PlayerLocation, bCovered);
	}
}

void UAcDungeonDressing::PrepareBlock(uint32 LandblockWord)
{
	if (!HaveFamiliesStarted(LandblockWord) && FamilyBlocks && Streamer) { FamilyBlocks->Prepare(*Streamer, LandblockWord); }
}

bool UAcDungeonDressing::HaveFamiliesStarted(uint32 LandblockWord) const
{
	return !GeneratedFamilies.ContainsByPredicate([LandblockWord](const UAcDungeonGenerationService* Family)
	{
		return !Family->HasStarted(LandblockWord);
	});
}

void UAcDungeonDressing::ForgetPreparedBlock(uint32 LandblockWord)
{
	if (FamilyBlocks) { FamilyBlocks->Forget(LandblockWord); }
}

void UAcDungeonDressing::ForgetRooms()
{
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { Family->ForgetGenerated(); }
	if (FamilyBlocks) { FamilyBlocks->Reset(); }
	ForgetShapeMeshes();
}

void UAcDungeonDressing::ForgetShapeMeshes()
{
	PendingSanctuary.Reset();
	PendingMoss.Reset();
	PendingDrudgeHall.Reset();
	SanctuaryMeshes.Reset();
	MossMeshes.Reset();
	DrudgeHallMeshes.Reset();
	WornMeshes.Reset();
	++RegionGeneration;
}

void UAcDungeonDressing::Prefetch(uint32 LandblockWord)
{
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { Family->Prefetch(LandblockWord); }
}

bool UAcDungeonDressing::IsLandblockReady(uint32 LandblockWord)
{
	// Ask every family: asking starts the block and runs its hold budget.
	bool bReady = true;
	for (UAcDungeonGenerationService* Family : GeneratedFamilies) { bReady &= Family->IsReady(LandblockWord); }
	return bReady;
}

#if WITH_EDITOR
bool UAcDungeonDressing::IsLandblockSettled(uint32 LandblockWord) const
{
	if (!PendingDrudgeHall.IsEmpty() || !PendingSanctuary.IsEmpty() || !PendingMoss.IsEmpty())
	{
		return false;
	}
	for (const UAcDungeonGenerationService* Family : GeneratedFamilies)
	{
		if (!Family->IsSettled(LandblockWord & 0xFFFFu))
		{
			return false;
		}
	}
	return true;
}
#endif
