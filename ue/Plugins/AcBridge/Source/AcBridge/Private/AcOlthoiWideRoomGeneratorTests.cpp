#if WITH_DEV_AUTOMATION_TESTS

#include "AcOlthoiWideRoomGenerator.h"
#include "AcOlthoiWideRoomGeneratorLod.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorPack.h"
#include "AcOlthoiWideRoomGeneratorPatch.h"
#include "AcOlthoiWideRoomRecipe.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// The test lambdas mirror Python arithmetic, so they keep its rounding too.
#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

// Every expected value below was computed with CPython 3.14 running the tools/world_art and
// ue/Tools functions these ports reproduce; the comparisons are exact.
static bool TestExact(FAutomationTestBase& Test, const TCHAR* What, double Actual, double Expected)
{
	if (Actual == Expected) { return true; }
	Test.AddError(FString::Printf(TEXT("%s: %.17g, expected %.17g"), What, Actual, Expected));
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorPythonNumericsTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.PythonNumerics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorPythonNumericsTest::RunTest(const FString&)
{
	using namespace AcOlthoiGeneratorMath;
	FPythonRandom Random(3931);
	const double Expected[] = {0.7402621116420803, 0.06971171271044185, 0.21853059289439003, 0.34201528005327353};
	for (const double Value : Expected) { TestExact(*this, TEXT("random.Random(3931).random()"), Random.Random(), Value); }
	FPythonRandom Wide((1ull << 40) + 5);
	TestExact(*this, TEXT("a two-word seed keys init_by_array"), Wide.Random(), 0.5043802970418443);
	TestExact(*this, TEXT("and continues the same stream"), Wide.Random(), 0.2686044399723282);

	const double Cancelling[] = {1e16, 1.0, -1e16};
	TestExact(*this, TEXT("sum() compensates"), Sum(Cancelling), 1.0);
	const double Tenths[] = {.1, .1, .1, .1, .1, .1, .1, .1, .1, .1};
	TestExact(*this, TEXT("sum() of ten tenths"), Sum(Tenths), 1.0);
	const double Residue[] = {.1, .2, .3, -.6};
	TestExact(*this, TEXT("sum() keeps the residue"), Sum(Residue), 2.7755575615628914e-17);
	TestExact(*this, TEXT("math.dist"), Distance3(FVector(1e-3, 2.5, 7.25), FVector(3.3, -4.1, 1e2)), 93.04303252259139);
	const double Tiny[] = {3e-310, 4e-310};
	TestExact(*this, TEXT("math.hypot of subnormals"), Hypot(Tiny), 5e-310);
	TestExact(*this, TEXT("-1e-20 % 1 rounds up to 1"), Modulo(-1e-20, 1), 1.0);
	TestExact(*this, TEXT("-0.25 % 1"), Modulo(-.25, 1), .75);
	TestEqual(TEXT("round() ties to even on the exact value"), RoundKey(0.0078125, 6), FString(TEXT("0.007812")));
	TestEqual(TEXT("round() keys -0.0 as 0.0"), RoundKey(-1e-9, 6), FString(TEXT("0.000000")));
	TestEqual(TEXT("round() of a positive value"), RoundKey(123.4567895, 6), FString(TEXT("123.456789")));
	return true;
}

static TArray<AcOlthoiWideRoomGenerator::FTriangle> GridTriangles(int32 Cells, double Spacing, TFunctionRef<double(int32, int32)> Height)
{
	TArray<AcOlthoiWideRoomGenerator::FTriangle> Result;
	for (int32 I = 0; I < Cells; ++I)
	{
		for (int32 J = 0; J < Cells; ++J)
		{
			const FVector A(I * Spacing, J * Spacing, Height(I, J));
			const FVector B((I + 1) * Spacing, J * Spacing, Height(I + 1, J));
			const FVector C(I * Spacing, (J + 1) * Spacing, Height(I, J + 1));
			const FVector D((I + 1) * Spacing, (J + 1) * Spacing, Height(I + 1, J + 1));
			Result.Add({A, B, C});
			Result.Add({B, D, C});
		}
	}
	return Result;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorLodTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.SurfaceMove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorLodTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	const TArray<FTriangle> Fine = GridTriangles(4, 100., [](int32 I, int32 J) { return ((I * 7 + J * 3) % 5) * 1.5; });
	const TArray<FTriangle> Coarse = GridTriangles(1, 400., [](int32, int32) { return 3.0; });
	double Move = 0.0;
	TestTrue(TEXT("both levels have faces"), SurfaceMove(Fine, Coarse, Move));
	TestExact(*this, TEXT("lod_budget.surface_move (MT19937 seed 3931, 1500 samples)"), Move, 2.3647536850776856);
	TestFalse(TEXT("an empty level is an error"), SurfaceMove(Fine, {}, Move));
	const double Moves[] = {5.0, 9.0, 30.0};
	const TArray<double> Swaps = SwapDistances(Moves);
	if (TestEqual(TEXT("one swap per reduction"), Swaps.Num(), 3))
	{
		TestExact(*this, TEXT("first swap"), Swaps[0], 3683.1695422990097);
		TestExact(*this, TEXT("second swap"), Swaps[1], 6629.705176138217);
		TestExact(*this, TEXT("third swap"), Swaps[2], 22099.017253794056);
	}
	const double Small[] = {2.3647536850776856, 2.3647536850776856, .5};
	TestTrue(TEXT("small moves keep the dungeon floors"), SwapDistances(Small) == TArray<double>({2500.0, 6000.0, 15000.0}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorPatchTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.PatchFit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorPatchTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	const TArray<FVector2D> Clipped = Clip({FVector2D(.5, .5), FVector2D(1.5, .5), FVector2D(1.5, 1.5), FVector2D(.5, 1.5)},
		{FVector2D(0, 0), FVector2D(2, 0), FVector2D(0, 2)});
	TestTrue(TEXT("fit.clip keeps its coincident cut points"), Clipped == TArray<FVector2D>({FVector2D(.5, .5), FVector2D(1.5, .5),
		FVector2D(1.5, .5), FVector2D(.5, 1.5), FVector2D(.5, 1.5)}));

	FRow Row;
	Row.Cell = 0x01000100;
	Row.Surfaces = {GroundFinish};
	Row.Position = FVector(12.5, -33.25, 4.0);
	Row.Rotation = {0.955336489125606, 0.0, 0.0, 0.29552020666133955}; // cos(.3), sin(.3)
	FAcEnvCellPatch& Native = Row.Patches.AddDefaulted_GetRef();
	Native.Normal = FVector(0.0, .6, .8);
	Native.Distance = .35f; // the export's float32, which Python holds as the same double
	Native.Outline = {FVector2D(-.6, -.5), FVector2D(.7, -.55), FVector2D(.9, .3), FVector2D(.1, .8), FVector2D(-.7, .4)};
	TArray<FPatch> Patches;
	FString Error;
	if (!TestTrue(TEXT("fit.describe accepts a convex hive patch"), Describe({Row}, {}, Patches, Error)) ||
		!TestEqual(TEXT("one patch"), Patches.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("frame U"), Patches[0].U == FVector(-1.0, 0.0, 0.0));
	const FMesh Mesh = Build(Patches[0], 25., [](ERole, double U, double V) { return .5 + .25 * U - .125 * V; },
		{true, false, true, false, true});
	TestEqual(TEXT("fit.build vertices"), Mesh.Vertices.Num(), 53);
	TestEqual(TEXT("fit.build indices"), Mesh.Triangles.Num(), 234);
	// FNV-1a 64 over every vertex's nine float64 values, then the int32 indices, as Python packs them.
	uint64 Hash = 0xcbf29ce484222325ull;
	const auto Feed = [&Hash](const void* Data, int32 Size)
	{
		for (int32 Index = 0; Index < Size; ++Index)
		{
			Hash ^= static_cast<const uint8*>(Data)[Index];
			Hash *= 0x100000001b3ull;
		}
	};
	for (int32 Index = 0; Index < Mesh.Vertices.Num(); ++Index)
	{
		const double Values[9] = {Mesh.Vertices[Index].X, Mesh.Vertices[Index].Y, Mesh.Vertices[Index].Z, Mesh.Uvs[Index].X,
			Mesh.Uvs[Index].Y, Mesh.Colors[Index].X, Mesh.Colors[Index].Y, Mesh.Colors[Index].Z, Mesh.Colors[Index].W};
		Feed(Values, sizeof(Values));
	}
	Feed(Mesh.Triangles.GetData(), Mesh.Triangles.Num() * sizeof(int32));
	TestEqual(TEXT("fit.build is bit-identical to Python"), FString::Printf(TEXT("%016llx"), Hash), FString(TEXT("6ab1c3868552f5f7")));
	if (Patches[0].WorldOutline.Num() == 5 && Mesh.Vertices.Num() > 0)
	{
		const FVector& Corner = Patches[0].WorldOutline[0];
		TestExact(*this, TEXT("first world corner x"), Corner.X, 1265.0769462194153);
		TestExact(*this, TEXT("first world corner y"), Corner.Y, -3240.7759793819705);
		TestExact(*this, TEXT("first world corner z"), Corner.Z, 397.99999952316284);
		TestExact(*this, TEXT("first vertex y"), Mesh.Vertices[0].Y, -61.72769195006445);
		TestExact(*this, TEXT("first vertex z"), Mesh.Vertices[0].Z, -1.6707697076063845);
		TestExact(*this, TEXT("first uv u"), Mesh.Uvs[0].X, 0.18883284641552844);
		TestExact(*this, TEXT("first uv v"), Mesh.Uvs[0].Y, -0.17943848434683574);
		TestExact(*this, TEXT("first relief sample"), Mesh.Colors[0].X, 0.19463802214723658);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorReliefTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.Relief",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorReliefTest::RunTest(const FString&)
{
	FAcOlthoiWideRoomRecipe::FRelief Relief;
	Relief.Width = 3;
	Relief.Height = 2;
	Relief.Green = {10, 200, 30, 40, 250, 60};
	TestExact(*this, TEXT("bilinear inside"), Relief.Sample(.3, .7), 0.6015686274509803);
	TestExact(*this, TEXT("wraps both axes"), Relief.Sample(-.2, 1.4), 0.4439215686274509);
	TestExact(*this, TEXT("clamps at the last texel"), Relief.Sample(.999999, 0.), 0.11764839215686279);
	TestExact(*this, TEXT("a tiny negative U wraps to the far edge"), Relief.Sample(-1e-20, .5), 0.1764705882352941);
	TestExact(*this, TEXT("whole repeats drop out"), Relief.Sample(2.6, -3.75), 0.6960784313725489);

	FAcOlthoiWideRoomRecipe Recipe;
	if (!Recipe.Load(FAcOlthoiWideRoomRecipe::DefaultPath()))
	{
		AddWarning(TEXT("No recipe payload in this checkout; run python -m tools.world_art.olthoi_recipe_payload"));
		return true;
	}
	const TSharedPtr<const FAcOlthoiWideRoomRecipe::FRelief> Wall = Recipe.FindRelief(TEXT("relief/wall"));
	TestTrue(TEXT("the payload's wall relief is 2048 x 1280"), Wall && Wall->Width == 2048 && Wall->Height == 1280);
	const TSharedPtr<const TArray<FAcOlthoiWideRoomRecipe::FLevel>> Back = Recipe.FindLevels(TEXT("mesh/wall_back"));
	TestTrue(TEXT("authored wall skins carry four levels"), Back && Back->Num() == 4 && (*Back)[0].Contains(TEXT("vertices")));
	const TSharedPtr<const TArray<double>> Swaps = Recipe.FindDoubles(TEXT("swaps/wall_back"));
	TestTrue(TEXT("precomputed skin swaps"), Swaps && Swaps->Num() == 3);
	TestTrue(TEXT("profiles are JSON text"), Recipe.FindJson(TEXT("json/network")).IsValid());
	TestFalse(TEXT("a section is typed"), Recipe.FindLevels(TEXT("relief/wall")).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorEncodeLevelsTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.EncodeLevels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorEncodeLevelsTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	FMesh Level;
	Level.Vertices = {FVector(0, 0, 0), FVector(100, 0, 0), FVector(0, 100, 0)};
	Level.Triangles = {0, 2, 1};
	Level.Uvs = {FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1)};
	Level.Colors = {FVector4(.2, .3, .4, 1), FVector4(.2, .3, .4, 1), FVector4(.2, .3, .4, 1)};
	TArray<uint8> Bytes;
	TestTrue(TEXT("four levels encode"), EncodeLevels({Level, Level, Level, Level}, Bytes));
	TArray<uint8> Wrong;
	TestFalse(TEXT("three levels do not"), EncodeLevels({Level, Level, Level}, Wrong));
	// The shared service builds the meshes from these bytes.
	TArray<FProcMeshSection> Levels;
	if (TestTrue(TEXT("the service decodes them"), AcDungeonGeneration::DecodeLevels(Bytes, Levels)))
	{
		TestEqual(TEXT("four sections"), Levels.Num(), 4);
		TestTrue(TEXT("winding kept"), Levels[0].ProcIndexBuffer == TArray<uint32>({0, 2, 1}));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorFitRoomsTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.FitRooms",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorFitRoomsTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	using FFit = TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>;
	FSHAHash A, B, C;
	A.Hash[0] = 1;
	B.Hash[0] = 2;
	C.Hash[0] = 3;
	FGenerationCache Session;
	const FFit Stored = Session.Add(B, MakeShared<FRoomFit, ESPMode::ThreadSafe>());
	// Jobs 0 and 2 share a key, job 1's room is already in the session: only jobs 0 and 3 fit, once each.
	const TArray<FSHAHash> Keys{A, B, A, C};
	TArray<int32> Calls;
	Calls.Init(0, Keys.Num());
	FCriticalSection Lock;
	TArray<bool> bFitted;
	const TArray<FFit> Fits = FitRooms(Session, Keys, [&Calls, &Lock](int32 Job)
	{
		{
			FScopeLock Guard(&Lock);
			++Calls[Job];
		}
		const TSharedPtr<FRoomFit, ESPMode::ThreadSafe> Fit = MakeShared<FRoomFit, ESPMode::ThreadSafe>();
		Fit->RowRecords = {Job};
		return FFit(Fit);
	}, &bFitted);
	TestEqual(TEXT("first A fitted once"), Calls[0], 1);
	TestEqual(TEXT("the stored room is not refitted"), Calls[1], 0);
	TestEqual(TEXT("a repeated key is not refitted"), Calls[2], 0);
	TestEqual(TEXT("C fitted once"), Calls[3], 1);
	if (!TestEqual(TEXT("one fit per job"), Fits.Num(), Keys.Num())) { return false; }
	TestTrue(TEXT("A's fit is job 0's"), Fits[0] && Fits[0]->RowRecords == TArray<int32>({0}));
	TestTrue(TEXT("a stored room is reused"), Fits[1] == Stored);
	TestTrue(TEXT("a repeated key shares the first job's room"), Fits[2] == Fits[0]);
	TestTrue(TEXT("C's fit is job 3's"), Fits[3] && Fits[3]->RowRecords == TArray<int32>({3}));
	TestTrue(TEXT("the fitted jobs are reported"), bFitted == TArray<bool>({true, false, false, true}));
	TestTrue(TEXT("the session keeps the new rooms"), Session.Find(A) == Fits[0] && Session.Find(C) == Fits[3]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorCopyObjectTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.CopyObject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorCopyObjectTest::RunTest(const FString&)
{
	// A parsed recipe shares one key set across its whole tree, and FJsonObject's copy constructor shares it too:
	// the parallel owner packing set fields on such copies from several workers and crashed the packaged game.
	TSharedPtr<FJsonObject> Recipe;
	if (!TestTrue(TEXT("the fixture parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(
		TEXT("{\"pieces\":[{\"name\":\"MouthA\",\"finish\":\"wall\",\"parameters\":{\"Glow\":1}}]}")), Recipe) && Recipe))
	{
		return false;
	}
	const FJsonObject& Piece = *Recipe->GetArrayField(TEXT("pieces"))[0]->AsObject();
	TestTrue(TEXT("a parsed tree shares its key set"), Piece.GetStringSet() && Piece.GetStringSet() == Recipe->GetStringSet());
	const TSharedPtr<FJsonObject> Copy = AcOlthoiWideRoomGenerator::CopyObject(Piece);
	Copy->SetStringField(TEXT("asset"), TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/SM_MouthA"));
	TestTrue(TEXT("the copy has a key set of its own"), Copy->GetStringSet() && Copy->GetStringSet() != Piece.GetStringSet());
	TestEqual(TEXT("the copy keeps the fields"), Copy->GetStringField(TEXT("finish")), FString(TEXT("wall")));
	TestTrue(TEXT("the copy is shallow, as dict(piece)"), Copy->GetObjectField(TEXT("parameters")) == Piece.GetObjectField(TEXT("parameters")));
	TestFalse(TEXT("the source is untouched"), Piece.HasField(TEXT("asset")));
	return true;
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif

#endif
