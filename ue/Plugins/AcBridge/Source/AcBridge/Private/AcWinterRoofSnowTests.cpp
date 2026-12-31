#include "AcWinterRoofSnowMesh.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGroundWindow.h"
#include "AcWinterRoofSnow.h"
#include "AcWinterRoofSnowMild.h"
#include "AcWorldStreamer.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"
#include "UObject/Package.h"

// ADR 0062 / #7940: winter's lying snow slab, built on a gable roof over a floor, with a chimney on the south
// pitch and a steep panel beside it.

static void AddRoofSnowQuad(TArray<AcWinterRoofSnowMesh::FTriangle>& Out, const FVector3f& A, const FVector3f& B,
	const FVector3f& C, const FVector3f& D, bool bTakesSnow = true)
{
	Out.Add({A, B, C, bTakesSnow});
	Out.Add({A, C, D, bTakesSnow});
}

static void AddRoofSnowBox(TArray<AcWinterRoofSnowMesh::FTriangle>& Out, const FVector3f& Min, const FVector3f& Max)
{
	AddRoofSnowQuad(Out, {Min.X, Min.Y, Max.Z}, {Max.X, Min.Y, Max.Z}, {Max.X, Max.Y, Max.Z}, {Min.X, Max.Y, Max.Z});
	AddRoofSnowQuad(Out, {Min.X, Min.Y, Min.Z}, {Max.X, Min.Y, Min.Z}, {Max.X, Min.Y, Max.Z}, {Min.X, Min.Y, Max.Z});
	AddRoofSnowQuad(Out, {Min.X, Max.Y, Min.Z}, {Max.X, Max.Y, Min.Z}, {Max.X, Max.Y, Max.Z}, {Min.X, Max.Y, Max.Z});
	AddRoofSnowQuad(Out, {Min.X, Min.Y, Min.Z}, {Min.X, Max.Y, Min.Z}, {Min.X, Max.Y, Max.Z}, {Min.X, Min.Y, Max.Z});
	AddRoofSnowQuad(Out, {Max.X, Min.Y, Min.Z}, {Max.X, Max.Y, Min.Z}, {Max.X, Max.Y, Max.Z}, {Max.X, Min.Y, Max.Z});
}

// The gable roof's surface height: eaves at Y = +-200 (z 300), the ridge along Y = 0 (z 450).
static float RoofSnowGableZ(float Y)
{
	return 450.0f - 150.0f * FMath::Abs(Y) / 200.0f;
}

// The slab's depth over the roof at (X, Y): its highest top-surface vertex within 12 cm, less the roof there.
static float RoofSnowDepthAt(const FProcMeshSection& Section, float X, float Y)
{
	float Best = -1.0f;
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		if (Vertex.Color.G != 0 || FVector2D::Distance(FVector2D(Vertex.Position), FVector2D(X, Y)) > 12.0) { continue; }
		Best = FMath::Max(Best, static_cast<float>(Vertex.Position.Z) - RoofSnowGableZ(static_cast<float>(Vertex.Position.Y)));
	}
	return Best;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofMirroredWindTest,
	"Mattekar.Seasons.WinterRoofSnow.MirroredWind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofMirroredWindTest::RunTest(const FString&)
{
	TArray<AcWinterRoofSnowMesh::FTriangle> Gable;
	AddRoofSnowQuad(Gable, {-300, -200, 300}, {300, -200, 300}, {300, 0, 450}, {-300, 0, 450});
	AddRoofSnowQuad(Gable, {-300, 0, 450}, {300, 0, 450}, {300, 200, 300}, {-300, 200, 300});
	AcWinterRoofSnowMesh::FSettings Settings;
	Settings.Variation = 0.0f;
	FTransform Placement = FTransform::Identity;
	Placement.SetScale3D(FVector(1.0, -2.0, 1.0));
	Settings.SetWorldWind(Placement, FVector(0.0, -1.0, 0.0));
	FProcMeshSection Section;
	if (!TestTrue(TEXT("mirrored gable holds snow"), AcWinterRoofSnowMesh::Build(Gable, Settings, Section)))
	{
		return false;
	}
	// World -Y is local +Y after reflection. The scale magnitude must not weaken the wind.
	const float Windward = RoofSnowDepthAt(Section, -150.0f, 100.0f);
	const float Lee = RoofSnowDepthAt(Section, -150.0f, -100.0f);
	TestTrue(TEXT("mirrored roof still scours the world-facing pitch"), Windward > 0.0f && Windward < Lee - 3.0f);
	TestTrue(TEXT("local wind stays normalized"), FMath::IsNearlyEqual(Settings.WindFrom.SizeSquared(), 1.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofDripTest, "Mattekar.Seasons.WinterRoofSnow.DripStrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofDripTest::RunTest(const FString&)
{
	TArray<AcWinterRoofSnowMesh::FTriangle> Roof;
	AddRoofSnowQuad(Roof, {-300, -200, 300}, {300, -200, 300}, {300, 200, 300}, {-300, 200, 300});
	AcWinterRoofSnowMesh::FSettings Settings;
	Settings.Variation = 0.0f;
	static const AcWinterRoofSnowMesh::FDripSite Sites[] = {{{100, -215, 295}}, {{-150, 215, 500}}};
	Settings.DripSites = Sites;
	FProcMeshSection Section;
	AcWinterRoofSnowMesh::Build(Roof, Settings, Section);
	int32 IceVertices = 0;
	double Lowest = 300.0;
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		if (!Vertex.Color.B) { continue; }
		++IceVertices;
		Lowest = FMath::Min(Lowest, Vertex.Position.Z);
		if (FMath::Abs(Vertex.Position.X - 100.0) > 55.0 || Vertex.Position.Y > -200.0)
		{
			AddError(TEXT("Ice extended beyond the fitted eave or attached to the wrong tier"));
			return false;
		}
	}
	TestTrue(TEXT("Short fringe below the overhang"), IceVertices > 0 && Lowest > 245.0 && Lowest < 285.0);
	// Twelve sites, each matching at least three edges on the 20 cm grid. A first-come
	// budget would spend all 24 strips before reaching the end of the second eave.
	TArray<AcWinterRoofSnowMesh::FDripSite> Runs;
	for (int32 X = -250; X <= 250; X += 100)
	{
		Runs.Add({{static_cast<float>(X), -215, 295}});
		Runs.Add({{static_cast<float>(X), 215, 295}});
	}
	Settings.DripSites = Runs;
	AcWinterRoofSnowMesh::Build(Roof, Settings, Section);
	for (const AcWinterRoofSnowMesh::FDripSite& Site : Runs)
	{
		TestTrue(TEXT("Every matched site gets ice even when the strip budget fills"),
			Section.ProcVertexBuffer.ContainsByPredicate([&Site](const FProcMeshVertex& Vertex)
			{
				return Vertex.Color.B && FVector::DistSquared(Vertex.Position, FVector(Site.Position)) < 50.0 * 50.0;
			}));
	}
	Settings.Affinity = 0.0f;
	TestFalse(TEXT("No fringe on a bare host"), AcWinterRoofSnowMesh::Build(Roof, Settings, Section));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofGateTest, "Mattekar.Seasons.WinterRoofSnow.Gate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofGateTest::RunTest(const FString&)
{
	TArray<AcWinterRoofSnowMesh::FTriangle> Gate;
	AddRoofSnowQuad(Gate, {-200, -10, 550}, {200, -10, 550}, {200, 10, 550}, {-200, 10, 550});
	AddRoofSnowQuad(Gate, {200, -10, 550}, {350, -10, 590}, {350, 10, 590}, {200, 10, 550});
	AcWinterRoofSnowMesh::FSettings Settings;
	Settings.Affinity = 0.68f;
	Settings.MeshStep = 10;
	Settings.bSweptEaves = true;
	FProcMeshSection Section;
	if (!TestTrue(TEXT("gate supports a cap"), AcWinterRoofSnowMesh::Build(Gate, Settings, Section))) { return false; }
	bool bOverhang = false;
	bool bUpturn = false;
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		const FVector& P = Vertex.Position;
		bOverhang |= FMath::Abs(P.X) < 150 && P.Y > 13 && P.Z < 550;
		bUpturn |= P.X > 340 && P.Z > 590;
	}
	TestTrue(TEXT("lip extends past the narrow crown"), bOverhang);
	TestTrue(TEXT("cap follows the raised end"), bUpturn);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofSnowSlabTest,
	"Mattekar.Seasons.WinterRoofSnow.Slab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofSnowSlabTest::RunTest(const FString&)
{
	TArray<AcWinterRoofSnowMesh::FTriangle> Building;
	// The two pitches, the floor the roof covers, a chimney through the south pitch and a 75 degree panel.
	AddRoofSnowQuad(Building, {-300, -200, 300}, {300, -200, 300}, {300, 0, 450}, {-300, 0, 450});
	AddRoofSnowQuad(Building, {-300, 0, 450}, {300, 0, 450}, {300, 200, 300}, {-300, 200, 300});
	AddRoofSnowQuad(Building, {-290, -190, 100}, {290, -190, 100}, {290, 190, 100}, {-290, 190, 100});
	AddRoofSnowBox(Building, {120, -130, 300}, {180, -70, 560});
	AddRoofSnowQuad(Building, {500, -100, 200}, {700, -100, 200}, {700, -46, 400}, {500, -46, 400});
	// A 10 cm rail, its top at deck-rail height (45 cm).
	AddRoofSnowBox(Building, {900, -150, 35}, {1200, -140, 45});
	AcWinterRoofSnowMesh::FSettings Settings;
	Settings.WindFrom = FVector2f(0.0f, -1.0f); // from the south: the south pitch faces it
	Settings.Variation = 0.0f; // the shape checks below compare single points

	FProcMeshSection Section;
	AcWinterRoofSnowMesh::FStats Stats;
	if (!TestTrue(TEXT("the roof holds a slab"), AcWinterRoofSnowMesh::Build(Building, Settings, Section, &Stats)))
	{
		return false;
	}
	TestTrue(TEXT("the slab is indexed triangles"), Section.ProcIndexBuffer.Num() > 0 && Section.ProcIndexBuffer.Num() % 3 == 0);

	const float Lee = RoofSnowDepthAt(Section, -150.0f, 100.0f);
	const float Windward = RoofSnowDepthAt(Section, -150.0f, -100.0f);
	TestTrue(FString::Printf(TEXT("the lee pitch lies deep (%.1f cm)"), Lee), Lee > 12.0f && Lee < 32.0f);
	TestTrue(FString::Printf(TEXT("the pitch facing the wind is scoured (%.1f against %.1f cm)"), Windward, Lee),
		Windward > 0.0f && Windward < Lee - 3.0f);
	const float Drift = RoofSnowDepthAt(Section, 150.0f, -50.0f);
	const float Open = RoofSnowDepthAt(Section, -150.0f, -50.0f);
	TestTrue(FString::Printf(TEXT("snow drifts against the chimney (%.1f against %.1f cm)"), Drift, Open), Drift > Open + 4.0f);
	TestTrue(TEXT("the slab runs over the ridge"), RoofSnowDepthAt(Section, -150.0f, 0.0f) > 0.0f);

	bool bOverhangs = false;
	bool bUnderRoof = false;
	bool bOnSteepPanel = false;
	float RailTop = 0.0f;
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		const FVector& P = Vertex.Position;
		if (P.X > 880.0)
		{
			RailTop = FMath::Max(RailTop, static_cast<float>(P.Z));
		}
		bOverhangs |= FMath::Abs(P.Y) > 210.0 && P.Z < 300.0;
		bUnderRoof |= P.Z < 260.0 && FMath::Abs(P.Y) < 170.0 && FMath::Abs(P.X) < 280.0;
		bOnSteepPanel |= P.X > 480.0 && P.X < 880.0;
	}
	TestTrue(TEXT("the cornice overhangs the eave and hangs below it"), bOverhangs);
	TestFalse(TEXT("the floor under the roof stays bare"), bUnderRoof);
	TestFalse(TEXT("a 75 degree panel stays bare"), bOnSteepPanel);
	TestTrue(FString::Printf(TEXT("a rail wears a thin cap, no deeper than it is wide (top at %.1f cm)"), RailTop),
		RailTop > 47.0f && RailTop < 57.0f);

	// Drifts: the lee pitch no longer lies as one even sheet.
	Settings.Variation = AcWinterRoofSnowMesh::FSettings().Variation;
	if (TestTrue(TEXT("a drifted roof holds a slab"), AcWinterRoofSnowMesh::Build(Building, Settings, Section)))
	{
		float Least = TNumericLimits<float>::Max();
		float Most = 0.0f;
		for (float X = -270.0f; X <= 50.0f; X += 20.0f)
		{
			const float Depth = RoofSnowDepthAt(Section, X, 100.0f);
			if (Depth < 0.0f) { continue; }
			Least = FMath::Min(Least, Depth);
			Most = FMath::Max(Most, Depth);
		}
		TestTrue(FString::Printf(TEXT("drifts swell and thin the lee pitch (%.1f to %.1f cm)"), Least, Most), Most - Least > 4.0f);
	}

	Settings.Affinity = 0.0f;
	TestFalse(TEXT("no winter cover builds nothing"), AcWinterRoofSnowMesh::Build(Building, Settings, Section));
	return true;
}

// A pole along X, its axis at AxisZ, as eight flat faces.
static void AddRoofSnowPole(TArray<AcWinterRoofSnowMesh::FTriangle>& Out, float MinX, float MaxX, float AxisZ, float Radius)
{
	for (int32 Side = 0; Side < 8; ++Side)
	{
		const float From = (Side + 0.5f) * UE_PI / 4.0f;
		const float To = (Side + 1.5f) * UE_PI / 4.0f;
		const FVector3f A(0.0f, Radius * FMath::Cos(From), AxisZ + Radius * FMath::Sin(From));
		const FVector3f B(0.0f, Radius * FMath::Cos(To), AxisZ + Radius * FMath::Sin(To));
		AddRoofSnowQuad(Out, {MinX, A.Y, A.Z}, {MaxX, A.Y, A.Z}, {MaxX, B.Y, B.Z}, {MinX, B.Y, B.Z});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterThinTopTest, "Mattekar.Seasons.WinterRoofSnow.ThinTop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #9210: a post head stood up a cube of snow. #9204: a slab hung in the air over a banner's arm.
bool FAcWinterThinTopTest::RunTest(const FString&)
{
	using namespace AcWinterRoofSnowMesh;
	FSettings Settings;
	FProcMeshSection Section;
	TArray<FTriangle> Post;
	AddRoofSnowBox(Post, {-8.6f, -9.9f, -50}, {8.6f, 9.9f, 50});
	for (uint32 Seed = 0; Seed < 8; ++Seed)
	{
		Settings.Seed = Seed;
		if (!TestTrue(TEXT("a post head holds a cap"), Build(Post, Settings, Section))) { return false; }
		float Middle = 0.0f;
		float Rim = 0.0f;
		for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
		{
			float& Height = Vertex.Color.G == 0 ? Middle : Rim;
			Height = FMath::Max(Height, static_cast<float>(Vertex.Position.Z) - 50.0f);
		}
		TestTrue(FString::Printf(TEXT("the cap is low (%.1f cm) and rounds off to its rim (%.1f cm)"), Middle, Rim),
			Middle > 2.0f && Middle < 7.5f && Rim < 0.6f * Middle);
		TestTrue(TEXT("the cap keeps to the post"), Section.SectionLocalBox.Max.X < 10.0 && Section.SectionLocalBox.Max.Y < 11.5 &&
			Section.SectionLocalBox.Min.X > -10.0 && Section.SectionLocalBox.Min.Y > -11.5);
	}

	// A bag: a level top, a flap turned down at 60 degrees and a pocket below. The cap lies on the top alone.
	TArray<FTriangle> Bag;
	AddRoofSnowQuad(Bag, {-14, -14, 60}, {14, -14, 60}, {14, 4, 60}, {-14, 4, 60});
	AddRoofSnowQuad(Bag, {-14, 4, 60}, {14, 4, 60}, {14, 14, 42.7f}, {-14, 14, 42.7f});
	AddRoofSnowQuad(Bag, {-6, 14, 42.7f}, {6, 14, 42.7f}, {6, 22, 42.7f}, {-6, 22, 42.7f});
	if (!TestTrue(TEXT("a bag's top holds a cap"), Build(Bag, Settings, Section))) { return false; }
	TestTrue(FString::Printf(TEXT("the flap is bare (cap to y %.1f, down to %.1f cm)"), Section.SectionLocalBox.Max.Y,
		Section.SectionLocalBox.Min.Z), Section.SectionLocalBox.Max.Y < 9.0 && Section.SectionLocalBox.Min.Z > 50.0);

	// A bottle: the ledge around its neck and the neck's own top are both too small for snow to lie on.
	TArray<FTriangle> Bottle;
	AddRoofSnowBox(Bottle, {-3, -3, 38}, {3, 3, 58});
	const FVector3f Outer[] = {{-8, -8, 34}, {8, -8, 34}, {8, 8, 34}, {-8, 8, 34}};
	const FVector3f Inner[] = {{-3, -3, 38}, {3, -3, 38}, {3, 3, 38}, {-3, 3, 38}};
	for (int32 Side = 0; Side < 4; ++Side)
	{
		AddRoofSnowQuad(Bottle, Outer[Side], Outer[(Side + 1) % 4], Inner[(Side + 1) % 4], Inner[Side]);
	}
	TestFalse(TEXT("a bottle holds no slab"), Build(Bottle, Settings, Section));

	// A banner's arm: a round pole, with the cloth's rings standing proud of it.
	TArray<FTriangle> Arm;
	AddRoofSnowPole(Arm, -140, 140, 600, 7.5f);
	for (float X = -120.0f; X <= 120.0f; X += 40.0f) { AddRoofSnowPole(Arm, X - 4, X + 4, 600, 9.5f); }
	TestFalse(TEXT("a round arm holds no slab"), Build(Arm, Settings, Section));
	Settings.bFinishWearsSnow = false;
	TestTrue(TEXT("an arm whose finish would stay bare keeps its slab"), Build(Arm, Settings, Section));
	Settings.bFinishWearsSnow = true;
	TArray<FTriangle> Rail;
	AddRoofSnowBox(Rail, {-100, -3.8f, 30}, {100, 3.8f, 40});
	TestTrue(TEXT("a flat rail keeps its cap"), Build(Rail, Settings, Section));
	// Close beside it, so that the two together are still as slender as a lamp.
	AddRoofSnowBox(Arm, {-60, 15, 0}, {60, 60, 80});
	TestTrue(TEXT("a broad top beside the arm keeps its slab"), Build(Arm, Settings, Section));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterWalkableDeckTest, "Mattekar.Seasons.WinterRoofSnow.WalkableDeck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterWalkableDeckTest::RunTest(const FString&)
{
	using namespace AcWinterRoofSnowMesh;
	FSettings Settings;
	FProcMeshSection Section;
	TArray<FTriangle> Faces;
	AddRoofSnowQuad(Faces, {-600,-200,350}, {600,-200,450}, {600,200,450}, {-600,200,350});
	if (!TestTrue(TEXT("high shallow roof builds"), Build(Faces, Settings, Section))) { return false; }
	TestTrue(TEXT("roof retains its lip"), Section.SectionLocalBox.Max.X > 600.0);

	// A roof and an isolated span above the river can have identical parapets.
	for (const float Y : {-250.0f, 200.0f})
	{
		AddRoofSnowQuad(Faces, {-600,Y,440}, {600,Y,540}, {600,Y+50,540}, {-600,Y+50,440});
	}
	Settings.TownWear = [](const FVector3f& Point) { return Point.Y > 100.0f ? 1.0f : 0.0f; };
	if (!TestTrue(TEXT("parapeted roof builds"), Build(Faces, Settings, Section))) { return false; }
	TestFalse(TEXT("raised borders and traffic below do not make a roof walkable"),
		Section.ProcVertexBuffer.ContainsByPredicate([](const FProcMeshVertex& Vertex) { return Vertex.Color.A == 0; }));
	Settings.bBridge = true;
	if (!TestTrue(TEXT("span builds"), Build(Faces, Settings, Section))) { return false; }
	bool bRail = false;
	bool bLane = false;
	bool bSide = false;
	bool bTownPath = false;
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		const FVector& Point = Vertex.Position;
		const double Above = Point.Z - (400.0 + Point.X / 12.0);
		if (Vertex.Color.A == 0)
		{
			if (Above < 0.0 || Above > 2.0)
			{
				AddError(FString::Printf(TEXT("deck film %.2f cm above tread at %s"), Above, *Point.ToString()));
				return false;
			}
			bLane |= FMath::Abs(Point.Y) < 30.0 && Vertex.Color.R > 200;
			bSide |= Point.Y < -150.0 && Vertex.Color.R < 100;
			bTownPath |= Point.Y > 150.0 && Vertex.Color.R == 255;
		}
		else
		{
			bRail |= Above > 90.0;
		}
	}
	TestTrue(TEXT("rail holds a cap"), bRail);
	TestTrue(TEXT("through path with less traffic at the edge"), bLane && bSide);
	TestTrue(TEXT("town wear extends to the margin"), bTownPath);

	Settings.bBridge = false;
	Faces.Reset();
	AddRoofSnowBox(Faces, {-85,-115,0}, {85,115,84});
	Settings.Approaches.Add({85,0,0});
	if (!TestTrue(TEXT("low unrailed dock builds"), Build(Faces, Settings, Section))) { return false; }
	TestTrue(TEXT("dock wears only a film"), Section.SectionLocalBox.Max.Z <= 86.0);
	Settings.Approaches.Reset();
	Settings.TownWear = nullptr;
	Settings.DockDistanceM = 12.0f;
	if (!TestTrue(TEXT("offshore section builds"), Build(Faces, Settings, Section))) { return false; }
	const FColor Far = Section.ProcVertexBuffer[0].Color;
	Settings.DockDistanceM = 0.0f;
	if (!TestTrue(TEXT("shore section builds"), Build(Faces, Settings, Section))) { return false; }
	TestTrue(TEXT("film continues over water with less wear"), Far.A == 0 && Far.R < Section.ProcVertexBuffer[0].Color.R);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRailedBalconyTest, "Mattekar.Seasons.WinterRoofSnow.RailedBalcony",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #8156: a raised balcony floor meets its roof's eave at the same height, and its rails are placements of their own.
bool FAcWinterRailedBalconyTest::RunTest(const FString&)
{
	using namespace AcWinterRoofSnowMesh;
	TArray<FTriangle> Faces;
	// The floor, 350 cm up, and a pitch rising from its far edge.
	AddRoofSnowQuad(Faces, {-600,-600,350}, {600,-600,350}, {600,0,350}, {-600,0,350});
	AddRoofSnowQuad(Faces, {-600,0,350}, {600,0,350}, {600,400,750}, {-600,400,750});
	FSettings Settings;
	Settings.Variation = 0.0f;
	auto FloorFilm = [](const FProcMeshSection& Section)
	{
		return Section.ProcVertexBuffer.ContainsByPredicate([](const FProcMeshVertex& Vertex)
		{
			return Vertex.Color.A == 0 && Vertex.Position.Y < -100.0 && Vertex.Position.Z < 352.0;
		});
	};
	FProcMeshSection Section;
	if (!TestTrue(TEXT("unrailed floor builds"), Build(Faces, Settings, Section))) { return false; }
	TestFalse(TEXT("a level top joined to a roof stays a roof without a railing"), FloorFilm(Section));

	// Posts and rail cards along the open sides, standing on the floor.
	auto Rail = [&Settings](const FVector2f& Center, const FVector2f& Axis, float HalfLength, float Bottom)
	{
		FBorder& Border = Settings.Borders.AddDefaulted_GetRef();
		Border.Center = Center;
		Border.Axis = Axis;
		Border.HalfExtent = FVector2f(HalfLength, 0.0f);
		Border.BottomZ = Bottom;
		Border.TopZ = 440.0f;
	};
	Rail({0, -570}, {1, 0}, 560.0f, 380.0f);
	Rail({-570, -300}, {0, 1}, 280.0f, 380.0f);
	Rail({570, -300}, {0, 1}, 280.0f, 380.0f);
	if (!TestTrue(TEXT("railed floor builds"), Build(Faces, Settings, Section))) { return false; }
	TestTrue(TEXT("the railed floor wears a film"), FloorFilm(Section));
	bool bDeepOnFloor = false;
	bool bRoofKept = false;
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		const FVector& Point = Vertex.Position;
		if (Vertex.Color.A == 0 && (Point.Z < 350.0 || Point.Z > 360.0))
		{
			AddError(FString::Printf(TEXT("the floor's film left the tread at %s"), *Point.ToString()));
			return false;
		}
		bDeepOnFloor |= Vertex.Color.A != 0 && Point.Y < -60.0 && Point.Z > 356.0;
		bRoofKept |= Vertex.Color.A != 0 && Point.Y > 100.0 && Point.Z > 500.0;
	}
	TestFalse(TEXT("no slab is left on the railed floor"), bDeepOnFloor);
	TestTrue(TEXT("the pitch keeps its slab"), bRoofKept);

	// Pieces too tall to be a railing change nothing.
	for (FBorder& Border : Settings.Borders)
	{
		Border.TopZ = 600.0f;
	}
	if (!TestTrue(TEXT("tall-bordered floor builds"), Build(Faces, Settings, Section))) { return false; }
	TestFalse(TEXT("walls are not a railing"), FloorFilm(Section));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofSnowSeasonCoverTest,
	"Mattekar.Seasons.WinterRoofSnow.SeasonCover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofSnowSeasonCoverTest::RunTest(const FString&)
{
	// A slab built in the first second of the ease once appeared at full snow while the ground was still bare (#8097).
	TestEqual(TEXT("bare while the ground is still bare"), UAcWinterRoofSnow::SeasonCover(0.25f), 0.0f);
	const float Half = UAcWinterRoofSnow::SeasonCover(0.5f);
	TestTrue(TEXT("partial while the ground fills in"), Half > 0.0f && Half < 0.5f);
	TestEqual(TEXT("full in full Winter"), UAcWinterRoofSnow::SeasonCover(1.0f), 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofWallAbutmentTest,
	"Mattekar.Seasons.WinterRoofSnow.WallAbutmentCornice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofWallAbutmentTest::RunTest(const FString&)
{
	// A lower porch roof (Y in [-200, 0], Z = 250) abutting a rising wall/upper body (Y in [0, 200], Z = 520)
	// on an ordinary non-swept-eave building: the wall-side edge must tuck flush rather than push a cornice
	// through the wall into the room (#8228), while the free eave at Y = -200 keeps its overhanging lip.
	TArray<AcWinterRoofSnowMesh::FTriangle> Building;
	AddRoofSnowQuad(Building, {-250, -200, 250}, {250, -200, 250}, {250, 0, 250}, {-250, 0, 250});
	AddRoofSnowBox(Building, {-250, 0, 0}, {250, 200, 520});
	AcWinterRoofSnowMesh::FSettings Settings;
	Settings.Variation = 0.0f;
	Settings.bSweptEaves = false;
	FProcMeshSection Section;
	if (!TestTrue(TEXT("two-tier building builds a slab"), AcWinterRoofSnowMesh::Build(Building, Settings, Section)))
	{
		return false;
	}
	bool bFreeEaveOverhang = false;
	bool bCorniceInsideWall = false;
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		const FVector& P = Vertex.Position;
		if (FMath::Abs(P.X) < 180.0)
		{
			bFreeEaveOverhang |= P.Y < -208.0 && P.Z < 250.0;
			// Lower-tier cornice pushing past the wall plane Y = 0 into the upper body's interior (Z < 320).
			bCorniceInsideWall |= P.Y > 8.0 && P.Z < 320.0;
		}
	}
	TestTrue(TEXT("free eave keeps its snow cornice"), bFreeEaveOverhang);
	TestFalse(TEXT("wall-abutting edge tucks flush without protruding through the wall"), bCorniceInsideWall);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofBarrelTileTest,
	"Mattekar.Seasons.WinterRoofSnow.BarrelTileRidges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofBarrelTileTest::RunTest(const FString&)
{
	// #8280: sculpted 3D barrel tiles have steep (~75 deg) side ribs on an otherwise gentle
	// (~22 deg) roof pitch. The slab must bridge those ribs smoothly above the tile crests
	// without punching holes along the tile courses, while a standalone steep panel stays bare.
	TArray<AcWinterRoofSnowMesh::FTriangle> Roof;
	auto BaseZ = [](float Y) { return 380.0f - 0.40f * (Y + 200.0f); };
	constexpr float TileSpan = 20.0f;
	constexpr float RibHeight = 8.0f;
	for (float X = -300.0f; X < 300.0f; X += TileSpan)
	{
		const float X0 = X;
		const float X1 = X + 5.0f;
		const float X2 = X + 7.5f;
		const float X3 = X + 12.5f;
		const float X4 = X + 15.0f;
		const float X5 = X + TileSpan;
		const float ZBack = BaseZ(-200.0f);
		const float ZFront = BaseZ(200.0f);
		// Flat trough, steep left rib (~73 deg), flat tile crest, steep right rib (~73 deg), flat trough.
		AddRoofSnowQuad(Roof, {X0, -200, ZBack}, {X1, -200, ZBack}, {X1, 200, ZFront}, {X0, 200, ZFront});
		AddRoofSnowQuad(Roof, {X1, -200, ZBack}, {X2, -200, ZBack + RibHeight}, {X2, 200, ZFront + RibHeight}, {X1, 200, ZFront});
		AddRoofSnowQuad(Roof, {X2, -200, ZBack + RibHeight}, {X3, -200, ZBack + RibHeight}, {X3, 200, ZFront + RibHeight}, {X2, 200, ZFront + RibHeight});
		AddRoofSnowQuad(Roof, {X3, -200, ZBack + RibHeight}, {X4, -200, ZBack}, {X4, 200, ZFront}, {X3, 200, ZFront + RibHeight});
		AddRoofSnowQuad(Roof, {X4, -200, ZBack}, {X5, -200, ZBack}, {X5, 200, ZFront}, {X4, 200, ZFront});
	}
	// Attached steep roof-edge trim (~73 deg fascia dropping off X = 300..308, continuous in height
	// with the roof edge so it shares the roof surface label) must not be promoted by the rib bridge.
	AddRoofSnowQuad(Roof, {300, -200, BaseZ(-200.0f)}, {308, -200, BaseZ(-200.0f) - 26.0f},
		{308, 200, BaseZ(200.0f) - 26.0f}, {300, 200, BaseZ(200.0f)});
	// Standalone 75-degree panel beside the roof must still stay bare.
	AddRoofSnowQuad(Roof, {500, -100, 200}, {700, -100, 200}, {700, -46, 400}, {500, -46, 400});

	AcWinterRoofSnowMesh::FSettings Settings;
	Settings.Affinity = 0.52f; // Shoushi southern winter affinity
	Settings.Variation = 0.0f;
	FProcMeshSection Section;
	if (!TestTrue(TEXT("barrel-tiled roof holds a slab"), AcWinterRoofSnowMesh::Build(Roof, Settings, Section)))
	{
		return false;
	}
	// Every interior sample across the tile courses has snow above the tile crest (no holes).
	for (float X = -220.0f; X <= 220.0f; X += 20.0f)
	{
		for (float Y = -120.0f; Y <= 120.0f; Y += 60.0f)
		{
			float Highest = -1.0e9f;
			for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
			{
				if (Vertex.Color.G != 0 || FVector2D::Distance(FVector2D(Vertex.Position), FVector2D(X, Y)) > 16.0) { continue; }
				Highest = FMath::Max(Highest, static_cast<float>(Vertex.Position.Z));
			}
			TestTrue(FString::Printf(TEXT("tile course at (%.0f, %.0f) stays covered above crest"), X, Y),
				Highest > BaseZ(Y) + RibHeight);
		}
	}
	// Interior top-surface vertices (G == 0, excluding the rolled cornice) must stop at the roof
	// plane (X <= 302) rather than climbing onto the attached steep edge trim at X = 304..308.
	const bool bTopOnEdgeTrim = Section.ProcVertexBuffer.ContainsByPredicate([](const FProcMeshVertex& Vertex)
	{
		return Vertex.Color.G == 0 && Vertex.Position.X > 302.0 && Vertex.Position.X < 480.0;
	});
	TestFalse(TEXT("attached steep roof-edge trim is not promoted onto the slab top"), bTopOnEdgeTrim);
	const bool bOnSteepPanel = Section.ProcVertexBuffer.ContainsByPredicate([](const FProcMeshVertex& Vertex)
	{
		return Vertex.Position.X > 480.0;
	});
	TestFalse(TEXT("standalone steep panel still stays bare"), bOnSteepPanel);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofOpenLadderTest,
	"Mattekar.Seasons.WinterRoofSnow.OpenLadder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofOpenLadderTest::RunTest(const FString&)
{
	// #8307: open-riser wooden fort ladders/stairs (0x020003FB: 10 horizontal treads, 50 cm deep,
	// 40 cm vertical riser, joined along both edges by sloped side stringers) must not receive a
	// solid snow sheet bridging across the open risers, while a nearby fort wall top keeps snow.
	TArray<AcWinterRoofSnowMesh::FTriangle> Ladder;
	for (int32 Step = 0; Step < 10; ++Step)
	{
		const float YMax = 25.0f - Step * 50.0f;
		const float YMin = YMax - 50.0f;
		const float Z = 40.0f + Step * 40.0f;
		AddRoofSnowQuad(Ladder, {-85.0f, YMin, Z}, {85.0f, YMin, Z}, {85.0f, YMax, Z}, {-85.0f, YMax, Z});
	}
	// Left and right sloped side stringers rising continuously beside the treads.
	AddRoofSnowQuad(Ladder, {-100.0f, -475.0f, 440.0f}, {-85.0f, -475.0f, 440.0f},
		{-85.0f, 25.0f, 0.0f}, {-100.0f, 25.0f, 0.0f});
	AddRoofSnowQuad(Ladder, {85.0f, -475.0f, 440.0f}, {100.0f, -475.0f, 440.0f},
		{100.0f, 25.0f, 0.0f}, {85.0f, 25.0f, 0.0f});

	AcWinterRoofSnowMesh::FSettings Settings;
	Settings.MeshStep = 10;
	Settings.Variation = 0.0f;
	FProcMeshSection Section;
	TestFalse(TEXT("open-riser ladder with side stringers stays bare"),
		AcWinterRoofSnowMesh::Build(Ladder, Settings, Section));

	// Add a separate flat fort wall top behind the ladder: the wall top must keep its snow slab
	// while the stepped ladder itself still stays clear.
	AddRoofSnowQuad(Ladder, {-400.0f, -700.0f, 500.0f}, {400.0f, -700.0f, 500.0f},
		{400.0f, -520.0f, 500.0f}, {-400.0f, -520.0f, 500.0f});
	if (!TestTrue(TEXT("wall top beside the ladder still builds snow"),
		AcWinterRoofSnowMesh::Build(Ladder, Settings, Section)))
	{
		return false;
	}
	const bool bWallHasSnow = Section.ProcVertexBuffer.ContainsByPredicate([](const FProcMeshVertex& Vertex)
	{
		return Vertex.Position.Y < -540.0 && Vertex.Position.Z > 505.0;
	});
	const bool bLadderHasSnow = Section.ProcVertexBuffer.ContainsByPredicate([](const FProcMeshVertex& Vertex)
	{
		return Vertex.Position.Y > -460.0 && Vertex.Position.Z < 480.0;
	});
	TestTrue(TEXT("fort wall top retains its winter snow"), bWallHasSnow);
	TestFalse(TEXT("open-riser ladder stays clear beside the snowy wall"), bLadderHasSnow);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofFinishTest, "Mattekar.Seasons.WinterRoofSnow.Finish",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofFinishTest::RunTest(const FString&)
{
	const auto Holds = [](EMaterialShadingModel Shading, EBlendMode Blend, bool bTwoSided)
	{
		UMaterial* Finish = NewObject<UMaterial>();
		Finish->SetShadingModel(Shading);
		Finish->BlendMode = Blend;
		Finish->TwoSided = bTwoSided;
		return UAcWinterRoofSnow::HoldsSlab(*Finish);
	};
	TestTrue(TEXT("a clipped hedge holds snow"), Holds(MSM_TwoSidedFoliage, BLEND_Opaque, false));
	TestFalse(TEXT("an opaque leaf card stays bare"), Holds(MSM_TwoSidedFoliage, BLEND_Opaque, true));
	TestFalse(TEXT("a cut-out leaf card stays bare"), Holds(MSM_TwoSidedFoliage, BLEND_Masked, false));
	TestTrue(TEXT("a plain roof holds snow"), Holds(MSM_DefaultLit, BLEND_Opaque, false));
	TestFalse(TEXT("a transparent effect stays bare"), Holds(MSM_DefaultLit, BLEND_Translucent, false));
	return true;
}

// #9550: a town built beside another shared one triangle budget with it, so which roofs wore snow depended on the order
// they finished in.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofSceneBudgetTest, "Mattekar.Seasons.WinterRoofSnow.SceneBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofSceneBudgetTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT
	{
		AcGroundWindow::ClearScene();
		World->DestroyWorld(false);
	};
	UAcWinterRoofSnow* Snow = NewObject<UAcWinterRoofSnow>();
	using EState = UAcWinterRoofSnow::EState;
	const auto AddRoof = [World, Snow](uint32 Key, double X, int32 Triangles)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->SetWorldLocation(FVector(X, 0.0, 0.0));
		UAcWinterRoofSnow::FPlacement& Placement = Snow->Placements.Add(Key);
		Placement.Actor = Actor;
		Placement.State = EState::Built;
		Placement.Triangles = Triangles;
		Snow->ResidentTriangles += Triangles;
		++Snow->ResidentSlabs;
	};
	// Two roofs around the first viewer, one around a second, 1 km away.
	AddRoof(1, 1000.0, 400);
	AddRoof(2, 3000.0, 500);
	AddRoof(3, 101000.0, 900);
	const FVector Other(100000.0, 0.0, 0.0);
	const auto GetState = [Snow](uint32 Key) { return Snow->Placements.FindChecked(Key).State; };

	Snow->MeasureViews(FVector::ZeroVector, MakeArrayView(&Other, 1));
	TestEqual(TEXT("each viewer counts the roofs around it"), Snow->GetViewUse(0).Triangles, 900);
	TestEqual(TEXT("and no others"), Snow->GetViewUse(1).Triangles, 900);

	UAcWinterRoofSnow::FPlacement Near;
	Near.DistanceSquared = FMath::Square(500.0);
	TestTrue(TEXT("a roof that fits its viewer's budget goes up"), Snow->MakeRoom(Near, 100, 1000));
	TestFalse(TEXT("in play one that does not fit waits while the others stand near the player"), Snow->MakeRoom(Near, 300, 1000));
	TestTrue(TEXT("and nothing gives way to it"), GetState(1) == EState::Built && GetState(2) == EState::Built);

	Snow->bUnseen = true;
	const AcGroundWindow::FScenePlace Place{0xDA55};
	AcGroundWindow::SetScene(1, MakeArrayView(&Place, 1));
	UAcWinterRoofSnow::FPlacement Far;
	Far.DistanceSquared = FMath::Square(5000.0);
	TestFalse(TEXT("a scene's farthest roof takes no nearer one's place"), Snow->MakeRoom(Far, 300, 1000));
	TestTrue(TEXT("its nearest does"), Snow->MakeRoom(Near, 300, 1000));
	TestTrue(TEXT("from the farthest around the same viewer alone"),
		GetState(1) == EState::Built && GetState(2) != EState::Built && GetState(3) == EState::Built);
	TestEqual(TEXT("and the totals follow"), Snow->ResidentTriangles, 1300);

	// Two at the same distance: where they stand decides, not which of them was built first.
	UAcWinterRoofSnow::FPlacement West = Near;
	UAcWinterRoofSnow::FPlacement East = Near;
	West.Location = FVector(-500.0, 0.0, 0.0);
	East.Location = FVector(500.0, 0.0, 0.0);
	TestTrue(TEXT("of two equally far one comes first"), West.ComesBefore(East) && !East.ComesBefore(West));

	// A full budget, all of it farther away than a roof still bare.
	Snow->bMaterialResolved = true;
	Snow->Material = UMaterial::GetDefaultMaterial(MD_Surface);
	AddRoof(4, 3000.0, 300000);
	AddRoof(5, 500.0, 0);
	--Snow->ResidentSlabs;
	Snow->Placements.FindChecked(5).State = EState::Settling;
	for (TPair<uint32, UAcWinterRoofSnow::FPlacement>& Pair : Snow->Placements) { Pair.Value.RangeCm = 1.0e6f; }
	AcGroundWindow::ClearScene();
	Snow->Tick(1.0f, 10.0, FVector::ZeroVector, UAcWinterRoofSnow::FInteriorExclusion(), MakeArrayView(&Other, 1));
	TestTrue(TEXT("in play it waits for room while that stands near"), GetState(5) == EState::Settling);
	AcGroundWindow::SetScene(1, MakeArrayView(&Place, 1));
	Snow->Tick(1.0f, 11.0, FVector::ZeroVector, UAcWinterRoofSnow::FInteriorExclusion(), MakeArrayView(&Other, 1));
	TestTrue(TEXT("in a scene its turn comes all the same"), GetState(5) != EState::Settling);
	return true;
}

// #9561: whichever roofs finished first kept their snow, so a lamp beside the player could stay bare.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofRestTest, "Mattekar.Seasons.WinterRoofSnow.Rest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Outside Winter a tick leaves settled placements alone. Winter, a new placement or a slab must still be noticed.
bool FAcWinterRoofRestTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWinterRoofSnow* Snow = NewObject<UAcWinterRoofSnow>();
	const auto Register = [World, Snow]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->SetWorldLocation(FVector(1000.0, 0.0, 0.0));
		Snow->Register(*Actor, 1.0f, 1);
		return Actor;
	};
	const auto IsResting = [Snow]() { return Snow->RestingKey == Snow->NextKey; };
	const double Settled = FPlatformTime::Seconds() + 100.0;
	AActor* First = Register();
	Snow->Tick(0.0f, Settled, FVector::ZeroVector);
	TestTrue(TEXT("nothing is left to do outside Winter"), IsResting() && Snow->IsSettled() && !Snow->NeedsInterior());

	// Winter comes. Two builds under way keep it from starting one.
	Snow->InFlight = 2;
	Snow->Tick(1.0f, Settled + 1.0, FVector::ZeroVector);
	TestTrue(TEXT("Winter lights the roof at once"), Snow->Placements.FindChecked(1).bWinterLighting);
	TestTrue(TEXT("a slab may come before the next tick"), Snow->NeedsInterior() && !IsResting());
	Snow->InFlight = 0;
	Snow->Tick(0.0f, Settled + 2.0, FVector::ZeroVector);
	TestFalse(TEXT("the light goes back at once"), Snow->Placements.FindChecked(1).bWinterLighting);
	TestTrue(TEXT("and it rests again"), IsResting() && !Snow->NeedsInterior());

	// Streaming goes on: a new placement wakes it, and one that left is dropped with it.
	First->Destroy();
	Register();
	TestFalse(TEXT("a new placement wakes it"), IsResting());
	Snow->Tick(0.0f, Settled + 3.0, FVector::ZeroVector);
	TestEqual(TEXT("the one that left is gone"), Snow->Placements.Num(), 1);
	TestTrue(TEXT("and it rests"), IsResting());

	// A slab that outlasts Winter is taken away as before.
	UAcWinterRoofSnow::FPlacement& Built = Snow->Placements.FindChecked(2);
	Built.State = UAcWinterRoofSnow::EState::Built;
	Built.CoverWeight = 1.0f;
	++Snow->ResidentSlabs;
	Snow->RestingKey = 0;
	Snow->Tick(0.0f, Settled + 4.0, FVector::ZeroVector);
	TestEqual(TEXT("its cover goes"), Snow->Placements.FindChecked(2).CoverWeight, 0.0f);
	TestTrue(TEXT("it is hidden from inside while it lasts"), Snow->NeedsInterior() && !IsResting());
	Snow->Tick(0.0f, Settled + 5.0, FVector(100000.0, 0.0, 0.0));
	TestTrue(TEXT("walking away drops it, and all rests"), IsResting() && !Snow->NeedsInterior());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofNearerWinsTest, "Mattekar.Seasons.WinterRoofSnow.NearerWins",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofNearerWinsTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWinterRoofSnow* Snow = NewObject<UAcWinterRoofSnow>();
	using EState = UAcWinterRoofSnow::EState;
	// Too busy to build one: the test says when a slab is ready.
	Snow->InFlight = 2;
	// Metres along a street, every roof with a slab of 100 triangles.
	const auto AddRoof = [World, Snow](uint32 Key, double Metres, EState State)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->SetWorldLocation(FVector(Metres * 100.0, 0.0, 0.0));
		UAcWinterRoofSnow::FPlacement& Placement = Snow->Placements.Add(Key);
		Placement.Actor = Actor;
		Placement.RangeCm = 13000.0f;
		Placement.State = State;
		Placement.Triangles = 100;
		if (State == EState::Built)
		{
			Snow->ResidentTriangles += Placement.Triangles;
			++Snow->ResidentSlabs;
		}
	};
	// The player walks to Metres. Does the roof get its slab, with a budget for two?
	const auto Claims = [Snow](uint32 Key, double Metres)
	{
		Snow->MeasureViews(FVector(Metres * 100.0, 0.0, 0.0), {});
		return Snow->MakeRoom(Snow->Placements.FindChecked(Key), 100, 200);
	};
	const auto GetState = [Snow](uint32 Key) { return Snow->Placements.FindChecked(Key).State; };
	const auto Attach = [Snow](uint32 Key)
	{
		Snow->Placements.FindChecked(Key).State = EState::Built;
		Snow->ResidentTriangles += 100;
		++Snow->ResidentSlabs;
	};

	AddRoof(1, 60.0, EState::Built);
	AddRoof(2, 90.0, EState::Built);
	AddRoof(3, 10.0, EState::Settling);
	TestTrue(TEXT("a lamp beside the player gets its slab"), Claims(3, 0.0));
	TestTrue(TEXT("from the farthest roof alone"), GetState(1) == EState::Built && GetState(2) == EState::Leaving);
	TestTrue(TEXT("which still hides from inside while it fades"), Snow->bHoldsSlabs);
	TestEqual(TEXT("which no longer counts against the budget"), Snow->ResidentTriangles, 100);
	Attach(3);

	// In the player's sight it fades over several ticks, and only then is bare.
	Snow->Tick(1.0f, 100.0, FVector::ZeroVector);
	Snow->Tick(1.0f, 100.1, FVector::ZeroVector);
	const float Fade = Snow->Placements.FindChecked(2).Fade;
	TestTrue(TEXT("it fades rather than going at once"), GetState(2) == EState::Leaving && Fade > 0.5f && Fade < 1.0f);
	for (int32 Index = 2; Index < 25; ++Index) { Snow->Tick(1.0f, 100.0 + Index * 0.1, FVector::ZeroVector); }
	TestTrue(TEXT("then it waits for room"), GetState(2) == EState::Settling);
	TestEqual(TEXT("and is taken off the totals once"), Snow->ResidentTriangles, 200);

	// The margin: roof 1 at 60 m, roof 4 at 160 m along the street, the player between them.
	Snow->Placements.Remove(2);
	AddRoof(4, 160.0, EState::Settling);
	Snow->Placements.FindChecked(3).Location = FVector::ZeroVector;
	Snow->Placements.FindChecked(3).Actor->SetActorLocation(FVector(11000.0, 0.0, 0.0));
	TestFalse(TEXT("a little nearer is not enough"), Claims(4, 115.0));
	TestTrue(TEXT("15 m nearer is"), Claims(4, 118.0));
	TestTrue(TEXT("and the farther one gives way"), GetState(1) == EState::Leaving && GetState(3) == EState::Built);
	Attach(4);
	Snow->DropSlab(1, Snow->Placements.FindChecked(1));
	TestFalse(TEXT("walking back past the middle does not swap them again"), Claims(1, 105.0));
	TestTrue(TEXT("walking well past it does"), Claims(1, 102.0));

	// Behind a portal nobody sees it, so distance alone decides, and at once.
	Attach(1);
	Snow->DropSlab(4, Snow->Placements.FindChecked(4));
	Snow->bUnseen = true;
	TestTrue(TEXT("behind a portal the nearer one always wins"), Claims(4, 111.0));
	TestTrue(TEXT("at once"), GetState(1) == EState::Settling);
	return true;
}

// The slab's upper skin at (X, Y), or a very low height where it has none.
static double RoofSnowSkinZ(const FProcMeshSection& Section, double X, double Y)
{
	double Best = -MAX_flt;
	for (int32 Index = 0; Index + 2 < Section.ProcIndexBuffer.Num(); Index += 3)
	{
		const FVector& A = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index]].Position;
		const FVector& B = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + 1]].Position;
		const FVector& C = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + 2]].Position;
		const double Area = (B.X - A.X) * (C.Y - A.Y) - (C.X - A.X) * (B.Y - A.Y);
		if (FMath::Abs(Area) < 1.0e-3) { continue; }
		const double U = ((X - A.X) * (C.Y - A.Y) - (C.X - A.X) * (Y - A.Y)) / Area;
		const double V = ((B.X - A.X) * (Y - A.Y) - (X - A.X) * (B.Y - A.Y)) / Area;
		if (U >= 0.0 && V >= 0.0 && U + V <= 1.0) { Best = FMath::Max(Best, A.Z + U * (B.Z - A.Z) + V * (C.Z - A.Z)); }
	}
	return Best;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofFarMeshTest, "Mattekar.Seasons.WinterRoofSnow.FarMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofFarMeshTest::RunTest(const FString&)
{
	AcWinterRoofSnowMesh::FSettings Fine;
	AcWinterRoofSnowMesh::FSettings Far;
	Far.Coarseness = 2;
	FProcMeshSection Section;
	AcWinterRoofSnowMesh::FStats FineStats;
	AcWinterRoofSnowMesh::FStats FarStats;
	// The ridge can fall between nodes on either grid. Check the actual triangles on both sides of the swap.
	Fine.bBuilding = true;
	Far.bBuilding = true;
	for (const float Ridge : {0.0f, 9.0f, 17.0f, 26.0f})
	{
		TArray<AcWinterRoofSnowMesh::FTriangle> Gable;
		AddRoofSnowQuad(Gable, {-600, -400, 300}, {600, -400, 300}, {600, Ridge, 700}, {-600, Ridge, 700});
		AddRoofSnowQuad(Gable, {-600, Ridge, 700}, {600, Ridge, 700}, {600, 400, 300}, {-600, 400, 300});
		const auto CheckRidge = [&](const AcWinterRoofSnowMesh::FSettings& Settings, AcWinterRoofSnowMesh::FStats& OutStats)
		{
			AcWinterRoofSnowMesh::Build(Gable, Settings, Section, &OutStats);
			double Lowest = MAX_flt;
			for (double X = -500.0; X <= 500.0; X += 23.0)
			{
				Lowest = FMath::Min(Lowest, RoofSnowSkinZ(Section, X, Ridge) - 700.0);
			}
			TestTrue(FString::Printf(TEXT("grid %d clears ridge %.0f by %.1f cm"), Settings.Coarseness, Ridge, Lowest), Lowest > 0.0);
		};
		CheckRidge(Fine, FineStats);
		CheckRidge(Far, FarStats);
		TestTrue(FString::Printf(TEXT("the far mesh costs under half: %d of %d"), FarStats.Triangles, FineStats.Triangles),
			FarStats.Triangles > 0 && 2 * FarStats.Triangles < FineStats.Triangles);
	}
	// A replacement vent curb stands at Y = 17 on the pitch (Z = 312.3 to 327 cm).
	// Like F38, the shell available to the snow builder omits the raised trim.
	AcWinterRoofSnowMesh::FSettings Shell = Fine;
	Shell.bShellOnly = true;
	Shell.MeshStep = 10;
	Shell.ThicknessCm = 14.0f;
	Shell.WindScour = 0.0f;
	Shell.Variation = 0.0f;
	Shell.MaxBuildupCm = 0.0f;
	TArray<AcWinterRoofSnowMesh::FTriangle> Slope;
	AddRoofSnowQuad(Slope, {-400, -315, 89}, {400, -315, 89}, {400, 0, 325}, {-400, 0, 325});
	AddRoofSnowQuad(Slope, {-400, 0, 325}, {400, 0, 325}, {400, 315, 89}, {-400, 315, 89});
	AcWinterRoofSnowMesh::Build(Slope, Shell, Section);
	for (int32 X = -80; X <= 80; X += 20)
	{
		const double Skin = RoofSnowSkinZ(Section, X, 17);
		TestTrue(FString::Printf(TEXT("snow meets the curb below its rim at X = %d (skin %.2f cm)"), X, Skin),
			Skin > 312.3 && Skin < 327.0);
	}

	// A narrow beam at a slant to the grid.
	TArray<AcWinterRoofSnowMesh::FTriangle> Beam;
	const FVector3f Along = FVector3f(400.0f, 230.0f, 0.0f);
	const FVector3f Side = FVector3f(-Along.Y, Along.X, 0.0f).GetSafeNormal() * 20.0f;
	const FVector3f Start(0.0f, 0.0f, 300.0f);
	AddRoofSnowQuad(Beam, Start - Side, Start + Along - Side, Start + Along + Side, Start + Side);
	const auto CountCovered = [&]()
	{
		int32 Covered = 0;
		for (int32 Index = 1; Index < 20; ++Index)
		{
			const FVector3f At = Start + Along * (Index / 20.0f);
			Covered += RoofSnowSkinZ(Section, At.X, At.Y) > 300.0 ? 1 : 0;
		}
		return Covered;
	};
	AcWinterRoofSnowMesh::Build(Beam, Fine, Section);
	TestEqual(TEXT("a beam is covered up close"), CountCovered(), 19);
	AcWinterRoofSnowMesh::Build(Beam, Far, Section);
	TestEqual(TEXT("and from afar"), CountCovered(), 19);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofDetailTest, "Mattekar.Seasons.WinterRoofSnow.Detail",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofDetailTest::RunTest(const FString&)
{
	UAcWinterRoofSnow* Snow = NewObject<UAcWinterRoofSnow>();
	UAcWinterRoofSnow::FPlacement Roof;
	Roof.State = UAcWinterRoofSnow::EState::Built;
	Roof.FullTriangles = 4000;
	Roof.FarTriangles = 1500;
	Roof.Triangles = Roof.FarTriangles;
	Snow->ResidentTriangles = Roof.Triangles;
	Snow->ResidentSlabs = 1;
	const auto DrawnAt = [Snow, &Roof](double Metres)
	{
		Roof.DistanceSquared = FMath::Square(Metres * 100.0);
		Snow->UpdateDetail(Roof, 5000);
		return Roof.Triangles;
	};
	TestEqual(TEXT("far off it draws the coarse mesh"), DrawnAt(80.0), 1500);
	TestEqual(TEXT("still so just inside the outer limit"), DrawnAt(55.0), 1500);
	TestEqual(TEXT("and the fine one near the player"), DrawnAt(49.0), 4000);
	TestEqual(TEXT("which the budget counts"), Snow->ResidentTriangles, 4000);
	TestEqual(TEXT("it does not flicker at the limit"), DrawnAt(55.0), 4000);
	TestEqual(TEXT("and is coarse again well past it"), DrawnAt(61.0), 1500);
	TestEqual(TEXT("which frees the budget"), Snow->ResidentTriangles, 1500);
	return true;
}

// #9918: a hip-and-gable roof whose upper gable and lower hip connect around the side eaves carries one
// surface label on both heights, separated at the front gable by a bare strip narrower than the coarse step.
// Neither coarseness may drape a vertical snow curtain across that upright gable, while a normal continuous
// roof keeps its full coverage.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterRoofSteppedGableTest, "Mattekar.Seasons.WinterRoofSnow.SteppedGable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterRoofSteppedGableTest::RunTest(const FString&)
{
	const auto CountSteepCurtains = [](const FProcMeshSection& Section, double& OutMaxZSpan)
	{
		int32 SteepCount = 0;
		OutMaxZSpan = 0.0;
		for (int32 Index = 0; Index + 2 < Section.ProcIndexBuffer.Num(); Index += 3)
		{
			const FProcMeshVertex& VA = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index]];
			const FProcMeshVertex& VB = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + 1]];
			const FProcMeshVertex& VC = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + 2]];
			const FVector& A = VA.Position;
			const FVector& B = VB.Position;
			const FVector& C = VC.Position;
			const double ZSpan = FMath::Max3(A.Z, B.Z, C.Z) - FMath::Min3(A.Z, B.Z, C.Z);
			const FVector Normal = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
			const bool bCorniceOnly = VA.Color.G != 0 && VB.Color.G != 0 && VC.Color.G != 0;
			// BareSlope = 0.42 holds snow up to 65.2 deg; a vertical gable curtain is steeper than 69.5 deg (|nz| < 0.35).
			// A swept-eave cornice roll itself can span ~95 cm vertically; reject any non-cornice steep face > 80 cm
			// or any cornice stretched > 120 cm down a wall (the gable drop here is 260 cm).
			if (FMath::Abs(Normal.Z) < 0.35 && ((ZSpan > 80.0 && !bCorniceOnly) || ZSpan > 120.0))
			{
				++SteepCount;
				OutMaxZSpan = FMath::Max(OutMaxZSpan, ZSpan);
			}
		}
		return SteepCount;
	};

	// Sweep four gable offsets so both grid phases (node on the bare strip vs bare strip between coarse nodes) run.
	for (const float Shift : {0.0f, 5.0f, 10.0f, 20.0f})
	{
		TArray<AcWinterRoofSnowMesh::FTriangle> Irimoya;
		const float GableY = Shift;
		// Lower front hip roof (Y in [GableY, GableY + 400], Z slopes from 500 down to 300).
		AddRoofSnowQuad(Irimoya, {-600, GableY, 500}, {600, GableY, 500}, {600, GableY + 400, 300}, {-600, GableY + 400, 300});
		// Side skirts connecting Y in [-400, GableY] outside X=+-300 so both tiers share one Field.Surface.
		AddRoofSnowQuad(Irimoya, {-600, -400, 300}, {-300, -400, 500}, {-300, GableY, 500}, {-600, GableY, 300});
		AddRoofSnowQuad(Irimoya, {300, -400, 500}, {600, -400, 300}, {600, GableY, 300}, {300, GableY, 500});
		// Upper gable roof behind a 30 cm bare strip (wider than the 20 cm near step, narrower than the 40 cm coarse step).
		AddRoofSnowQuad(Irimoya, {-300, -400, 500}, {0, -400, 760}, {0, GableY - 30, 760}, {-300, GableY - 30, 500});
		AddRoofSnowQuad(Irimoya, {0, -400, 760}, {300, -400, 500}, {300, GableY - 30, 500}, {0, GableY - 30, 760});
		AddRoofSnowQuad(Irimoya, {-300, GableY - 30, 760}, {300, GableY - 30, 760}, {300, GableY, 760}, {-300, GableY, 760}, false);

		for (const int32 Coarseness : {1, 2})
		{
			AcWinterRoofSnowMesh::FSettings Settings;
			Settings.MeshStep = 4;
			Settings.Coarseness = Coarseness;
			Settings.bSweptEaves = true;
			FProcMeshSection Section;
			AcWinterRoofSnowMesh::FStats Stats;
			TestTrue(FString::Printf(TEXT("irimoya builds at shift %.0f coarseness %d"), Shift, Coarseness),
				AcWinterRoofSnowMesh::Build(Irimoya, Settings, Section, &Stats));
			double MaxCurtainZ = 0.0;
			const int32 Curtains = CountSteepCurtains(Section, MaxCurtainZ);
			TestEqual(FString::Printf(TEXT("no steep curtain at shift %.0f coarseness %d (max %.1f cm)"),
				Shift, Coarseness, MaxCurtainZ), Curtains, 0);
			TestTrue(FString::Printf(TEXT("upper gable roof stays covered at shift %.0f coarseness %d"), Shift, Coarseness),
				RoofSnowSkinZ(Section, 0.0, -200.0) > 760.0);
			TestTrue(FString::Printf(TEXT("lower front hip stays covered at shift %.0f coarseness %d"), Shift, Coarseness),
				RoofSnowSkinZ(Section, 0.0, GableY + 150.0) > 420.0);
			// Under the ridge (|X| < 40, where upper roof is 725..760 and lower hip is 500), no slab vertex may hang mid-wall.
			int32 MidWallVertices = 0;
			for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
			{
				if (FMath::Abs(Vertex.Position.X) < 40.0 && Vertex.Position.Y >= GableY - 25.0 &&
					Vertex.Position.Y <= GableY + 5.0 && Vertex.Position.Z > 540.0 && Vertex.Position.Z < 700.0)
				{
					++MidWallVertices;
				}
			}
			TestEqual(FString::Printf(TEXT("no snow hanging on the upright gable face at shift %.0f coarseness %d"),
				Shift, Coarseness), MidWallVertices, 0);
		}
	}

	// Two directly adjoining tiers (110 cm cliff <= MaxBoxRiseCm, no bare strip, connected around the sides so
	// they share one Field.Surface) fill every cell of a coarse node box straddling the step; FindMainComponent
	// must still run so no coarse node averages both tiers halfway down the cliff (~575 cm).
	for (const float Shift : {0.0f, 5.0f, 10.0f, 20.0f})
	{
		TArray<AcWinterRoofSnowMesh::FTriangle> Adjoining;
		const float StepY = Shift;
		AddRoofSnowQuad(Adjoining, {-600, StepY, 500}, {600, StepY, 500}, {600, StepY + 400, 500}, {-600, StepY + 400, 500});
		AddRoofSnowQuad(Adjoining, {-300, -400, 610}, {300, -400, 610}, {300, StepY, 610}, {-300, StepY, 610});
		AddRoofSnowQuad(Adjoining, {-600, -400, 610}, {-300, -400, 610}, {-300, StepY, 500}, {-600, StepY, 500});
		AddRoofSnowQuad(Adjoining, {300, -400, 610}, {600, -400, 610}, {600, StepY, 500}, {300, StepY, 500});
		AcWinterRoofSnowMesh::FSettings Settings;
		Settings.MeshStep = 4;
		Settings.Coarseness = 2;
		Settings.MaxBuildupCm = 0.0f;
		Settings.Variation = 0.0f;
		FProcMeshSection Section;
		TestTrue(FString::Printf(TEXT("adjoining tiers build at shift %.0f"), Shift),
			AcWinterRoofSnowMesh::Build(Adjoining, Settings, Section));
		int32 MidCliffVertices = 0;
		for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
		{
			if (FMath::Abs(Vertex.Position.X) < 180.0 && FMath::Abs(Vertex.Position.Y - StepY) <= 25.0 &&
				Vertex.Color.G == 0 && Vertex.Position.Z > 555.0 && Vertex.Position.Z < 595.0)
			{
				++MidCliffVertices;
			}
		}
		TestEqual(FString::Printf(TEXT("fully occupied box across adjoining 110 cm cliff keeps tier height at shift %.0f"),
			Shift), MidCliffVertices, 0);
	}

	// A normal continuous gable roof keeps its full coverage at both coarseness levels.
	TArray<AcWinterRoofSnowMesh::FTriangle> Continuous;
	AddRoofSnowQuad(Continuous, {-600, -400, 300}, {600, -400, 300}, {600, 0, 560}, {-600, 0, 560});
	AddRoofSnowQuad(Continuous, {-600, 0, 560}, {600, 0, 560}, {600, 400, 300}, {-600, 400, 300});
	for (const int32 Coarseness : {1, 2})
	{
		AcWinterRoofSnowMesh::FSettings Settings;
		Settings.MeshStep = 4;
		Settings.Coarseness = Coarseness;
		FProcMeshSection Section;
		TestTrue(FString::Printf(TEXT("continuous roof builds at coarseness %d"), Coarseness),
			AcWinterRoofSnowMesh::Build(Continuous, Settings, Section));
		int32 Covered = 0;
		for (int32 Sample = 0; Sample < 9; ++Sample)
		{
			const double Y = -320.0 + Sample * 80.0;
			const double RoofZ = 560.0 - 260.0 * FMath::Abs(Y) / 400.0;
			Covered += RoofSnowSkinZ(Section, 0.0, Y) > RoofZ ? 1 : 0;
		}
		TestEqual(FString::Printf(TEXT("continuous roof stays covered at coarseness %d"), Coarseness), Covered, 9);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterMildRoofBreakupTest,
	"Mattekar.Seasons.WinterRoofSnow.MildBreakup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterMildRoofBreakupTest::RunTest(const FString&)
{
	// Mirror check (#9688): C++ SampleWinterCapPatches matches winter_cap_graph.py PATCH_HLSL
	// across positive, negative, fractional and DA75 world positions, including after an origin rebase.
	struct FPatchCase
	{
		double XCm;
		double YCm;
		float Expected;
	};
	const FPatchCase Cases[] = {
		{0.0, 0.0, 0.242301937f},
		{123.45, 678.90, 0.281181023f},
		{-450.25, -912.75, 0.759259594f},
		{4201200.0, -2252400.0, 0.563421846f},
		{4198669.8, -2249817.0, 0.535169100f},
	};
	for (const FPatchCase& Case : Cases)
	{
		const float Actual = AcWinterRoofSnowMesh::SampleWinterCapPatches(Case.XCm, Case.YCm);
		TestTrue(FString::Printf(TEXT("patch mirror at (%.2f, %.2f): %.6f vs %.6f"),
			Case.XCm, Case.YCm, Actual, Case.Expected), FMath::IsNearlyEqual(Actual, Case.Expected, 1.0e-5f));
	}

	// Rebase invariance: PlacementToWorld = LocalTransform + WorldOrigin produces identical vertex Thin values.
	TArray<AcWinterRoofSnowMesh::FTriangle> Roof;
	AddRoofSnowQuad(Roof, {-600, -400, 300}, {600, -400, 300}, {600, 0, 560}, {-600, 0, 560});
	AddRoofSnowQuad(Roof, {-600, 0, 560}, {600, 0, 560}, {600, 400, 300}, {-600, 400, 300});
	AcWinterRoofSnowMesh::FSettings Mild;
	Mild.Affinity = 0.27f;
	Mild.bMildBreakup = true;
	Mild.PlacementToWorld = FTransform(FVector(4201200.0, -2252400.0, 1800.0));
	FProcMeshSection SectionA;
	TestTrue(TEXT("mild roof builds"), AcWinterRoofSnowMesh::Build(Roof, Mild, SectionA));

	AcWinterRoofSnowMesh::FSettings Rebased = Mild;
	Rebased.PlacementToWorld = FTransform(FVector(2400.0, 0.0, 1800.0));
	Rebased.PlacementToWorld.AddToTranslation(FVector(4198800.0, -2252400.0, 0.0));
	FProcMeshSection SectionB;
	TestTrue(TEXT("rebased mild roof builds"), AcWinterRoofSnowMesh::Build(Roof, Rebased, SectionB));
	TestEqual(TEXT("rebased mild roof matches vertex count"), SectionA.ProcVertexBuffer.Num(), SectionB.ProcVertexBuffer.Num());
	int32 ThinVertices = 0;
	int32 FullVertices = 0;
	for (int32 Index = 0; Index < SectionA.ProcVertexBuffer.Num(); ++Index)
	{
		TestEqual(TEXT("rebased Thin channel matches"), SectionA.ProcVertexBuffer[Index].Color.B, SectionB.ProcVertexBuffer[Index].Color.B);
		if (SectionA.ProcVertexBuffer[Index].Color.B > 20) { ++ThinVertices; }
		if (SectionA.ProcVertexBuffer[Index].Color.B < 20) { ++FullVertices; }
	}
	TestTrue(TEXT("mild roof mixes bare/thin and snow-covered patches"), ThinVertices > 0 && FullVertices > 0);

	// Full winter (affinity >= 0.60) is bit-identical whether bMildBreakup is on or off.
	AcWinterRoofSnowMesh::FSettings FullWinterOff = Mild;
	FullWinterOff.Affinity = 0.85f;
	FullWinterOff.bMildBreakup = false;
	AcWinterRoofSnowMesh::FSettings FullWinterOn = FullWinterOff;
	FullWinterOn.bMildBreakup = true;
	FProcMeshSection FullOffSection;
	FProcMeshSection FullOnSection;
	TestTrue(TEXT("full-winter off builds"), AcWinterRoofSnowMesh::Build(Roof, FullWinterOff, FullOffSection));
	TestTrue(TEXT("full-winter on builds"), AcWinterRoofSnowMesh::Build(Roof, FullWinterOn, FullOnSection));
	TestEqual(TEXT("full-winter vertex count unchanged"), FullOnSection.ProcVertexBuffer.Num(), FullOffSection.ProcVertexBuffer.Num());
	int32 FullWinterMismatch = 0;
	for (int32 Index = 0; Index < FMath::Min(FullOnSection.ProcVertexBuffer.Num(), FullOffSection.ProcVertexBuffer.Num()); ++Index)
	{
		if (FullOnSection.ProcVertexBuffer[Index].Color != FullOffSection.ProcVertexBuffer[Index].Color ||
			!FullOnSection.ProcVertexBuffer[Index].Position.Equals(FullOffSection.ProcVertexBuffer[Index].Position, 1.0e-4))
		{
			++FullWinterMismatch;
		}
	}
	TestEqual(TEXT("full-winter roof is unchanged by mild breakup"), FullWinterMismatch, 0);

	// Balcony/ledge finish (CapEdge 0.55, CapAmount 0.72, CapSlope 0.80..0.95) stays bare at mild affinity 0.27.
	TArray<AcWinterRoofSnowMesh::FTriangle> Balcony;
	Balcony.Add({{-300, -200, 120}, {300, -200, 120}, {300, 200, 120}, true, false, 0.55f, 0.72f, FVector2f(0.80f, 0.95f)});
	Balcony.Add({{-300, -200, 120}, {300, 200, 120}, {-300, 200, 120}, true, false, 0.55f, 0.72f, FVector2f(0.80f, 0.95f)});
	FProcMeshSection BalconySection;
	TestFalse(TEXT("mild balcony ledge holds no slab"), AcWinterRoofSnowMesh::Build(Balcony, Mild, BalconySection));

	// Bare band (affinity <= 0) builds no slab with mild breakup on or off.
	AcWinterRoofSnowMesh::FSettings Bare = Mild;
	Bare.Affinity = 0.0f;
	FProcMeshSection BareSection;
	TestFalse(TEXT("bare band builds no slab"), AcWinterRoofSnowMesh::Build(Roof, Bare, BareSection));

	// Narrow ridge slivers (~20 cm wide) and small isolated lumps (~40x40 cm) are pruned in mild mode (#9688).
	TArray<AcWinterRoofSnowMesh::FTriangle> SliverAndLump;
	AddRoofSnowQuad(SliverAndLump, {-300, -10, 400}, {300, -10, 400}, {300, 10, 400}, {-300, 10, 400});
	AddRoofSnowQuad(SliverAndLump, {-20, 100, 320}, {20, 100, 320}, {20, 140, 320}, {-20, 140, 320});
	FProcMeshSection SliverSection;
	TestFalse(TEXT("mild mode prunes narrow ridge threads and small isolated lumps"),
		AcWinterRoofSnowMesh::Build(SliverAndLump, Mild, SliverSection));

	// Every distinct WinterCapEdge profile exposed by winter_cap_graph.py is readable directly from the saved
	// master materials (single source of truth; no second table in C++).
	struct FCapProfileCheck
	{
		const TCHAR* AssetPath;
		float ExpectedEdge;
		float ExpectedAmount;
		float ExpectedSlopeMin;
		float ExpectedSlopeMax;
		bool bExpectRoofParam;
	};
	const FCapProfileCheck ProfileChecks[] = {
		{TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/M_Roof.M_Roof"), 0.24f, 1.00f, 0.20f, 0.48f, true},
		{TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/M_Roof.M_Roof"), 0.28f, 0.99f, 0.24f, 0.50f, true},
		{TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/M_Thatch.M_Thatch"), 0.20f, 0.98f, 0.22f, 0.48f, true},
		{TEXT("/Game/Mattekar/Rendition/WorldArt/SharedFortifications/M_fort_0.M_fort_0"), 0.55f, 0.90f, 0.80f, 0.95f, true},
		{TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/M_Balcony.M_Balcony"), 0.55f, 0.72f, 0.80f, 0.95f, false},
	};
	for (const FCapProfileCheck& Check : ProfileChecks)
	{
		UMaterialInterface* Mat = LoadObject<UMaterialInterface>(nullptr, Check.AssetPath);
		if (!TestNotNull(FString::Printf(TEXT("load capped master %s"), Check.AssetPath), Mat)) { continue; }
		float Edge = -1.0f, Amount = -1.0f, SlopeMin = -1.0f, SlopeMax = -1.0f, MinDepth = -1.0f;
		TestTrue(FString::Printf(TEXT("%s exposes WinterCapEdge"), Check.AssetPath),
			Mat->GetScalarParameterValue(TEXT("WinterCapEdge"), Edge));
		TestTrue(FString::Printf(TEXT("%s exposes WinterCapAmount"), Check.AssetPath),
			Mat->GetScalarParameterValue(TEXT("WinterCapAmount"), Amount));
		TestTrue(FString::Printf(TEXT("%s exposes WinterCapSlopeMin"), Check.AssetPath),
			Mat->GetScalarParameterValue(TEXT("WinterCapSlopeMin"), SlopeMin));
		TestTrue(FString::Printf(TEXT("%s exposes WinterCapSlopeMax"), Check.AssetPath),
			Mat->GetScalarParameterValue(TEXT("WinterCapSlopeMax"), SlopeMax));
		TestTrue(FString::Printf(TEXT("%s edge=%.2f"), Check.AssetPath, Edge), FMath::IsNearlyEqual(Edge, Check.ExpectedEdge, 1.0e-3f));
		TestTrue(FString::Printf(TEXT("%s amount=%.2f"), Check.AssetPath, Amount), FMath::IsNearlyEqual(Amount, Check.ExpectedAmount, 1.0e-3f));
		TestTrue(FString::Printf(TEXT("%s slopeMin=%.2f"), Check.AssetPath, SlopeMin), FMath::IsNearlyEqual(SlopeMin, Check.ExpectedSlopeMin, 1.0e-3f));
		TestTrue(FString::Printf(TEXT("%s slopeMax=%.2f"), Check.AssetPath, SlopeMax), FMath::IsNearlyEqual(SlopeMax, Check.ExpectedSlopeMax, 1.0e-3f));
		const bool bHasRoofParam = Mat->GetScalarParameterValue(TEXT("WinterRoofMinDepth"), MinDepth);
		TestEqual(FString::Printf(TEXT("%s WinterRoofMinDepth presence"), Check.AssetPath), bHasRoofParam, Check.bExpectRoofParam);

		// Verify Build accepts each profile's exact parameters cleanly in the mild band.
		if (Check.bExpectRoofParam)
		{
			TArray<AcWinterRoofSnowMesh::FTriangle> ProfileRoof;
			const float PeakZ = Check.ExpectedSlopeMin > 0.5f ? 320.0f : 560.0f;
			ProfileRoof.Add({{-600, -400, 300}, {600, -400, 300}, {600, 0, PeakZ}, true, false, Edge, Amount, FVector2f(SlopeMin, SlopeMax)});
			ProfileRoof.Add({{-600, -400, 300}, {600, 0, PeakZ}, {-600, 0, PeakZ}, true, false, Edge, Amount, FVector2f(SlopeMin, SlopeMax)});
			ProfileRoof.Add({{-600, 0, PeakZ}, {600, 0, PeakZ}, {600, 400, 300}, true, false, Edge, Amount, FVector2f(SlopeMin, SlopeMax)});
			ProfileRoof.Add({{-600, 0, PeakZ}, {600, 400, 300}, {-600, 400, 300}, true, false, Edge, Amount, FVector2f(SlopeMin, SlopeMax)});
			AcWinterRoofSnowMesh::FSettings ProfileSettings = Mild;
			ProfileSettings.Affinity = Check.ExpectedEdge > 0.40f ? 0.42f : 0.32f;
			FProcMeshSection ProfileSection;
			TestTrue(FString::Printf(TEXT("mild roof builds for %s (edge=%.2f)"), Check.AssetPath, Edge),
				AcWinterRoofSnowMesh::Build(ProfileRoof, ProfileSettings, ProfileSection));
		}
	}

	// Regression (#9688): an overhanging upper roof above a lower annex or step must never pull a
	// lower-level boundary vertex up to the upper cornice during SmoothMildBoundary.
	{
		TArray<AcWinterRoofSnowMesh::FTriangle> Overhang;
		// Upper cornice roof at Z = 450 (X in [-300, 300], Y in [-200, 200])
		AddRoofSnowQuad(Overhang, {-300, -200, 450}, {300, -200, 450}, {300, 200, 450}, {-300, 200, 450});
		// Lower annex / entrance platform at Z = 50 extending right under the Y = 200 cornice edge
		AddRoofSnowQuad(Overhang, {-300, 180, 50}, {300, 180, 50}, {300, 480, 50}, {-300, 480, 50});
		AcWinterRoofSnowMesh::FSettings HighMild = Mild;
		HighMild.Affinity = 0.50f;
		FProcMeshSection OverhangSection;
		TestTrue(TEXT("overhanging mild roof builds"), AcWinterRoofSnowMesh::Build(Overhang, HighMild, OverhangSection));
		double MaxTriZSpan = 0.0;
		for (int32 Index = 0; Index + 2 < OverhangSection.ProcIndexBuffer.Num(); Index += 3)
		{
			const double Z0 = OverhangSection.ProcVertexBuffer[OverhangSection.ProcIndexBuffer[Index]].Position.Z;
			const double Z1 = OverhangSection.ProcVertexBuffer[OverhangSection.ProcIndexBuffer[Index + 1]].Position.Z;
			const double Z2 = OverhangSection.ProcVertexBuffer[OverhangSection.ProcIndexBuffer[Index + 2]].Position.Z;
			MaxTriZSpan = FMath::Max(MaxTriZSpan, FMath::Max3(Z0, Z1, Z2) - FMath::Min3(Z0, Z1, Z2));
		}
		TestTrue(FString::Printf(TEXT("no vertical spike bridges overhanging roof levels (max triangle Z span %.1f cm)"), MaxTriZSpan),
			MaxTriZSpan < 80.0);
	}

	// Regression (#9688): MildEaveProfile preserves the full-cover cornice (EdgeThin == 0) unchanged,
	// tapering only as the eave itself breaks up toward bare roof (EdgeThin -> ThinColor).
	{
		float Radius = 14.0f;
		float Hang = 11.0f;
		AcWinterSnow::MildEaveProfile(0, 0.55f, Radius, Hang);
		TestTrue(TEXT("full-cover eave keeps full radius"), FMath::IsNearlyEqual(Radius, 14.0f, 1.0e-3f));
		TestTrue(TEXT("full-cover eave keeps full hang"), FMath::IsNearlyEqual(Hang, 11.0f, 1.0e-3f));
		float BareRadius = 14.0f;
		float BareHang = 11.0f;
		AcWinterSnow::MildEaveProfile(static_cast<uint8>(AcWinterRoofSnowMesh::ThinColor), 1.0f, BareRadius, BareHang);
		TestTrue(TEXT("bare mild eave tapers radius to zero"), FMath::IsNearlyEqual(BareRadius, 0.0f, 1.0e-3f));
		TestTrue(TEXT("bare mild eave tapers hang to zero"), FMath::IsNearlyEqual(BareHang, 0.0f, 1.0e-3f));
	}

	// Regression (#9688): interior bare-patch holes on mild thatch feather Thin to ThinColor on ALL sides
	// (upper, side, and lower) so DeckMask frays every edge and hides interior vertical cornice skirts.
	{
		TArray<AcWinterRoofSnowMesh::FTriangle> ThatchPitch;
		// Continuous sloped thatch pitch (CapEdge=0.20) with a steep bare patch in the middle.
		auto AddThatch = [&](FVector3f A, FVector3f B, FVector3f C, FVector3f D)
		{
			ThatchPitch.Add({A, B, C, true, false, 0.20f, 0.98f, FVector2f(0.10f, 0.36f)});
			ThatchPitch.Add({A, C, D, true, false, 0.20f, 0.98f, FVector2f(0.10f, 0.36f)});
		};
		AddThatch({-600, -400, 300}, {600, -400, 300}, {600, 400, 560}, {-600, 400, 560});
		AcWinterRoofSnowMesh::FSettings ThatchMild = Mild;
		ThatchMild.Affinity = 0.265f;
		ThatchMild.PlacementToWorld = FTransform(FVector(12000.0, -4500.0, 0.0));
		FProcMeshSection ThatchSection;
		if (TestTrue(TEXT("mild thatch pitch builds with bare patch"),
			AcWinterRoofSnowMesh::Build(ThatchPitch, ThatchMild, ThatchSection)))
		{
			int32 InteriorSkirtVerts = 0;
			int32 FeatheredInteriorVerts = 0;
			for (const FProcMeshVertex& V : ThatchSection.ProcVertexBuffer)
			{
				const bool bInteriorXY = FMath::Abs(V.Position.X) < 420.0 && FMath::Abs(V.Position.Y) < 260.0;
				if (bInteriorXY && V.Color.G > 128)
				{
					++InteriorSkirtVerts;
					if (V.Color.B >= 95) { ++FeatheredInteriorVerts; }
				}
			}
			TestTrue(FString::Printf(TEXT("mild thatch interior hole edges feather for DeckMask (%d/%d)"),
				FeatheredInteriorVerts, InteriorSkirtVerts),
				InteriorSkirtVerts == 0 || FeatheredInteriorVerts == InteriorSkirtVerts);
		}
	}

	// Regression (#9688): a capped remastered building whose dressing subcomponent lacks CPU access falls back
	// to the DAT shell with bBuiltMildBreakup kept in sync with ShouldUseMildRoofBreakup so Tick never loops.
	{
		UMaterialInterface* ThatchMat = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/M_Thatch.M_Thatch"));
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		if (TestNotNull(TEXT("thatch master"), ThatchMat) && TestNotNull(TEXT("cube mesh"), Cube) &&
			TestNotNull(TEXT("proxy test world"), World))
		{
			ON_SCOPE_EXIT { World->DestroyWorld(false); };
			UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
			UAcWinterRoofSnow* Snow = NewObject<UAcWinterRoofSnow>(Streamer);
			AActor* Actor = World->SpawnActor<AActor>();
			UStaticMesh* NoCpuMesh = DuplicateObject(Cube, GetTransientPackage());
			NoCpuMesh->bAllowCPUAccess = false;
			UStaticMeshComponent* ShellRoot = NewObject<UStaticMeshComponent>(Actor);
			Actor->SetRootComponent(ShellRoot);
			ShellRoot->SetStaticMesh(NoCpuMesh);
			ShellRoot->SetHiddenInGame(true);
			ShellRoot->RegisterComponent();
			UStaticMeshComponent* Dress = NewObject<UStaticMeshComponent>(Actor);
			Dress->SetupAttachment(ShellRoot);
			Dress->SetStaticMesh(NoCpuMesh);
			Dress->SetMaterial(0, ThatchMat);
			Dress->RegisterComponent();

			UAcWinterRoofSnow::FPlacement& Placement = Snow->Placements.Add(1);
			Placement.Actor = Actor;
			Placement.Affinity = 0.35f;
			Placement.RangeCm = 13000.0f;
			Snow->Start(1, Placement);
			TestTrue(TEXT("proxy fallback sets bBuiltMildBreakup"), Placement.bBuiltMildBreakup);
			TestEqual(TEXT("unreadable shell settles cleanly to Bare"), Placement.State, UAcWinterRoofSnow::EState::Bare);
			Snow->Tick(1.0f, 10.0, Actor->GetActorLocation());
			TestEqual(TEXT("next tick does not re-queue a Bare capped proxy placement"),
				Placement.State, UAcWinterRoofSnow::EState::Bare);
		}
	}

	return true;
}

#endif
