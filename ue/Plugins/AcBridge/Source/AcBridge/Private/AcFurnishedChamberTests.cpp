#include "AcFurnishedChamber.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonSpaces.h"
#include "AcFireComponent.h"
#include "AcFurnishedChamberHearthComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFurnishedChamberTest,
	"Mattekar.Rendering.FurnishedChamber.EdgesFinishAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static FAcEnvCellPortal ChamberPortal(uint16 Other, const FVector& Min, const FVector& Max)
{
	FAcEnvCellPortal Portal;
	Portal.OtherCell = Other;
	Portal.bHasBounds = true;
	Portal.Min = Min;
	Portal.Max = Max;
	return Portal;
}

// Live 8C04 data (landblock_envcell_portals.bin): the cells' openings in their own frames.
static FAcEnvCell ChamberCell(TArray<uint32> Surfaces, TArray<FAcEnvCellPortal> Portals)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x01C90000;
	Cell.Surfaces = MoveTemp(Surfaces);
	Cell.Portals = MoveTemp(Portals);
	return Cell;
}

static const FAcEnvCellPortal GreeterArch = ChamberPortal(0x01B4, FVector(-5, -2.67, 0), FVector(-5, 2.67, 3.75));
static const FAcEnvCellPortal GreeterCeiling = ChamberPortal(0x02E2, FVector(-5, -5, 6), FVector(5, 5, 6));

bool FAcFurnishedChamberTest::RunTest(const FString&)
{
	using namespace AcDungeonSpaces;
	const TArray<uint32> Academy = {0x08000374, 0x08000373, 0x08000034};
	const FAcEnvCell Greeter = ChamberCell(Academy, {GreeterArch, GreeterCeiling});
	FAcEnvCell Cap;
	Cap.ShapeKey = 0x00CA0000;
	Cap.Surfaces = {0x0800037F};
	FAcEnvCell Upper;
	Upper.ShapeKey = 0x00630000;
	Upper.Surfaces = {0x0800037C, 0x0800037F, 0x08000034};
	Upper.Statics.AddDefaulted();

	// The hall's 0x01F4: full sides to its neighbours, an arch out, an upper storey above.
	const FCellEdges Hall = Classify(ChamberCell(Academy, {
		ChamberPortal(0x01DF, FVector(-5, -2.67, 0), FVector(-5, 2.67, 3.75)),
		ChamberPortal(0x0220, FVector(5, -5, 0), FVector(5, 5, 6)),
		ChamberPortal(0x01F5, FVector(-5, -5, 0), FVector(5, -5, 6)),
		ChamberPortal(0x02EF, FVector(-5, -5, 6), FVector(5, 5, 6))}));
	TestFalse(TEXT("an envelope room classifies"), Hall.bUnclassified);
	TestTrue(TEXT("a whole-side portal is open to the neighbour"), Hall.Side(ESide::PlusX).Kind == EEdge::Open &&
		Hall.Side(ESide::PlusX).OtherCell == 0x0220 && Hall.Side(ESide::MinusY).Kind == EEdge::Open);
	TestTrue(TEXT("a centred arch is an opening of its size"), Hall.Side(ESide::MinusX).Kind == EEdge::Opening &&
		FMath::IsNearlyEqual(Hall.Side(ESide::MinusX).WidthMeters, 5.34f, 0.01f) &&
		FMath::IsNearlyEqual(Hall.Side(ESide::MinusX).CenterMeters, 0.0f, 0.01f));
	TestTrue(TEXT("a wall without a portal is solid"), Hall.Side(ESide::PlusY).Kind == EEdge::Solid);
	TestEqual(TEXT("the ceiling names the cell above"), Hall.CeilingCell, uint16(0x02EF));
	TestTrue(TEXT("a portal off the envelope is unclassified"), Classify(ChamberCell(Academy, {
		ChamberPortal(0x0200, FVector(2, -1, 0), FVector(2, 1, 3))})).bUnclassified);
	TestTrue(TEXT("a cell without portal data is unclassified"), Classify(ChamberCell(Academy, {})).bUnclassified);

	using AcFurnishedChamber::FRoomPlan;
	TMap<uint16, FAcEnvCell> Block;
	auto Find = [&Block](uint16 Index) { return static_cast<const FAcEnvCell*>(Block.Find(Index)); };
	auto Modules = [](const FRoomPlan& Plan)
	{
		TArray<FString> Result;
		for (const FRoomPlan::FSide& Side : Plan.Sides)
		{
			Result.Add(FString::Printf(TEXT("%s@%d"), *Side.Module.ToString(), FMath::RoundToInt(Side.YawDegrees)));
		}
		return FString::Join(Result, TEXT(" "));
	};
	Block.Add(0x02E2, Cap);
	Block.Add(0x02E6, Upper);
	FRoomPlan Plan;
	TestTrue(TEXT("the greeter room plans"), AcFurnishedChamber::Plan(Greeter, Find, Plan));
	TestEqual(TEXT("an arch and three solid walls, all inside corners"), Modules(Plan),
		FString(TEXT("SideArchCC@0 SideSolidCC@90 SideSolidCC@180 SideSolidCC@270")));
	TestEqual(TEXT("four inside corners take posts"), Plan.CornerYawDegrees.Num(), 4);
	TestTrue(TEXT("a cap closes the ceiling"), Plan.bClosedCeiling);
	TestTrue(TEXT("the stair room plans"), AcFurnishedChamber::Plan(ChamberCell(Academy, {GreeterArch,
		ChamberPortal(0x02E6, FVector(-5, -5, 6), FVector(5, 5, 6))}), Find, Plan));
	TestFalse(TEXT("an upper storey leaves the ceiling open"), Plan.bClosedCeiling);
	TestEqual(TEXT("its inside corners take posts through both storeys"), Plan.CornerModule, FName(TEXT("TallCornerPost")));

	// The upper storey over the stair room: walled all round, its own ceiling, its floor open below.
	FAcEnvCell Loft = Upper;
	Loft.Portals = {ChamberPortal(0x01B6, FVector(-5, -5, 0), FVector(5, 5, 0))};
	Block.Add(0x01B6, ChamberCell(Academy, {GreeterArch, ChamberPortal(0x02E6, FVector(-5, -5, 6), FVector(5, 5, 6))}));
	TestTrue(TEXT("an upper storey over a dressed room plans"), AcFurnishedChamber::Plan(Loft, Find, Plan));
	TestEqual(TEXT("oak plates on its four walls"), Modules(Plan),
		FString(TEXT("PlateCC@0 PlateCC@90 PlateCC@180 PlateCC@270")));
	TestTrue(TEXT("its own ceiling takes the kit ceiling at its 4 m top"), Plan.bClosedCeiling &&
		FMath::IsNearlyEqual(Plan.CeilingHeightCm, 400.0f));
	TestTrue(TEXT("it has no floor and no posts of its own"), !Plan.bFloor && Plan.CornerYawDegrees.IsEmpty());
	TestTrue(TEXT("its plaster drops the bedding band"), Plan.bUpperStorey);
	FAcEnvCell Elsewhere = Loft;
	Elsewhere.Portals = {ChamberPortal(0x0B0, FVector(-5, -5, 0), FVector(5, 5, 0))};
	Block.Add(0x0B0, ChamberCell({0x080002AC, 0x08000526, 0x08000034}, {}));
	TestFalse(TEXT("an upper storey over another finish stays native"), AcFurnishedChamber::Plan(Elsewhere, Find, Plan));
	TestTrue(TEXT("a cap is a ceiling"), AcFurnishedChamber::IsCeilingCap(Cap));
	TestFalse(TEXT("an upper storey is not"), AcFurnishedChamber::IsCeilingCap(Upper));

	// An L of three open cells round a solid block: A (0x0A) opens +X to B (0x0B) and -Y to C (0x0C).
	const FVector OpenPlusX[2] = {FVector(5, -5, 0), FVector(5, 5, 6)};
	const FVector OpenMinusX[2] = {FVector(-5, -5, 0), FVector(-5, 5, 6)};
	const FVector OpenPlusY[2] = {FVector(-5, 5, 0), FVector(5, 5, 6)};
	const FVector OpenMinusY[2] = {FVector(-5, -5, 0), FVector(5, -5, 6)};
	Block.Add(0x0A, ChamberCell(Academy, {ChamberPortal(0x0B, OpenPlusX[0], OpenPlusX[1]),
		ChamberPortal(0x0C, OpenMinusY[0], OpenMinusY[1]), GreeterArch}));
	Block.Add(0x0C, ChamberCell(Academy, {ChamberPortal(0x0A, OpenPlusY[0], OpenPlusY[1])}));
	// B is turned a quarter counter-clockwise, so its local +Y side faces A (landblock -X).
	FAcEnvCell Turned = ChamberCell(Academy, {ChamberPortal(0x0A, OpenPlusY[0], OpenPlusY[1])});
	Turned.AcRot = FQuat(FVector::UpVector, UE_HALF_PI);
	Block.Add(0x0B, Turned);
	TestTrue(TEXT("the corner cell plans"), AcFurnishedChamber::Plan(Block[0x0A], Find, Plan));
	TestEqual(TEXT("walls carry on into the open neighbours"), Modules(Plan),
		FString(TEXT("SideArchCS@0 SideSolidSC@90")));
	TestTrue(TEXT("the cell beside the block plans"), AcFurnishedChamber::Plan(Block[0x0C], Find, Plan));
	TestEqual(TEXT("the wall facing the block wraps its outside corner"), Modules(Plan),
		FString(TEXT("SideSolidSC@0 SideSolidCO@180 SideSolidCC@270")));
	TestTrue(TEXT("a turned cell plans in its own frame"), AcFurnishedChamber::Plan(Block[0x0B], Find, Plan));
	TestEqual(TEXT("its block face wraps the same corner"), Modules(Plan),
		FString(TEXT("SideSolidOC@0 SideSolidCS@180 SideSolidCC@270")));

	TestTrue(TEXT("a room with a narrow opening plans"), AcFurnishedChamber::Plan(ChamberCell(Academy, {
		ChamberPortal(0x0328, FVector(-5, -1.67, 0), FVector(-5, 1.67, 3)), GreeterCeiling}), Find, Plan));
	TestTrue(TEXT("a narrow opening uses its own module"), Plan.Sides.Num() == 4 &&
		Plan.Sides[0].Module == FName(TEXT("SideNarrowCC")));
	// A neighbour whose portals could not be read is no wall to continue.
	FAcEnvCell Unknown = ChamberCell(Academy, {ChamberPortal(0x0A, OpenMinusX[0], OpenMinusX[1])});
	Unknown.Portals[0].bHasBounds = false;
	Block.Add(0x0D, Unknown);
	TestTrue(TEXT("a cell beside an unknown neighbour plans"), AcFurnishedChamber::Plan(ChamberCell(Academy, {
		ChamberPortal(0x0D, OpenPlusX[0], OpenPlusX[1])}), Find, Plan));
	TestEqual(TEXT("its walls end there as outside corners"), Modules(Plan),
		FString(TEXT("SideSolidCC@0 SideSolidOC@90 SideSolidCO@270")));
	TestFalse(TEXT("the same edges in a storeroom finish stay native"), AcFurnishedChamber::Plan(
		ChamberCell({0x0800018C, 0x0800018B, 0x08000034}, {GreeterArch, GreeterCeiling}), Find, Plan));
	TestFalse(TEXT("the academy cave finish stays native"), AcFurnishedChamber::Plan(
		ChamberCell({0x080002AC, 0x08000526, 0x08000034}, {GreeterArch, GreeterCeiling}), Find, Plan));
	TestFalse(TEXT("a plaster corridor stays native"), AcFurnishedChamber::Plan(
		ChamberCell({0x08000374, 0x08000539, 0x08000373, 0x080000DD, 0x0800037C}, {GreeterArch, GreeterCeiling}), Find, Plan));
	TestFalse(TEXT("an opening the modules are not cut for stays native"), AcFurnishedChamber::Plan(ChamberCell(Academy, {
		ChamberPortal(0x01B4, FVector(-5, -2.67, 0.5), FVector(-5, 2.67, 3.75)), GreeterCeiling}), Find, Plan));
	TestFalse(TEXT("without portal data the room stays native"),
		AcFurnishedChamber::Plan(ChamberCell(Academy, {}), Find, Plan));

	for (const FSoftObjectPath& Path : AcFurnishedChamber::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	for (const bool bCap : {true, false})
	{
		FRoomPlan RoomPlan;
		AcFurnishedChamber::Plan(ChamberCell(Academy, {GreeterArch, bCap ? GreeterCeiling :
			ChamberPortal(0x02E6, FVector(-5, -5, 6), FVector(5, 5, 6))}), Find, RoomPlan);
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Shell->SetStaticMesh(Native);
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->RegisterComponent();
		const FTransform Pose(FRotator(0, 90, 0), FVector(2000, -4000, 0));
		Shell->SetWorldTransform(Pose);
		UMaterialInterface* Original = Shell->GetMaterial(0);
		const TMap<FName, int32> Slots = {{Native->GetStaticMaterials()[0].MaterialSlotName, 0}};
		TestTrue(TEXT("a planned room binds"), AcFurnishedChamber::AttachRoom(*Shell, Greeter, RoomPlan, Slots));
		TestFalse(TEXT("a repeated attach is idempotent"), AcFurnishedChamber::AttachRoom(*Shell, Greeter, RoomPlan, Slots));
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("presentation owner"), Owner)) { continue; }
		Owner->Present(true);
		TArray<UStaticMeshComponent*> Components;
		Actor->GetComponents(Components);
		bool bCeiling = false;
		int32 Pieces = 0;
		for (UStaticMeshComponent* Piece : Components)
		{
			if (Piece == Shell) { continue; }
			++Pieces;
			bCeiling |= Piece->GetStaticMesh()->GetName() == TEXT("SM_CeilingBoards");
			TestTrue(TEXT("pieces stay in the room's frame"), Piece->GetComponentLocation().Equals(Pose.GetLocation()));
			// Drawn pieces stop the camera (#2804) but never the player.
			TestTrue(TEXT("pieces add no gameplay collision"), Piece->GetCollisionEnabled() != ECollisionEnabled::QueryAndPhysics &&
				Piece->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block);
			// The drawn shell stays the room's Lumen proxy (#4127).
			TestTrue(TEXT("pieces add no distance field or Lumen cards"),
				!Piece->bAffectDistanceFieldLighting && !Piece->bAffectDynamicIndirectLighting);
		}
		TestEqual(TEXT("the closed ceiling goes on only under a cap"), bCeiling, bCap);
		// Floor and four sides, and four corner posts: under a cap also the boards and beams, under
		// an upper storey the posts run up through it instead.
		TestEqual(TEXT("floor, sides, posts, and the ceiling under a cap"), Pieces, bCap ? 11 : 9);
		TestTrue(TEXT("the plaster surface takes the kit finish"), Shell->GetMaterial(0) != Original);
		TestTrue(TEXT("the native shell stays drawn"), Shell->IsVisible());
		Owner->Present(false);
		TestTrue(TEXT("Classic restores the native finish"), Shell->GetMaterial(0) == Original);
		TestEqual(TEXT("native collision retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	// A rug laid on the native floor (8C0401F5) is lifted onto the kit floor; furniture is left alone.
	UStaticMesh* Rug = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	for (UStaticMesh* Mesh : {Rug, Native})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Static = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Static);
		Static->SetStaticMesh(Mesh);
		Static->RegisterComponent();
		Static->SetWorldTransform(FTransform(FRotator(0, 37, 0), FVector(300, 200, Mesh == Rug ? 0.0 : 50.0)));
		const bool bLifted = AcFurnishedChamber::AttachFloorDecoration(*Static, 0.0);
		TestEqual(TEXT("only a flat floor decoration is lifted"), bLifted, Mesh == Rug);
		if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			Owner->Present(true);
			TArray<UStaticMeshComponent*> Components;
			Actor->GetComponents(Components);
			for (UStaticMeshComponent* Copy : Components)
			{
				if (Copy != Static)
				{
					TestTrue(TEXT("the copy sits a centimetre up"), FMath::IsNearlyEqual(Copy->GetComponentLocation().Z, 1.0, 0.01));
				}
			}
			TestFalse(TEXT("the native rug hides under Remastered"), Static->IsVisible());
			Owner->Present(false);
			TestTrue(TEXT("Classic shows the native rug again"), Static->IsVisible());
		}
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFurnishedChamberHearthTest,
	"Mattekar.WorldArt.FurnishedChamber.HearthFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFurnishedChamberHearthTest::RunTest(const FString& Parameters)
{
	TArray<FSoftObjectPath> Paths = AcFurnishedChamber::HearthAssetPaths();
	Paths.Append(UAcFireComponent::AssetPaths());
	for (const FSoftObjectPath& Path : Paths)
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Mesh);
	Mesh->RegisterComponent();
	Mesh->SetWorldLocation(FVector(100, 200, 300));
	UAcFurnishedChamberHearthComponent* Hearth = NewObject<UAcFurnishedChamberHearthComponent>(Actor);
	Hearth->SourceMesh = Mesh;
	Actor->AddInstanceComponent(Hearth);
	Hearth->RegisterComponent();
	TestTrue(TEXT("The hearth loads"), Hearth->LoadPresentation());
	// The kit's fire burns in place of the flame mesh, standing on the ember bed.
	TInlineComponentArray<UAcFireComponent*> Fires(Actor);
	if (TestEqual(TEXT("One kit fire in the hearth"), Fires.Num(), 1) && !Hearth->Parts.IsEmpty())
	{
		TestTrue(TEXT("It stands on the flame mesh"), Fires[0]->GetAttachParent() == Hearth->Parts.Last());
		// Measured against the embers themselves, not the profile it was placed from.
		const TObjectPtr<UStaticMeshComponent>* Ember = Hearth->Parts.FindByPredicate([](const UStaticMeshComponent* Part)
		{
			return Part->GetStaticMesh() && Part->GetStaticMesh()->GetName() == TEXT("SM_HearthEmber");
		});
		if (TestNotNull(TEXT("The hearth has its embers"), Ember))
		{
			const FBox Bed = (*Ember)->GetStaticMesh()->GetBoundingBox();
			const FVector Local = Mesh->GetComponentTransform().InverseTransformPosition(Fires[0]->GetComponentLocation());
			TestTrue(TEXT("It stands within the ember bed"), Local.X > Bed.Min.X && Local.X < Bed.Max.X &&
				Local.Y > Bed.Min.Y && Local.Y < Bed.Max.Y);
			TestTrue(TEXT("It stands on top of the embers"), FMath::Abs(Local.Z - Bed.Max.Z) < 2.);
		}
	}
	const TArray<UAcFireComponent*> Lit(Fires);
	Hearth->DestroyComponent();
	for (const UAcFireComponent* Fire : Lit)
	{
		TestFalse(TEXT("Removing the hearth retires its fire"), IsValid(Fire) && Fire->IsRegistered());
	}
	World->DestroyWorld(false);
	return true;
}
#endif
