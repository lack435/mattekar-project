#if WITH_DEV_AUTOMATION_TESTS

#include "AcAuthoredPropComponent.h"
#include "AcDarkChamber.h"
#include "AcDungeonFeatures.h"
#include "AcDungeonFrame.h"
#include "AcDungeonGeneration.h"
#include "AcDungeonRecipe.h"
#include "AcDungeonRecipeFamily.h"
#include "AcEnvCellPatch.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcMineElbow.h"
#include "AcMinePassageFrame.h"
#include "AcMineShaft.h"
#include "AcTestStreamableDelay.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/Reverse.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshCompiler.h"
#include "UObject/GCObject.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

static constexpr uint32 Plaster = 0x08000374;
static constexpr uint32 DungeonSlateSurface = 0x08000373;

static FAcEnvCellPatch RecipePatch(uint16 Slot, TArray<FVector> Points, const FVector& Inward)
{
	FVector Normal = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).GetSafeNormal();
	if (FVector::DotProduct(Normal, Inward) < 0.0)
	{
		Algo::Reverse(Points);
		Normal = -Normal;
	}
	FAcEnvCellPatch Patch;
	Patch.Slot = Slot;
	Patch.Normal = Normal;
	Patch.Distance = FVector::DotProduct(Normal, Points[0]);
	const FVector Along = AcEnvCellPatch::Along(Normal);
	const FVector Up = FVector::CrossProduct(Normal, Along);
	for (const FVector& Point : Points) { Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up)); }
	return Patch;
}

// One cell of a tile placed at the origin: slot 0 slate floor over X0..X1 (Y -5..5) at Height, slot 1 a plaster wall
// along its south edge.
static FAcEnvCell TileCell(uint32 Shape, double X0, double X1, double Height)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = Shape;
	Cell.Surfaces = {DungeonSlateSurface, Plaster};
	Cell.Patches.Add(RecipePatch(0, {FVector(X0, -5, Height), FVector(X1, -5, Height), FVector(X1, 5, Height), FVector(X0, 5, Height)},
		FVector::UpVector));
	Cell.Patches.Add(RecipePatch(1, {FVector(X0, -5, Height), FVector(X1, -5, Height), FVector(X1, -5, Height + 3), FVector(X0, -5, Height + 3)},
		FVector(0, 1, 0)));
	return Cell;
}

static void CheckPartialFrame(FAutomationTestBase& Test, const UStaticMeshComponent& Shell)
{
	bool bDuplicate = false;
	bool bOppositePost = false;
	bool bPlate = false;
	for (const USceneComponent* Part : Shell.GetAttachChildren())
	{
		const FVector Center = Part->GetRelativeLocation();
		bDuplicate |= FMath::IsNearlyEqual(Center.X, -220., 1.);
		bOppositePost |= FMath::IsNearlyEqual(Center.X, 220., 1.);
		bPlate |= FMath::IsNearlyEqual(Center.Z, 268., 1.);
	}
	Test.TestFalse(TEXT("The existing post keeps its seat"), bDuplicate);
	Test.TestTrue(TEXT("The opposite post still fits"), bOppositePost);
	Test.TestTrue(TEXT("The wall plate can meet the existing post"), bPlate);
}

static void CheckRoomSpill(FAutomationTestBase& Test, FAcDungeonRecipeKit Dressed, FAcEnvCell Room,
	UStaticMesh* Cube, TFunctionRef<UStaticMeshComponent*()> Spawn)
{
	// Block the selected fall with a centred six-metre post in a rotated room.
	FAcScenePlacement Post = Room.Statics[0];
	Dressed.BankScree = FSoftObjectPath(Cube);
	Dressed.GallerySpoil = FSoftObjectPath(Cube);
	Room.Statics.Reset();
	const auto FindSpill = [&]() -> TOptional<FVector>
	{
		UStaticMeshComponent* Floor = Spawn();
		AcDungeonFrame::Attach(Dressed, *Floor, Room, 0x00010100u, {}, [](uint16) -> const FAcEnvCell* { return nullptr; });
		for (const USceneComponent* Part : Floor->GetAttachChildren())
		{
			const FVector Foot = Part->GetRelativeLocation();
			if (FMath::IsNearlyZero(Foot.Z) && Foot.Y > 400. && Foot.Y < 490.) { return Foot; }
		}
		return {};
	};
	const TOptional<FVector> Clear = FindSpill();
	if (!Test.TestTrue(TEXT("Loose rubble spills out from the wall"), Clear.IsSet())) { return; }
	Post.AcPos = Room.AcPos + Room.AcRot.RotateVector(FVector(Clear->X * .01, -4.76, 3.));
	Room.Statics.Add(Post);
	const TOptional<FVector> OccupiedSpan = FindSpill();
	Test.TestTrue(TEXT("The spill clears a post with a raised pivot"),
		OccupiedSpan.IsSet() && FMath::Abs(OccupiedSpan->X - Clear->X) > 150.);

	Room.Statics.Reset();
	for (double Side : {-5., 5.})
	{
		Room.Patches.Add(RecipePatch(1, {FVector(Side,-5,0), FVector(Side,5,0),
			FVector(Side,5,3), FVector(Side,-5,3)}, FVector(-Side,0,0)));
	}
	UStaticMeshComponent* Enclosed = Spawn();
	AcDungeonFrame::Attach(Dressed, *Enclosed, Room, 0x00010100u, {}, [](uint16) -> const FAcEnvCell* { return nullptr; });
	int32 Large = 0;
	int32 Small = 0;
	for (const USceneComponent* Part : Enclosed->GetAttachChildren())
	{
		const FVector Foot = Part->GetRelativeLocation();
		const double Edge = Foot.GetAbsMax();
		if (!FMath::IsNearlyZero(Foot.Z) || Edge < 400. || Edge > 490.) { continue; }
		if (Part->GetRelativeScale3D().Z > 1.) { ++Large; }
		else { ++Small; }
	}
	Test.TestEqual(TEXT("A room has a single large fall across its walls"), Large, 1);
	Test.TestEqual(TEXT("Only one other wall has a small scatter"), Small, 1);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonTimberTest, "AcBridge.Dungeons.Generation.Recipe.PlacedTimber",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonTimberTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Shell stand-in"), Cube)) { return false; }
	const auto Spawn = [&]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Mesh->SetStaticMesh(Cube);
		Mesh->RegisterComponent();
		return Mesh;
	};
	constexpr uint32 Post = 0x02000202;
	UStaticMeshComponent* Shell = Spawn();
	const auto PlacePost = [&](UStaticMeshComponent* Room)
	{
		UStaticMeshComponent* Source = Spawn();
		UAcAuthoredPropComponent::Attach(*Source, Post, true, false, 0, Room);
		return Source->GetOwner()->FindComponentByClass<UAcAuthoredPropComponent>();
	};
	UAcAuthoredPropComponent* Timber = PlacePost(Shell);
	UAcAuthoredPropComponent* Other = PlacePost(Spawn());
	if (!Timber || !Other) { AddError(TEXT("Missing timber presenters")); return false; }
	Timber->PrepareAssets();
	Other->PrepareAssets();
	FlushAsyncLoading();
	Timber->Present(.25f, true, false);
	if (!TestEqual(TEXT("Post streams before its frame"), Timber->Parts.Num(), 1)) { return false; }
	UMaterialInterface* Original = Timber->Parts[0]->GetMaterial(0);
	UMaterial* Finish = UMaterial::GetDefaultMaterial(MD_Surface);
	FAcEnvCell Cell = TileCell(12, -5., 5., 0.);
	Cell.AcPos = FVector(20., -30., 6.);
	Cell.AcRot = FQuat(FVector::UpVector, UE_HALF_PI);
	FAcScenePlacement& Existing = Cell.Statics.AddDefaulted_GetRef();
	Existing.ModelId = Post;
	Existing.AcPos = Cell.AcPos + Cell.AcRot.RotateVector(FVector(-2.2, -4.76, 3.));
	Existing.AcRot = Cell.AcRot * FQuat(FVector::UpVector, UE_HALF_PI);
	FAcDungeonRecipeKit Kit;
	FAcDungeonFrameBay& Bay = Kit.FrameBays.AddDefaulted_GetRef();
	Bay.Shape = Cell.ShapeKey;
	Bay.Deck = DungeonSlateSurface;
	Bay.Wall = Plaster;
	Kit.FrameMember = FSoftObjectPath(Cube);
	Kit.FrameFinish = FSoftObjectPath(Finish);
	Kit.BankFinish = FSoftObjectPath(Finish);
	AcDungeonFrame::Attach(Kit, *Shell, Cell, 0x00010100u, {}, [](uint16) -> const FAcEnvCell* { return nullptr; });
	CheckPartialFrame(*this, *Shell);
	Timber->Present(.25f, true, false);
	Other->Present(.25f, true, false);
	if (Timber->Parts.Num() != 1 || Other->Parts.Num() != 1) { AddError(TEXT("Missing post")); return false; }
	TestTrue(TEXT("Only the fitted cell inherits the frame finish"), Timber->Parts[0]->GetMaterial(0) == Finish &&
		Other->Parts[0]->GetMaterial(0) == Original && Original != Finish);
	TestTrue(TEXT("Only fitted timber gets architecture ambient"),
		Timber->Parts[0]->LightingChannels.bChannel1 && !Other->Parts[0]->LightingChannels.bChannel1);
	Timber->Present(.25f, false, false);
	TestTrue(TEXT("Classic restores the original post"), Timber->Source->IsVisible() && !Timber->Parts[0]->IsVisible());

	CheckRoomSpill(*this, Kit, Cell, Cube, Spawn);

	// Two walls under a passage roof, rotated relative to the placed fixtures.
	FAcEnvCell Bend = TileCell(14, -5., 5., 0.);
	Bend.AcRot = FQuat(FVector::UpVector, UE_HALF_PI);
	Bend.Surfaces.Append({1001, 1002});
	Bend.Patches.SetNum(1);
	for (uint16 Slot = 1; Slot <= 2; ++Slot)
	{
		const double Z = Slot == 1 ? 0. : 1.5;
		Bend.Patches.Add(RecipePatch(Slot, {FVector(-5,-5,Z), FVector(5,-5,Z),
			FVector(5,-5,Z+1.5), FVector(-5,-5,Z+1.5)}, FVector::YAxisVector));
		Bend.Patches.Add(RecipePatch(Slot, {FVector(5,-5,Z), FVector(5,5,Z),
			FVector(5,5,Z+1.5), FVector(5,-5,Z+1.5)}, -FVector::XAxisVector));
	}
	Bend.Patches.Add(RecipePatch(3, {FVector(-5,-5,3), FVector(-5,5,3), FVector(5,5,3), FVector(5,-5,3)}, -FVector::UpVector));
	Bay.Shape = Bend.ShapeKey;
	Bay.UpperWall = 1001;
	Bay.Roof = 1002;
	struct FFrameCounts
	{
		int32 Posts = 0;
		int32 Crossbeams = 0;
		int32 Braces = 0;
		int32 Boards = 0;
	};
	const auto CountMembers = [&](const FAcEnvCell& Cut, const FAcEnvCell* Adjacent = nullptr)
	{
		UStaticMeshComponent* Passage = Spawn();
		AcDungeonFrame::Attach(Kit, *Passage, Cut, 0x00010101u, {}, [Adjacent](uint16) { return Adjacent; });
		const FVector Half = AcDungeonFeatures::Extract(Cut).Bounds.GetExtent() * 100.;
		FFrameCounts Counts;
		for (USceneComponent* Part : Passage->GetAttachChildren())
		{
			const FVector Center = Part->GetRelativeLocation();
			if (Part->GetUpVector().Z > .99 && FMath::IsNearlyZero(Center.Z))
			{
				++Counts.Boards;
			}
			else if (Part->GetUpVector().Z > .95 && Center.Z > 0. && Part->Bounds.GetBox().Min.Z < 20.)
			{
				++Counts.Posts;
			}
			else if (FMath::Abs(Part->GetUpVector().Z) > .1)
			{
				++Counts.Braces;
				TestTrue(TEXT("Knee clears the player"), Part->Bounds.GetBox().Min.Z > 200.);
			}
			else if (Center.Z > 250. && FMath::Abs(Center.X) < Half.X - 30. && FMath::Abs(Center.Y) < Half.Y - 30.)
			{
				++Counts.Crossbeams;
			}
		}
		return Counts;
	};
	const FFrameCounts Clear = CountMembers(Bend);
	TestEqual(TEXT("One support under the two meeting plates"), Clear.Posts, 1);
	TestEqual(TEXT("The crossbeam carries a return to the end wall"), Clear.Crossbeams, 2);
	Bend.Statics.AddDefaulted_GetRef().AcPos = FVector(5., 4.8, 1.);
	TestEqual(TEXT("Leave a furnished corner free"), CountMembers(Bend).Posts, 0);
	Bend.Statics.AddDefaulted_GetRef().AcPos = FVector(0., 4.8, 2.5);
	TestEqual(TEXT("Keep the main beam when a high fixture blocks the return"), CountMembers(Bend).Crossbeams, 1);

	// A straight cut with a floor-mounted frame under one of the two beam seats.
	FAcEnvCell Straight = TileCell(14, -1.67, 1.67, 0.);
	Straight.Surfaces.Append({1001, 1002});
	Straight.Patches.SetNum(1);
	for (uint16 Slot = 1; Slot <= 2; ++Slot)
	{
		const double Z = Slot == 1 ? 0. : 1.5;
		for (const double X : {-1.67, 1.67})
		{
			Straight.Patches.Add(RecipePatch(Slot, {FVector(X,-5,Z), FVector(X,5,Z),
				FVector(X,5,Z+1.5), FVector(X,-5,Z+1.5)}, X < 0. ? FVector::XAxisVector : -FVector::XAxisVector));
		}
	}
	Straight.Patches.Add(RecipePatch(3, {FVector(-1.67,-5,3), FVector(-1.67,5,3), FVector(1.67,5,3), FVector(1.67,-5,3)}, -FVector::UpVector));
	const FFrameCounts Pair = CountMembers(Straight);
	TestEqual(TEXT("A long cut carries a pair"), Pair.Crossbeams, 2);
	TestEqual(TEXT("Brace only one of the two spans"), Pair.Braces, 2);
	TestEqual(TEXT("Keep a short link open"), Pair.Posts, 0);
	{
		FAcDungeonRecipeKit Transition = Kit;
		Transition.EarthThreshold = FSoftObjectPath(Cube);
		FAcEnvCell Cut = Straight;
		Cut.AcRot = FQuat(FVector::UpVector, UE_HALF_PI);
		FAcEnvCellPortal& Mouth = Cut.Portals.AddDefaulted_GetRef();
		Mouth.OtherCell = 2;
		Mouth.bHasBounds = true;
		Mouth.Min = FVector(-1.67, -5., 0.);
		Mouth.Max = FVector(1.67, -5., 3.);
		FAcEnvCell Chamber = TileCell(22, -5., 5., 0.);
		Chamber.AcPos.X = 10.;
		FAcEnvCellPortal& Return = Chamber.Portals.AddDefaulted_GetRef();
		Return.OtherCell = 1;
		Return.bHasBounds = true;
		Return.Min = FVector(-5., -1.67, 0.);
		Return.Max = FVector(-5., 1.67, 3.);
		const auto Fit = [&]()
		{
			UStaticMeshComponent* Entry = Spawn();
			AcDungeonFrame::Attach(Transition, *Entry, Cut, 0x00010102u, {}, [&](uint16) { return &Chamber; });
			return Entry;
		};
		const int32 Plain = Fit()->GetAttachChildren().Num();
		Chamber.Surfaces[0] = AcDarkChamber::FloorSurface;
		UStaticMeshComponent* FramedEntry = Fit();
		TestEqual(TEXT("Rotated earth opening adds a sill, two posts, knees and cap"),
			FramedEntry->GetAttachChildren().Num(), Plain + 6);
		UStaticMeshComponent* Refit = Fit();
		int32 Posts = 0;
		for (int32 Index = 0; Index < FramedEntry->GetAttachChildren().Num(); ++Index)
		{
			const USceneComponent* Part = FramedEntry->GetChildComponent(Index);
			const USceneComponent* Repeat = Refit->GetChildComponent(Index);
			TestTrue(TEXT("Timber seats survive regeneration"),
				Repeat && Repeat->GetRelativeTransform().Equals(Part->GetRelativeTransform()));
			const FVector Center = Part->GetRelativeLocation();
			if (Center.Y > 495. && Center.Z > 20. && Part->GetUpVector().Z > .99)
			{
				++Posts;
				TestTrue(TEXT("Jamb feet splay away from the passage"),
					Center.X * Part->GetUpVector().X < 0. && FMath::Abs(Center.X) > 167.);
			}
		}
		TestEqual(TEXT("Both jambs carry the cap"), Posts, 2);
		Chamber.Statics.AddDefaulted_GetRef().AcPos = FVector(5.2, 1.72, 1.5);
		const UStaticMeshComponent* Furnished = Fit();
		TestEqual(TEXT("Room fixture reserves the timber"), Furnished->GetAttachChildren().Num(), Plain + 1);
		TestTrue(TEXT("Dirt faces out of the cut and remains visual only"),
			Furnished->GetAttachChildren().ContainsByPredicate([](const USceneComponent* Part)
			{
				const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part);
				return Mesh && Part->GetRelativeLocation().Equals(FVector(0., 500., 0.), .01) &&
					Part->GetForwardVector().Equals(FVector::YAxisVector, .001) &&
					Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
			}));
		Chamber.AcPos.Z += .25;
		TestEqual(TEXT("Do not bridge a step"), Fit()->GetAttachChildren().Num(), Plain);
	}
	FAcEnvCell Run = Straight;
	Run.Portals.AddDefaulted_GetRef().OtherCell = 1;
	Run.AcPos.Y = 10.;
	TestEqual(TEXT("Two uprights under the braced span"), CountMembers(Run, &Straight).Posts, 2);
	{
		FAcDungeonRecipeKit Worn = Kit;
		Worn.BrokenTimber = FSoftObjectPath(Cube);
		const auto HasBreak = [&](const FAcEnvCell& Passage)
		{
			UStaticMeshComponent* Lining = Spawn();
			AcDungeonFrame::Attach(Worn, *Lining, Passage, 0x00010103u, {}, [&](uint16) { return &Straight; });
			int32 Fragments = 0;
			int32 Ties = 0;
			for (const USceneComponent* Part : Lining->GetAttachChildren())
			{
				const FVector Center = Part->GetRelativeLocation();
				if (Center.Z < 240. || FMath::Abs(Part->GetUpVector().X) < .92) { continue; }
				if (Part->GetRelativeScale3D().Z > 3.)
				{
					++Ties;
					continue;
				}
				++Fragments;
				TestTrue(TEXT("Snapped ends stay overhead"), Part->Bounds.GetBox().Min.Z > 210.);
				TestTrue(TEXT("Each fragment still rests on a wall plate"),
					FMath::Abs(Center.X) + Part->Bounds.BoxExtent.X >= 166.);
			}
			TestTrue(TEXT("Only the spare crossbar can fail"),
				(Ties == 2 && Fragments == 0) || (Ties == 1 && Fragments == 2));
			return Fragments > 0;
		};
		FAcEnvCell Passage = Run;
		bool bFoundBreak = false;
		for (int32 Index = 0; Index < 12 && !bFoundBreak; ++Index)
		{
			Passage.AcPos.Y = Index * 10.;
			bFoundBreak = HasBreak(Passage);
		}
		TestTrue(TEXT("A weathered run has a failed tie"), bFoundBreak);
		TestTrue(TEXT("The same tie fails on reload"), HasBreak(Passage));
		Passage.AcPos.Y += 10.;
		TestFalse(TEXT("The neighbouring span stays whole"), HasBreak(Passage));
	}
	Kit.RetainingBoards = FSoftObjectPath(Cube);
	FAcScenePlacement& Lamp = Run.Statics.AddDefaulted_GetRef();
	Lamp.ModelId = 0x020001E5;
	Lamp.AcPos = FVector(1.5, 10., 1.5);
	TestEqual(TEXT("Back just the upright opposite the torch"), CountMembers(Run, &Straight).Boards, 1);
	Run.Statics.AddDefaulted_GetRef().AcPos = FVector(-1.5, 9., 1.);
	TestEqual(TEXT("Reserve the board end for a fixture"), CountMembers(Run, &Straight).Boards, 0);
	Run.Statics.Reset();
	Run.AcPos.Y = 0.;
	TestEqual(TEXT("Single shore between paired spans"), CountMembers(Run, &Straight).Posts, 1);
	FAcScenePlacement& Across = Run.Statics.AddDefaulted_GetRef();
	Across.ModelId = 0x020001E5;
	Across.AcPos = FVector(1.5, 0., 1.5);
	TestEqual(TEXT("Back a lit single shore"), CountMembers(Run, &Straight).Boards, 1);
	Run.Statics.Reset();
	Run.AcRot = FQuat(FVector::UpVector, UE_PI);
	FAcScenePlacement& Torch = Run.Statics.AddDefaulted_GetRef();
	Torch.ModelId = 0x020001F6;
	Torch.AcPos = FVector(-1.50, -1.97, 1.50);
	TestEqual(TEXT("A torch reserves the same wall in a reversed cut"), CountMembers(Run, &Straight).Posts, 0);
	FAcScenePlacement& Frame = Straight.Statics.AddDefaulted_GetRef();
	Frame.AcPos = FVector(1.50, -1.97, 1.50);
	Frame.ModelId = 0x020001F6;
	TestEqual(TEXT("A low torch reserves its end of the beam"), CountMembers(Straight).Braces, 1);
	Frame.AcPos = FVector(0., 2.03, 0.);
	Frame.ModelId = 0x020001E7;
	const FFrameCounts Framed = CountMembers(Straight);
	TestEqual(TEXT("Span between frames instead of doubling the header"), Framed.Crossbeams, 1);
	TestEqual(TEXT("Leave the single span free of braces"), Framed.Braces, 0);
	Frame.ModelId = 0x010009C8;
	Frame.AcPos = FVector(0., 1.97, 2.80);
	FAcScenePlacement& Second = Straight.Statics.AddDefaulted_GetRef();
	Second.ModelId = 0x010009C8;
	Second.AcPos = FVector(0., -1.97, 2.80);
	Straight.AcRot = FQuat(FVector::UpVector, UE_PI);
	const FFrameCounts Placed = CountMembers(Straight);
	TestEqual(TEXT("Do not double the placed beams"), Placed.Crossbeams, 0);
	TestEqual(TEXT("Brace the placed pair in a rotated cut"), Placed.Braces, 2);
	UStaticMeshComponent* Hall = Spawn();
	UStaticMeshComponent* Early = Spawn();
	UStaticMeshComponent* Late = Spawn();
	UStaticMeshComponent* Door = Spawn();
	Kit.PassageDoorFrame = FSoftObjectPath(Cube);
	Straight.Statics.AddDefaulted_GetRef().ModelId = 0x020001E7;
	UAcDungeonFrameFinish::BindSupport(*Hall, *Door, 0x020001E7);
	TestFalse(TEXT("Unfitted door stays native"), UAcHoltburgPresentationComponent::ReplacesSource(*Door));
	UAcDungeonFrameFinish::BindSupport(*Hall, *Early, 0x010009C8);
	TestFalse(TEXT("An unfitted hall keeps its native beam"), UAcHoltburgPresentationComponent::ReplacesSource(*Early));
	AcDungeonFrame::Attach(Kit, *Hall, Straight, 0x00010104u, {}, [](uint16) -> const FAcEnvCell* { return nullptr; });
	UAcDungeonFrameFinish::BindSupport(*Hall, *Late, 0x010009C8);
	TestTrue(TEXT("Fitted door replaces the native surround"), UAcHoltburgPresentationComponent::ReplacesSource(*Door));
	if (!TestEqual(TEXT("One surround"), Door->GetAttachChildren().Num(), 1)) { return false; }
	const UStaticMeshComponent* Surround = Cast<UStaticMeshComponent>(Door->GetAttachChildren()[0]);
	TestTrue(TEXT("Surround retains the retail pivot and uses the passage finish"), Surround &&
		Surround->GetRelativeTransform().Equals(FTransform::Identity) && Surround->GetMaterial(0) == Finish);
	for (UStaticMeshComponent* Beam : {Early, Late})
	{
		TestTrue(TEXT("Placed beam replaced in either stream order"), UAcHoltburgPresentationComponent::ReplacesSource(*Beam));
		if (!TestEqual(TEXT("One replacement per placement"), Beam->GetAttachChildren().Num(), 1)) { return false; }
		const UStaticMeshComponent* Replacement = Cast<UStaticMeshComponent>(Beam->GetAttachChildren()[0]);
		TestTrue(TEXT("Placed beams use the frame finish and lighting"), Replacement &&
			Replacement->GetMaterial(0) == Finish && Replacement->LightingChannels.bChannel1);
	}

	// Drop six metres. The lower end's upper course lies below the cell origin.
	FAcEnvCell Ramp = Straight;
	Ramp.Statics.Reset();
	for (FAcEnvCellPatch& Patch : Ramp.Patches)
	{
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = Patch.Normal.Cross(Along);
		TArray<FVector> Points;
		for (const FVector2D& Point : Patch.Outline)
		{
			FVector Position = Patch.Normal * Patch.Distance + Along * Point.X + Up * Point.Y;
			Position.Z += .6 * Position.Y - 3.;
			Points.Add(Position);
		}
		Patch = RecipePatch(Patch.Slot, MoveTemp(Points), Patch.Normal);
	}
	// A straight bordering a flight is also a continuation, even when
	// the next flat cut is beyond a bend.
	Ramp.ShapeKey = 15;
	FAcDungeonFrameBay Flight = Bay;
	Flight.Shape = Ramp.ShapeKey;
	Kit.FrameBays.Add(Flight);
	Run.Statics.Reset();
	TestEqual(TEXT("Resume supports after a flight"), CountMembers(Run, &Ramp).Posts, 1);
	UStaticMeshComponent* Descent = Spawn();
	AcDungeonFrame::Attach(Kit, *Descent, Ramp, 0x00010105u, {}, [](uint16) -> const FAcEnvCell* { return nullptr; });
	TestEqual(TEXT("Two rails, two ties, boards and one shore"), Descent->GetAttachChildren().Num(), 6);
	int32 Repairs = 0;
	for (const USceneComponent* Part : Descent->GetAttachChildren())
	{
		const FVector Center = Part->GetRelativeLocation();
		const double Height = Center.Z + .6 * Center.Y + 300.;
		if (Height < 200.)
		{
			if (Height < 10.)
			{
				++Repairs;
				TestTrue(TEXT("Board edges track the grade"), Part->GetUpVector().Equals(FVector(0., .6, 1.).GetSafeNormal(), .001));
			}
			else { TestTrue(TEXT("Slope shore stays plumb"), Part->GetUpVector().Z > .999); }
			continue;
		}
		const double Depth = -.6 * Center.Y - Center.Z;
		TestTrue(TEXT("Timber follows the sloping roof"), Depth > 9. && Depth < 18.);
	}
	TestEqual(TEXT("One uphill repair"), Repairs, 1);
	Kit.RampCleats = FSoftObjectPath(Cube);
	Ramp.Statics.AddDefaulted_GetRef().AcPos = Ramp.AcPos + Ramp.AcRot.RotateVector(FVector(-1.6, 1.97, -.7));
	UStaticMeshComponent* Occupied = Spawn();
	AcDungeonFrame::Attach(Kit, *Occupied, Ramp, 0x00010106u, {}, [](uint16) -> const FAcEnvCell* { return nullptr; });
	TestEqual(TEXT("Clear the repair and shore but keep the floor cleats"), Occupied->GetAttachChildren().Num(), 5);
	int32 Treads = 0;
	for (USceneComponent* Part : Occupied->GetAttachChildren())
	{
		if (!Part->GetRelativeLocation().Equals(FVector(0., 0., -300.), .01)) { continue; }
		++Treads;
		const FTransform CleatFrame = Part->GetRelativeTransform();
		const double HalfLength = FMath::Sqrt(500. * 500. + 300. * 300.);
		TestTrue(TEXT("Cleats meet the upper landing"), CleatFrame.TransformPosition(FVector(0., -HalfLength, 0.)).Equals(
			FVector(0., -500., 0.), .01));
		TestTrue(TEXT("Cleats meet the lower landing"), CleatFrame.TransformPosition(FVector(0., HalfLength, 0.)).Equals(
			FVector(0., 500., -600.), .01));
		const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part);
		TestTrue(TEXT("Cleats leave the walking plane and camera to retail"), Mesh &&
			Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision && !Mesh->CanEverAffectNavigation());
	}
	TestEqual(TEXT("One set of cleats per flight"), Treads, 1);
	Kit.BankScree = FSoftObjectPath(Cube);
	UStaticMeshComponent* Banked = Spawn();
	AcDungeonFrame::Attach(Kit, *Banked, Ramp, 0x00010107u, {}, [](uint16) -> const FAcEnvCell* { return nullptr; });
	bool bLeftBank = false;
	bool bRightBank = false;
	for (const USceneComponent* Part : Banked->GetAttachChildren())
	{
		const FVector Foot = Part->GetRelativeLocation();
		if (FMath::Abs(Foot.X) < 100. || FMath::Abs(Foot.Z + .6 * Foot.Y + 300.) > .01) { continue; }
		bLeftBank |= Foot.X < 0.;
		bRightBank |= Foot.X > 0.;
		const double End = FMath::Abs(Foot.Y) + Part->GetRelativeScale3D().Y * 100. * Part->GetUpVector().Z;
		TestTrue(TEXT("Bank ends before the landing"), End < 500.);
		TestTrue(TEXT("Deposit follows grade and faces into the cut"),
			Part->GetUpVector().Equals(FVector(0., .6, 1.).GetSafeNormal(), .001) &&
			Foot.X * Part->GetForwardVector().X < 0.);
		const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part);
		TestTrue(TEXT("Loose soil cannot obstruct camera or movement"), Mesh &&
			Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision && !Mesh->CanEverAffectNavigation());
	}
	TestTrue(TEXT("Both banks receive loose earth"), bLeftBank && bRightBank);
	Swap(Ramp.Surfaces[1], Ramp.Surfaces[2]);
	TestFalse(TEXT("Reject swapped courses even on a slope"), Flight.Matches(Ramp));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonLintelTest, "AcBridge.Dungeons.Generation.Recipe.Lintel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonLintelTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.AcPos = FVector(50., -50., 0.);
	Cell.AcRot = FQuat(FVector::UpVector, UE_DOUBLE_PI);
	AcDungeonFeatures::FOpening Door;
	Door.JambA = FVector(1.67, 5., 0.);
	Door.JambB = FVector(-1.67, 5., 0.);
	Door.Inward = FVector2D(0., -1.);
	Door.Max.Z = 3.;
	FAcScenePlacement& Mount = Cell.Statics.AddDefaulted_GetRef();
	Mount.AcPos = FVector(49.95, -54.885, 3.424);
	TestTrue(TEXT("Recess the rotated doorway beam behind the shield"),
		FMath::IsNearlyEqual(AcDungeonFrame::LintelDepth(Cell, Door, .22), .115, .0001));
	Mount.AcPos.Y = -55.;
	TestEqual(TEXT("Skip a beam under a flush hanging"), AcDungeonFrame::LintelDepth(Cell, Door, .22), 0.);
	Mount.AcPos.X = 53.;
	TestEqual(TEXT("Keep depth beside the hanging"), AcDungeonFrame::LintelDepth(Cell, Door, .22), .22);
	Mount.AcPos = FVector(50., -54.9, 1.5);
	TestEqual(TEXT("Ignore props below the head"), AcDungeonFrame::LintelDepth(Cell, Door, .13), .13);
	// #10303: a tall wall hanging (ochre-pennon 0x0100061D, DAT z = +0.5..+3.0 m) placed at mid-height
	// (z = 1.92 m) spans 2.42..4.92 m across the 3.0 m doorway head and must omit the projecting lintel.
	Mount.ModelId = 0x0100061Du;
	Mount.AcPos = FVector(49.92, -54.99, 1.92);
	Mount.Scale = 1.f;
	TestEqual(TEXT("Skip a lintel crossed by a tall mid-height wall hanging (#10303)"),
		AcDungeonFrame::LintelDepth(Cell, Door, .22), 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMineElbowTest, "AcBridge.Dungeons.Generation.Recipe.MineElbow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMineElbowTest::RunTest(const FString&)
{
	// Compare the swept corner to the straight bank and the diagonal
	// between its two returns. The relief must not suggest a new step.
	double LargestOffset = 0.;
	for (int32 Height = 0; Height <= 210; Height += 10)
	{
		const double Width = FMath::Lerp(230., 266.67, Height / 210.);
		for (int32 Station = 0; Station <= 96; Station += 6)
		{
			const FVector Point = AcMineElbow::BankPoint(Station, Height, true, .5);
			const double Gap = FMath::Max(Width + Station, (302. + Width) * .5) - (Point.Y - Point.X) * .5;
			LargestOffset = FMath::Max(LargestOffset, Gap * FMath::Sqrt(2.));
			if (Height == 0 || Station == 96)
			{
				TestTrue(TEXT("Tread and ends stay behind the source"), Gap < 0.);
			}
		}
	}
	TestTrue(TEXT("Shallow outer dressing stays inside the collision allowance"), LargestOffset > 4. && LargestOffset < 18.);
	const FVector Left = AcMineElbow::BankPoint(-24., 145., true, 1.);
	const FVector Right = AcMineElbow::BankPoint(24., 145., true, 1.);
	TestTrue(TEXT("Corner remains open across the turn"), Left.X < Right.X && Left.Y < Right.Y);

	// One arm owns its frame and the other shares the next cell's.
	FAcEnvCell Cell;
	Cell.AcPos = FVector::ZeroVector;
	int32 West = 0;
	int32 South = 0;
	int32 Members = 0;
	const auto Place = [&](FVector Start, FVector End, FVector, double, double, UStaticMesh* = nullptr)
	{
		++Members;
		if (FMath::IsNearlyEqual(Start.X, -4.63)) { ++West; }
		if (FMath::IsNearlyEqual(Start.Y, -5.37)) { ++South; }
		TestTrue(TEXT("Both runs land on the diagonal"), FMath::IsNearlyEqual(End.X, End.Y));
	};
	bool bOccupied = false;
	const auto Blocked = [&](const FVector& A, const FVector& B)
	{
		return bOccupied && FMath::PointDistToSegment(FVector(-.6, -.6, 3.6), A, B) < .8;
	};
	AcMinePassageFrame::FitElbowRoof(Cell, 4.63, 5.37, nullptr, Blocked, Place);
	TestEqual(TEXT("Both west plates reach the local frame"), West, 2);
	TestEqual(TEXT("Both south plates reach the shared frame"), South, 2);
	TestEqual(TEXT("One tie carries the four plates"), Members, 5);
	Members = 0;
	bOccupied = true;
	AcMinePassageFrame::FitElbowRoof(Cell, 4.63, 5.37, nullptr, Blocked, Place);
	TestEqual(TEXT("An occupied tie cannot carry free ends"), Members, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMineCurveTest, "AcBridge.Dungeons.Generation.Recipe.MineCurve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMineCurveTest::RunTest(const FString&)
{
	AcDungeonFeatures::FShapeFeatures Shape;
	Shape.Bounds = FBox(FVector(-3., -3., 0.), FVector(1., 1., 3.));
	AcDungeonFeatures::FWallRun& Inner = Shape.Tops.AddDefaulted_GetRef();
	Inner.A = FVector(-3., -2., 3.);
	Inner.B = FVector(-2., -3., 3.);
	Inner.Inward = FVector2D(1., 1.).GetSafeNormal();
	AcDungeonFeatures::FWallRun& Outer = Shape.Tops.AddDefaulted_GetRef();
	Outer.A = FVector(1., -1., 3.);
	Outer.B = FVector(-2., 1., 3.);
	Outer.Inward = FVector2D(-2., -3.).GetSafeNormal();
	FAcEnvCell Cell;
	Cell.AcRot = FQuat(FVector::UpVector, UE_HALF_PI);
	Cell.Portals.AddDefaulted_GetRef().OtherCell = 1;
	FAcEnvCell Mouth;
	const auto Find = [&](uint16 Id) -> const FAcEnvCell* { return Id == 1 ? &Mouth : nullptr; };
	int32 Ties = 0;
	bool bPost = false;
	const auto Place = [&](FVector A, FVector B, FVector, double, double)
	{
		if (A.Z > 2.8 && B.Z > 2.8 && A.Z < 3.)
		{
			++Ties;
			TestTrue(TEXT("Ties span the nearest seats across the bend"), FVector::Dist2D(A, B) < 3.7);
		}
		bPost |= A.Z < .1 && FVector::Dist2D(A, Outer.B) < .1;
	};
	Cell.ShapeKey = 0x00FF0000;
	AcMinePassageFrame::FitCurve(Cell, Shape, Find, false, Place);
	TestEqual(TEXT("Mouth leaves the shared seams free"), Ties, 0);
	Cell.ShapeKey = 0x00FF0002;
	AcMinePassageFrame::FitCurve(Cell, Shape, Find, false, Place);
	TestEqual(TEXT("Middle frames both seams"), Ties, 2);
	TestTrue(TEXT("Free outer seat takes a post"), bPost);
	Mouth.Statics.AddDefaulted_GetRef().AcPos = Cell.AcPos + Cell.AcRot.RotateVector(FVector(-2., 1., 1.6));
	bPost = false;
	AcMinePassageFrame::FitCurve(Cell, Shape, Find, false, Place);
	TestFalse(TEXT("Neighbour's torch reserves the post across a rotated seam"), bPost);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMineReducerTest, "AcBridge.Dungeons.Generation.Recipe.MineReducer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMineReducerTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.AcPos = FVector::ZeroVector;
	Cell.AcRot = FQuat::Identity;
	TArray<FVector> Seats;
	int32 Runs = 0;
	int32 Knees = 0;
	const auto Place = [&](FVector Start, FVector End, FVector, double, double Depth)
	{
		TestTrue(TEXT("Keep the walking space clear"), FMath::Min(Start.Z, End.Z) - Depth > 2.4);
		if (Start.Y < -1.6 && End.Y > 1.6) { Seats.Add(End); }
		if (End.Y > 4.6)
		{
			TestTrue(TEXT("Plate continues from the sloped rail"), Seats.Contains(Start));
			TestTrue(TEXT("Plate reaches the shared frame"), FMath::IsNearlyEqual(End.Y, 5.37));
			++Runs;
		}
		if (FMath::Abs(Start.X) > 2.) { ++Knees; }
	};
	bool bOccupied = false;
	const auto Blocked = [&](const FVector& Start, const FVector& End)
	{
		return bOccupied && FMath::PointDistToSegment(FVector(0., 1.67, 3.5), Start, End) < .8;
	};
	AcMinePassageFrame::FitReducerRoof(Cell, 5.37, Blocked, Place);
	TestEqual(TEXT("Carry both rails over the rise"), Seats.Num(), 2);
	TestEqual(TEXT("Reach both sides of the exit"), Runs, 2);
	TestEqual(TEXT("Brace the wide tie on both sides"), Knees, 2);
	bOccupied = true;
	Knees = 0;
	AcMinePassageFrame::FitReducerRoof(Cell, 5.37, Blocked, Place);
	TestEqual(TEXT("Skip the knees when a fixture takes the tie"), Knees, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMineShaftTest, "AcBridge.Dungeons.Generation.Recipe.MineShaft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMineShaftTest::RunTest(const FString&)
{
	FAcEnvCell Threshold;
	Threshold.Surfaces = {0x08000134, 0x08000135, Plaster};
	for (const double Side : {-1., 1.})
	{
		const double Edge = Side * 5. / 3.;
		const double End = Side * .25;
		FAcEnvCellPortal& Mouth = Threshold.Portals.AddDefaulted_GetRef();
		Mouth.bHasBounds = true;
		Mouth.Min = FVector(End, -5. / 3., 0.);
		Mouth.Max = FVector(End, 5. / 3., 3.);
		Threshold.Patches.Add(RecipePatch(0, {FVector(-.25, Edge, 0), FVector(.25, Edge, 0),
			FVector(.25, Edge, 3), FVector(-.25, Edge, 3)}, FVector(0, -Side, 0)));
		const double Level = Side > 0. ? 3. : 0.;
		Threshold.Patches.Add(RecipePatch(1, {FVector(-.25, -Edge, Level), FVector(.25, -Edge, Level),
			FVector(.25, Edge, Level), FVector(-.25, Edge, Level)}, FVector(0, 0, -Side)));
	}
	TestTrue(TEXT("Short clay room connection takes a shaft surround"), AcMineShaft::IsRoomThreshold(Threshold));
	Threshold.Surfaces[0] = Plaster;
	TestFalse(TEXT("A different wall finish keeps its trim"), AcMineShaft::IsRoomThreshold(Threshold));
	Threshold.Surfaces[0] = 0x08000134;
	Threshold.Portals.Last().Min.X = Threshold.Portals.Last().Max.X = 4.;
	TestFalse(TEXT("Longer cells still need a passage match"), AcMineShaft::IsRoomThreshold(Threshold));

	FAcDungeonRecipeKit Kit;
	TArray<FAcEnvCell> Stack;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FAcEnvCell& Cell = Stack.Add_GetRef(TileCell(20 + Index, -5., 5., 0.));
		Cell.AcPos = FVector(0., 0., 6. * Index);
		FAcDungeonFrameBay& Bay = Kit.FrameBays.AddDefaulted_GetRef();
		Bay.Shape = Cell.ShapeKey;
		Bay.bShaft = Index < 3;
		Bay.Wall = Index < 3 ? Plaster : 0;
		Bay.Deck = Index == 0 || Index == 3 ? DungeonSlateSurface : 0;
		Bay.bUpper = Bay.bFlatRoof = Index == 3;
		if (Index == 3)
		{
			Cell.Patches = {RecipePatch(0, {FVector(-5, -5, 0), FVector(-5, 5, 0), FVector(5, 5, 0)}, -FVector::UpVector)};
		}
		else if (Index > 0) { Cell.Patches.RemoveAt(0); }
		const auto Connect = [&Cell](uint16 Other, double Low, double High)
		{
			FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
			Portal.bHasBounds = true;
			Portal.Min = FVector(-5, -5, Low);
			Portal.Max = FVector(5, 5, High);
			Portal.OtherCell = Other;
		};
		if (Index > 0) { Connect(Index - 1, 0., 0.); }
		if (Index < 3) { Connect(Index + 1, 6., 6.); }
		if (Index == 0)
		{
			Connect(7, 0., 3.);
			Cell.Portals.Last().Max.X = -5.;
		}
		if (Index == 2) { Connect(8, 0., 3.); }
	}
	const auto Find = [&Stack](uint16 Index) -> const FAcEnvCell* { return Stack.IsValidIndex(Index) ? &Stack[Index] : nullptr; };
	using AcMineShaft::EPart;
	TestTrue(TEXT("Foot sees through both lifts"), AcDungeonFrame::MatchesStack(Kit, Stack[0], Find));
	TestTrue(TEXT("Solid lift"), AcMineShaft::Measure(Kit.FrameBays, Stack[1], Find) == EPart::Wall);
	TestTrue(TEXT("Side passage carries the bracket"), AcMineShaft::Measure(Kit.FrameBays, Stack[2], Find) == EPart::Lip);
	TestTrue(TEXT("Cap finds the deck below"), AcDungeonFrame::MatchesStack(Kit, Stack[3], Find));
	AcDungeonLightRules::FRuleSet Rules;
	FString Error;
	const FString Lighting = TEXT(R"({"schema":"mattekar.dungeon-light-rules.v1","rules":[
		{"id":"shaft","selector":"mine_shaft","minimum":2,"slots":[
			{"id":"foot-east","kind":"mine_bracket","location":[436,-202,210],"yaw":90,"covers_cm":550},
			{"id":"foot-west","kind":"mine_bracket","location":[-436,202,210],"yaw":-90,"covers_cm":550},
			{"id":"lip","kind":"mine_bracket","location":[-436,-202,210],"yaw":-90,"covers_cm":550},
			{"id":"corner","kind":"mine_hoist","location":[0,0,-200],"yaw":0,"covers_cm":650},
			{"id":"cap","kind":"mine_hoist","location":[0,0,-245],"yaw":0,"covers_cm":650},
			{"id":"cap-wall","kind":"mine_bracket","location":[0,-455,210],"yaw":0,"priority":10,"covers_cm":550}
		]}]})");
	if (!AcDungeonLightRules::Parse(Lighting, Rules, Error)) { AddError(Error); return false; }
	Rules.ShaftBays = MakeShared<TArray<FAcDungeonFrameBay>>(Kit.FrameBays);
	const auto Lamps = [&](const FAcEnvCell& Tile)
	{
		TArray<AcDungeonLightRules::FRuleRoom> Rooms;
		AcDungeonLightRules::Generate(Rules, Tile, Find, [](const FAcEnvCell&) { return false; }, Rooms);
		return Rooms.IsEmpty() ? 0 : Rooms[0].Room.Minimum;
	};
	TestEqual(TEXT("Opposing brackets at the foot"), Lamps(Stack[0]), 2);
	TestEqual(TEXT("No lantern rows on blank walls"), Lamps(Stack[1]), 0);
	TestEqual(TEXT("One bracket at the drop"), Lamps(Stack[2]), 1);
	TestEqual(TEXT("Single hoist under the lid"), Lamps(Stack[3]), 1);
	Stack[2].Portals.Last().Min = FVector(-1.67, 5., 0.);
	Stack[2].Portals.Last().Max = FVector(1.67, 5., 3.);
	TestEqual(TEXT("Solid lift below the open passage gets a hoist"), Lamps(Stack[1]), 1);
	const TOptional<AcMineShaft::FCornerHoist> Lower = AcMineShaft::CornerHoist(Kit.FrameBays, Stack[1], Find);
	if (!TestTrue(TEXT("Lower bearing"), Lower.IsSet())) { return false; }
	TestTrue(TEXT("Lower bearing stays beyond the jamb"), Lower->Heel.X < -1.67 && Lower->Opposite.X < -1.67);
	const FVector Fall = Lower->Heel - Lower->BrokenEnd();
	TestTrue(TEXT("Broken timber falls more than it runs"), Fall.Z > Fall.Size2D());
	TestTrue(TEXT("Chain hangs vertically below a sloping timber"),
		Lower->LanternSeat().GetRotation().GetUpVector().Equals(FVector::UpVector));
	FAcScenePlacement& Crate = Stack[1].Statics.AddDefaulted_GetRef();
	Crate.AcPos = Stack[1].AcPos + Lower->BlockBottom();
	TestEqual(TEXT("No hanging cage without the bearing"), Lamps(Stack[1]), 0);
	Stack[1].Statics.Reset();
	Stack[2].AcRot = FRotator(0., -90., 0.).Quaternion();
	const TOptional<AcMineShaft::FCornerHoist> Turned = AcMineShaft::CornerHoist(Kit.FrameBays, Stack[1], Find);
	if (!TestTrue(TEXT("Rotated bearing"), Turned.IsSet())) { return false; }
	const FVector Expected = FRotator(0., 90., 0.).RotateVector(Lower->LanternSeat().GetLocation());
	TestTrue(TEXT("Mount follows the adjoining passage in mirrored centimetres"),
		Turned->LanternSeat().GetLocation().Equals(Expected, .01));
	Stack[2].Portals.Pop();
	TestEqual(TEXT("A blank span stays dark"), Lamps(Stack[1]), 0);
	// A cap with its own four metres of walls can also carry exits.
	FAcDungeonFrameBay& Cap = Kit.FrameBays[3];
	Cap.bFlatRoof = false;
	Cap.bShaft = true;
	Cap.Wall = Plaster;
	Rules.ShaftBays = MakeShared<TArray<FAcDungeonFrameBay>>(Kit.FrameBays);
	Stack[3].Patches = {
		RecipePatch(0, {FVector(-5, -5, 4), FVector(-5, 5, 4), FVector(5, 5, 4)}, -FVector::UpVector),
		Stack[0].Patches[1]};
	TArray<AcDungeonLightRules::FRuleRoom> Rooms;
	AcDungeonLightRules::Generate(Rules, Stack[3], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	if (!TestTrue(TEXT("Closed roof carries its hoist up to the ceiling"), Rooms.Num() == 1 &&
		Rooms[0].Room.Slots.Num() == 2 && Rooms[0].Room.Slots[0].Mount.GetLocation().Z == 155.)) { return false; }
	const FAcLightRoom& Roof = Rooms[0].Room;
	const TArray<FBox> Props{FBox(FVector(50., 50., 0.), FVector(490., 490., 400.))};
	TestTrue(TEXT("A clear hoist needs no extra bracket"),
		AcPrefabLightSlots::Resolve(Roof, {}, {}).States[1] == EAcLightSlotState::NotNeeded);
	TestTrue(TEXT("A stocked roof falls back to the wall"),
		AcPrefabLightSlots::Resolve(Roof, {}, Props).States[1] == EAcLightSlotState::Lit);
	Stack[3].Portals.Add(Stack[0].Portals.Last());
	TestEqual(TEXT("Passage in the cap motivates a hoist below"), Lamps(Stack[2]), 1);
	FAcEnvCellPortal& Opposite = Stack[3].Portals.Add_GetRef(Stack[0].Portals.Last());
	Opposite.Min.X = Opposite.Max.X = 5.;
	TestEqual(TEXT("Two exits use post brackets in place of the centre chain"), Lamps(Stack[3]), 2);
	Stack[0].Portals[0].OtherCell = 3;
	Stack[3].Portals[0].OtherCell = 0;
	TestFalse(TEXT("Ordinary bay has no shaft"), AcDungeonFrame::MatchesStack(Kit, Stack[0], Find));
	TestEqual(TEXT("No shaft lights in an ordinary cap"), Lamps(Stack[3]), 0);
	Stack[0].Portals[0].OtherCell = 1;
	Stack[3].Portals[0].OtherCell = 2;
	Stack[1].Surfaces[1] = DungeonSlateSurface;
	TestEqual(TEXT("Foreign wall also leaves the cap unlit"), Lamps(Stack[3]), 0);
	TestFalse(TEXT("Foreign wall breaks the stack"), AcDungeonFrame::MatchesStack(Kit, Stack[3], Find));
	Stack[1].Surfaces[1] = Plaster;
	Stack[1].Portals.Last().OtherCell = 0;
	TestFalse(TEXT("Loop cannot claim a shaft"), AcDungeonFrame::MatchesStack(Kit, Stack[0], Find));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonFrameTest, "AcBridge.Dungeons.Generation.Recipe.Frame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonFrameTest::RunTest(const FString&)
{
	FAcDungeonFrameBay Bay;
	Bay.Shape = 12;
	Bay.Wall = Plaster;
	Bay.Deck = DungeonSlateSurface;
	FAcEnvCell Cell = TileCell(12, -5., 5., 0.);
	TestTrue(TEXT("Wall and level deck"), Bay.Matches(Cell));
	Cell.Surfaces.Add(Plaster);
	Cell.Surfaces[1] = DungeonSlateSurface;
	TestFalse(TEXT("An unused wall binding cannot claim another finish"), Bay.Matches(Cell));
	Cell.Patches[1].Slot = 2;
	TestTrue(TEXT("Read drawn slots even when reordered"), Bay.Matches(Cell));
	Bay.bUpper = true;
	TestFalse(TEXT("An upper frame needs a ceiling"), Bay.Matches(Cell));
	Bay.bUpper = false;
	Bay.bFlatRoof = true;
	FAcDungeonRecipeKit Kit;
	Kit.FrameBays.Add(Bay);
	Bay.bUpper = true;
	Bay.Shape = 13;
	Bay.Wall = 0;
	Kit.FrameBays.Add(Bay);
	FAcEnvCell Lid;
	Lid.ShapeKey = 13;
	Lid.Surfaces.Add(DungeonSlateSurface);
	Lid.Patches.Add(RecipePatch(0, {FVector(-5, -5, 0), FVector(-5, 5, 0), FVector(5, 5, 0)}, -FVector::UpVector));
	FAcEnvCellPortal& Above = Cell.Portals.AddDefaulted_GetRef();
	Above.bHasBounds = true;
	Above.Min = FVector(-5, -5, 3);
	Above.Max = FVector(5, 5, 3);
	Above.OtherCell = 13;
	FAcEnvCellPortal& Below = Lid.Portals.AddDefaulted_GetRef();
	Below.bHasBounds = true;
	Below.Min = FVector(-5, -5, 0);
	Below.Max = FVector(5, 5, 0);
	Below.OtherCell = 12;
	const auto Find = [&](uint16 Index) -> const FAcEnvCell* { return Index == 12 ? &Cell : &Lid; };
	TestTrue(TEXT("Gallery floor and separate ceiling"), AcDungeonFrame::MatchesStack(Kit, Cell, Find));
	TestTrue(TEXT("Lid over gallery"), AcDungeonFrame::MatchesStack(Kit, Lid, Find));
	Lid.Surfaces[0] = Plaster;
	TestFalse(TEXT("Other roof finish leaves floor native"), AcDungeonFrame::MatchesStack(Kit, Cell, Find));
	Lid.Surfaces[0] = DungeonSlateSurface;
	Cell.Surfaces[2] = DungeonSlateSurface;
	TestFalse(TEXT("Shared lid outside gallery stays native"), AcDungeonFrame::MatchesStack(Kit, Lid, Find));

	FAcDungeonFrameBay& Interior = Kit.FrameBays.AddDefaulted_GetRef();
	Interior.Shape = 14;
	Interior.Deck = DungeonSlateSurface;
	Interior.bFlatRoof = true;
	Cell.ShapeKey = Interior.Shape;
	TestFalse(TEXT("A centre bay cannot swallow a vertical wall"), Interior.Matches(Cell));
	Cell.Patches.SetNum(1);
	TestTrue(TEXT("An open deck uses the paired gallery roof"), AcDungeonFrame::MatchesStack(Kit, Cell, Find));
	Lid.Patches.Add(RecipePatch(0, {FVector(-5, -5, 0), FVector(5, -5, 0), FVector(4, -4, 1)},
		FVector(0., 1., -1.).GetSafeNormal()));
	TestTrue(TEXT("A recessed lid carries its sloped return"), AcDungeonFrame::MatchesStack(Kit, Lid, Find));
	Lid.Surfaces.Add(Plaster);
	Lid.Patches.Last().Slot = 1;
	TestFalse(TEXT("A mixed cap leaves the open deck alone"), AcDungeonFrame::MatchesStack(Kit, Cell, Find));
	TestFalse(TEXT("A mixed cap stays native too"), AcDungeonFrame::MatchesStack(Kit, Lid, Find));

	FAcDungeonFrameBay Passage;
	Passage.Shape = 14;
	Passage.Deck = DungeonSlateSurface;
	Passage.Wall = Plaster;
	Passage.UpperWall = 1001;
	Passage.Roof = 1002;
	FAcEnvCell Cut = TileCell(14, -1., 1., 0.);
	Cut.Surfaces.Append({1001, 1002});
	Cut.Patches[1] = RecipePatch(1, {FVector(-1,-5,0), FVector(1,-5,0), FVector(1,-5,1.5)}, FVector::YAxisVector);
	Cut.Patches.Add(RecipePatch(2, {FVector(-1,-5,1.5), FVector(1,-5,1.5), FVector(1,-5,3)}, FVector::YAxisVector));
	TestFalse(TEXT("A passage needs its own roof"), Passage.Matches(Cut));
	Cut.Patches.Add(RecipePatch(3, {FVector(-1,-5,3), FVector(-1,5,3), FVector(1,5,3)}, -FVector::UpVector));
	TestTrue(TEXT("Both exposed courses under the mine roof"), Passage.Matches(Cut));
	FAcEnvCell Vault = Cut;
	Vault.Patches[1].Normal = FVector(0., 1., .17).GetSafeNormal();
	Vault.Patches[2].Normal = FVector(0., 1., -1.3).GetSafeNormal();
	TestFalse(TEXT("Flared walls need their own fit"), Passage.Matches(Vault));
	FAcDungeonFrameBay Splayed = Passage;
	Splayed.bSplayed = true;
	TestTrue(TEXT("Flared wall and folded shoulder"), Splayed.Matches(Vault));
	Vault.Surfaces.Add(Plaster);
	Vault.Surfaces[1] = 0x080003B8;
	TestFalse(TEXT("Shared vault with an Earthen bank stays native to its kit"), Splayed.Matches(Vault));
	Kit.FrameBays.Add(Passage);
	Cut.Portals.AddDefaulted_GetRef().OtherCell = 15;
	FAcEnvCell Return = Cut;
	Return.Portals[0].OtherCell = 14;
	Return.AcRot = FQuat(FVector::UpVector, -UE_HALF_PI);
	Return.AcPos = FVector(6., -6., 0.);
	const auto Neighbor = [&](uint16 Id) { return Id == 15 ? &Return : &Cut; };
	const AcDungeonFeatures::FShapeFeatures Shape = AcDungeonFeatures::Extract(Cut);
	const auto Corners = [&]() { return AcDungeonFrame::PassageCorners(Kit, Cut, Shape, Neighbor); };
	const TArray<FTransform> Turns = Corners();
	if (TestEqual(TEXT("One exposed turn across rotated cells"), Turns.Num(), 1))
	{
		TestTrue(TEXT("At the wall end in UE cm"), Turns[0].GetLocation().Equals(FVector(100., 500., 0.), .01));
		TestTrue(TEXT("Second face looks down the first run"), Turns[0].GetUnitAxis(EAxis::Y).Equals(FVector::XAxisVector, .001));
	}
	TestTrue(TEXT("Other cell does not double dress"), AcDungeonFrame::PassageCorners(Kit, Return, Shape, Neighbor).IsEmpty());
	Return.AcRot = FQuat::Identity;
	Return.AcPos = FVector(2., 0., 0.);
	TestTrue(TEXT("Straight continuation stays open"), Corners().IsEmpty());
	Return.AcRot = FQuat(FVector::UpVector, UE_HALF_PI);
	Return.AcPos = FVector(-4., -4., 0.);
	TestTrue(TEXT("Inside turn stays bare"), Corners().IsEmpty());
	Cut.Surfaces.Swap(1, 2);
	TestFalse(TEXT("Inverted wall finishes stay native"), Passage.Matches(Cut));
	return true;
}

// A 10 x 10 m donor floor (UE cm, one material, at height 0) of four quads, and a 100 cm strip of one face.
static FAcDungeonRecipeInputs Inputs()
{
	FAcDungeonRecipeInputs Recipe;
	Recipe.WallSurfaces.Add(Plaster);
	Recipe.FloorSurfaces.Add(DungeonSlateSurface);
	FProcMeshSection Floor;
	for (const double X : {-500.0, 0.0})
	{
		for (const double Y : {-500.0, 0.0})
		{
			const uint32 Base = static_cast<uint32>(Floor.ProcVertexBuffer.Num());
			for (const FVector& Corner : {FVector(X, Y, 0), FVector(X + 500, Y, 0), FVector(X + 500, Y + 500, 0), FVector(X, Y + 500, 0)})
			{
				FProcMeshVertex& Vertex = Floor.ProcVertexBuffer.AddDefaulted_GetRef();
				Vertex.Position = Corner;
				Vertex.Normal = FVector::UpVector;
			}
			Floor.ProcIndexBuffer.Append({Base, Base + 2, Base + 1, Base, Base + 3, Base + 2});
		}
	}
	Recipe.FloorLevels = {{Floor}};
	Recipe.FloorMaterials = {TEXT("/Game/Test/M_Slate")};
	Recipe.FloorTileMin = FVector2D(-500, -500);
	Recipe.FloorTileSize = FVector2D(1000, 1000);
	FAcDungeonRecipeInputs::FTriangleIndex Index;
	Index.Origin = Recipe.FloorTileMin;
	Index.Columns = 1;
	Index.Rows = 1;
	Index.Buckets = {{0, 1, 2, 3, 4, 5, 6, 7}};
	Recipe.FloorIndex = {{Index}};
	Recipe.FloorBacking = TEXT("/Game/Test/M_Backing");
	AcDungeonSweep::FStrip Strip;
	Strip.Length = 100.0f;
	Strip.Top = 30.0f;
	AcDungeonSweep::FStripSection& Face = Strip.Sections.AddDefaulted_GetRef();
	Face.Points = {FVector3f(0, 0, 0), FVector3f(0, 100, 0), FVector3f(0, 100, 30), FVector3f(0, 0, 30)};
	Face.Uvs.Init(FVector2f::ZeroVector, 4);
	Face.Colors.Init(FColor::White, 4);
	Face.Blocks.Init(FVector3f(0, 100, AcDungeonSweep::FirstBlock | AcDungeonSweep::LastBlock), 4);
	Face.Indices = {0, 2, 1, 0, 3, 2};
	Recipe.Strips = {Strip};
	Recipe.StripMaterials = {TEXT("/Game/Test/M_Stone")};
	return Recipe;
}

static double PlanArea(const FProcMeshSection& Section)
{
	double Area = 0.0;
	for (int32 Index = 0; Index + 2 < Section.ProcIndexBuffer.Num(); Index += 3)
	{
		const FVector& A = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index]].Position;
		const FVector& B = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + 1]].Position;
		const FVector& C = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + 2]].Position;
		Area += FMath::Abs(FVector2D::CrossProduct(FVector2D(B - A), FVector2D(C - A))) * .5;
	}
	return Area / 10000.0;
}

// The levels of the record's piece with this name prefix, or null.
static const TArray<FProcMeshSection>* PieceLevels(const AcDungeonGeneration::FGeneratedBlock& Block, int32 Record, const FString& Prefix)
{
	for (const TSharedPtr<FJsonValue>& Piece : Block.Records[Record]->GetArrayField(TEXT("pieces")))
	{
		if (Piece->AsObject()->GetStringField(TEXT("name")).StartsWith(Prefix))
		{
			const TSharedPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>* Levels = Block.Sections.Find(Piece->AsObject().Get());
			return Levels ? Levels->Get() : nullptr;
		}
	}
	return nullptr;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonRecipeOperatorsTest, "AcBridge.Dungeons.Generation.Recipe.Operators",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonRecipeOperatorsTest::RunTest(const FString&)
{
	const FAcDungeonRecipeInputs Recipe = Inputs();
	AcDungeonGeneration::FBlockSnapshot Block;
	Block.Word = 0x0100;
	Block.FeatureCache = MakeShared<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe>();
	// One tile placement of two cells (one frame): the west cell over the donor, the east one beyond it. A third
	// cell of the same tile draws the west floor again; a fourth, raised cell is another placement.
	Block.Cells.Emplace(0x01000101, TileCell(0x00E60001, -5, 5, 0));
	Block.Cells.Emplace(0x01000102, TileCell(0x00E60002, 5, 15, 0));
	FAcEnvCell Again = TileCell(0x00E60003, -5, 5, 0);
	Again.Patches.SetNum(1);
	Block.Cells.Emplace(0x01000103, Again);
	// Its own shape: a shape's patches are the same in every cell (the features are cached by shape).
	FAcEnvCell Raised = TileCell(0x00E60009, -5, 5, 2);
	Raised.AcPos = FVector(40, 0, 0);
	Block.Cells.Emplace(0x01000104, Raised);
	Block.Index();
	TestTrue(TEXT("the block wears the recipe's surfaces"), AcDungeonRecipeGenerator::HasSeed(Block, Recipe));
	const AcDungeonGeneration::FGeneratedBlock Result = AcDungeonRecipeGenerator::GenerateBlock(Block, Recipe);
	TMap<uint32, int32> Records;
	for (const AcDungeonGeneration::FGeneratedBlock::FCell& Cell : Result.Cells) { Records.Add(Cell.FullCellId, Cell.Record); }
	if (!TestEqual(TEXT("every cell of a dressed placement is bound"), Records.Num(), 4)) { return false; }

	// Region fill: the donor tiles past its own 10 m, the duplicate piece is laid once, and a raised floor is raised.
	const TArray<FProcMeshSection>* West = PieceLevels(Result, Records[0x01000101], TEXT("floor"));
	const TArray<FProcMeshSection>* East = PieceLevels(Result, Records[0x01000102], TEXT("floor"));
	if (TestNotNull(TEXT("the west floor"), West) && TestNotNull(TEXT("the east floor, beyond the donor"), East))
	{
		TestEqual(TEXT("the west floor is whole"), PlanArea((*West)[0]), 100.0, .01);
		TestEqual(TEXT("the east floor is whole"), PlanArea((*East)[0]), 100.0, .01);
	}
	TestNull(TEXT("a floor two cells draw is laid by the first"), PieceLevels(Result, Records[0x01000103], TEXT("floor")));
	const TArray<TSharedPtr<FJsonValue>>* AgainBacking = nullptr;
	TestTrue(TEXT("but the second cell's native floor still goes under it"),
		Result.Records[Records[0x01000103]]->TryGetArrayField(TEXT("backing_slots"), AgainBacking) && AgainBacking->Num() == 1);
	const TArray<FProcMeshSection>* Upper = PieceLevels(Result, Records[0x01000104], TEXT("floor"));
	TestTrue(TEXT("a raised floor sits at its height"), Upper && !(*Upper)[0].ProcVertexBuffer.ContainsByPredicate(
		[](const FProcMeshVertex& Vertex) { return !FMath::IsNearlyEqual(Vertex.Position.Z, 200.0, .01); }));
	const TArray<TSharedPtr<FJsonValue>>* Backing = nullptr;
	TestTrue(TEXT("the floor slot is backed"), Result.Records[Records[0x01000101]]->TryGetArrayField(TEXT("backing_slots"), Backing) &&
		Backing->Num() == 1 && (*Backing)[0]->AsNumber() == 0);

	// Edge sweep: the south wall runs 20 m across both cells; each cell takes the courses standing on its floor.
	const TArray<FProcMeshSection>* WestCourses = PieceLevels(Result, Records[0x01000101], TEXT("courses"));
	const TArray<FProcMeshSection>* EastCourses = PieceLevels(Result, Records[0x01000102], TEXT("courses"));
	if (TestNotNull(TEXT("west courses"), WestCourses) && TestNotNull(TEXT("east courses"), EastCourses))
	{
		const auto Within = [](const FProcMeshSection& Section, double Low, double High)
		{
			return !Section.ProcVertexBuffer.ContainsByPredicate([Low, High](const FProcMeshVertex& Vertex)
			{
				return Vertex.Position.X < Low || Vertex.Position.X > High;
			});
		};
		TestEqual(TEXT("one course level"), WestCourses->Num(), 1);
		TestTrue(TEXT("the west share stays over the west floor"), Within((*WestCourses)[0], -501.0, 601.0));
		TestTrue(TEXT("the east share stays over the east floor"), Within((*EastCourses)[0], 399.0, 1501.0));
		TestEqual(TEXT("between them, the whole 20 m wall"), (*WestCourses)[0].ProcIndexBuffer.Num() + (*EastCourses)[0].ProcIndexBuffer.Num(),
			20 * 6);
	}
	TestNull(TEXT("the raised cell's wall is above the origin floor"), PieceLevels(Result, Records[0x01000104], TEXT("courses")));
	return true;
}

namespace
{
// A collection visits this while it holds the object tables locked: long enough for a task to look something up.
class FSlowCollection final : public FGCObject
{
public:
	void AddReferencedObjects(FReferenceCollector&) override { FPlatformProcess::Sleep(0.05f); }
	FString GetReferencerName() const override { return TEXT("FSlowCollection"); }
};
}

// #9626: the snapshot task looked the recipe's art up by path, which is fatal while the game thread collects garbage.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonRecipeSnapshotTest, "AcBridge.Dungeons.Generation.Recipe.SnapshotDuringCollection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonRecipeSnapshotTest::RunTest(const FString&)
{
	const FNoStreamableDelegateDelay NoDelay;
	const TStrongObjectPtr<UAcDungeonRecipe> Saved(LoadObject<UAcDungeonRecipe>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/DA_AcademyCorridors.DA_AcademyCorridors")));
	if (!TestTrue(TEXT("the Academy corridor recipe loads"), Saved.IsValid())) { return false; }
	TArray<TStrongObjectPtr<UObject>> Art;
	for (const FSoftObjectPath& Path : Saved->ArtPaths()) { Art.Emplace(Path.TryLoad()); }
#if WITH_EDITOR
	FStaticMeshCompilingManager::Get().FinishAllCompilation();
#endif

	const TSharedRef<AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe> Block =
		MakeShared<AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>();
	Block->Word = 0x0100;
	Block->Cells.Emplace(0x01000101, TileCell(0x00E60001, -5, 5, 0));
	Block->Index();
	const FSlowCollection SlowCollection;
	for (int32 Attempt = 0; Attempt < 3; ++Attempt)
	{
		// A copy has looked up none of its art yet.
		const TStrongObjectPtr<UAcDungeonRecipe> Recipe(DuplicateObject<UAcDungeonRecipe>(Saved.Get(), GetTransientPackage()));
		FAcDungeonRecipeFamily Family{FSoftObjectPath(Recipe.Get())};
		bool bSettled = false;
		// The task starts as a collection begins, and that collection keeps the object tables locked while it runs.
		const FDelegateHandle Started = FCoreUObjectDelegates::GetGarbageCollectStartedDelegate().AddLambda(
			[&Family, &bSettled]() { bSettled = Family.HasSettled(); });
		ON_SCOPE_EXIT { FCoreUObjectDelegates::GetGarbageCollectStartedDelegate().Remove(Started); };
		for (int32 Frame = 0; Frame < 50 && !bSettled; ++Frame) { CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); }
		if (!TestTrue(TEXT("the recipe settles while garbage is collected"), bSettled) ||
			!TestTrue(TEXT("the recipe's art was read"), static_cast<bool>(Family.MakeJob(Block))))
		{
			return false;
		}
	}
	return true;
}

#endif
