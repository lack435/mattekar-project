#include "AcDungeonRegionMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonDressing.h"
#include "AcFurnishedChamber.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonRegionTest,
	"Mattekar.Rendering.DungeonRegions.GeometryFinishAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonRegionTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 123;
	Cell.Surfaces = {0x0800037F, 0x08000373}; // deliberately not material-slot order
	FAcEnvCellRegion Floor;
	Floor.Kind = 1; Floor.Slot = 1;
	Floor.Outline = {FVector2D(-5,-5), FVector2D(5,-5), FVector2D(-5,5)};
	FAcEnvCellRegion Ceiling;
	Ceiling.Kind = 2; Ceiling.Slot = 0; Ceiling.Height = 4;
	Ceiling.Outline = {FVector2D(-5,-5), FVector2D(5,-5), FVector2D(5,5), FVector2D(-5,5)};
	Cell.Regions = {Floor, Ceiling};

	// The kits read the recipe: its floor and ceiling surfaces, and the ceiling pieces (modelled at 6 m).
	const FString Root = AcFurnishedChamber::AssetRoot;
	FAcDungeonRecipeKit Kit;
	Kit.Name = TEXT("Test");
	Kit.FloorSurfaces = {0x08000373};
	Kit.CeilingSurfaces = {0x0800037F};
	Kit.CeilingPieces = {FSoftObjectPath(Root + TEXT("SM_CeilingBoards.SM_CeilingBoards")),
		FSoftObjectPath(Root + TEXT("SM_CeilingBeams.SM_CeilingBeams"))};
	Kit.CeilingPieceHeight = 600.0;
	UAcDungeonDressing* Dressing = NewObject<UAcDungeonDressing>();
	TestFalse(TEXT("without a recipe nothing is styled"), Dressing->FindRegionKit(Cell, Ceiling) || Dressing->HasStyledFloor(Cell));
	Dressing->RecipeKits = {Kit};
	TestNotNull(TEXT("the recipe's ceiling surface qualifies"), Dressing->FindRegionKit(Cell, Ceiling));
	TestNotNull(TEXT("and its floor surface"), Dressing->FindRegionKit(Cell, Floor));
	FAcEnvCell Other = Cell;
	Other.Surfaces = {0x080000DB, 0x080000DA};
	TestNull(TEXT("another ceiling finish stays native"), Dressing->FindRegionKit(Other, Ceiling));
	TestTrue(TEXT("the recipe's floor requests decoration lift"), Dressing->HasStyledFloor(Cell));
	TestFalse(TEXT("other floor finish requests no lift"), Dressing->HasStyledFloor(Other));
	TestTrue(TEXT("a dressed cell"), Dressing->IsDressed(Cell));

	// The recipe's floor operator clips its donor through AcDungeonRegionMesh, with every level kept.
	for (const FSoftObjectPath& Path : AcFurnishedChamber::AssetPaths()) { Path.TryLoad(); }
	UStaticMesh* Donor = LoadObject<UStaticMesh>(nullptr, *(Root + TEXT("SM_Floor.SM_Floor")));
	if (!TestNotNull(TEXT("saved floor donor"), Donor)) { return false; }
	TArray<TArray<FProcMeshSection>> Source;
	if (!TestTrue(TEXT("saved LOD geometry is CPU readable"), AcDungeonRegionMesh::Read(*Donor, Source))) { return false; }
	for (const TArray<FProcMeshSection>& Level : Source)
	{
		TArray<FProcMeshSection> Sections;
		AcDungeonRegionMesh::Clip(Level, Floor, Sections);
		bool bInside = Sections.ContainsByPredicate([](const FProcMeshSection& Section) { return !Section.ProcVertexBuffer.IsEmpty(); });
		for (const FProcMeshSection& Section : Sections)
		{
			for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer) { bInside &= Vertex.Position.X - Vertex.Position.Y <= .001; }
		}
		TestTrue(TEXT("each clipped level is nonempty and inside the diagonal region"), bInside);
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Donor, GetTransientPackage());
	UMaterialInterface* Original = Native->GetMaterial(0);
	Native->GetStaticMaterials() = {FStaticMaterial(Original, TEXT("ceiling")), FStaticMaterial(Original, TEXT("floor"))};
	const TMap<FName, int32> Slots = {{TEXT("ceiling"), 0}, {TEXT("floor"), 1}};
	for (int32 Copy = 0; Copy < 2; ++Copy)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Shell->SetStaticMesh(Native);
		Shell->SetRelativeRotation(FRotator(0, Copy * 90, 0));
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->RegisterComponent();
		Dressing->DressCeilings(*Shell, Other, Slots);
		TestNull(TEXT("unsupported finishes create no owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		Dressing->DressCeilings(*Shell, Cell, Slots);
		Dressing->DressCeilings(*Shell, Cell, Slots);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("existing presentation owns regions"), Owner)) { continue; }
		Owner->Present(true);
		TestEqual(TEXT("the recipe's two ceiling pieces, no duplicates and no floor"), Owner->Additions.Num(), 2);
		TestTrue(TEXT("the native floor keeps its binding (the recipe family lays floors)"), Shell->GetMaterial(1) == Original);
		for (UStaticMeshComponent* Addition : Owner->Additions)
		{
			TestEqual(TEXT("no gameplay collision added"), Addition->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			TestTrue(TEXT("a ceiling piece"), Addition->ComponentHasTag(TEXT("MattekarDungeonCeiling")));
			TestTrue(TEXT("dropped from its 6 m model to the 4 m region"), FMath::IsNearlyEqual(Addition->GetRelativeLocation().Z, -200.0));
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native materials"), Shell->GetMaterial(0) == Original && Shell->GetMaterial(1) == Original);
		TestEqual(TEXT("native collision retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		for (UStaticMeshComponent* Addition : Owner->Additions) { TestFalse(TEXT("Classic hides additions"), Addition->IsVisible()); }
	}
	AActor* RugActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Rug = NewObject<UStaticMeshComponent>(RugActor);
	RugActor->SetRootComponent(Rug);
	Rug->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
	Rug->RegisterComponent();
	TestTrue(TEXT("flat native rug lifts onto the slate"), Dressing->HasStyledFloor(Cell) &&
		AcFurnishedChamber::AttachFloorDecoration(*Rug, 0.0));
	if (UAcHoltburgPresentationComponent* RugOwner = RugActor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		RugOwner->Present(true);
		TestTrue(TEXT("rug copy sits one cm higher"), RugOwner->Additions.Num() == 1 &&
			FMath::IsNearlyEqual(RugOwner->Additions[0]->GetRelativeLocation().Z, 1.0));
		RugOwner->Present(false);
		TestTrue(TEXT("Classic recovers native rug"), Rug->IsVisible() && !RugOwner->Additions[0]->IsVisible());
	}
	World->DestroyWorld(false);
	Dressing->Reset();
	return true;
}
#endif
