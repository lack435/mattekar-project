#include "AcSanctuarySpire.h"

#include "AcAncientSanctuary.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Math/Transform.h"

namespace
{
struct FSpirePart
{
	uint32 Identity = 0;
	const TCHAR* Path = nullptr;
};
struct FSpireSurface
{
	uint32 Surface = 0;
	const TCHAR* Path = nullptr;
};
}

static constexpr const TCHAR* SpireRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/");
static constexpr const TCHAR* SpireStone = TEXT("Hilltop/M_2");
static constexpr const TCHAR* SpireHidden = TEXT("Coastal/M_HiddenRail");
static constexpr const TCHAR* TrialSpire = TEXT("Quarry9978/Masons/Site/SM_Spire");
static constexpr const TCHAR* TrialBlades = TEXT("Quarry9978/Masons/Site/SM_SpireBlades");
static constexpr const TCHAR* TrialEntry = TEXT("Quarry9978/Masons/Site/SM_SpireEntry");
static constexpr const TCHAR* TrialSpireIron = TEXT("Quarry9978/Masons/M_FortIron");
static const FSpirePart SpireParts[] = {
	{0x01000F49, TEXT("Spire/SM_sanctuary")}, {0x01000F49, TEXT("Spire/SM_backing")},
	{0x03D30000, TEXT("Spire/SM_gallery")}, {0x03D30000, TEXT("Coastal/SM_gallery_floor")},
	{0x03D30001, TEXT("Spire/SM_entry")}, {0x03D30002, TEXT("Spire/SM_alcove")},
	{0x03D30003, TEXT("Spire/SM_crown")}
};

TArray<FSoftObjectPath> AcSanctuarySpire::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	if (AcAncientSanctuary::IsTrialEnabled())
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SpireRoot) + TrialSpire));
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SpireRoot) + TrialBlades));
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SpireRoot) + TrialEntry));
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SpireRoot) + TrialSpireIron));
	}
	for (const FSpirePart& Part : SpireParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SpireRoot) + Part.Path));
	}
	for (const TCHAR* Path : {SpireStone, SpireHidden, TEXT("Coastal/M_Roof"), TEXT("Coastal/M_NativeIron")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SpireRoot) + Path));
	}
	return Result;
}

bool AcSanctuarySpire::IsRoomPalette(uint32 Identity, const TArray<uint32>& Surfaces)
{
	if (Identity < 0x03D30000 || Identity > 0x03D30003 || Surfaces.Num() <= 2 || Surfaces[2] != 0x080004DA) { return false; }
	if (Identity == 0x03D30003) { return true; }
	if (Surfaces[0] != 0x080004D9) { return false; }
	if (Identity == 0x03D30000) { return Surfaces[1] == 0x080006C8; }
	return (Identity == 0x03D30001 || Identity == 0x03D30002) &&
		Surfaces.Num() > 4 && Surfaces[4] == 0x08000232;
}

TArray<UStaticMeshComponent*> AcSanctuarySpire::Attach(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* CellSurfaces)
{
	TArray<UStaticMeshComponent*> Result;
	if (!Source.GetOwner() || Source.ComponentHasTag(TEXT("SanctuarySpireBound")) ||
		(Identity != 0x01000F49 && (!CellSurfaces || !IsRoomPalette(Identity, *CellSurfaces)))) { return Result; }
	const int32 ExpectedSlots = Identity == 0x01000F49 ? 5 : Identity == 0x03D30003 ? 1 : 3;
	if (Source.GetNumMaterials() != ExpectedSlots) { return Result; }
	// The trial exterior contains its own recessed backing. Keep the gallery,
	// alcove, native roof under the turf and crown on their existing routes.
	UStaticMesh* Blades = nullptr;
	UStaticMesh* Exterior = nullptr;
	if (Identity == 0x01000F49 && AcAncientSanctuary::IsTrialEnabled())
	{
		UStaticMesh* Candidate = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SpireRoot) + TrialSpire);
		Blades = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SpireRoot) + TrialBlades);
		if (Blades && Blades->GetNumLODs() == 4 && Blades->GetMaterial(0) &&
			Candidate && Candidate->GetNumLODs() == 4 && Candidate->GetMaterial(0) &&
			AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(SpireRoot) + TrialSpireIron))
		{
			Exterior = Candidate;
		}
	}
	// Replace only the two sloping wall skins. The floor, ceiling and
	// collision are still supplied by the room. Keep the old lining as
	// a fallback if the trial entrance could not be loaded.
	UStaticMesh* Lining = nullptr;
	if (Identity == 0x03D30001 && AcAncientSanctuary::IsTrialEnabled())
	{
		UStaticMesh* Candidate = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SpireRoot) + TrialEntry);
		if (Candidate && Candidate->GetNumLODs() == 4 && Candidate->GetMaterial(0))
		{
			Lining = Candidate;
		}
	}
	TArray<FSpireSurface> Surfaces;
	if (Identity == 0x01000F49)
	{
		Surfaces = {{0x080001F7, TEXT("Coastal/M_Roof")}, {0x080006DE, Exterior ? TrialSpireIron : TEXT("Coastal/M_NativeIron")},
			{0x08000230, SpireHidden}, {0x08000232, SpireHidden}, {0x08000427, SpireHidden}};
	}
	else if (Identity == 0x03D30003) { Surfaces = {{0x080004DA, SpireStone}}; }
	else if (Identity == 0x03D30000) { Surfaces = {{0x080004D9, SpireStone}, {0x080006C8, SpireStone}}; }
	else if (Identity == 0x03D30001 || Identity == 0x03D30002)
	{
		Surfaces = {{0x080004D9, Lining ? SpireHidden : SpireStone}, {0x08000232, SpireStone}};
	}
	else { return Result; }
	// The shared Sanctuary owner keeps the three lower cells' ceiling slots.
	TArray<TPair<int32, UMaterialInterface*>> Finishes;
	for (const FSpireSurface& Surface : Surfaces)
	{
		const int32 Slot = Source.GetMaterialIndex(FName(*FString::Printf(TEXT("surface_0x%08X"), Surface.Surface)));
		UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(SpireRoot) + Surface.Path);
		if (Slot == INDEX_NONE || !Material) { return Result; }
		Finishes.Emplace(Slot, Material);
	}
	TArray<UStaticMesh*> Meshes;
	if (Exterior)
	{
		Meshes.Add(Exterior);
		Meshes.Add(Blades);
	}
	if (Lining) { Meshes.Add(Lining); }
	for (const FSpirePart& Part : SpireParts)
	{
		if (Exterior || Lining || Part.Identity != Identity) { continue; }
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SpireRoot) + Part.Path);
		if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().Num() != 1 || !Mesh->GetMaterial(0))
		{
			return {};
		}
		Meshes.Add(Mesh);
	}
	if (Meshes.IsEmpty()) { return Result; }
	const FTransform Fit(FVector(0, 0, -1260));
	for (UStaticMesh* Mesh : Meshes)
	{
		if (UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
			EAcPresentationLighting::RetainSource, NAME_None, Fit))
		{
			if (Mesh == Blades)
			{
				Piece->SetCastShadow(false);
				Piece->SetCastContactShadow(false);
				Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
			Piece->ComponentTags.Add(TEXT("SanctuarySpireAuthored"));
			Result.Add(Piece);
		}
	}
	if (Result.Num() != Meshes.Num()) { return Result; }
	for (const TPair<int32, UMaterialInterface*>& Finish : Finishes)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Finish.Key, Finish.Value);
	}
	// Keep native meshes and collision, the solid gallery floor, fixtures and effects.
	Source.ComponentTags.Add(TEXT("SanctuarySpireBound"));
	return Result;
}
