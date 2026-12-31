#include "AcSanctuaryDungeon.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonDressing.h"
#include "AcDungeonRegionMesh.h"
#include "AcEnvCellPatch.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryDungeonTest,
	"Mattekar.Rendering.SanctuaryDungeon.GenerationFinishAndReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryDungeonTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 123;
	Cell.Surfaces = {0x080004DA,0x08000671};
	FAcEnvCellPatch Floor;
	Floor.Slot = 1; Floor.Distance = -20.8f;
	Floor.Outline = {FVector2D(-4,-19),FVector2D(10,-19),FVector2D(10,1),FVector2D(-4,1)};
	FAcEnvCellPatch Ceiling = Floor;
	Ceiling.Slot = 0; Ceiling.Normal = -FVector::UpVector; Ceiling.Distance = 16.1f;
	// In a downward patch frame, v = -y. Two strips preserve the northwest stair hole.
	Ceiling.Outline = {FVector2D(-4,6),FVector2D(10,6),FVector2D(10,19),FVector2D(-4,19)};
	FAcEnvCellPatch CeilingNorth = Ceiling;
	CeilingNorth.Outline = {FVector2D(-2,-1),FVector2D(10,-1),FVector2D(10,6),FVector2D(-2,6)};
	FAcEnvCellPatch Wall;
	Wall.Slot = 0; Wall.Normal = FVector(0,-1,0); Wall.Distance = -1;
	Wall.Outline = {FVector2D(-4,-20.8),FVector2D(10,-20.8),FVector2D(10,-16.1),FVector2D(-4,-16.1)};
	Cell.Patches = {Floor,Ceiling,CeilingNorth,Wall};
	TestEqual(TEXT("actual finishes select floors and mixed wall/ceiling slot"), AcSanctuaryDungeon::StyledSlots(Cell), 3u);
	TestTrue(TEXT("native floor decorations can follow the shallow paving"), AcSanctuaryDungeon::HasFloor(Cell));
	FAcEnvCell ExistingOwner = Cell; ExistingOwner.ShapeKey = 0x03E20015;
	TestEqual(TEXT("existing architecture wins before its component tag is attached"), AcSanctuaryDungeon::StyledSlots(ExistingOwner), 0u);
	FAcEnvCell Other = Cell; Other.Surfaces = {0x08000374,0x08000373};
	TestEqual(TEXT("same geometry with Academy finishes stays with its own style"), AcSanctuaryDungeon::StyledSlots(Other), 0u);
	FAcEnvCell Unsupported = Cell;
	FAcEnvCellPatch Slope = Wall; Slope.Normal = FVector(.8,0,.6);
	Unsupported.Patches.Add(Slope);
	TestEqual(TEXT("unsupported face prevents partially masking a shared slot"), AcSanctuaryDungeon::StyledSlots(Unsupported), 2u);
	FAcEnvCell LowShrine = Cell;
	LowShrine.ShapeKey = 0x03E4000D;
	LowShrine.Surfaces = {0x08000233, 0x08000757};
	TestEqual(TEXT("low shrine actual palette reuses the shared kit"), AcSanctuaryDungeon::StyledSlots(LowShrine), 3u);
	FAcEnvCell OtherGeometry = LowShrine;
	OtherGeometry.ShapeKey = 0x00960000;
	TestEqual(TEXT("common legacy finishes do not select unrelated geometry"), AcSanctuaryDungeon::StyledSlots(OtherGeometry), 0u);
	LowShrine.Patches.Add(Slope);
	TestEqual(TEXT("mixed slope slot remains native in the low shrine"), AcSanctuaryDungeon::StyledSlots(LowShrine), 2u);
	FAcEnvCell Variant = Cell;
	Variant.ShapeKey = 0x03E50008;
	Variant.Surfaces = {0x08000233};
	for (FAcEnvCellPatch& Patch : Variant.Patches) { Patch.Slot = 0; }
	TestEqual(TEXT("variant masonry shared by floor wall and ceiling takes all three roles"), AcSanctuaryDungeon::StyledSlots(Variant), 1u);
	TestTrue(TEXT("variant shared masonry includes the patterned floor"), AcSanctuaryDungeon::HasFloor(Variant));
	FAcEnvCell VariantLanding = Cell; VariantLanding.ShapeKey = 0x03E50011;
	VariantLanding.Surfaces = {0x08000790, 0x08000372};
	TestEqual(TEXT("variant stair landing uses its actual wall ceiling and floor finishes"), AcSanctuaryDungeon::StyledSlots(VariantLanding), 3u);
	FAcEnvCell VariantJamb = Cell; VariantJamb.ShapeKey = 0x03E50019;
	VariantJamb.Surfaces = {0x080004D9, 0x080004DA};
	TestEqual(TEXT("variant doorway wall and ceiling sharing a finish are dressed together"), AcSanctuaryDungeon::StyledSlots(VariantJamb), 3u);
	OtherGeometry = VariantJamb; OtherGeometry.ShapeKey = 0x00960000;
	TestEqual(TEXT("doorway ceiling finish is scoped to the variant family"), AcSanctuaryDungeon::StyledSlots(OtherGeometry), 2u);
	OtherGeometry = Variant; OtherGeometry.ShapeKey = 0x00960000;
	TestEqual(TEXT("variant finish does not spread to unrelated geometry"), AcSanctuaryDungeon::StyledSlots(OtherGeometry), 0u);
	FAcEnvCell VariantCave = Cell; VariantCave.ShapeKey = 0x03E5001B;
	VariantCave.Surfaces = {0x080006E3, 0x080001F7};
	TestEqual(TEXT("variant moss and rock cave keeps its own treatment"), AcSanctuaryDungeon::StyledSlots(VariantCave), 0u);
	FAcEnvCell FortBasement = Variant; FortBasement.ShapeKey = 0x03E2000F;
	TestEqual(TEXT("fort basement shared masonry takes floor wall and ceiling roles"), AcSanctuaryDungeon::StyledSlots(FortBasement), 1u);
	TestTrue(TEXT("fort basement receives the shared patterned floor"), AcSanctuaryDungeon::HasFloor(FortBasement));
	FAcEnvCell FortLanding = Cell; FortLanding.ShapeKey = 0x03E2000C;
	FortLanding.Surfaces = {0x08000790, 0x08000372};
	TestEqual(TEXT("earthen landing keeps its separate finish owner"), AcSanctuaryDungeon::StyledSlots(FortLanding), 0u);
	FAcEnvCell FortHall = Cell; FortHall.ShapeKey = 0x03E20010;
	FortHall.Surfaces = {0x08000756, 0x08000757};
	for (FAcEnvCellPatch& Patch : FortHall.Patches)
	{
		if (Patch.Normal.Z < -.999) { Patch.Slot = 1; }
	}
	TestEqual(TEXT("fort hall shared floor ceiling finish and masonry walls are dressed"), AcSanctuaryDungeon::StyledSlots(FortHall), 3u);
	OtherGeometry = FortHall; OtherGeometry.ShapeKey = 0x00960000;
	TestEqual(TEXT("fort hall palette does not select unrelated geometry"), AcSanctuaryDungeon::StyledSlots(OtherGeometry), 0u);
	FortHall.Surfaces[0] = 0x0800027B;
	TestEqual(TEXT("fort decorative wall finish remains native"), AcSanctuaryDungeon::StyledSlots(FortHall), 2u);
	FortBasement.Patches.Add(Slope);
	TestEqual(TEXT("fort mixed slope slot cannot be partly masked"), AcSanctuaryDungeon::StyledSlots(FortBasement), 0u);
	Variant.Patches.Add(Slope);
	TestEqual(TEXT("variant mixed slope slot cannot be partly masked"), AcSanctuaryDungeon::StyledSlots(Variant), 0u);
	AcSanctuaryDungeon::FModuleLods Modules;
	TArray<UStaticMesh*> Donors;
	const TArray<FSoftObjectPath> Paths = AcSanctuaryDungeon::AssetPaths();
	for (int32 Index = 0; Index < 7; ++Index)
	{
		UStaticMesh* Donor = Cast<UStaticMesh>(Paths[Index].TryLoad());
		if (!TestNotNull(TEXT("saved shared module"), Donor)) { return false; }
		Donors.Add(Donor);
		if (!TestTrue(TEXT("four CPU-readable source LODs"), AcDungeonRegionMesh::Read(*Donor, Modules.AddDefaulted_GetRef()) && Donor->GetNumLODs() == 4)) { return false; }
	}
	TArray<FMeshDescription> Descriptions; Descriptions.SetNum(4);
	TArray<const FMeshDescription*> Lods;
	int32 PreviousTriangles = MAX_int32;
	for (int32 Lod = 0; Lod < 4; ++Lod)
	{
		TArray<FProcMeshSection> Sections;
		if (!TestTrue(TEXT("generated geometry builds"), AcSanctuaryDungeon::Build(Cell,3,Modules,Lod,Sections))) { return false; }
		int32 Triangles = 0;
		for (const FProcMeshSection& Section : Sections)
		{
			Triangles += Section.ProcIndexBuffer.Num()/3;
			for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
			{
				if (Vertex.Position.ContainsNaN() || Vertex.Normal.ContainsNaN() || !FMath::IsNearlyEqual(Vertex.Normal.SizeSquared(),1.0,.01))
				{
					AddError(TEXT("non-finite geometry or invalid normal")); return false;
				}
			}
		}
		TestTrue(TEXT("authored LODs reduce"), Triangles <= PreviousTriangles); PreviousTriangles = Triangles;
		for (const FProcMeshVertex& Vertex : Sections[2].ProcVertexBuffer)
		{
			if (Vertex.Position.X < -200.001 && Vertex.Position.Y < 599.999)
			{
				AddError(TEXT("ceiling covered the extracted stair aperture")); return false;
			}
		}
		if (!TestTrue(TEXT("complete generated mesh description"), AcHoltburgDetailMesh::BuildDescription(Sections,Descriptions[Lod]))) { return false; }
		Lods.Add(&Descriptions[Lod]);
	}
	UAcDungeonDressing* Dressing = NewObject<UAcDungeonDressing>();
	Dressing->bSanctuaryRead = true;
	Dressing->SanctuaryModules = MakeShared<const AcSanctuaryDungeon::FModuleLods,ESPMode::ThreadSafe>(MoveTemp(Modules));
	Dressing->SanctuaryMaterials = {Donors[6]->GetMaterial(0),Donors[0]->GetMaterial(0),Donors[5]->GetMaterial(0)};
	Dressing->SanctuaryHidden = Cast<UMaterialInterface>(Paths.Last().TryLoad());
	const uint64 Key = (static_cast<uint64>(Cell.ShapeKey)<<32)|3u;
	Dressing->PendingSanctuary.Add(Key);
	Dressing->FinishSanctuary(Key,AcHoltburgDetailMesh::BuildRenderData(Lods,3),0);
	UStaticMesh* Generated = Dressing->SanctuaryMeshes.FindRef(Key);
	if (!TestNotNull(TEXT("shared worker mesh created"), Generated)) { return false; }
	TestEqual(TEXT("generated mesh keeps four distance levels"),Generated->GetNumLODs(),4);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview,false);
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Donors[0],GetTransientPackage());
	UMaterialInterface* Original = Native->GetMaterial(0);
	Native->GetStaticMaterials() = {FStaticMaterial(Original,TEXT("floor")),FStaticMaterial(Original,TEXT("wall"))};
	const TMap<FName,int32> Slots = {{TEXT("floor"),1},{TEXT("wall"),0}};
	for (int32 Copy = 0; Copy < 2; ++Copy)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell); Shell->SetStaticMesh(Native); Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->RegisterComponent(); Actor->SetActorTransform(FTransform(FRotator(0,Copy*137,0),FVector(Copy*20000,0,0)));
		Dressing->DressSanctuary(*Shell,Other,Slots);
		TestNull(TEXT("another style creates no owner"),Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		Dressing->DressSanctuary(*Shell,Cell,Slots); Dressing->DressSanctuary(*Shell,Cell,Slots);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("existing presentation owner"),Owner)) { continue; }
		Owner->Present(true);
		TestEqual(TEXT("one addition per cell despite repeated binding"),Owner->Additions.Num(),1);
		TestTrue(TEXT("rotated placements share the cached mesh"),Owner->Additions[0]->GetStaticMesh()==Generated);
		TestEqual(TEXT("drawing adds no gameplay collision"),Owner->Additions[0]->GetCollisionEnabled(),ECollisionEnabled::NoCollision);
		TestEqual(TEXT("native collision is retained"),Shell->GetCollisionEnabled(),ECollisionEnabled::QueryOnly);
		TestTrue(TEXT("native slot mapping is order-independent"),Shell->GetMaterial(0)==Dressing->SanctuaryHidden && Shell->GetMaterial(1)==Dressing->SanctuaryHidden);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native bindings and hides generated art"),Shell->GetMaterial(0)==Original && Shell->GetMaterial(1)==Original && !Owner->Additions[0]->IsVisible());
	}
	World->DestroyWorld(false); Dressing->Reset();
	TestTrue(TEXT("teardown clears cache and pending work"),Dressing->SanctuaryMeshes.IsEmpty() && Dressing->PendingSanctuary.IsEmpty());
	return true;
}
#endif
