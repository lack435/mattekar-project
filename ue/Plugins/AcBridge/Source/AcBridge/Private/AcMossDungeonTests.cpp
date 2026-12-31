#include "AcMossDungeon.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonDressing.h"
#include "AcDungeonRegionMesh.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMossDungeonTest,
	"Mattekar.Rendering.MossGarden.GenerationFinishAndReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMossEarthOpeningTest,
	"Mattekar.Rendering.MossGarden.EarthOpeningClearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMossCollarIdentityTest,
	"Mattekar.Rendering.MossGarden.CollarIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static bool SameGeneratedSections(const TArray<FProcMeshSection>& A, const TArray<FProcMeshSection>& B)
{
	if (A.Num() != B.Num()) { return false; }
	for (int32 Section = 0; Section < A.Num(); ++Section)
	{
		const TArray<FProcMeshVertex>& First = A[Section].ProcVertexBuffer;
		const TArray<FProcMeshVertex>& Second = B[Section].ProcVertexBuffer;
		if (First.Num() != Second.Num() || A[Section].ProcIndexBuffer != B[Section].ProcIndexBuffer) { return false; }
		for (int32 Index = 0; Index < First.Num(); ++Index)
		{
			if (!First[Index].Position.Equals(Second[Index].Position, .001) ||
				!First[Index].Normal.Equals(Second[Index].Normal, .0001) ||
				!First[Index].UV0.Equals(Second[Index].UV0, .001) || First[Index].Color != Second[Index].Color) { return false; }
		}
	}
	return true;
}

bool FAcMossCollarIdentityTest::RunTest(const FString&)
{
	// A 2 m deep room: the floor's centre line is equidistant from both openings, inside the clearance.
	FAcEnvCell Room;
	Room.ShapeKey = 123; Room.Surfaces = {0x08000526u, 0x080002ACu};
	FAcEnvCellPatch Floor;
	Floor.Slot = 0; Floor.Normal = FVector::UpVector; Floor.Distance = 0;
	Floor.Outline = {FVector2D(-5,-1), FVector2D(5,-1), FVector2D(5,1), FVector2D(-5,1)};
	Room.Patches.Add(Floor);
	for (const double Facing : {-1.0, 1.0})
	{
		FAcEnvCellPatch Wall;
		Wall.Slot = 1; Wall.Normal = FVector(0,Facing,0); Wall.Distance = -1;
		Wall.Outline = {FVector2D(-5,0), FVector2D(-2,0), FVector2D(-2,6), FVector2D(-5,6)};
		Room.Patches.Add(Wall);
		Wall.Outline = {FVector2D(2,0), FVector2D(5,0), FVector2D(5,6), FVector2D(2,6)};
		Room.Patches.Add(Wall);
	}
	FAcEnvCellPortal North;
	North.bEarthOpening = North.bHasBounds = true; North.OtherCell = 42; North.EarthOpeningIndex = 0;
	North.Min = FVector(-2,1,0); North.Max = FVector(2,1,3.75);
	FAcEnvCellPortal South = North;
	South.OtherCell = 43; South.EarthOpeningIndex = 1; South.Min.Y = South.Max.Y = -1;
	FAcEnvCellPortal Unlinked = North;
	Unlinked.OtherCell = 99;

	FAcEnvCell NorthOutlet;
	NorthOutlet.Surfaces = {0x08000245u,0x08000246u,0x08000247u,0x08000248u};
	NorthOutlet.Tunnel.Part = 3; NorthOutlet.Tunnel.MaskSlots = {0,1,2,3}; NorthOutlet.AcPos.Y = 6;
	FAcEnvCellPortal Mouth = North; Mouth.Min.Y = Mouth.Max.Y = -5;
	NorthOutlet.Portals.Add(Mouth);
	FAcEnvCell SouthOutlet = NorthOutlet;
	SouthOutlet.AcPos.Y = -6; SouthOutlet.AcRot = FQuat(FVector::UpVector, PI);
	auto OnlyNorth = [&NorthOutlet](uint16 Identity) -> const FAcEnvCell* { return Identity == 42 ? &NorthOutlet : nullptr; };
	auto OnlySouth = [&SouthOutlet](uint16 Identity) -> const FAcEnvCell* { return Identity == 43 ? &SouthOutlet : nullptr; };

	FAcEnvCell Listed = Room, Reordered = Room, Shifted = Room, Repeated = Room;
	Listed.Portals = {North, South};
	Reordered.Portals = {South, North};
	// Retail lists a shape's opening polygon more than once, which shifts every later position.
	Shifted.Portals = {South, South, North};
	Repeated.Portals = {Unlinked, North, South};

	uint16 ListedNorth = 0, ReorderedNorth = 0, ShiftedNorth = 0, RepeatedNorth = 0, ListedSouth = 0, ReorderedSouth = 0;
	AcMossDungeon::FindEarthBoundaries(Listed, OnlyNorth, ListedNorth);
	AcMossDungeon::FindEarthBoundaries(Reordered, OnlyNorth, ReorderedNorth);
	AcMossDungeon::FindEarthBoundaries(Shifted, OnlyNorth, ShiftedNorth);
	AcMossDungeon::FindEarthBoundaries(Repeated, OnlyNorth, RepeatedNorth);
	AcMossDungeon::FindEarthBoundaries(Listed, OnlySouth, ListedSouth);
	AcMossDungeon::FindEarthBoundaries(Reordered, OnlySouth, ReorderedSouth);
	const uint64 NorthKey = AcMossDungeon::CacheKey(Listed, ListedNorth);
	TestEqual(TEXT("north collar selected"), ListedNorth, static_cast<uint16>(1));
	TestEqual(TEXT("south collar selected"), ListedSouth, static_cast<uint16>(2));
	TestEqual(TEXT("reordered list shares the collared opening's key"), AcMossDungeon::CacheKey(Reordered, ReorderedNorth), NorthKey);
	TestEqual(TEXT("repeated entry shift shares the collared opening's key"), AcMossDungeon::CacheKey(Shifted, ShiftedNorth), NorthKey);
	TestEqual(TEXT("one linked entry of a repeated opening selects that opening"), AcMossDungeon::CacheKey(Repeated, RepeatedNorth), NorthKey);
	// By list position both of these were bit 1, and the second would reuse the first's mesh.
	TestNotEqual(TEXT("collars on different openings at one list position cannot share a fit"),
		AcMossDungeon::CacheKey(Reordered, ReorderedNorth), AcMossDungeon::CacheKey(Listed, ListedSouth));
	TestNotEqual(TEXT("each opening keeps its own key in any list"), NorthKey, AcMossDungeon::CacheKey(Reordered, ReorderedSouth));

	FAcEnvCell UpperFinish = Listed;
	UpperFinish.Surfaces = {0x0800056Fu, 0x08000527u};
	uint16 UpperBoundaries = 0;
	AcMossDungeon::FindEarthBoundaries(UpperFinish, OnlyNorth, UpperBoundaries);
	TestEqual(TEXT("another finish on the same link owns no collar"), UpperBoundaries, static_cast<uint16>(0));
	TestEqual(TEXT("another finish reuses the shape's uncollared fit"),
		AcMossDungeon::CacheKey(UpperFinish, UpperBoundaries), AcMossDungeon::CacheKey(Listed));
	TestNotEqual(TEXT("another finish cannot reuse a collared fit"), AcMossDungeon::CacheKey(UpperFinish, UpperBoundaries), NorthKey);

	AcMossDungeon::FModuleLods Modules;
	const TArray<FSoftObjectPath> Paths = AcMossDungeon::AssetPaths();
	for (int32 Index = 0; Index < 8; ++Index)
	{
		UStaticMesh* Donor = Cast<UStaticMesh>(Paths[Index].TryLoad());
		if (!Donor || !AcDungeonRegionMesh::Read(*Donor, Modules.AddDefaulted_GetRef())) { return false; }
	}
	constexpr int32 Lod = 3;
	constexpr uint32 Mask = 3;
	const uint16 Both = static_cast<uint16>(ListedNorth | ListedSouth);
	TArray<FProcMeshSection> Uncollared, ListedFit, ReorderedFit, ShiftedFit, SouthFit, BothFit, ReorderedBothFit;
	if (!AcMossDungeon::Build(Listed, Mask, Modules, Lod, Uncollared) ||
		!AcMossDungeon::Build(Listed, Mask, Modules, Lod, ListedFit, ListedNorth) ||
		!AcMossDungeon::Build(Reordered, Mask, Modules, Lod, ReorderedFit, ReorderedNorth) ||
		!AcMossDungeon::Build(Shifted, Mask, Modules, Lod, ShiftedFit, ShiftedNorth) ||
		!AcMossDungeon::Build(Listed, Mask, Modules, Lod, SouthFit, ListedSouth) ||
		!AcMossDungeon::Build(Listed, Mask, Modules, Lod, BothFit, Both) ||
		!AcMossDungeon::Build(Reordered, Mask, Modules, Lod, ReorderedBothFit, Both)) { return false; }
	TestTrue(TEXT("reordered list generates the same clearance"), SameGeneratedSections(ListedFit, ReorderedFit));
	TestTrue(TEXT("repeated entry shift generates the same clearance"), SameGeneratedSections(ListedFit, ShiftedFit));
	TestTrue(TEXT("two collars resolve equidistant growth alike in any list"), SameGeneratedSections(BothFit, ReorderedBothFit));
	TestFalse(TEXT("a collar on the other opening generates another clearance"), SameGeneratedSections(ListedFit, SouthFit));
	const TArray<FProcMeshVertex>& Base = Uncollared[1].ProcVertexBuffer;
	const TArray<FProcMeshVertex>& NorthRock = ListedFit[1].ProcVertexBuffer;
	const TArray<FProcMeshVertex>& SouthRock = SouthFit[1].ProcVertexBuffer;
	if (!TestEqual(TEXT("north clearance adds no rock"), NorthRock.Num(), Base.Num()) ||
		!TestEqual(TEXT("south clearance adds no rock"), SouthRock.Num(), Base.Num())) { return false; }
	bool bSawNorthClearance = false, bSawSouthClearance = false;
	for (int32 Index = 0; Index < Base.Num(); ++Index)
	{
		const FVector& Before = Base[Index].Position;
		if (FMath::Abs(Before.X) >= 270 || Before.Z <= 50 || Before.Z >= 350) { continue; }
		const bool bNorthMoved = !NorthRock[Index].Position.Equals(Before, .001);
		const bool bSouthMoved = !SouthRock[Index].Position.Equals(Before, .001);
		// Each wall answers only to the collar in its own plane. AC +Y is UE -Y.
		if (bNorthMoved && bSouthMoved) { AddError(TEXT("one wall moved for both collars")); return false; }
		if (bNorthMoved && NorthRock[Index].Position.Y + 100 > 2) { AddError(TEXT("rock covers the north collar")); return false; }
		if (bSouthMoved && SouthRock[Index].Position.Y - 100 < -2) { AddError(TEXT("rock covers the south collar")); return false; }
		bSawNorthClearance |= bNorthMoved;
		bSawSouthClearance |= bSouthMoved;
	}
	TestTrue(TEXT("north collar clears its own wall"), bSawNorthClearance);
	TestTrue(TEXT("south collar clears its own wall"), bSawSouthClearance);
	return true;
}

bool FAcMossEarthOpeningTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 123; Cell.Surfaces = {0x08000526u, 0x080002ACu};
	FAcEnvCellPatch Floor;
	Floor.Slot = 0; Floor.Normal = FVector::UpVector; Floor.Distance = 0;
	Floor.Outline = {FVector2D(-5,-5), FVector2D(5,-5), FVector2D(5,5), FVector2D(-5,5)};
	FAcEnvCellPatch Left;
	Left.Slot = 1; Left.Normal = FVector(0,-1,0); Left.Distance = -5;
	Left.Outline = {FVector2D(-5,0), FVector2D(-2,0), FVector2D(-2,6), FVector2D(-5,6)};
	FAcEnvCellPatch Right = Left;
	Right.Outline = {FVector2D(2,0), FVector2D(5,0), FVector2D(5,6), FVector2D(2,6)};
	Cell.Patches = {Floor, Left, Right};
	FAcEnvCellPortal Portal;
	Portal.bEarthOpening = Portal.bHasBounds = true; Portal.OtherCell = 42;
	Portal.Min = FVector(-2,5,0); Portal.Max = FVector(2,5,3.75);
	Cell.Portals.Add(Portal);
	FAcEnvCell Outlet;
	Outlet.Surfaces = {0x08000245u,0x08000246u,0x08000247u,0x08000248u};
	Outlet.Tunnel.Part = 3; Outlet.Tunnel.MaskSlots = {0,1,2,3}; Outlet.AcPos.Y = 10;
	FAcEnvCellPortal Mouth = Portal; Mouth.Min.Y = Mouth.Max.Y = -5;
	Outlet.Portals.Add(Mouth);
	auto FindOutlet = [&Outlet](uint16 Identity) -> const FAcEnvCell* { return Identity == 42 ? &Outlet : nullptr; };
	uint16 Boundaries = 0;
	TestTrue(TEXT("supported boundary lookup"), AcMossDungeon::FindEarthBoundaries(Cell, FindOutlet, Boundaries));
	TestEqual(TEXT("matching outlet owns this portal collar"), Boundaries, static_cast<uint16>(1));
	TestNotEqual(TEXT("same shape with and without a collar cannot share a fit"),
		AcMossDungeon::CacheKey(Cell), AcMossDungeon::CacheKey(Cell, Boundaries));
	uint16 WithoutCollar = 0;
	Outlet.Tunnel.Part = 1;
	TestTrue(TEXT("another tunnel part remains supported"), AcMossDungeon::FindEarthBoundaries(Cell, FindOutlet, WithoutCollar));
	TestEqual(TEXT("same arch profile without a collar retains relief"), WithoutCollar, static_cast<uint16>(0));
	Outlet.Surfaces = Cell.Surfaces;
	AcMossDungeon::FindEarthBoundaries(Cell, FindOutlet, WithoutCollar);
	TestEqual(TEXT("moss-to-moss arch has no earth collar"), WithoutCollar, static_cast<uint16>(0));
	Outlet.Surfaces = {0x08000245u,0x08000246u,0x08000247u,0x08000248u};
	Outlet.Tunnel.Part = 3; Outlet.AcPos.Y += 1;
	AcMossDungeon::FindEarthBoundaries(Cell, FindOutlet, WithoutCollar);
	TestEqual(TEXT("unmatched opening cannot reserve a collar"), WithoutCollar, static_cast<uint16>(0));
	Outlet.AcPos.Y -= 1;
	FAcEnvCell ManyPortals = Cell;
	ManyPortals.Portals[0].EarthOpeningIndex = 14;
	TestFalse(TEXT("unrepresentable boundary retains native presentation"),
		AcMossDungeon::FindEarthBoundaries(ManyPortals, FindOutlet, WithoutCollar));
	ManyPortals.Portals = Cell.Portals; ManyPortals.Portals.InsertDefaulted(0, 15);
	TestTrue(TEXT("a late list position is not an unsupported opening"),
		AcMossDungeon::FindEarthBoundaries(ManyPortals, FindOutlet, WithoutCollar));
	TestEqual(TEXT("a late list position keeps its opening's bit"), WithoutCollar, static_cast<uint16>(1));
	AcMossDungeon::FModuleLods Modules;
	const TArray<FSoftObjectPath> Paths = AcMossDungeon::AssetPaths();
	for (int32 Index = 0; Index < 8; ++Index)
	{
		UStaticMesh* Donor = Cast<UStaticMesh>(Paths[Index].TryLoad());
		if (!Donor || !AcDungeonRegionMesh::Read(*Donor, Modules.AddDefaulted_GetRef())) { return false; }
	}
	for (int32 Lod = 0; Lod < 4; ++Lod)
	{
		TArray<FProcMeshSection> Baseline, Fitted;
		if (!AcMossDungeon::Build(Cell, 3, Modules, Lod, Baseline) || !AcMossDungeon::Build(Cell, 3, Modules, Lod, Fitted, Boundaries)) { return false; }
		bool bSawWall = false, bSawFloor = false, bSawDistant = false, bSawNativeRelief = false;
		for (int32 Section = 0; Section < Fitted.Num(); ++Section)
		{
			if (!TestEqual(TEXT("clearance adds no geometry"), Fitted[Section].ProcVertexBuffer.Num(), Baseline[Section].ProcVertexBuffer.Num())) { return false; }
			for (int32 Index = 0; Index < Fitted[Section].ProcVertexBuffer.Num(); ++Index)
			{
				const FProcMeshVertex& Before = Baseline[Section].ProcVertexBuffer[Index];
				const FProcMeshVertex& After = Fitted[Section].ProcVertexBuffer[Index];
				if (After.Position.ContainsNaN() || After.Normal.ContainsNaN() || After.Tangent.TangentX.ContainsNaN() ||
					After.UV0.ContainsNaN() || After.UV1.ContainsNaN()) { AddError(TEXT("non-finite opening fit")); return false; }
				if (Section == 1 && FMath::Abs(Before.Position.X) < 270 && Before.Position.Z > 50 &&
					Before.Position.Z < 350 && Before.Position.Y < -350)
				{
					if (After.Position.Y + 500 > 2) { AddError(TEXT("room rock covers earth collar")); return false; }
					bSawNativeRelief |= Before.Position.Y + 500 > 10;
					bSawWall = true;
				}
				if (Section == 2 && FMath::Abs(Before.Position.X) < 190 && Before.Position.Y < -430 &&
					Before.Position.Z > 2 && Before.Position.Z < 30)
				{
					if (After.Position.Z > 1) { AddError(TEXT("ground clump covers earth apron")); return false; }
					bSawFloor = true;
				}
				if (FMath::Abs(Before.Position.X) > 380)
				{
					if (!After.Position.Equals(Before.Position, .001) || !After.UV0.Equals(Before.UV0, .001))
					{
						AddError(TEXT("earth clearance changed distant growth")); return false;
					}
					bSawDistant = true;
				}
			}
		}
		TestTrue(TEXT("wall clearance exercised"), bSawWall);
		TestTrue(TEXT("ordinary opening retains full relief"), bSawNativeRelief);
		TestTrue(TEXT("apron clearance exercised"), bSawFloor);
		TestTrue(TEXT("distant relief retained"), bSawDistant);
	}
	return true;
}

bool FAcMossDungeonTest::RunTest(const FString&)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 123; Cell.Surfaces = {0x08000526u, 0x080002ACu};
	FAcEnvCellPatch Floor;
	Floor.Slot = 0; Floor.Normal = FVector::UpVector; Floor.Distance = 0;
	Floor.Outline = {FVector2D(-5,-5), FVector2D(5,-5), FVector2D(5,5), FVector2D(-5,5)};
	FAcEnvCellPatch Wall;
	Wall.Slot = 1; Wall.Normal = FVector(0,-1,0); Wall.Distance = -5;
	// Two piers around a real aperture: do not fill the outline's convex hull.
	Wall.Outline = {FVector2D(-5,0), FVector2D(-2,0), FVector2D(-2,6), FVector2D(-5,6)};
	FAcEnvCellPatch Right = Wall;
	Right.Outline = {FVector2D(2,0), FVector2D(5,0), FVector2D(5,6), FVector2D(2,6)};
	Cell.Patches = {Floor, Wall, Right};
	TestEqual(TEXT("actual finish pair selects shared geometry"), AcMossDungeon::StyledSlots(Cell), 3u);
	FAcEnvCell Other = Cell; Other.Surfaces = {0x08000373u,0x08000374u};
	TestEqual(TEXT("same shape with a different finish stays native"), AcMossDungeon::StyledSlots(Other), 0u);
	FAcEnvCell Upper = Cell; Upper.AcPos.Z = 6;
	TestNotEqual(TEXT("upper wall phase is part of the cache identity"), AcMossDungeon::CacheKey(Cell), AcMossDungeon::CacheKey(Upper));
	FAcEnvCell Copy = Cell; Copy.AcPos.X += 12345; Copy.AcRot = FQuat(FVector::UpVector, 1.7);
	TestEqual(TEXT("translated rotated copies reuse local geometry"), AcMossDungeon::CacheKey(Cell), AcMossDungeon::CacheKey(Copy));
	AcMossDungeon::FModuleLods Modules;
	const TArray<FSoftObjectPath> Paths = AcMossDungeon::AssetPaths();
	for (int32 Index = 0; Index < 8; ++Index)
	{
		UStaticMesh* Donor = Cast<UStaticMesh>(Paths[Index].TryLoad());
		if (!TestNotNull(TEXT("saved original donor"), Donor) || !TestTrue(TEXT("four CPU-readable LODs"),
			Donor->GetNumLODs() == 4 && AcDungeonRegionMesh::Read(*Donor, Modules.AddDefaulted_GetRef()))) { return false; }
	}
	TArray<FMeshDescription> Descriptions; Descriptions.SetNum(4);
	const FProcMeshSection& Ground = Modules[3][0][0];
	const FVector A = Ground.ProcVertexBuffer[Ground.ProcIndexBuffer[0]].Position;
	const FVector B = Ground.ProcVertexBuffer[Ground.ProcIndexBuffer[1]].Position;
	const FVector C = Ground.ProcVertexBuffer[Ground.ProcIndexBuffer[2]].Position;
	TestTrue(TEXT("solid ground donor faces upward under UE clockwise raster winding"), FVector::CrossProduct(B-A, C-A).Z < 0);
	TestTrue(TEXT("ground tint is normalized to solid-moss visibility"), !Ground.ProcVertexBuffer.ContainsByPredicate(
		[](const FProcMeshVertex& Vertex) { return Vertex.Color.A < 200; }));
	TArray<const FMeshDescription*> Lods;
	int32 Previous = MAX_int32;
	for (int32 Lod = 0; Lod < 4; ++Lod)
	{
		TArray<FProcMeshSection> Sections;
		if (!TestTrue(TEXT("bounded automatic fitting builds"), AcMossDungeon::Build(Cell, 3, Modules, Lod, Sections))) { return false; }
		int32 Triangles = 0;
		for (int32 Section = 0; Section < Sections.Num(); ++Section)
		{
			Triangles += Sections[Section].ProcIndexBuffer.Num()/3;
			for (const FProcMeshVertex& Vertex : Sections[Section].ProcVertexBuffer)
			{
				if (Vertex.Position.ContainsNaN() || Vertex.Normal.ContainsNaN() || Vertex.UV0.ContainsNaN() || Vertex.UV1.ContainsNaN())
				{
					AddError(TEXT("non-finite fitted geometry or wind metadata")); return false;
				}
				if (Section == 1 && Vertex.Position.Z > 30 && FMath::Abs(Vertex.Position.X) < 199.99)
				{
					AddError(TEXT("rock covered an aperture")); return false;
				}
			}
		}
		TestTrue(TEXT("each LOD reduces actual generated triangles"), Triangles < Previous); Previous = Triangles;
		if (!TestTrue(TEXT("complete render description"), AcHoltburgDetailMesh::BuildDescription(Sections, Descriptions[Lod]))) { return false; }
		Lods.Add(&Descriptions[Lod]);
	}
	// The floor's ferns are placed meshes: one per fern tile, inside the floor clear of its walls,
	// none in the open middle of the room, and the same local placements in every copy.
	const TArray<FTransform> Ferns = AcMossDungeon::FernPlacements(Cell, 3);
	const TArray<FTransform> CopyFerns = AcMossDungeon::FernPlacements(Copy, 3);
	TestTrue(TEXT("the moss floor places ferns"), Ferns.Num() > 0);
	TestEqual(TEXT("a rotated copy places as many ferns"), CopyFerns.Num(), Ferns.Num());
	for (int32 Index = 0; Index < Ferns.Num(); ++Index)
	{
		const FTransform& Fern = Ferns[Index];
		const FVector Location = Fern.GetLocation();
		TestTrue(TEXT("a rotated copy places each fern alike"), CopyFerns.IsValidIndex(Index) && CopyFerns[Index].Equals(Fern));
		TestTrue(TEXT("a fern stands 40 cm inside the floor"), FMath::Abs(Location.X) <= 460.01 && FMath::Abs(Location.Y) <= 460.01);
		TestTrue(TEXT("a fern stands on the floor"), FMath::IsNearlyZero(Location.Z, .01));
		TestFalse(TEXT("the middle of the room stays open"), FMath::Abs(Location.X) < 290 && FMath::Abs(Location.Y) < 290);
		TestTrue(TEXT("a fern keeps its tile's scale"), Fern.GetScale3D().GetMin() > .5 && Fern.GetScale3D().GetMax() < 1);
		TestTrue(TEXT("a fern stands upright"), Fern.GetRotation().GetUpVector().Z > .999);
	}
	UAcDungeonDressing* Dressing = NewObject<UAcDungeonDressing>();
	Dressing->bMossRead = true;
	Dressing->MossFern = Cast<UStaticMesh>(Paths[AcMossDungeon::FernAssetIndex].TryLoad());
	if (!TestNotNull(TEXT("saved biome fern clump"), Dressing->MossFern.Get())) { return false; }
	Dressing->MossModules = MakeShared<const AcMossDungeon::FModuleLods, ESPMode::ThreadSafe>(MoveTemp(Modules));
	for (int32 Index = 8; Index < 12; ++Index) { Dressing->MossMaterials.Add(Cast<UMaterialInterface>(Paths[Index].TryLoad())); }
	const uint64 Key = AcMossDungeon::CacheKey(Cell);
	Dressing->PendingMoss.Add(Key);
	Dressing->FinishMoss(Key, AcHoltburgDetailMesh::BuildRenderData(Lods, 4), 0);
	UStaticMesh* Generated = Dressing->MossMeshes.FindRef(Key);
	if (!TestNotNull(TEXT("generated cache mesh"), Generated)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cast<UStaticMesh>(Paths[0].ResolveObject()), GetTransientPackage());
	UMaterialInterface* Original = Native->GetMaterial(0);
	Native->GetStaticMaterials() = {FStaticMaterial(Original,TEXT("rock")), FStaticMaterial(Original,TEXT("moss"))};
	const TMap<FName,int32> Slots = {{TEXT("rock"),1}, {TEXT("moss"),0}};
	auto NoNeighbours = [](uint16) -> const FAcEnvCell* { return nullptr; };
	for (int32 Index = 0; Index < 2; ++Index)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell); Shell->SetStaticMesh(Native); Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->RegisterComponent(); Actor->SetActorRotation(FRotator(0, Index*137, 0));
		Dressing->DressMoss(*Shell, Other, Slots, NoNeighbours);
		TestNull(TEXT("different finish creates no owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		Dressing->DressMoss(*Shell, Cell, Slots, NoNeighbours); Dressing->DressMoss(*Shell, Cell, Slots, NoNeighbours);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("existing presentation owner"), Owner)) { continue; }
		Owner->Present(true);
		TestEqual(TEXT("idempotent ownership: the growth and each fern once"), Owner->Additions.Num(), 1 + Ferns.Num());
		TestTrue(TEXT("rotated copy shares mesh"), Owner->Additions[0]->GetStaticMesh() == Generated);
		TestEqual(TEXT("native collision retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("growth has no collision"), Owner->Additions[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		for (int32 Addition = 1; Addition < Owner->Additions.Num(); ++Addition)
		{
			const UStaticMeshComponent* Plant = Owner->Additions[Addition];
			TestTrue(TEXT("each fern is the swaying fern clump without collision"),
				Plant->GetStaticMesh() == Dressing->MossFern && Plant->bEvaluateWorldPositionOffset &&
				Plant->GetCollisionEnabled() == ECollisionEnabled::NoCollision &&
				Plant->GetRelativeTransform().Equals(Ferns[Addition - 1]));
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native and hides additions"), Shell->GetMaterial(0) == Original && Shell->GetMaterial(1) == Original &&
			!Owner->Additions.ContainsByPredicate([](const UStaticMeshComponent* Addition) { return Addition->IsVisible(); }));
	}
	// #9608: two rooms share the mesh. It stays while either stands, and for ten minutes after the last has gone.
	{
		TArray<AActor*> Rooms;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->FindComponentByClass<UAcHoltburgPresentationComponent>()) { Rooms.Add(*It); }
		}
		const double Start = FPlatformTime::Seconds();
		if (TestEqual(TEXT("two dressed rooms"), Rooms.Num(), 2))
		{
			TestEqual(TEXT("a worn mesh stays however long"), Dressing->ReleaseUnworn(Start + 10000.0), 0);
			Rooms[0]->Destroy();
			TestEqual(TEXT("the other room keeps the shared mesh"), Dressing->ReleaseUnworn(Start + 20000.0), 0);
			Rooms[1]->Destroy();
			TestEqual(TEXT("a mesh just left is kept"), Dressing->ReleaseUnworn(Start + 20590.0), 0);
			TestTrue(TEXT("and is still cached for a return"), Dressing->MossMeshes.FindRef(Key) == Generated);
			TestEqual(TEXT("ten minutes later it goes"), Dressing->ReleaseUnworn(Start + 20600.0), 1);
			TestFalse(TEXT("so a later visit builds it again"), Dressing->MossMeshes.Contains(Key));
		}
	}
	World->DestroyWorld(false); Dressing->Reset();
	TestTrue(TEXT("teardown clears pending work and cache"), Dressing->MossMeshes.IsEmpty() && Dressing->PendingMoss.IsEmpty());
	return true;
}
#endif
