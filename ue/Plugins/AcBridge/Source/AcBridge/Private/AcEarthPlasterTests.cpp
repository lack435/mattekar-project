#include "AcEarthTunnel.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEarthPlasterTest, "Mattekar.WorldStream.EarthPlasterTransition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEarthPlasterTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : AcEarthTunnel::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("native fixture"), Cube))
	{
		return false;
	}
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	UMaterialInterface* Original = Native->GetMaterial(0);
	Native->GetStaticMaterials() = {FStaticMaterial(Original, TEXT("a")), FStaticMaterial(Original, TEXT("b")),
		FStaticMaterial(Original, TEXT("c")), FStaticMaterial(Original, TEXT("d"))};
	const TMap<FName, int32> Slots = {{TEXT("a"), 0}, {TEXT("b"), 1}, {TEXT("c"), 2}, {TEXT("d"), 3}};
	FAcEnvCell Cell;
	Cell.Tunnel.Part = 4;
	Cell.Tunnel.MaskSlots = {2, 0, 3, 1};
	Cell.Surfaces = {0x08000247, 0x08000248, 0x08000246, 0x08000245};
	Cell.AcPos = FVector(17, -23, 4);
	Cell.AcRot = FQuat(FVector::UpVector, FMath::DegreesToRadians(45.0));
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.OtherCell = static_cast<uint16>(Index + 1);
		Portal.bEarthOpening = Portal.bHasBounds = true;
		const double Y = Index == 0 ? -5.0 : 5.0;
		Portal.Min = FVector(-2.66667, Y, 0);
		Portal.Max = FVector(2.66667, Y, 3.75);
	}
	TArray<FAcEnvCell> Rooms;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FAcEnvCell& Room = Rooms.AddDefaulted_GetRef();
		Room.AcRot = Cell.AcRot;
		Room.AcPos = Cell.AcPos + Cell.AcRot.RotateVector(FVector(0, Index == 0 ? -10.0 : 10.0, 0));
		Room.Surfaces = {0x08000373, 0x08000374};
		FAcEnvCellPortal& Opening = Room.Portals.AddDefaulted_GetRef();
		Opening.bEarthOpening = Opening.bHasBounds = true;
		const double Y = Index == 0 ? 5.0 : -5.0;
		Opening.Min = FVector(-2.66667, Y, 0);
		Opening.Max = FVector(2.66667, Y, 3.75);
	}
	auto FindCell = [&Rooms](uint16 Index) -> const FAcEnvCell*
	{
		return Index > 0 && Rooms.IsValidIndex(Index - 1) ? &Rooms[Index - 1] : nullptr;
	};
	auto SpawnShell = [&]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Shell->SetStaticMesh(Native);
		Shell->ComponentTags.Add(TEXT("MattekarDungeonShell"));
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Shell->RegisterComponent();
		return Shell;
	};
	auto CheckSelection = [&](const TCHAR* Label, bool bPlaster)
	{
		UStaticMeshComponent* Shell = SpawnShell();
		if (!TestTrue(Label, AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell)))
		{
			return;
		}
		UAcHoltburgPresentationComponent* Owner = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("shared presentation owner"), Owner))
		{
			return;
		}
		TestEqual(TEXT("one body and only the supported collar pair"), Owner->Additions.Num(), bPlaster ? 3 : 1);
		TestEqual(TEXT("fitted soil only accompanies matching collars"),
			Owner->Additions[0]->GetStaticMesh()->GetPathName().Contains(TEXT("/PlasterTransition/")), bPlaster);
		Owner->Present(true);
		int32 Collars = 0;
		for (const UStaticMeshComponent* Addition : Owner->Additions)
		{
			TestEqual(TEXT("native collision remains authoritative"), Addition->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			TestTrue(TEXT("shared architecture lighting admission"), Addition->LightingChannels.bChannel1 && Addition->bCastShadowAsTwoSided);
			if (Addition->ComponentHasTag(TEXT("MattekarEarthPlasterBoundary")))
			{
				++Collars;
				TestTrue(TEXT("collar follows either canonical mouth"), FMath::IsNearlyEqual(FMath::Abs(Addition->GetRelativeLocation().Y), 500.0, .01));
			}
		}
		TestEqual(TEXT("one owner per mouth"), Collars, bPlaster ? 2 : 0);
		TestTrue(TEXT("native source is masked after the complete bundle"), Shell->GetMaterial(0) != Original);
		TestFalse(TEXT("native GI hands over with its presentation"), Shell->bAffectDynamicIndirectLighting);
		TestFalse(TEXT("reattach creates no duplicates"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell));
		Owner->Present(false);
		TestTrue(TEXT("Classic restores all native finishes"), Shell->GetMaterial(0) == Original && Shell->GetMaterial(3) == Original);
		TestEqual(TEXT("Classic preserves native camera blocking"), Shell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
		TestTrue(TEXT("Classic restores native GI"), Shell->bAffectDynamicIndirectLighting);
	};
	CheckSelection(TEXT("translated and rotated profile matches by actual finishes"), true);
	Rooms[1].Surfaces[1] = 0x08000526;
	CheckSelection(TEXT("one other finish retains the ordinary earth body"), false);
	Rooms[1].Surfaces[1] = 0x08000374;
	Rooms[0].Portals[0].Max.X += .3;
	Rooms[0].Portals[0].Min.X -= .3;
	CheckSelection(TEXT("equal centres with different opening bounds do not match"), false);
	Rooms[0].Portals[0].Max.X -= .3;
	Rooms[0].Portals[0].Min.X += .3;
	const FAcEnvCell SavedRoom = Rooms[0];
	const FVector OpeningCenter = Cell.AcPos + Cell.AcRot.RotateVector(FVector(0, -5, 1.875));
	Rooms[0].AcRot = Cell.AcRot * FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0));
	Rooms[0].AcPos = OpeningCenter - Rooms[0].AcRot.RotateVector(FVector(0, 5, 1.875));
	CheckSelection(TEXT("crossing planes with identical world bounds do not match"), false);
	Rooms[0] = SavedRoom;
	Rooms[1].Portals[0].bEarthOpening = false;
	CheckSelection(TEXT("an unrecognized reciprocal opening is not guessed"), false);
	Rooms[1].Portals[0].bEarthOpening = true;
	Rooms[1].Surfaces.Add(0x08000539);
	CheckSelection(TEXT("the corridor finish family is excluded"), false);
	Rooms[1].Surfaces.Pop();
	Cell.Portals[1].OtherCell = 99;
	CheckSelection(TEXT("an absent neighbour does not trim the opposite end"), false);
	Cell.Portals[1].OtherCell = 2;
	UStaticMesh* Collar = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/PlasterTransition/SM_Collar.SM_Collar"));
	if (TestNotNull(TEXT("saved collar"), Collar))
	{
		UMaterialInterface* Stone = Collar->GetMaterial(0);
		ON_SCOPE_EXIT { SetSavedMeshSlot(*Collar, 0, Stone); };
		SetSavedMeshSlot(*Collar, 0, nullptr);
		UStaticMeshComponent* Shell = SpawnShell();
		TestFalse(TEXT("an incomplete collar preserves the complete native bundle"), AcEarthTunnel::Attach(*Shell, Cell, Slots, FindCell));
		TestTrue(TEXT("no source materials hidden on failed admission"), Shell->GetMaterial(0) == Original);
		TestNull(TEXT("no partial fitted body admitted"), Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	}
	return true;
}
#endif
