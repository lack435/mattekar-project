#include "AcAncientSanctuary.h"
#include "AcFireComponent.h"
#include "AcHilltopTorchesComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

static constexpr const TCHAR* SanctuaryRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Sanctuary/");

static TAutoConsoleVariable<int32> SanctuaryTrial(
	TEXT("ac.SanctuaryTrial"), 0, TEXT("Try the reviewed Sanctuary pieces on the next world load."));

bool AcAncientSanctuary::IsTrialEnabled()
{
	return SanctuaryTrial.GetValueOnGameThread() != 0;
}

TOptional<FTransform> AcAncientSanctuary::BunkerTorchMount(uint32 Shape)
{
	// Warm low wall torches on the outer walls of every 050E carved-head bunker
	// (050E0001 back wall opposite stairs, 050E0000 right outer wall, 050E0002 left outer wall
	// when unlit and portal-free), clear of stairs, carvings, props and tall-player headroom (Z=-245).
	if (Shape == 0x050E0001)
	{
		return FTransform(FRotator(0, 0, 0), FVector(0.0, -1199.4, -245.0));
	}
	if (Shape == 0x050E0000)
	{
		return FTransform(FRotator(0, -90, 0), FVector(-599.8, -150.0, -245.0));
	}
	if (Shape == 0x050E0002)
	{
		return FTransform(FRotator(0, 90, 0), FVector(599.8, -150.0, -245.0));
	}
	if (Shape == 0x050E0003)
	{
		return FTransform(FRotator(0, 90, 0), FVector(99.8, -235.0, -245.0));
	}
	return {};
}

void AcAncientSanctuary::AttachBunkerTorches(UStaticMeshComponent& Source, uint32 Shape, uint32 CellId)
{
	(void)CellId;
	if (!IsTrialEnabled()) { return; }
	const TOptional<FTransform> Mount = BunkerTorchMount(Shape);
	if (!Mount.IsSet()) { return; }
	// 050E0001's back wall (Y=-1199.4) runs unbroken across all three cells (X in [-600, +600]),
	// and 050E0000/050E0002's outer walls (X=+-599.8) run across Y in [-1199.4, +300]. Giving each mount
	// its full wall span lets Scan() both detect furnishings/lamps anywhere in the bay and
	// slide cleanly past center statues, banners, portals or vines instead of dropping the torch.
	const FBox RoomBounds = Shape == 0x050E0001
		? FBox(FVector(-590, -1200, -480), FVector(590, -405, -80))
		: Shape == 0x050E0002
			? FBox(FVector(160, -1050, -480), FVector(600, 300, -80))
			: Shape == 0x050E0003
				? FBox(FVector(-100, -480, -480), FVector(100, 150, -40))
				: FBox(FVector(-600, -1050, -480), FVector(-160, 300, -80));
	UAcHilltopTorchesComponent::AttachBunkerTrial(Source, *Mount, RoomBounds, Shape == 0x050E0002, Shape == 0x050E0003);
}

const TCHAR* AcAncientSanctuary::FortMasonryName(uint32 Surface)
{
	switch (Surface)
	{
	case 0x08000233: return TEXT("M_FortWall");
	case 0x080004D9: return TEXT("M_FortHallWall");
	case 0x080004DA: return TEXT("M_FortFloorRings");
	case 0x08000671: return TEXT("M_FortFloor0671_Trial");
	case 0x0800078D:
	case 0x0800078F: return TEXT("M_FortFloorCeil");
	default: return nullptr;
	}
}

UMaterialInterface* AcAncientSanctuary::PassageLining(uint32 Shape, uint32 Surface, uint32 CellId)
{
	(void)CellId;
	// The back panel in the chamber meets both sides of the passage.
	if (Shape == 0x050D0000 && Surface == 0x0800078A && IsTrialEnabled())
	{
		return AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(TrialRoot) + TEXT("Heads/M_Recess"));
	}
	// Bunker room walls/piers (08000232 -> M_BunkerRoom) and larger-slab ceilings
	// (080006BE -> M_BunkerCeil) across all 21 050E carved-head bunkers under ac.SanctuaryTrial
	// (patterned floor 080004DA kept).
	const bool bBunkerRoom = (Shape >= 0x050E0000 && Shape <= 0x050E0003) &&
		(Surface == 0x08000232 || Surface == 0x080006BE);
	if (bBunkerRoom && IsTrialEnabled())
	{
		return AcTownDecorationAssets::Resolve<UMaterialInterface>(
			Surface == 0x080006BE
				? TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Hilltop/M_BunkerCeil")
				: TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Hilltop/M_BunkerRoom"));
	}
	if (UsesFortSampleTrial(Shape))
	{
		static constexpr const TCHAR* FortRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Fort/");
		if (const TCHAR* MaterialName = FortMasonryName(Surface))
		{
			// At the ends of these short passages the adjacent cells both
			// draw the same winding. The passage must also show the back
			// of that wall. Leave the rest of the fort single-sided.
			if (Shape == 0x03E20019 && Surface == 0x080004DA)
			{
				MaterialName = TEXT("MI_FortFloorRingsPassage");
			}
			else if ((Shape == 0x03E2001E || Shape == 0x03E2001F) && Surface == 0x080004DA)
			{
				MaterialName = TEXT("M_FortRingWall");
			}
			else if (Shape == 0x03E20020 && Surface == 0x08000233)
			{
				MaterialName = TEXT("MI_FortWallPassage");
			}
			return AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(FortRoot) + MaterialName);
		}
	}
	const bool bChamber = ((Shape == 0x050D0000 || Shape == 0x050D0001) && Surface == 0x08000789) ||
		(Shape == 0x050D0000 && Surface == 0x080006C0);
	const bool bRefuge = (Shape == 0x050E0003 || Shape == 0x050E0004) && Surface == 0x080006C0;
	if ((!bChamber && !bRefuge) || !IsTrialEnabled()) { return nullptr; }
	return AcTownDecorationAssets::Resolve<UMaterialInterface>(
		FString(TrialRoot) + (bChamber ? TEXT("Heads/M_Chamber") : TEXT("Heads/M_Refuge")));
}

TArray<FSoftObjectPath> AcAncientSanctuary::PassageAssetPaths()
{
	TArray<FSoftObjectPath> Result;
	const FString Folder = FString(TrialRoot) + TEXT("Heads/");
	for (const TCHAR* Name : {TEXT("SM_Chamber"), TEXT("SM_Refuge"), TEXT("M_Chamber"), TEXT("M_Refuge"), TEXT("M_Recess")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(Folder + Name));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Hilltop/M_BunkerRoom")));
	Result.Add(AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Hilltop/M_BunkerCeil")));
	const FString FortFolder = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Fort/");
	for (const TCHAR* Name : {TEXT("M_FortWall"), TEXT("M_FortHallWall"), TEXT("M_FortFloorCeil"),
		TEXT("M_FortFloorRings"), TEXT("M_FortFloor0671_Trial"), TEXT("M_FortRingWall"),
		TEXT("MI_FortFloorRingsPassage"), TEXT("MI_FortWallPassage")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FortFolder + Name));
	}
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role));
	}
	Result.Append(UAcFireComponent::AssetPaths());
	return Result;
}

UStaticMesh* AcAncientSanctuary::ResolveHead(uint32 Model, UStaticMesh* Source)
{
	if (!Source || !UsesHeadTrial(Model)) { return Source; }
	// Swap only the two authored Setup payloads. A native mesh (including
	// Original View) or a missing trial asset keeps its own presentation.
	const bool bStanding = Model == StandingHead;
	const TCHAR* Expected = bStanding
		? TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/AncientHeads/SM_UprightHead.SM_UprightHead")
		: TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/AncientHeads/SM_TiltedHead.SM_TiltedHead");
	if (Source->GetPathName() != Expected) { return Source; }
	UStaticMesh* Carving = AcTownDecorationAssets::Resolve<UStaticMesh>(
		FString(TrialRoot) + (bStanding ? TEXT("Heads/SM_Standing") : TEXT("Heads/SM_Leaning")));
	return Carving && Carving->GetMaterial(0) ? Carving : Source;
}

TArray<const TCHAR*> AcAncientSanctuary::TrialMeshNames(uint32 Model)
{
	if (Model == 0x03D60001)
	{
		return {TEXT("carved_floor"), TEXT("carved_ceiling"), TEXT("chamber"), TEXT("interior_spiral_relief")};
	}
	TArray<const TCHAR*> Names = MeshNames(Model);
	if (Model == ExteriorId)
	{
		Names.Last() = TEXT("bedded_crown");
		Names.Add(TEXT("soffit"));
	}
	return Names;
}

static TArray<UStaticMesh*> TrialParts(uint32 Model)
{
	TArray<UStaticMesh*> Parts;
	if (AcAncientSanctuary::IsTrialEnabled())
	{
		for (const TCHAR* Name : AcAncientSanctuary::TrialMeshNames(Model))
		{
			UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
				FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_holt_") + Name);
			if (!Mesh || !Mesh->GetMaterial(0))
			{
				return {};
			}
			Parts.Add(Mesh);
		}
	}
	return Parts;
}

TArray<const TCHAR*> AcAncientSanctuary::MeshNames(uint32 Model)
{
	switch (Model)
	{
	case ExteriorId:
		return {TEXT("base"), TEXT("west_wall"), TEXT("east_wall"), TEXT("rear"), TEXT("entrance_wall"), TEXT("crown")};
	case 0x03D60001:
		return {TEXT("interior_floor_seal"), TEXT("interior_ceiling_seal"),
			TEXT("interior_ceiling_lining"), TEXT("interior_spiral_relief")};
	case 0x020003C7: case 0x02000D73: case 0x01000F68: return {TEXT("freestanding_pier")};
	case 0x0200040B: case 0x02000D72: case 0x01000F66: return {TEXT("half_pier")};
	case 0x020003C8: case 0x02000D71: case 0x01000FC9: return {TEXT("broken_tall_pier")};
	case 0x020003CA: case 0x02000D70: case 0x01000FC8: return {TEXT("broken_medium_pier")};
	case 0x020003C9: case 0x01000FC7: return {TEXT("broken_short_pier")};
	default: return {};
	}
}

bool AcAncientSanctuary::IsSupported(uint32 ModelOrShape)
{
	return ModelOrShape == 0x03D60000 || ModelOrShape == 0x03D60001 || !MeshNames(ModelOrShape).IsEmpty();
}

bool AcAncientSanctuary::AttachExterior(UStaticMeshComponent& Source, uint32 Model,
	TArray<UStaticMeshComponent*>* OutParts)
{
	if ((Model == ChamberHead || Model == RefugeHead) && IsTrialEnabled())
	{
		if (Source.ComponentHasTag(TEXT("AncientSanctuary"))) { return true; }
		UStaticMesh* Head = AcTownDecorationAssets::Resolve<UStaticMesh>(
			FString(TrialRoot) + (Model == ChamberHead ? TEXT("Heads/SM_Chamber") : TEXT("Heads/SM_Refuge")));
		if (!Head || !Head->GetMaterial(0)) { return false; }
		UStaticMeshComponent* Carving = UAcHoltburgPresentationComponent::AddMesh(
			Source, Source, Head, EAcPresentationLighting::RetainSource);
		if (!Carving) { return false; }
		if (OutParts) { OutParts->Add(Carving); }
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
		Source.ComponentTags.Add(TEXT("AncientSanctuary"));
		return true;
	}
	if (Model == TabletId && IsTrialEnabled() && Source.GetStaticMesh() &&
		Source.GetStaticMesh()->GetPathName() == TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryTablet/SM_Tablet.SM_Tablet"))
	{
		if (UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(
			FString(TrialRoot) + TEXT("M_SanctuaryTablet")))
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, 0, Finish);
			return true;
		}
	}
	const TArray<const TCHAR*> Names = MeshNames(Model);
	if (Names.IsEmpty()) { return false; }
	if (!Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("AncientSanctuary"))) { return true; }
	// Resolve the entire bundle before hiding anything. A missing asset leaves the original intact.
	TArray<UStaticMesh*> Meshes = TrialParts(Model);
	if (Meshes.IsEmpty())
	{
		for (const TCHAR* Name : Names)
		{
			UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SanctuaryRoot) + TEXT("SM_") + Name);
			if (!Mesh) { return true; }
			Meshes.Add(Mesh);
		}
	}
	for (UStaticMesh* Mesh : Meshes)
	{
		UStaticMeshComponent* Part = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
		if (Part && OutParts) { OutParts->Add(Part); }
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("AncientSanctuary"));
	return true;
}

void AcAncientSanctuary::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (Shape != 0x03D60000 && Shape != 0x03D60001) { return; }
	if (!Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("AncientSanctuaryRoom"))) { return; }
	UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(SanctuaryRoot) + TEXT("M_Interior"));
	if (!Material) { return; }
	for (const TCHAR* Name : MeshNames(ExteriorId))
	{
		if (!AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SanctuaryRoot) + TEXT("SM_") + Name)) { return; }
	}
	TArray<UStaticMesh*> Decorations;
	const TArray<const TCHAR*> Names = MeshNames(Shape);
	for (const TCHAR* Name : Names)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SanctuaryRoot) + TEXT("SM_") + Name);
		if (!Mesh) { return; }
		Decorations.Add(Mesh);
	}
	if (Shape == 0x03D60001)
	{
		// A presentation copy blocks sunlight through exterior masonry joints. The
		// original room keeps native traversal/collision and restores in Classic.
		UStaticMeshComponent* Room = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Source.GetStaticMesh(), EAcPresentationLighting::RetainSource);
		if (!Room) { return; }
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot) { Room->SetMaterial(Slot, Material); }
		Room->SetCastShadow(true);
		Room->bCastShadowAsTwoSided = true;
		// The room faces inwards, so its distance field reads solid outside and blackens the masonry
		// standing 10 cm behind it. The exterior shell lights both sides.
		Room->SetAffectDistanceFieldLighting(false);
		// Keep the stock ceiling lining and light blocker. Dress the walls on
		// the room side only and reuse the four existing cross transforms.
		const TArray<UStaticMesh*> Trial = TrialParts(Shape);
		if (!Trial.IsEmpty())
		{
			Decorations[0] = Trial[0];
			Decorations[1] = Trial[1];
			Decorations[3] = Trial[3];
			Decorations.Add(Trial[2]);
		}
		for (int32 Index = 0; Index < Decorations.Num(); ++Index)
		{
			const bool bRelief = Index == 3;
			const int32 Count = bRelief ? 4 : 1;
			for (int32 Copy = 0; Copy < Count; ++Copy)
			{
				const FVector Offset = bRelief ? FVector(Copy < 2 ? -190 : 190, 0, Copy % 2 ? 800 : 400) : FVector::ZeroVector;
				UStaticMeshComponent* Part = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Decorations[Index], EAcPresentationLighting::RetainSource, NAME_None, FTransform(Offset));
				if (!Part) { continue; }
				AcUtil::OptOutOfCameraCollision(*Part);
				Part->SetCastShadow(Index == 2 || bRelief);
				Part->bCastShadowAsTwoSided = Index == 2;
				if (!Trial.IsEmpty() && (bRelief || Index == 4))
				{
					Part->SetAffectDistanceFieldLighting(false);
				}
			}
		}
	}
	// The doorway's saved jambs/soffit/threshold replace only its native skin.
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::ReleaseSource);
	Source.ComponentTags.Add(TEXT("AncientSanctuaryRoom"));
}
