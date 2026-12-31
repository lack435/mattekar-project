#include "AcDungeonArch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcDungeonDressing.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonArchTest,
	"Mattekar.Rendering.DungeonArch.ProfileFinishAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonArchTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08000539, 0x08000374, 0x08000373, 0x080000DD, 0x0800037C};
	Cell.Arch.Profile = 1;
	Cell.Arch.FloorSlot = 2;
	Cell.Arch.StyleSlots = {1};
	Cell.Arch.MaskSlots = {1, 4};
	Cell.Arch.Center = FVector(-2.5, 2.5, 0);
	Cell.Arch.Normal = FVector2D(UE_INV_SQRT_2, UE_INV_SQRT_2);
	TestTrue(TEXT("recognized outline and actual mineral/slate finish qualify"), AcDungeonArch::IsStyled(Cell));
	FAcEnvCell Other = Cell;
	Other.Surfaces[1] = 0x080000DA;
	TestFalse(TEXT("same shape with another wall finish stays native"), AcDungeonArch::IsStyled(Other));
	Other = Cell;
	Other.Surfaces[2] = 0x080000DC;
	TestFalse(TEXT("another floor family stays native"), AcDungeonArch::IsStyled(Other));
	Other = Cell;
	Other.Arch.Profile = 0;
	TestFalse(TEXT("unrecognized outline stays native"), AcDungeonArch::IsStyled(Other));
	for (const FSoftObjectPath& Path : AcDungeonArch::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("native fixture mesh"), Cube)) { World->DestroyWorld(false); return false; }
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	UMaterialInterface* Original = Native->GetMaterial(0);
	Native->GetStaticMaterials() = {FStaticMaterial(Original, TEXT("floor")), FStaticMaterial(Original, TEXT("wall")),
		FStaticMaterial(Original, TEXT("crown"))};
	const TMap<FName, int32> Slots = {{TEXT("floor"), 2}, {TEXT("wall"), 1}, {TEXT("crown"), 4}};
	UAcDungeonDressing* Dressing = NewObject<UAcDungeonDressing>();
	// The shared async kit is already loaded above. Exercise the actual arch-only
	// cell path (no recipe kit: the arch alone dresses it).
	for (const uint8 Profile : {uint8(1), uint8(2)})
	{
		Cell.Arch.Profile = Profile;
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Shell->SetStaticMesh(Native);
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->RegisterComponent();
		TestFalse(TEXT("incomplete native slot mapping leaves drawing untouched"),
			AcDungeonArch::Attach(*Shell, Cell, {{TEXT("wall"), 1}}));
		TestTrue(TEXT("no incomplete overlay or mask"), Shell->GetMaterial(1) == Original &&
			!Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		Dressing->DressCell(*Shell, Cell, 0x8C040100u, Slots, [](uint16) -> const FAcEnvCell* { return nullptr; });
		TestTrue(TEXT("complete profile attaches through dungeon dressing"), Shell->ComponentHasTag(TEXT("MattekarDungeonArchBound")));
		TestFalse(TEXT("a repeated attach adds no duplicate"), AcDungeonArch::Attach(*Shell, Cell, Slots));
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("existing presentation owner"), Owner)) { continue; }
		Owner->Present(true);
		TestTrue(TEXT("native floor remains bound"), Shell->GetMaterial(0) == Original);
		TestTrue(TEXT("old skin masked after complete attach"), Shell->GetMaterial(1) != Original && Shell->GetMaterial(2) != Original);
		TestEqual(TEXT("one shared saved mesh per opening"), Owner->Additions.Num(), 1);
		if (Owner->Additions.Num() == 1)
		{
			UStaticMeshComponent* Addition = Owner->Additions[0];
			TestTrue(TEXT("extracted placement frame used"), Addition->GetRelativeLocation().Equals(FVector(-250, -250, 0)) &&
				FMath::IsNearlyEqual(Addition->GetRelativeRotation().Yaw, -45.0, .01));
			TestEqual(TEXT("arch adds no collision"), Addition->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores all native bindings"), Shell->GetMaterial(0) == Original &&
			Shell->GetMaterial(1) == Original && Shell->GetMaterial(2) == Original);
		TestEqual(TEXT("native collision retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestTrue(TEXT("Classic hides overlay"), Owner->Additions.Num() == 1 && !Owner->Additions[0]->IsVisible());
	}
	World->DestroyWorld(false);
	return true;
}
#endif
