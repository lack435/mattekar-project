#if WITH_DEV_AUTOMATION_TESTS
#include "AcDrudgeCitadel.h"
#include "AcDrudgeGallery.h"
#include "AcDrudgeOculusComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEnvCellPatch.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/Reverse.h"
#include "Components/RectLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

static void DrudgeTestFace(FAcEnvCell& Cell, TArray<FVector> Points, uint16 Slot, const FVector& Inside)
{
	FAcEnvCellPatch Patch;
	Patch.Slot = Slot;
	Patch.Normal = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).GetSafeNormal();
	if (FVector::DotProduct(Patch.Normal, Inside - Points[0]) < 0)
	{
		Algo::Reverse(Points);
		Patch.Normal *= -1;
	}
	Patch.Distance = FVector::DotProduct(Patch.Normal, Points[0]);
	const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
	const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
	for (const FVector& Point : Points)
	{
		Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up));
	}
	Cell.Patches.Add(MoveTemp(Patch));
}

/** The room's west doorway mouth, built from its plain dimensions: a 0.5 m deep, 3.33 m wide, 3 m tall box
 *  open at both ends, walls and floor and ceiling in the reinforced finishes. */
static FAcEnvCell DrudgeTestThroat()
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x12345678;
	Cell.AcRot = FQuat::Identity;
	Cell.Surfaces = {0x08000166, 0x0800016A, 0x08000167};
	const FVector Inside(-4.75, 0, 1.5);
	const double Half = 1.6667;
	for (double Side : {-Half, Half})
	{
		DrudgeTestFace(Cell, {{-5, Side, 0}, {-4.5, Side, 0}, {-4.5, Side, 3}, {-5, Side, 3}}, 0, Inside);
	}
	DrudgeTestFace(Cell, {{-5, -Half, 3}, {-4.5, -Half, 3}, {-4.5, Half, 3}, {-5, Half, 3}}, 1, Inside);
	DrudgeTestFace(Cell, {{-5, -Half, 0}, {-4.5, -Half, 0}, {-4.5, Half, 0}, {-5, Half, 0}}, 2, Inside);
	for (double End : {-5.0, -4.5})
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.bHasBounds = true;
		Portal.Min = FVector(End, -Half, 0);
		Portal.Max = FVector(End, Half, 3);
	}
	return Cell;
}

/** A length of the passage from its plain dimensions: a corridor 3.33 m wide and 3 m high along y, open at
 *  both ends, its side walls in two finishes above and below 1.5 m. */
static FAcEnvCell DrudgeTestCorridor(double FirstY, double LastY)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x23456789;
	Cell.AcRot = FQuat::Identity;
	Cell.Surfaces = {0x0800016B, 0x08000168, 0x08000167, 0x0800016C};
	const FVector Inside(0, (FirstY + LastY) / 2, 1.5);
	const double Half = 1.6667;
	for (double Side : {-Half, Half})
	{
		DrudgeTestFace(Cell, {{Side, FirstY, 0}, {Side, LastY, 0}, {Side, LastY, 1.5}, {Side, FirstY, 1.5}}, 0, Inside);
		DrudgeTestFace(Cell, {{Side, FirstY, 1.5}, {Side, LastY, 1.5}, {Side, LastY, 3}, {Side, FirstY, 3}}, 1, Inside);
	}
	DrudgeTestFace(Cell, {{-Half, FirstY, 0}, {Half, FirstY, 0}, {Half, LastY, 0}, {-Half, LastY, 0}}, 2, Inside);
	DrudgeTestFace(Cell, {{-Half, FirstY, 3}, {Half, FirstY, 3}, {Half, LastY, 3}, {-Half, LastY, 3}}, 3, Inside);
	for (double End : {FirstY, LastY})
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.bHasBounds = true;
		Portal.Min = FVector(-Half, End, 0);
		Portal.Max = FVector(Half, End, 3);
	}
	return Cell;
}

/** The corner passage's short arm. */
static FAcEnvCell DrudgeTestBranch()
{
	return DrudgeTestCorridor(1.6667, 5);
}

static FAcEnvCell DrudgeTestElbow()
{
	constexpr double Half = 5. / 3.;
	FAcEnvCell Cell{};
	Cell.Surfaces = {0x0800016B, 0x08000168, 0x08000167, 0x0800016C};
	const FVector Inside(-Half, 0, 1.5);
	for (uint16 Band = 0; Band < 2; ++Band)
	{
		const double Low = 1.5 * Band;
		const double High = Low + 1.5;
		for (const double Y : {-Half, Half})
		{
			const double End = Y < 0 ? Half : -Half;
			DrudgeTestFace(Cell, {{-5,Y,Low},{End,Y,Low},{End,Y,High},{-5,Y,High}}, Band, Inside);
		}
		DrudgeTestFace(Cell, {{Half,-Half,Low},{Half,Half,Low},{Half,Half,High},{Half,-Half,High}}, Band, Inside);
	}
	for (const double Z : {0., 3.})
	{
		DrudgeTestFace(Cell, {{-5,-Half,Z},{Half,-Half,Z},{Half,Half,Z},{-5,Half,Z}}, Z == 0 ? 2 : 3, Inside);
	}
	for (const FBox& Bounds : {FBox(FVector(-5,-Half,0), FVector(-5,Half,3)),
		FBox(FVector(-Half,Half,0), FVector(Half,Half,3))})
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.bHasBounds = true;
		Portal.Min = Bounds.Min;
		Portal.Max = Bounds.Max;
	}
	return Cell;
}

/** Three independent bents of the same corridor. Cut the landing open on the two flight sides. */
static TArray<FAcEnvCell> DrudgeTestTurn(bool bMirrored)
{
	constexpr double Half = 5.0 / 3.0;
	const double Side = bMirrored ? -1.0 : 1.0;
	TArray<FAcEnvCell> Turn;
	for (int32 Part = 0; Part < 3; ++Part)
	{
		FAcEnvCell& Cell = Turn.AddDefaulted_GetRef();
		Cell.Surfaces = {0x0800016B, 0x08000168, 0x08000167, 0x0800016C};
		const auto Point = [Part, Side](double U, double V, double Z)
		{
			if (Part == 0) { return FVector(Side * (2 * Half + U), V, -4.5 - .9 * U + Z); }
			if (Part == 2) { return FVector(Side * U, 2 * Half + V, -1.5 + .9 * V + Z); }
			return FVector(Side * U, V, -3 + Z);
		};
		const FVector Inside = Point(0, 0, 1.5);
		for (double End : {-Half, Half})
		{
			for (int32 Axis = 0; Axis < 2; ++Axis)
			{
				const auto Edge = [Axis, End, &Point](double Across, double Z)
				{
					return Axis == 0 ? Point(End, Across, Z) : Point(Across, End, Z);
				};
				if ((Part == 0 && Axis == 0) || (Part == 2 && Axis == 1) || (Part == 1 && End > 0))
				{
					FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
					FBox Box(EForceInit::ForceInit);
					Box += Edge(-Half, 0);
					Box += Edge(Half, 3);
					Portal.Min = Box.Min;
					Portal.Max = Box.Max;
					Portal.bHasBounds = true;
					Portal.OtherCell = Part == 1 ? (Axis == 0 ? 0 : 2) : (End < 0 ? 1 : 3);
					continue;
				}
				for (uint16 Band = 0; Band < 2; ++Band)
				{
					const double Low = Band * 1.5;
					DrudgeTestFace(Cell, {Edge(-Half, Low), Edge(Half, Low),
						Edge(Half, Low + 1.5), Edge(-Half, Low + 1.5)}, Band, Inside);
				}
			}
		}
		for (double Z : {0., 3.})
		{
			DrudgeTestFace(Cell, {Point(-Half, -Half, Z), Point(Half, -Half, Z),
				Point(Half, Half, Z), Point(-Half, Half, Z)}, Z == 0 ? 2 : 3, Inside);
		}
	}
	return Turn;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeCitadelProfileTest, "AcBridge.DrudgeCitadel.FinishAndGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeCitadelProfileTest::RunTest(const FString&)
{
	const FAcEnvCell Throat = DrudgeTestThroat();
	TestTrue(TEXT("an independently built doorway mouth matches by shell and actual finishes"), AcDrudgeCitadel::IsStyled(Throat));
	FAcEnvCell Changed = Throat;
	Changed.Surfaces[0] = 0x08000245;
	TestFalse(TEXT("the same shell in another wall finish stays native"), AcDrudgeCitadel::IsStyled(Changed));
	Changed = Throat;
	Changed.Patches[0].Distance += .1f;
	TestFalse(TEXT("a wider mouth stays native"), AcDrudgeCitadel::IsStyled(Changed));
	Changed = Throat;
	Changed.Portals[0].Max.Z -= .25;
	TestFalse(TEXT("a lower opening stays native"), AcDrudgeCitadel::IsStyled(Changed));
	Changed = Throat;
	Changed.Surfaces.Insert(0x08000245, 0);
	for (FAcEnvCellPatch& Patch : Changed.Patches)
	{
		++Patch.Slot;
	}
	TestTrue(TEXT("a reordered surface list still resolves each face's actual finish"), AcDrudgeCitadel::IsStyled(Changed));
	TestTrue(TEXT("an independently built passage arm matches"), AcDrudgeCitadel::IsStyled(DrudgeTestBranch()));
	TestTrue(TEXT("an independently built ten-metre straight passage matches"), AcDrudgeCitadel::IsStyled(DrudgeTestCorridor(-5, 5)));
	TestFalse(TEXT("a corridor of another length stays native"), AcDrudgeCitadel::IsStyled(DrudgeTestCorridor(-5, 2)));
	TArray<FAcEnvCell> Pair = {DrudgeTestElbow(), DrudgeTestBranch(), DrudgeTestBranch(), DrudgeTestElbow()};
	const auto Find = [&Pair](uint16 Index) -> const FAcEnvCell*
	{
		return Pair.IsValidIndex(Index) ? &Pair[Index] : nullptr;
	};
	for (int32 Index = 0; Index < Pair.Num(); ++Index)
	{
		FAcEnvCell& Cell = Pair[Index];
		Cell.AcPos = FVector(0, Index < 2 ? 0 : 10, 0);
		Cell.AcRot = FRotator(0, Index < 2 ? 0 : 180, 0).Quaternion();
	}
	Pair[0].Portals[0].OtherCell = MAX_uint16;
	Pair[0].Portals[1].OtherCell = 1;
	Pair[1].Portals[0].OtherCell = 0;
	Pair[1].Portals[1].OtherCell = 2;
	Pair[2].Portals[1].OtherCell = 1;
	Pair[2].Portals[0].OtherCell = 3;
	Pair[3].Portals[1].OtherCell = 2;
	Pair[3].Portals[0].OtherCell = MAX_uint16;
	TestTrue(TEXT("one elbow moves its sconce along the joined wall"), AcDrudgeCitadel::UsesInnerCornerTorch(Pair[0], Find));
	TestFalse(TEXT("the opposite elbow keeps its normal placement"), AcDrudgeCitadel::UsesInnerCornerTorch(Pair[3], Find));
	Pair[2].Portals[1].OtherCell = MAX_uint16;
	TestFalse(TEXT("an unpaired short arm keeps its normal placement"), AcDrudgeCitadel::UsesInnerCornerTorch(Pair[0], Find));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeRampCameraCoreTest, "AcBridge.DrudgeCitadel.RampCameraCore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeRampCameraCoreTest::RunTest(const FString&)
{
	// #4401: the straight ramp's board courses step down 25 cm at a time and bounced the camera. Its core
	// must run with the floor's slope, the ceiling timber's 57 cm under the ceiling's top (304 cm over the
	// floor): 247 cm, under the beams (272 cm) and the same height as the passage roofs it meets.
	const FString Root(AcDrudgeCitadel::AssetRoot);
	const UStaticMesh* Trim = LoadObject<UStaticMesh>(nullptr, *(Root + TEXT("SM_ramp_straight_trim.SM_ramp_straight_trim")));
	const UStaticMesh* Floor = LoadObject<UStaticMesh>(nullptr, *(Root + TEXT("SM_ramp_straight_floor.SM_ramp_straight_floor")));
	if (!TestNotNull(TEXT("ramp trim"), Trim) || !TestNotNull(TEXT("ramp floor"), Floor)) { return false; }
	const FKBoxElem Core = AcDrudgeCitadel::RampCeilingCameraCore(*Trim);
	const FVector Normal = Core.Rotation.RotateVector(FVector::UpVector);
	const FVector Underside = Core.Center - Normal * (Core.Z / 2.0);
	const FBox FloorBounds = Floor->GetBoundingBox();
	for (const double Y : {-450.0, -250.0, 0.0, 250.0, 450.0})
	{
		// The floor falls from 0 at the high end (-Y) to its lowest point at +Y.
		const double FloorZ = FloorBounds.Max.Z + (Y - FloorBounds.Min.Y) / FloorBounds.GetSize().Y * (FloorBounds.Min.Z - FloorBounds.Max.Z);
		const double CoreZ = Underside.Z - (Normal.X * (Core.Center.X - Underside.X) + Normal.Y * (Y - Underside.Y)) / Normal.Z;
		TestEqual(*FString::Printf(TEXT("core underside at y %.0f stands over the floor"), Y), CoreZ - FloorZ, 247.0, 5.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeCitadelTest, "AcBridge.DrudgeCitadel.SavedLiningAndDaylight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeCitadelTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : AcDrudgeCitadel::AssetPaths())
	{
		if (!TestNotNull(*FString::Printf(TEXT("Saved kit dependency %s"), *Path.ToString()), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const auto Spawn = [World, Original](bool bShell)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Original);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		if (bShell) { Source->ComponentTags.Add(TEXT("MattekarDungeonShell")); }
		Source->RegisterComponent();
		Source->SetWorldLocationAndRotation(FVector(12000, -3000, -600), FRotator(0, 90, 0));
		return Source;
	};
	const FAcEnvCell Throat = DrudgeTestThroat();
	const FAcEnvCell Branch = DrudgeTestBranch();
	const auto Alone = [](uint16) -> const FAcEnvCell* { return nullptr; };

	// A vault needs both mouths in its own frame and finish. Reloading the cell must not double the lining.
	TArray<FAcEnvCell> Gallery;
	Gallery.SetNum(3);
	for (int32 Index = 0; Index < Gallery.Num(); ++Index)
	{
		Gallery[Index].ShapeKey = 0x00C80003 + Index;
		Gallery[Index].Surfaces = {0x08000115, 0x08000185, 0x08000114, 0x080000DD, 0x0800016A};
	}
	Gallery[2].Portals.AddDefaulted_GetRef().OtherCell = 0;
	Gallery[2].Portals.AddDefaulted_GetRef().OtherCell = 1;
	const auto FindGallery = [&Gallery](uint16 Index) -> const FAcEnvCell* { return Gallery.IsValidIndex(Index) ? &Gallery[Index] : nullptr; };
	UStaticMeshComponent* GalleryShell = Spawn(true);
	Gallery[0].Surfaces.Pop();
	AcDrudgeGallery::Attach(*GalleryShell, Gallery[2], FindGallery);
	TestTrue(TEXT("incomplete reinforced vault keeps native shell"), GalleryShell->GetAttachChildren().IsEmpty());
	Gallery[0].Surfaces.Add(0x0800016A);
	AcDrudgeGallery::Attach(*GalleryShell, Gallery[2], FindGallery);
	AcDrudgeGallery::Attach(*GalleryShell, Gallery[2], FindGallery);
	TestEqual(TEXT("complete arch adds its barrel once"), GalleryShell->GetAttachChildren().Num(), 1);
	// The Underground City builds the same crossing in its own environment (0x0052): it takes the same barrel.
	for (FAcEnvCell& Part : Gallery)
	{
		Part.ShapeKey = 0x00520000 | (Part.ShapeKey & 0xFFFF);
	}
	UStaticMeshComponent* TwinShell = Spawn(true);
	AcDrudgeGallery::Attach(*TwinShell, Gallery[2], FindGallery);
	TestEqual(TEXT("the other environment's crossing takes the barrel too"), TwinShell->GetAttachChildren().Num(), 1);
	Gallery[0].ShapeKey = 0x00C80003;
	UStaticMeshComponent* MixedShell = Spawn(true);
	AcDrudgeGallery::Attach(*MixedShell, Gallery[2], FindGallery);
	TestTrue(TEXT("a crossing is one environment's cells, not a mix"), MixedShell->GetAttachChildren().IsEmpty());

	// The east-west passage numbers its vault between its two mouths and exchanges the wall and deck slots.
	Gallery[0].ShapeKey = 0x00E60003;
	Gallery[1].ShapeKey = 0x00E60005;
	Gallery[2].ShapeKey = 0x00E60004;
	for (FAcEnvCell& Part : Gallery) { Part.Surfaces.Swap(0, 1); }
	UStaticMeshComponent* TurnedShell = Spawn(true);
	AcDrudgeGallery::Attach(*TurnedShell, Gallery[2], FindGallery);
	if (TestEqual(TEXT("the east-west passage takes one barrel"), TurnedShell->GetAttachChildren().Num(), 1))
	{
		const USceneComponent* Barrel = TurnedShell->GetAttachChildren()[0];
		TestTrue(TEXT("the barrel spans the rotated opening"),
			Barrel->GetRelativeRotation().Equals(FRotator(0, 90, 0), .01));
	}
	FAcEnvCell Deck = Gallery[2];
	Deck.ShapeKey = 0x00D50001;
	Deck.Surfaces.Swap(0, 2);
	TestTrue(TEXT("the floor-first crossing carries its deck on part one"), AcDrudgeGallery::IsStyled(Deck));
	Deck.ShapeKey = 0x00D50000;
	TestFalse(TEXT("the solid pier beside that deck stays clear of the gallery overlay"), AcDrudgeGallery::IsStyled(Deck));
	Gallery[0].ShapeKey = 0x009A0001;
	Gallery[1].ShapeKey = 0x009A0003;
	Gallery[2].ShapeKey = 0x009A0002;
	UStaticMeshComponent* CornerShell = Spawn(true);
	AcDrudgeGallery::Attach(*CornerShell, Gallery[2], FindGallery);
	if (TestEqual(TEXT("the small diagonal crossing takes one barrel"), CornerShell->GetAttachChildren().Num(), 1))
	{
		const FTransform& Seat = CornerShell->GetAttachChildren()[0]->GetRelativeTransform();
		TestTrue(TEXT("the barrel meets the measured foot of the diagonal opening"),
			Seat.TransformPosition(FVector(400, 196.667, 0)).Equals(FVector(461.47, 235.20, 0), .02));
		TestTrue(TEXT("the diagonal keeps the vault's original rise"),
			Seat.TransformPosition(FVector(0, 0, 500)).Equals(FVector(250, 250, 500), .01));
	}

	Gallery[0].ShapeKey = 0x00690002;
	Gallery[1].ShapeKey = 0x00690003;
	Gallery[2].ShapeKey = 0x00690001;
	for (FAcEnvCell& Part : Gallery) { Part.Surfaces = {0x08000185, 0x08000115, 0x0800016A, 0x08000114, 0x080000DD}; }
	UStaticMeshComponent* OtherCorner = Spawn(true);
	AcDrudgeGallery::Attach(*OtherCorner, Gallery[2], FindGallery);
	if (TestEqual(TEXT("the quarter-turned diagonal takes one barrel"), OtherCorner->GetAttachChildren().Num(), 1))
	{
		const FTransform& Seat = OtherCorner->GetAttachChildren()[0]->GetRelativeTransform();
		TestTrue(TEXT("the barrel meets the foot of the quarter-turned opening"),
			Seat.TransformPosition(FVector(400, 196.667, 0)).Equals(FVector(-235.20, 461.47, 0), .02));
	}

	Gallery[0].ShapeKey = 0x011C0000;
	Gallery[1].ShapeKey = 0x011C0003;
	Gallery[2].ShapeKey = 0x011C0001;
	for (FAcEnvCell& Part : Gallery) { Part.Surfaces = {0x08000114, 0x08000115, 0x080000DD, 0x0800016A, 0x08000185}; }
	UStaticMeshComponent* FloorFirstCorner = Spawn(true);
	AcDrudgeGallery::Attach(*FloorFirstCorner, Gallery[2], FindGallery);
	if (TestEqual(TEXT("the floor-first diagonal takes one barrel"), FloorFirstCorner->GetAttachChildren().Num(), 1))
	{
		const FTransform& Seat = FloorFirstCorner->GetAttachChildren()[0]->GetRelativeTransform();
		TestTrue(TEXT("the floor-first barrel meets the same foot as the original diagonal"),
			Seat.TransformPosition(FVector(400, 196.667, 0)).Equals(FVector(461.47, 235.20, 0), .02));
	}

	Gallery[0].ShapeKey = 0x01460001;
	Gallery[1].ShapeKey = 0x01460002;
	Gallery[2].ShapeKey = 0x01460003;
	for (FAcEnvCell& Part : Gallery) { Part.Surfaces = {0x08000185, 0x08000115, 0x08000114, 0x080000DD, 0x08000034, 0x0800016A}; }
	UStaticMeshComponent* OppositeCorner = Spawn(true);
	AcDrudgeGallery::Attach(*OppositeCorner, Gallery[2], FindGallery);
	if (TestEqual(TEXT("the opposite diagonal with an extra portal finish takes one barrel"), OppositeCorner->GetAttachChildren().Num(), 1))
	{
		const FTransform& Seat = OppositeCorner->GetAttachChildren()[0]->GetRelativeTransform();
		TestTrue(TEXT("the barrel reaches the foot on the opposite diagonal"),
			Seat.TransformPosition(FVector(400, 196.667, 0)).Equals(FVector(235.20, -461.47, 0), .02));
	}

	// A middle storey is any of whole landing walls between hall storeys, whichever portal finish fills its open sides.
	FAcEnvCell Middle;
	Middle.ShapeKey = 0x00C50000;
	Middle.Surfaces = {0x08000116, 0x080000DD};
	for (const double Side : {-1.0, 1.0})
	{
		FAcEnvCellPatch Wall;
		Wall.Normal = FVector(Side, 0, 0);
		Wall.Distance = -5.0f;
		Wall.Outline = {FVector2D(-5, 0), FVector2D(5, 0), FVector2D(5, 6), FVector2D(-5, 6)};
		Middle.Patches.Add(Wall);
	}
	TestTrue(TEXT("two opposite whole landing walls are a middle storey"), AcDrudgeGallery::IsMiddleWall(Middle));
	FAcEnvCell Pierced = Middle;
	Pierced.Patches[1].Outline = {FVector2D(-5, 0), FVector2D(2, 0), FVector2D(2, 6), FVector2D(-5, 6)};
	TestFalse(TEXT("a wall cut by an opening keeps the shell native"), AcDrudgeGallery::IsMiddleWall(Pierced));
	FAcEnvCell Sloped = Middle;
	Sloped.Patches[1].Outline = {FVector2D(-5, 0), FVector2D(5, 0), FVector2D(5, 6), FVector2D(-3, 6)};
	TestFalse(TEXT("a quad of the wall's extent that is no rectangle keeps the shell native"), AcDrudgeGallery::IsMiddleWall(Sloped));
	FAcEnvCell Shifted = Middle;
	Shifted.Patches[1].Outline = {FVector2D(-5, 1), FVector2D(5, 1), FVector2D(5, 7), FVector2D(-5, 7)};
	TestFalse(TEXT("a wall rectangle off the band's seat keeps the shell native"), AcDrudgeGallery::IsMiddleWall(Shifted));
	FAcEnvCell Shaft = Middle;
	Shaft.Patches.Append(Middle.Patches);
	TestFalse(TEXT("four walls are a shaft, not a storey open on the hall"), AcDrudgeGallery::IsMiddleWall(Shaft));
	FAcEnvCell Other = Middle;
	Other.Surfaces = {0x08000116, 0x08000115};
	TestFalse(TEXT("another finish beside the landing wall stays native"), AcDrudgeGallery::IsMiddleWall(Other));

	FAcEnvCell Straight = DrudgeTestCorridor(-5, 5);
	FAcEnvCell Elbow = DrudgeTestElbow();
	const auto Passage = [&](uint16 Index) -> const FAcEnvCell*
	{
		if (Index == 1) { return &Straight; }
		if (Index == 2) { return &Elbow; }
		return nullptr;
	};
	Elbow.Portals[0].OtherCell = 1;
	const auto CheckJoin = [&](const FAcEnvCell& Cell, int32 Expected, bool bRotated)
	{
		UStaticMeshComponent* Source = Spawn(true);
		TestTrue(TEXT("the ordinary passage still attaches"), AcDrudgeCitadel::Attach(*Source, Cell, Passage));
		int32 Joined = 0;
		for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Source->GetOwner()))
		{
			if (Part->GetStaticMesh() && Part->GetStaticMesh()->GetName().EndsWith(TEXT("_joined")))
			{
				++Joined;
				TestEqual(TEXT("joined piece faces its portal"), Part->GetRelativeRotation().Quaternion().GetForwardVector().X,
					bRotated ? -1. : 1., .001);
			}
		}
		TestEqual(TEXT("matching join assets"), Joined, Expected);
	};
	for (int32 End = 0; End < 2; ++End)
	{
		const bool bRotated = End == 1;
		Straight.Portals[End].OtherCell = 2;
		Elbow.AcPos = FVector(0, bRotated ? 10 : -10, 0);
		Elbow.AcRot = FRotator(0, bRotated ? 90 : -90, 0).Quaternion();
		CheckJoin(Straight, 2, bRotated);
		CheckJoin(Elbow, 2, false);
		Elbow.AcPos.Z += 1.;
		CheckJoin(Straight, 0, false);
		CheckJoin(Elbow, 0, false);
		Straight.Portals[End].OtherCell = 0;
	}

	for (const bool bMirrored : {false, true})
	{
		TArray<FAcEnvCell> Turn = DrudgeTestTurn(bMirrored);
		const auto Neighbour = [&Turn](uint16 Index) -> const FAcEnvCell*
		{
			return Turn.IsValidIndex(Index) ? &Turn[Index] : nullptr;
		};
		for (const FAcEnvCell& Cell : Turn)
		{
			UStaticMeshComponent* Ramp = Spawn(true);
			if (!TestTrue(TEXT("each connected flight and landing fits"), AcDrudgeCitadel::Attach(*Ramp, Cell, Neighbour))) { return false; }
			TInlineComponentArray<UStaticMeshComponent*> Lining(Ramp->GetOwner());
			Lining.Remove(Ramp);
			if (!TestEqual(TEXT("a free portal takes no doorway backing"), Lining.Num(), 1)) { return false; }
			TestEqual(TEXT("the entire turn takes its landing's hand"), Lining[0]->GetRelativeScale3D().X, bMirrored ? -1. : 1.);
		}
		Turn[2].Surfaces[0] = 0x08000245;
		for (const FAcEnvCell& Cell : Turn)
		{
			TestFalse(TEXT("a turn with a foreign flight stays native throughout"), AcDrudgeCitadel::Attach(*Spawn(true), Cell, Neighbour));
		}
	}

	UStaticMeshComponent* Mouth = Spawn(true);
	TestFalse(TEXT("a doorway mouth with no lined room beside it stays native"), AcDrudgeCitadel::Attach(*Mouth, Throat, Alone));
	TestNull(TEXT("and takes no presentation owner"), Mouth->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());

	UStaticMeshComponent* Shell = Spawn(true);
	if (!TestTrue(TEXT("the saved lining attaches"), AcDrudgeCitadel::Attach(*Shell, Branch, Alone))) { return false; }
	TestTrue(TEXT("a second pass keeps the one lining"), AcDrudgeCitadel::Attach(*Shell, Branch, Alone));
	UStaticMeshComponent* Beam = Spawn(false);
	Beam->SetWorldLocation(Shell->GetComponentTransform().TransformPosition(FVector(0, -330, 150)));
	AcDrudgeCitadel::CoverCeilingBeam(*Beam, *Shell);
	TestNull(TEXT("a beam below the roof stays native"), Beam->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	Beam->SetWorldLocation(Shell->GetComponentTransform().TransformPosition(FVector(0, -330, 280)));
	AcDrudgeCitadel::CoverCeilingBeam(*Beam, *Shell);
	UAcHoltburgPresentationComponent* BeamPresentation = Beam->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("the fitted roof owns the beam beneath it"), BeamPresentation)) { return false; }
	BeamPresentation->Present(true);
	TestFalse(TEXT("the fitted roof covers the original beam"), Beam->IsVisible());
	BeamPresentation->Present(false);
	TestTrue(TEXT("Classic restores the original beam"), Beam->IsVisible());
	TestEqual(TEXT("the beam retains native camera collision"), Beam->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	UAcHoltburgPresentationComponent* Presentation = Shell->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("the shared presentation owner"), Presentation)) { return false; }
	TInlineComponentArray<UStaticMeshComponent*> Pieces(Shell->GetOwner());
	Pieces.Remove(Shell);
	if (!TestEqual(TEXT("the passage arm takes its floor, stone, timber and backing"), Pieces.Num(), 4)) { return false; }
	const UStaticMeshComponent* Piece = Pieces[0];
	TestEqual(TEXT("four authored detail levels"), Piece->GetStaticMesh()->GetNumLODs(), 4);
	TestEqual(TEXT("the client keeps gameplay collision"), Piece->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	TestFalse(TEXT("the lining adds no distance field beside the native shell's"), Piece->bAffectDistanceFieldLighting);
	TestTrue(TEXT("the lining takes the dungeon's own ambient"), Piece->LightingChannels.bChannel1);
	Presentation->Present(true);
	TestTrue(TEXT("Remastered draws the lining"), Piece->IsVisible());
	TestFalse(TEXT("Remastered hides the native shell behind it"), Shell->IsVisible());
	TestTrue(TEXT("the hidden shell stays Lumen's surface"), Shell->bAffectIndirectLightingWhileHidden);
	Presentation->Present(false);
	TestFalse(TEXT("Classic hides the lining"), Piece->IsVisible());
	TestTrue(TEXT("Classic restores the native shell"), Shell->IsVisible());
	TestTrue(TEXT("the native mesh is retained"), Shell->GetStaticMesh() == Original);
	TestEqual(TEXT("native collision is retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);

	FAcEnvCell CrossHall{};
	CrossHall.ShapeKey = 0x00650000;
	CrossHall.Surfaces = {0x08000114, 0x08000034};
	UStaticMeshComponent* Pier = Spawn(false);
	AcDrudgeCitadel::AttachPier(*Pier, 0x02000292, CrossHall);
	UAcHoltburgPresentationComponent* PierOwner = Pier->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("the reinforced cross hall dresses its central pier"), PierOwner)) { return false; }
	PierOwner->Present(true);
	TestFalse(TEXT("the hewn timbers cover the retail post"), Pier->IsVisible());
	PierOwner->Present(false);
	TestTrue(TEXT("Classic restores the native post"), Pier->IsVisible());

	UStaticMeshComponent* Frame = Spawn(false);
	Frame->ComponentTags.Add(AcDungeonAmbientChannels::DungeonCellTag);
	FAcEnvCell Elsewhere = Branch;
	Elsewhere.Surfaces[0] = 0x08000245;
	TestFalse(TEXT("a door frame in a passage of another style stays native"),
		AcDrudgeCitadel::AttachDoorFrame(*Frame, AcDrudgeCitadel::DoorFrameSetup, Elsewhere, Alone));
	TestFalse(TEXT("a door frame in a mouth whose room is not lined stays native"),
		AcDrudgeCitadel::AttachDoorFrame(*Frame, AcDrudgeCitadel::DoorFrameSetup, Throat, Alone));
	TestFalse(TEXT("another fixture in a lined cell stays native"), AcDrudgeCitadel::AttachDoorFrame(*Frame, 0x020000A5, Branch, Alone));
	TestTrue(TEXT("the door frame in a lined cell takes the kit's frame"),
		AcDrudgeCitadel::AttachDoorFrame(*Frame, AcDrudgeCitadel::DoorFrameSetup, Branch, Alone));
	TInlineComponentArray<UStaticMeshComponent*> FramePieces(Frame->GetOwner());
	TestEqual(TEXT("one saved frame over the native one"), FramePieces.Num(), 2);
	for (const UStaticMeshComponent* FramePiece : FramePieces)
	{
		if (FramePiece != Frame)
		{
			TestEqual(TEXT("a placed frame overrides the prop receiver"),
				AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(FramePiece->LightingChannels)),
				AcDungeonAmbientChannels::EReceiver::Architecture);
		}
	}

	FAcEnvCell AngledPassage{};
	AngledPassage.ShapeKey = 0x010C0000;
	AngledPassage.Surfaces = {0x08000168, 0x0800016B, 0x08000167, 0x0800016C, 0x08000034};
	UStaticMeshComponent* PassageFrame = Spawn(false);
	TestTrue(TEXT("a separately placed frame in a fitted angled passage takes the same saved frame"),
		AcDrudgeCitadel::AttachDoorFrame(*PassageFrame, AcDrudgeCitadel::DoorFrameSetup, AngledPassage, Alone));
	AngledPassage.Surfaces[0] = 0x08000245;
	TestFalse(TEXT("the same passage shape with a different finish keeps its native frame"),
		AcDrudgeCitadel::AttachDoorFrame(*Spawn(false), AcDrudgeCitadel::DoorFrameSetup, AngledPassage, Alone));

	// The roof's daylight follows whichever lining piece it is given.
	UStaticMeshComponent* Roof = Spawn(true);
	UStaticMeshComponent* Lining = NewObject<UStaticMeshComponent>(Roof->GetOwner());
	Lining->SetupAttachment(Roof);
	Lining->SetStaticMesh(Original);
	Lining->RegisterComponent();
	UAcDrudgeOculusComponent::Attach(*Roof, *Lining);
	UAcDrudgeOculusComponent* Oculus = Roof->GetOwner()->FindComponentByClass<UAcDrudgeOculusComponent>();
	if (!TestNotNull(TEXT("the oculus owner"), Oculus)) { return false; }
	TestEqual(TEXT("shaft, spill and rim lights"), Oculus->Lights.Num(), 3);
	TestNotNull(TEXT("the shaft's glowing air"), Oculus->Shaft.Get());
	Oculus->TickComponent(0.f, LEVELTICK_All, nullptr);
	TestTrue(TEXT("daylight shows with the lining"), Oculus->Lights[0]->IsVisible() && Oculus->Shaft->IsVisible());
	// One sun for every such room: the leaning light points the same world way in a turned room.
	const FVector Aim = Oculus->Lights[0]->GetComponentQuat().GetForwardVector();
	TestTrue(TEXT("the shaft light leans along the world lean"), Aim.Z < -.9 && Aim.X > .2 && Aim.Y < 0);
	TestTrue(TEXT("the shaft's foot stands along the world lean"),
		(Oculus->Shaft->GetComponentLocation() - Roof->GetComponentLocation()).Equals(FVector(64, -21.5, 272.5), .01));
	Lining->SetVisibility(false);
	Oculus->TickComponent(0.f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("Classic puts the daylight out"), Oculus->Lights[0]->IsVisible() || Oculus->Shaft->IsVisible());
	Oculus->DestroyComponent();
	TestEqual(TEXT("teardown removes every added light"), TInlineComponentArray<URectLightComponent*>(Roof->GetOwner()).Num(), 0);
	return true;
}
#endif
