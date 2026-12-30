// ac.SceneryAmbientAudit [radius=<m>] [out=<file>]: scenery and static primitives around the player
// (generated scenery batches, landblock and cell statics, the pieces presentation owners add to them, biome
// ground cover and regional scenery), with its setup, mesh, lighting channels, ambient receiver and every material
// slot, and the mismatches AcSceneryAmbientAudit::Classify finds. Writes JSON and logs a short summary; changes
// nothing (docs/asset-pipeline.md "Ambient channel audit").

#include "AcSceneryAmbientAudit.h"

#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcLightingController.h"
#include "AcParticlePresentation.h"
#include "AcSeasonAssets.h"
#include "AcSeasonDomain.h"
#include "AcWallArtAmbient.h"
#include "AcWorldStreamerHelpers.h"
#include "MaterialShared.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace AcSceneryAmbientAudit
{
	const TCHAR* KindName(EKind Kind)
	{
		switch (Kind)
		{
		case EKind::Scenery: return TEXT("scenery");
		case EKind::Static: return TEXT("static");
		case EKind::Piece: return TEXT("piece");
		case EKind::GroundCover: return TEXT("ground_cover");
		case EKind::Regional: return TEXT("regional");
		}
		return TEXT("unknown");
	}

	const TCHAR* ReceiverName(uint32 ChannelMask)
	{
		switch (AcDungeonAmbientChannels::ReceiverFor(ChannelMask))
		{
		case AcDungeonAmbientChannels::EReceiver::Native: return TEXT("native");
		case AcDungeonAmbientChannels::EReceiver::Architecture: return TEXT("architecture");
		case AcDungeonAmbientChannels::EReceiver::Prop: return TEXT("prop");
		case AcDungeonAmbientChannels::EReceiver::Occupant: return TEXT("occupant");
		}
		return TEXT("unknown");
	}

	bool IsRemasteredPath(const FString& Path)
	{
		return Path.StartsWith(TEXT("/Game/Mattekar/"));
	}

	bool IsRetailMaterial(const FSlot& Slot)
	{
		if (Slot.SourceMaterial.IsEmpty())
		{
			return false;
		}
		if (!IsRemasteredPath(Slot.SourceMaterial))
		{
			return true;
		}
		const FString Name = FPackageName::ObjectPathToObjectName(Slot.SourceMaterial);
		return Name.StartsWith(TEXT("MI_AcSurfaceRuntime")) || Name.StartsWith(TEXT("M_AcSurfaceRuntime")) ||
			Name.StartsWith(TEXT("M_RuntimeContent"));
	}

	bool IsRemasteredArt(const FString& Mesh, const TArray<FSlot>& Slots)
	{
		if (IsRemasteredPath(Mesh))
		{
			return true;
		}
		bool bAnyLit = false;
		for (const FSlot& Slot : Slots)
		{
			if (Slot.bUnlit || Slot.SourceMaterial.IsEmpty())
			{
				continue;
			}
			if (IsRetailMaterial(Slot))
			{
				return false;
			}
			bAnyLit = true;
		}
		return bAnyLit;
	}

	static bool IsLit(const TArray<FSlot>& Slots)
	{
		return Slots.IsEmpty() || Slots.ContainsByPredicate([](const FSlot& Slot) { return !Slot.bUnlit; });
	}

	// The source and its fitted replacement form the room's flight, including
	// the short extension where two placements overlap.
	static bool IsNativeStair(const FEntry& Entry)
	{
		return Entry.DungeonPlacement == EDungeonPlacement::Static && Entry.SourceModel == 0x020003C4 &&
			(Entry.Kind == EKind::Static || Entry.Kind == EKind::Piece);
	}

	TArray<FString> Classify(const FEntry& Entry)
	{
		TArray<FString> Flags;
		if (!Entry.bVisible)
		{
			return Flags;
		}
		using AcDungeonAmbientChannels::EReceiver;
		const EReceiver Receiver = AcDungeonAmbientChannels::ReceiverFor(Entry.ChannelMask);
		// A placed static (or a piece standing in for one) may be a structure, which takes the architecture share.
		const bool bMayBeStructure = Entry.Kind == EKind::Static || Entry.Kind == EKind::Piece;
		const auto Fits = [&](bool bRemasteredArt)
		{
			if (!bRemasteredArt)
			{
				return Receiver != EReceiver::Prop;
			}
			if (bMayBeStructure && Entry.DungeonPlacement != EDungeonPlacement::None)
			{
				if (IsNativeStair(Entry)) { return Receiver == EReceiver::Native; }
				const EReceiver Expected = Entry.DungeonPlacement == EDungeonPlacement::Architecture
					? EReceiver::Architecture : AcWallArtAmbient::IndoorReceiver(Entry.SourceModel);
				return Receiver == Expected;
			}
			return Receiver == EReceiver::Prop || (bMayBeStructure && Receiver == EReceiver::Architecture) ||
				(Entry.bOutdoorBanner && Receiver == EReceiver::Native);
		};
		const bool bCheckReceiver = IsLit(Entry.Slots) && !Entry.bSeasonRelit;
		const bool bRemastered = IsRemasteredArt(Entry.Mesh, Entry.Slots);
		const bool bFitsNow = !bCheckReceiver || Fits(bRemastered);
		if (!bFitsNow)
		{
			Flags.Add(!bRemastered ? TEXT("retail_on_prop") : TEXT("remastered_not_prop"));
		}
		if (IsRemasteredPath(Entry.Mesh) && Entry.Slots.ContainsByPredicate(&IsRetailMaterial))
		{
			Flags.Add(TEXT("retail_material"));
		}
		for (const FSeasonAlternate& Alternate : Entry.Alternates)
		{
			const FString Prefix = TEXT("season_") + Alternate.Season.ToLower() + TEXT("_");
			if (Alternate.Mesh.IsEmpty())
			{
				Flags.Add(Prefix + TEXT("missing"));
				continue;
			}
			// The swap keeps the component's channels: does the swapped-in art still fit them?
			if (bCheckReceiver && bFitsNow && !Fits(IsRemasteredArt(Alternate.Mesh, Alternate.Slots)))
			{
				Flags.Add(Prefix + TEXT("channel"));
			}
			if (IsRemasteredPath(Alternate.Mesh) && Alternate.Slots.ContainsByPredicate(&IsRetailMaterial))
			{
				Flags.Add(Prefix + TEXT("retail_material"));
			}
		}
		return Flags;
	}

	FSlot DescribeSlot(const UMaterialInterface* Material)
	{
		FSlot Slot;
		if (!Material)
		{
			return Slot;
		}
		Slot.Material = Material->GetPathName();
		const UMaterialInterface* Source = Material;
		while (const UMaterialInstanceDynamic* Dynamic = Cast<UMaterialInstanceDynamic>(Source))
		{
			if (!Dynamic->Parent)
			{
				break;
			}
			Source = Dynamic->Parent;
		}
		Slot.SourceMaterial = Source->GetPathName();
		Slot.bUnlit = Material->GetShadingModels().IsUnlit() || IsTranslucentBlendMode(Material->GetBlendMode());
		return Slot;
	}
}


static FString SpeciesOf(const USceneComponent& Component)
{
	for (const FName& Tag : Component.ComponentTags)
	{
		const FString Text = Tag.ToString();
		if (Text.StartsWith(TEXT("species=")))
		{
			return Text.Mid(8);
		}
	}
	return FString();
}

/** The component's kind and setup, or false for a primitive the audit does not cover (terrain, occupants, effects). */
static bool ResolveKind(const UMeshComponent& Component, AcSceneryAmbientAudit::EKind& OutKind, uint32& OutSetup, FString& OutSpecies)
{
	OutSetup = AcWorldStreamerPrivate::FindSourceModel(Component);
	if (OutSetup != 0)
	{
		OutKind = Component.IsA<UInstancedStaticMeshComponent>() ? AcSceneryAmbientAudit::EKind::Scenery : AcSceneryAmbientAudit::EKind::Static;
		return true;
	}
	OutSpecies = SpeciesOf(Component);
	if (!OutSpecies.IsEmpty())
	{
		// Volcanic walls and terrain outcrops wear the landblock's terrain material: terrain, lit with it.
		if (Component.ComponentHasTag(TEXT("volcanic-wall")) || Component.ComponentHasTag(TEXT("terrain-outcrop")))
		{
			return false;
		}
		OutKind = AcSceneryAmbientAudit::EKind::GroundCover;
		return true;
	}
	const AActor* Owner = Component.GetOwner();
	if (Owner && Owner->ActorHasTag(TEXT("AcRegionalScenery")))
	{
		OutKind = AcSceneryAmbientAudit::EKind::Regional;
		return true;
	}
	// A presentation piece: the nearest source-tagged parent, else a placed static's actor root.
	for (const USceneComponent* Parent = Component.GetAttachParent(); Parent; Parent = Parent->GetAttachParent())
	{
		if (const uint32 Setup = AcWorldStreamerPrivate::FindSourceModel(*Parent))
		{
			OutKind = AcSceneryAmbientAudit::EKind::Piece;
			OutSetup = Setup;
			return true;
		}
	}
	return false;
}

static AcSceneryAmbientAudit::EDungeonPlacement DungeonPlacementOf(const UMeshComponent& Component)
{
	using AcSceneryAmbientAudit::EDungeonPlacement;
	for (const USceneComponent* Scene = &Component; Scene; Scene = Scene->GetAttachParent())
	{
		if (Scene->ComponentHasTag(AcDungeonAmbientChannels::DungeonShellTag))
		{
			return EDungeonPlacement::Architecture;
		}
		if (Scene->ComponentHasTag(AcDungeonAmbientChannels::DungeonCellTag))
		{
			return Component.ComponentHasTag(AcDungeonAmbientChannels::ArchitecturePieceTag)
				? EDungeonPlacement::Architecture : EDungeonPlacement::Static;
		}
	}
	return EDungeonPlacement::None;
}

static const TCHAR* SeasonName(EAcSeason Season)
{
	switch (Season)
	{
	case EAcSeason::Default: return TEXT("default");
	case EAcSeason::Winter: return TEXT("winter");
	case EAcSeason::Spring: return TEXT("spring");
	case EAcSeason::Autumn: return TEXT("autumn");
	}
	return TEXT("unknown");
}

static TSharedRef<FJsonObject> SlotJson(int32 Index, const FName& Name, const AcSceneryAmbientAudit::FSlot& Slot)
{
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetNumberField(TEXT("index"), Index);
	Json->SetStringField(TEXT("name"), Name.ToString());
	Json->SetStringField(TEXT("material"), Slot.Material);
	Json->SetStringField(TEXT("source_material"), Slot.SourceMaterial);
	Json->SetBoolField(TEXT("retail_material"), AcSceneryAmbientAudit::IsRetailMaterial(Slot));
	Json->SetBoolField(TEXT("unlit"), Slot.bUnlit);
	return Json;
}

/** The mesh a Winter bare-tree swap (UAcVegetationWindDomain::UpdateTree) would put on this component, and its slots. */
static bool DescribeWinterAlternate(const UStaticMeshComponent& Component, AcSceneryAmbientAudit::FSeasonAlternate& OutAlternate)
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	const FSoftObjectPath* Bare = Mesh ? AcSeasonAssets::BareTrees().Find(Mesh->GetFName()) : nullptr;
	if (!Bare)
	{
		return false;
	}
	OutAlternate.Season = TEXT("winter");
	const UStaticMesh* Target = Cast<UStaticMesh>(Bare->TryLoad());
	if (!Target)
	{
		return true;
	}
	OutAlternate.Mesh = Target->GetPathName();
	// The swap keeps the component's slot overrides (the weather wrappers); a slot without one shows the bare mesh's.
	for (int32 Index = 0; Index < Target->GetStaticMaterials().Num(); ++Index)
	{
		const UMaterialInterface* Override = Component.OverrideMaterials.IsValidIndex(Index)
			? Component.OverrideMaterials[Index].Get() : nullptr;
		OutAlternate.Slots.Add(AcSceneryAmbientAudit::DescribeSlot(Override ? Override : Target->GetMaterial(Index)));
	}
	return true;
}

/** A roof addition UAcWinterRoofSnow relit to the native share for Winter's snow (its FindSnowRoof), or one of the
 *  snow caps it generates, lit the same way (#7986). */
static bool IsWinterSnowRoof(const UMeshComponent& Component, const TArray<AcSceneryAmbientAudit::FSlot>& Slots, bool bWinter)
{
	if (!bWinter)
	{
		return false;
	}
	const FString SnowCap = AcSeasonAssets::WinterRoofSnowMaterial;
	if (!Slots.IsEmpty() && !Slots.ContainsByPredicate([&SnowCap](const AcSceneryAmbientAudit::FSlot& Slot) { return Slot.SourceMaterial != SnowCap; }))
	{
		return true;
	}
	if (!Component.ComponentHasTag(TEXT("MattekarTavernAuthored")) && !Component.ComponentHasTag(TEXT("MattekarTownSurround")))
	{
		return false;
	}
	static const FName RoofDepth(TEXT("WinterRoofMinDepth"));
	for (int32 Slot = 0; Slot < Component.GetNumMaterials(); ++Slot)
	{
		float Depth = 0.0f;
		const UMaterialInterface* Material = Component.GetMaterial(Slot);
		if (!Material || !Material->GetScalarParameterValue(RoofDepth, Depth))
		{
			return false;
		}
	}
	return Component.GetNumMaterials() > 0;
}

static bool FindAuditCenter(UWorld& World, FVector& OutCenter)
{
	APlayerController* Controller = World.GetFirstPlayerController();
	if (!Controller)
	{
		return false;
	}
	// The follow camera trails the character; the controller's own pawn is not the mirrored character.
	FRotator Rotation{FRotator::ZeroRotator};
	Controller->GetPlayerViewPoint(OutCenter, Rotation);
	return true;
}

static void RunSceneryAmbientAudit(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	FVector Center{FVector::ZeroVector};
	if (!Bridge || !FindAuditCenter(*World, Center))
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_SCENERY_AMBIENT refused: no bridge or player in this world (start PIE and enter the world)"));
		return;
	}
	double RadiusM = 100.0;
	FString OutPath;
	for (const FString& Argument : Arguments)
	{
		FString Key;
		FString Value;
		if (Argument.Split(TEXT("="), &Key, &Value))
		{
			if (Key == TEXT("radius")) { RadiusM = FMath::Clamp(FCString::Atod(*Value), 1.0, 2000.0); }
			else if (Key == TEXT("out")) { OutPath = Value; }
		}
	}
	if (OutPath.IsEmpty())
	{
		OutPath = FPaths::ProjectSavedDir() / TEXT("SceneryAmbientAudit") /
			FString::Printf(TEXT("scenery_ambient_%s.json"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
	}
	const double RadiusCm = RadiusM * 100.0;
	const UAcSeasonDomain* Seasons = Bridge->GetDomain<UAcSeasonDomain>();
	const bool bWinter = Seasons && Seasons->GetWinterWeight() > 0.0f;

	TArray<TSharedPtr<FJsonValue>> Entries;
	TMap<FString, int32> ReceiverCounts;
	TMap<FString, int32> KindCounts;
	// flag|kind|mesh -> (count, a setup that shows it)
	TMap<FString, TPair<int32, uint32>> FlagGroups;
	int32 Flagged = 0;
	int32 DungeonCandidates = 0;
	int32 Candidates = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		const AActor* Actor = *It;
		if (Actor->IsA<APawn>())
		{
			continue;
		}
		for (UMeshComponent* Component : TInlineComponentArray<UMeshComponent*>(Actor))
		{
			AcSceneryAmbientAudit::EKind Kind = AcSceneryAmbientAudit::EKind::Static;
			uint32 Setup = 0;
			FString Species;
			// A brazier can have dozens of fire particles attached to its source. They aren't scenery.
			if (!Component->IsRegistered() || Component->IsA<UAcParticlePrimitive>() ||
				!ResolveKind(*Component, Kind, Setup, Species))
			{
				continue;
			}
			const AcSceneryAmbientAudit::EDungeonPlacement Placement = DungeonPlacementOf(*Component);
			const bool bDungeon = Placement != AcSceneryAmbientAudit::EDungeonPlacement::None;
			DungeonCandidates += bDungeon ? 1 : 0;
			++Candidates;
			int32 InstancesInRadius = 0;
			double DistanceCm = 0.0;
			if (const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Component))
			{
				DistanceCm = TNumericLimits<double>::Max();
				for (int32 Index = 0; Index < Instances->GetInstanceCount(); ++Index)
				{
					FTransform Transform;
					if (Instances->GetInstanceTransform(Index, Transform, /*bWorldSpace=*/true))
					{
						const double Distance = FVector::Distance(Transform.GetLocation(), Center);
						DistanceCm = FMath::Min(DistanceCm, Distance);
						InstancesInRadius += Distance <= RadiusCm ? 1 : 0;
					}
				}
				if (InstancesInRadius == 0)
				{
					continue;
				}
			}
			else
			{
				const FBoxSphereBounds Bounds = Component->Bounds;
				DistanceCm = FMath::Max(0.0, FVector::Distance(Bounds.Origin, Center) - Bounds.SphereRadius);
				if (DistanceCm > RadiusCm)
				{
					continue;
				}
			}
			AcSceneryAmbientAudit::FEntry Entry;
			Entry.Kind = Kind;
			Entry.DungeonPlacement = Placement;
			Entry.SourceModel = Setup;
			Entry.ChannelMask = GetLightingChannelMaskForStruct(Component->LightingChannels) &
				(AcDungeonAmbientChannels::NumChannelSets - 1);
			Entry.bVisible = Component->IsVisible() && !Actor->IsHidden();
			const UObject* MeshAsset = nullptr;
			if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Component))
			{
				MeshAsset = Static->GetStaticMesh();
				AcSceneryAmbientAudit::FSeasonAlternate Winter;
				if (DescribeWinterAlternate(*Static, Winter))
				{
					Entry.Alternates.Add(MoveTemp(Winter));
				}
			}
			else if (const USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Component))
			{
				MeshAsset = Skinned->GetSkinnedAsset();
			}
			Entry.Mesh = MeshAsset ? MeshAsset->GetPathName() : FString();
			const TArray<FName> SlotNames = Component->GetMaterialSlotNames();
			TArray<TSharedPtr<FJsonValue>> SlotsJson;
			for (int32 Index = 0; Index < Component->GetNumMaterials(); ++Index)
			{
				Entry.Slots.Add(AcSceneryAmbientAudit::DescribeSlot(Component->GetMaterial(Index)));
				SlotsJson.Add(MakeShared<FJsonValueObject>(SlotJson(Index,
					SlotNames.IsValidIndex(Index) ? SlotNames[Index] : NAME_None, Entry.Slots.Last())));
			}
			Entry.bSeasonRelit = IsWinterSnowRoof(*Component, Entry.Slots, bWinter);
			Entry.bOutdoorBanner = AcWallArtAmbient::IsOutdoorBanner(*Component);
			const TArray<FString> Flags = AcSceneryAmbientAudit::Classify(Entry);

			TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
			Json->SetStringField(TEXT("kind"), AcSceneryAmbientAudit::KindName(Kind));
			Json->SetBoolField(TEXT("dungeon"), bDungeon);
			Json->SetStringField(TEXT("setup"), Setup ? FString::Printf(TEXT("0x%08X"), Setup) : FString());
			if (!Species.IsEmpty()) { Json->SetStringField(TEXT("species"), Species); }
			Json->SetStringField(TEXT("actor"), Actor->GetName());
			Json->SetStringField(TEXT("component"), Component->GetName());
			Json->SetStringField(TEXT("class"), Component->GetClass()->GetName());
			Json->SetStringField(TEXT("mesh"), Entry.Mesh);
			Json->SetBoolField(TEXT("remastered_mesh"), AcSceneryAmbientAudit::IsRemasteredPath(Entry.Mesh));
			Json->SetBoolField(TEXT("remastered_art"), AcSceneryAmbientAudit::IsRemasteredArt(Entry.Mesh, Entry.Slots));
			Json->SetNumberField(TEXT("channel_mask"), Entry.ChannelMask);
			Json->SetStringField(TEXT("receiver"), AcSceneryAmbientAudit::ReceiverName(Entry.ChannelMask));
			Json->SetBoolField(TEXT("visible"), Entry.bVisible);
			if (Entry.bSeasonRelit) { Json->SetStringField(TEXT("note"), TEXT("winter_snow_roof: native on purpose (#7986)")); }
			else if (AcSceneryAmbientAudit::IsNativeStair(Entry))
			{
				Json->SetStringField(TEXT("note"), TEXT("stone stairs: room architecture on native ambient (#9902)"));
			}
			else if (Entry.bOutdoorBanner && AcDungeonAmbientChannels::ReceiverFor(Entry.ChannelMask) == AcDungeonAmbientChannels::EReceiver::Native)
			{
				Json->SetStringField(TEXT("note"), TEXT("outdoor_banner: ac.OutdoorBannerAmbientScale of the native share, kept by its material"));
			}
			Json->SetNumberField(TEXT("distance_m"), FMath::RoundToDouble(DistanceCm) / 100.0);
			if (InstancesInRadius > 0) { Json->SetNumberField(TEXT("instances_in_radius"), InstancesInRadius); }
			Json->SetArrayField(TEXT("slots"), SlotsJson);
			TArray<TSharedPtr<FJsonValue>> SeasonsJson;
			for (const AcSceneryAmbientAudit::FSeasonAlternate& Alternate : Entry.Alternates)
			{
				TSharedRef<FJsonObject> Season = MakeShared<FJsonObject>();
				Season->SetStringField(TEXT("season"), Alternate.Season);
				Season->SetStringField(TEXT("mesh"), Alternate.Mesh);
				TArray<TSharedPtr<FJsonValue>> AlternateSlots;
				for (int32 Index = 0; Index < Alternate.Slots.Num(); ++Index)
				{
					AlternateSlots.Add(MakeShared<FJsonValueObject>(SlotJson(Index, NAME_None, Alternate.Slots[Index])));
				}
				Season->SetArrayField(TEXT("slots"), AlternateSlots);
				SeasonsJson.Add(MakeShared<FJsonValueObject>(Season));
			}
			if (!SeasonsJson.IsEmpty()) { Json->SetArrayField(TEXT("seasons"), SeasonsJson); }
			TArray<TSharedPtr<FJsonValue>> FlagsJson;
			for (const FString& Flag : Flags)
			{
				FlagsJson.Add(MakeShared<FJsonValueString>(Flag));
				TPair<int32, uint32>& Group = FlagGroups.FindOrAdd(
					FString::Printf(TEXT("%s|%s|%s"), *Flag, AcSceneryAmbientAudit::KindName(Kind), *Entry.Mesh), TPair<int32, uint32>(0, Setup));
				++Group.Key;
			}
			Json->SetArrayField(TEXT("flags"), FlagsJson);
			Entries.Add(MakeShared<FJsonValueObject>(Json));
			Flagged += Flags.IsEmpty() ? 0 : 1;
			++ReceiverCounts.FindOrAdd(AcSceneryAmbientAudit::ReceiverName(Entry.ChannelMask));
			++KindCounts.FindOrAdd(AcSceneryAmbientAudit::KindName(Kind));
		}
	}

	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("command"), TEXT("ac.SceneryAmbientAudit"));
	Root->SetStringField(TEXT("captured"), FDateTime::Now().ToIso8601());
	Root->SetNumberField(TEXT("radius_m"), RadiusM);
	const FVector Origin = Center + FVector(World->OriginLocation);
	Root->SetStringField(TEXT("center_cm"), FString::Printf(TEXT("%.0f,%.0f,%.0f"), Origin.X, Origin.Y, Origin.Z));
	Root->SetBoolField(TEXT("world_art_remastered"), UAcLightingController::IsWorldArtRemastered(*World));
	Root->SetStringField(TEXT("season"), Seasons ? SeasonName(Seasons->GetEffectiveSeason()) : TEXT("unknown"));
	Root->SetNumberField(TEXT("winter_weight"), Seasons ? Seasons->GetWinterWeight() : 0.0);
	Root->SetNumberField(TEXT("entries"), Entries.Num());
	Root->SetNumberField(TEXT("flagged"), Flagged);
	Root->SetNumberField(TEXT("dungeon_candidates_loaded"), DungeonCandidates);
	Root->SetNumberField(TEXT("outdoor_candidates_loaded"), Candidates - DungeonCandidates);
	const auto CountsJson = [](const TMap<FString, int32>& Counts)
	{
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		for (const TPair<FString, int32>& Count : Counts) { Json->SetNumberField(Count.Key, Count.Value); }
		return Json;
	};
	Root->SetObjectField(TEXT("receivers"), CountsJson(ReceiverCounts));
	Root->SetObjectField(TEXT("kinds"), CountsJson(KindCounts));
	TArray<FString> GroupKeys;
	FlagGroups.GetKeys(GroupKeys);
	GroupKeys.Sort([&FlagGroups](const FString& A, const FString& B) { return FlagGroups[A].Key > FlagGroups[B].Key; });
	TArray<TSharedPtr<FJsonValue>> GroupsJson;
	for (const FString& Key : GroupKeys)
	{
		TArray<FString> Parts;
		Key.ParseIntoArray(Parts, TEXT("|"), /*CullEmpty=*/false);
		TSharedRef<FJsonObject> Group = MakeShared<FJsonObject>();
		Group->SetStringField(TEXT("flag"), Parts[0]);
		Group->SetStringField(TEXT("kind"), Parts[1]);
		Group->SetStringField(TEXT("mesh"), Parts[2]);
		Group->SetNumberField(TEXT("components"), FlagGroups[Key].Key);
		Group->SetStringField(TEXT("example_setup"), FlagGroups[Key].Value ? FString::Printf(TEXT("0x%08X"), FlagGroups[Key].Value) : FString());
		GroupsJson.Add(MakeShared<FJsonValueObject>(Group));
	}
	Root->SetArrayField(TEXT("flag_groups"), GroupsJson);
	Root->SetArrayField(TEXT("components"), Entries);

	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	const bool bSerialized = FJsonSerializer::Serialize(Root, Writer);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutPath), /*Tree=*/true);
	const bool bSaved = bSerialized && FFileHelper::SaveStringToFile(Text, *OutPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	const FString FullPath = FPaths::ConvertRelativePathToFull(OutPath);
	if (!bSaved)
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_SCENERY_AMBIENT could not write %s"), *FullPath);
	}
	TArray<FString> Receivers;
	for (const TPair<FString, int32>& Count : ReceiverCounts) { Receivers.Add(FString::Printf(TEXT("%s=%d"), *Count.Key, Count.Value)); }
	Receivers.Sort();
	Output.Logf(TEXT("AC_SCENERY_AMBIENT components=%d flagged=%d loaded=%d radius_m=%.0f season=%s receivers=%s json=%s"),
		Entries.Num(), Flagged, Candidates, RadiusM, Seasons ? SeasonName(Seasons->GetEffectiveSeason()) : TEXT("unknown"),
		*FString::Join(Receivers, TEXT(",")), bSaved ? *FullPath : TEXT("none"));
	constexpr int32 MaxSummaryGroups = 25;
	for (int32 Index = 0; Index < GroupKeys.Num() && Index < MaxSummaryGroups; ++Index)
	{
		const TPair<int32, uint32>& Group = FlagGroups[GroupKeys[Index]];
		Output.Logf(TEXT("AC_SCENERY_AMBIENT_FLAG %s components=%d setup=0x%08X"),
			*GroupKeys[Index].Replace(TEXT("|"), TEXT(" ")), Group.Key, Group.Value);
	}
	if (GroupKeys.Num() > MaxSummaryGroups)
	{
		Output.Logf(TEXT("AC_SCENERY_AMBIENT_FLAG ... %d more groups in the JSON"), GroupKeys.Num() - MaxSummaryGroups);
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcSceneryAmbientAuditCommand(
	TEXT("ac.SceneryAmbientAudit"),
	TEXT("List nearby scenery and statics, including dungeon cells, with their setup, mesh, lighting channels, ")
	TEXT("ambient receiver and material slots, and flag Remastered art off the prop receiver, retail art on it, and ")
	TEXT("season swaps that change either. Args: radius=<m> (100), out=<file> (Saved/SceneryAmbientAudit/). Changes nothing."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunSceneryAmbientAudit));
