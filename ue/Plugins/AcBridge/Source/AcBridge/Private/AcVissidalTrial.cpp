#include "AcVissidalTrial.h"

#if WITH_EDITOR
#include "AcHoltburgPresentationComponent.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectGlobals.h"
#include "Util/AcMeshCollision.h"

static TAutoConsoleVariable<int32> CVarVissidalTrial(
	TEXT("ac.VissidalTrial"), 0,
	TEXT("Use the Vissidal reef study on newly streamed remastered placements. Set before entering the area."));

bool AcVissidalTrial::IsEnabled()
{
	return CVarVissidalTrial.GetValueOnGameThread() != 0;
}

UStaticMesh* AcVissidalTrial::FindReplacement(uint32 ModelId, const UStaticMesh& Resolved)
{
	if (!IsEnabled())
	{
		return nullptr;
	}
	const TCHAR* Expected = nullptr;
	const TCHAR* Path = nullptr;
	switch (ModelId)
	{
	case 0x020014A1:
		Expected = TEXT("SM_LichenBalance");
		Path = TEXT("/Game/Mattekar/Rendition/WorldArt/VissidalTrial/SM_ReefBalance.SM_ReefBalance");
		break;
	case 0x020014A2:
	case 0x020015D8:
		Expected = TEXT("SM_LichenTaper");
		Path = TEXT("/Game/Mattekar/Rendition/WorldArt/VissidalTrial/SM_ReefTaper.SM_ReefTaper");
		break;
	case 0x020014A3:
		Expected = TEXT("SM_LichenColumn");
		Path = TEXT("/Game/Mattekar/Rendition/WorldArt/VissidalTrial/SM_ReefColumn.SM_ReefColumn");
		break;
	case 0x020014B5:
	case 0x020015D9:
		Expected = TEXT("SM_LichenLow");
		Path = TEXT("/Game/Mattekar/Rendition/WorldArt/VissidalTrial/SM_ReefLow.SM_ReefLow");
		break;
	case 0x020014A5: Expected = TEXT("SM_CoralCrown"); break;
	case 0x020014A7: Expected = TEXT("SM_MintCrown"); break;
	case 0x020014A8: Expected = TEXT("SM_TurquoiseCrown"); break;
	case 0x020014AA:
		Expected = TEXT("SM_CoralBud");
		Path = TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Plants/VissidalTrial/SM_ReefBud.SM_ReefBud");
		break;
	case 0x020014AE:
		Expected = TEXT("SM_TurquoiseWedge");
		Path = TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Plants/VissidalTrial/SM_ReefWedge.SM_ReefWedge");
		break;
	case 0x020014AF: Expected = TEXT("SM_CoralRosette"); break;
	case 0x020014B0: Expected = TEXT("SM_MintRosette"); break;
	case 0x020014B1: Expected = TEXT("SM_TurquoiseRosette"); break;
	default: return nullptr;
	}
	if (Resolved.GetFName() != FName(Expected))
	{
		return nullptr;
	}
	if (!Path)
	{
		Path = ModelId <= 0x020014A8
			? TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Plants/VissidalTrial/SM_ReefCrown.SM_ReefCrown")
			: TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Plants/VissidalTrial/SM_ReefRosette.SM_ReefRosette");
	}
	return LoadObject<UStaticMesh>(nullptr, Path);
}

static bool IsTintedReefMesh(const UStaticMesh* Mesh)
{
	return Mesh && (Mesh->GetFName() == TEXT("SM_ReefCrown") || Mesh->GetFName() == TEXT("SM_ReefRosette"));
}

void AcVissidalTrial::AttachShelter(UStaticMeshComponent& Source, uint32 ModelOrShape)
{
	if (!IsEnabled())
	{
		return;
	}
	TArray<const TCHAR*> Parts;
	switch (ModelOrShape)
	{
	case 0x01003D10:
		Parts = { TEXT("Mound") };
		break;
	case 0x06150000:
		Parts = { TEXT("Passage") };
		break;
	case 0x06150001:
		Parts = { TEXT("Terminus") };
		break;
	case 0x01003D13:
		Parts = { TEXT("Skin"), TEXT("Timber"), TEXT("Bronze"), TEXT("Rope"), TEXT("Straw"),
			TEXT("Seat"), TEXT("Threshold") };
		break;
	case 0x06160000:
		Parts = { TEXT("Band"), TEXT("Trim"), TEXT("Boards"), TEXT("Overhead") };
		break;
	case 0x06160001:
		Parts = { TEXT("MiddleLining"), TEXT("MiddleOak") };
		break;
	case 0x06160003:
		Parts = { TEXT("Hatch") };
		break;
	case 0x06160004:
		Parts = { TEXT("UpperLining"), TEXT("UpperOak") };
		break;
	default:
		return;
	}
	if (!Source.GetOwner() || !Source.GetStaticMesh() || UAcHoltburgPresentationComponent::ReplacesSource(Source))
	{
		return;
	}
	// Load a complete set before replacing the source. These trial assets have no
	// hard references from a map or shared material when the switch is off.
	TArray<UStaticMesh*> Meshes;
	for (const TCHAR* Part : Parts)
	{
		const FString Path = FString::Printf(
			TEXT("/Game/Mattekar/Rendition/WorldArt/VissidalTrial/SM_Reef%s.SM_Reef%s"), Part, Part);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
		if (!Mesh)
		{
			return;
		}
		Meshes.Add(Mesh);
	}
	for (UStaticMesh* Mesh : Meshes)
	{
		UStaticMeshComponent* Facing = UAcHoltburgPresentationComponent::AddMesh(
			Source, Source, Mesh, EAcPresentationLighting::SourceProxy);
		if (!Facing)
		{
			return;
		}
		// Keep the camera on the same main surface as the in-game study.
		if (Mesh != Meshes[0])
		{
			AcUtil::OptOutOfCameraCollision(*Facing);
		}
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::SourceProxy);
}

// Scenery batches are keyed by setup. Share geometry, maps and weather
// materials without writing the pigment to a shared dynamic instance.
void AcVissidalTrial::BindPigment(UStaticMeshComponent& Component, uint32 ModelId)
{
	if (ModelId != 0x020014A7 && ModelId != 0x020014B0 && ModelId != 0x020014A8 && ModelId != 0x020014B1)
	{
		return;
	}
	if (IsTintedReefMesh(Component.GetStaticMesh()))
	{
		const bool bJade = ModelId == 0x020014A7 || ModelId == 0x020014B0;
		Component.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ReefPigment, bJade ? 1.0f : 2.0f);
	}
}
#endif
