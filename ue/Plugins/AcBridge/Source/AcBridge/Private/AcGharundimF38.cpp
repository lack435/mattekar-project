#include "AcGharundimF38.h"

#include "AcAuthoredPropComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcGharundimLanternComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

static constexpr const TCHAR* F38SharedRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/");
static constexpr const TCHAR* F38PropsRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/");

bool AcGharundimF38::IsRoom(uint32 Shape)
{
	return Shape >= 0x03CF0000 && Shape <= 0x03CF0019;
}

static bool HasF38RoomMesh(uint32 Shape)
{
	return AcGharundimF38::IsRoom(Shape) && Shape != 0x03CF0003 && Shape != 0x03CF000F;
}

void AcGharundimF38::AttachFixture(UAcStaticParticleComponent& Program, const UMeshComponent& Anchor)
{
	// The room binder sets this only after the exact F38 identity and complete
	// saved bundle have passed. Other prefabs also use the same retail lantern.
	if (Anchor.ComponentHasTag(TEXT("GharundimF38Bound")))
	{
		UAcGharundimLanternComponent::Attach(Program);
	}
}

static FString F38SurfacePath(uint32 Shape, uint32 Surface)
{
	const bool bExterior = Shape == AcGharundimF38::ExteriorId;
	const TCHAR* Relative = nullptr;
	if (bExterior)
	{
		switch (Surface)
		{
		case 0x08000604: case 0x08000727: case 0x0800072A: case 0x0800071E:
		case 0x0800072B: case 0x0800072C: case 0x08000729: Relative = TEXT("Terrace/M_plaster"); break;
		case 0x080001C8: case 0x080001C9: Relative = TEXT("Bazaar/M_native_timber"); break;
		case 0x080004BB: Relative = TEXT("Smith/M_workshop_stone"); break;
		case 0x0800072D: Relative = TEXT("Bazaar/M_terracotta"); break;
		case 0x0800072F: Relative = TEXT("Bazaar/M_green"); break;
		case 0x08000733: Relative = TEXT("BuildingF38/M_shutter_plaster"); break;
		case 0x0800070B: case 0x0800070D: Relative = TEXT("BazaarInterior/M_dome_hidden"); break;
		default: break;
		}
	}
	else
	{
		switch (Surface)
		{
		case 0x08000719: case 0x0800071B: case 0x0800071C: case 0x08000720:
			Relative = TEXT("TerraceInterior/M_rough_plaster"); break;
		case 0x08000721: Relative = TEXT("BuildingF38/M_shutter_rough_plaster"); break;
		case 0x080001C8: case 0x080001C9: Relative = TEXT("Bazaar/M_native_timber"); break;
		case 0x0800071D: Relative = TEXT("BazaarInterior/M_floor_grout"); break;
		case 0x08000704: Relative = TEXT("BazaarInterior/M_dome_hidden"); break;
		case 0x08000708: Relative = TEXT("BuildingF38/M_canopy_backing_roof"); break;
		case 0x0800071E: case 0x0800072B: case 0x08000727: case 0x08000729:
			if (Shape == 0x03CF0000) { Relative = TEXT("Terrace/M_plaster"); }
			break;
		case 0x080004BB:
			if (Shape == 0x03CF0000 || Shape == 0x03CF0011) { Relative = TEXT("Smith/M_workshop_stone"); }
			break;
		case 0x08000372:
			if (Shape == 0x03CF0000 || Shape == 0x03CF0010 || Shape == 0x03CF0011 ||
				Shape == 0x03CF0015 || Shape == 0x03CF0016 || Shape == 0x03CF0017)
			{
				Relative = TEXT("Smith/M_paving_grout");
			}
			break;
		default: break;
		}
	}
	return Relative ? FString(F38SharedRoot) + Relative : FString();
}

TArray<FSoftObjectPath> AcGharundimF38::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	const auto Add = [&Result](const FString& Path) { Result.AddUnique(AcTownDecorationAssets::ObjectPath(Path)); };
	Add(FString(AssetRoot) + TEXT("SM_Exterior"));
	for (uint32 Shape = 0x03CF0000; Shape <= 0x03CF0019; ++Shape)
	{
		if (HasF38RoomMesh(Shape)) { Add(FString::Printf(TEXT("%sSM_Cell%02X"), AssetRoot, Shape & 255)); }
	}
	for (const TCHAR* Owner : {TEXT("Exterior"), TEXT("Cell00"), TEXT("Cell02")})
	{
		for (const TCHAR* Role : {TEXT("canopy_wall"), TEXT("canopy_roof")})
		{
			Add(FString(AssetRoot) + TEXT("SM_") + Owner + TEXT("_") + Role);
		}
	}
	for (const TCHAR* Name : {TEXT("HallLowerStair"), TEXT("HallUpperStair"), TEXT("CanopyLowerStair"), TEXT("CanopyUpperStair")})
	{
		Add(FString(AssetRoot) + TEXT("SM_") + Name);
	}
	for (const TCHAR* Name : {TEXT("bench"), TEXT("hanging_chain")})
	{
		Add(FString(F38PropsRoot) + TEXT("SM_") + Name);
	}
	for (const TCHAR* Relative : {TEXT("Terrace/M_plaster"), TEXT("Bazaar/M_native_timber"),
		TEXT("Smith/M_workshop_stone"), TEXT("Bazaar/M_terracotta"), TEXT("Bazaar/M_green"),
		TEXT("BuildingF38/M_shutter_plaster"), TEXT("BuildingF38/M_shutter_rough_plaster"),
		TEXT("BazaarInterior/M_dome_hidden"), TEXT("TerraceInterior/M_rough_plaster"),
		TEXT("BazaarInterior/M_floor_grout"), TEXT("BuildingF38/M_canopy_backing_roof"), TEXT("Smith/M_paving_grout"),
		TEXT("TerraceInterior/SM_WallLantern"), TEXT("TerraceInterior/SM_BlueFlame")})
	{
		Add(FString(F38SharedRoot) + Relative);
	}
	return Result;
}

static bool IsF38Available()
{
	for (const FSoftObjectPath& Path : AcGharundimF38::AssetPaths())
	{
		UObject* Asset = Path.ResolveObject();
		if (!Asset) { return false; }
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset); Mesh &&
			(Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; })))
		{
			return false;
		}
	}
	return true;
}

static void AddF38Part(UMeshComponent& Source, const FString& Name, bool bCloth = false)
{
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcGharundimF38::AssetRoot) + TEXT("SM_") + Name);
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("GharundimF38Authored"));
		if (bCloth)
		{
			Detail->SetEvaluateWorldPositionOffset(true);
			AcUtil::OptOutOfCameraCollision(*Detail);
		}
	}
}

static void AddF38Cloth(UMeshComponent& Source, const FString& Owner)
{
	AddF38Part(Source, Owner + TEXT("_canopy_wall"), true);
	AddF38Part(Source, Owner + TEXT("_canopy_roof"), true);
}

void AcGharundimF38::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity != ExteriorId || !Source.GetOwner() || Source.ComponentHasTag(TEXT("GharundimF38Bound")) ||
		!IsF38Available()) { return; }
	AddF38Part(Source, TEXT("Exterior"));
	AddF38Cloth(Source, TEXT("Exterior"));
	for (const FName Slot : Source.GetMaterialSlotNames())
	{
		const FString Name = Slot.ToString();
		if (!Name.StartsWith(TEXT("surface_0x"))) { continue; }
		const uint32 Surface = FCString::Strtoui64(*Name.Mid(10), nullptr, 16);
		const FString Path = F38SurfacePath(Identity, Surface);
		if (!Path.IsEmpty())
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Slot),
				AcTownDecorationAssets::Resolve<UMaterialInterface>(Path));
		}
	}
	Source.ComponentTags.Add(TEXT("GharundimF38Bound"));
}

void AcGharundimF38::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	if (!IsRoom(Shape) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimF38Bound")) || !IsF38Available()) { return; }
	const FString Name = FString::Printf(TEXT("Cell%02X"), Shape & 255);
	if (HasF38RoomMesh(Shape)) { AddF38Part(Source, Name); }
	if (Shape == 0x03CF0000 || Shape == 0x03CF0002) { AddF38Cloth(Source, Name); }
	for (const TPair<FName, int32>& Entry : Slots)
	{
		if (!Surfaces.IsValidIndex(Entry.Value)) { continue; }
		const FString Path = F38SurfacePath(Shape, Surfaces[Entry.Value]);
		if (!Path.IsEmpty())
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Entry.Key),
				AcTownDecorationAssets::Resolve<UMaterialInterface>(Path));
		}
	}
	Source.ComponentTags.Add(TEXT("GharundimF38Bound"));
}

static void AttachF38Prop(UStaticMeshComponent& Source, uint32 Model)
{
	if (!Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimF38Bound")) || !IsF38Available()) { return; }
	const TCHAR* Name = nullptr;
	bool bStair = true;
	switch (Model)
	{
	case 0x0200038C: Name = TEXT("HallLowerStair"); break;
	case 0x0200038B: Name = TEXT("HallUpperStair"); break;
	case 0x020005C6: Name = TEXT("CanopyLowerStair"); break;
	case 0x020005C7: Name = TEXT("CanopyUpperStair"); break;
	case 0x02000120: Name = TEXT("bench"); bStair = false; break;
	case 0x01000E0E: Name = TEXT("hanging_chain"); bStair = false; break;
	default: return;
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(bStair ? AcGharundimF38::AssetRoot : F38PropsRoot) + TEXT("SM_") + Name);
	const FTransform Fit = bStair ? FTransform(FRotator(0, 180, 0)) : FTransform::Identity;
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource, NAME_None, Fit))
	{
		Detail->ComponentTags.Add(TEXT("GharundimF38Authored"));
		// The F38 bench wins over the global Meshy bench in this building.
		UAcAuthoredPropComponent::Release(Source);
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
		Source.ComponentTags.Add(TEXT("GharundimF38Bound"));
	}
}

void AcGharundimF38::AttachProp(UStaticMeshComponent& Source, uint32 Shape, uint32 Model)
{
	if (IsRoom(Shape)) { AttachF38Prop(Source, Model); }
}

void AcGharundimF38::AttachRoofBench(UStaticMeshComponent& Source, const FAcScenePlacement& Prop,
	const TArray<FAcScenePlacement>& Placements)
{
	if (Prop.ModelId != 0x02000120) { return; }
	for (const FAcScenePlacement& Building : Placements)
	{
		if (Building.ModelId != ExteriorId || Building.Scale <= 0) { continue; }
		const FVector Local = Building.AcRot.UnrotateVector(Prop.AcPos - Building.AcPos) / Building.Scale;
		// The two accepted roof seats, in the prefab's native metre frame. This
		// works at every rotation/location without claiming nearby street benches.
		if (Local.Equals(FVector(-2.104, -9.117, 5.205), .02) ||
			Local.Equals(FVector(-2.790, -3.470, 5.205), .02))
		{
			AttachF38Prop(Source, Prop.ModelId);
			return;
		}
	}
}
