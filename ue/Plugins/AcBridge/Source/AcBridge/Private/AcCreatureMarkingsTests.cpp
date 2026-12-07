#include "AcCreatureMarkings.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureMarkingsTest,
	"AcBridge.CreaturePilot.Markings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static FAcMarkingTriangle AcMarkingTestTriangle(float Z, int32 Part, int32 Slot)
{
	// The unit square's lower-left half in the XY plane, its UVs equal to its X and Y.
	FAcMarkingTriangle Triangle;
	Triangle.A = FVector3f(0.0f, 0.0f, Z);
	Triangle.B = FVector3f(1.0f, 0.0f, Z);
	Triangle.C = FVector3f(0.0f, 1.0f, Z);
	Triangle.UvA = FVector2f(0.0f, 0.0f);
	Triangle.UvB = FVector2f(1.0f, 0.0f);
	Triangle.UvC = FVector2f(0.0f, 1.0f);
	Triangle.Part = Part;
	Triangle.Slot = Slot;
	return Triangle;
}

bool FAcCreatureMarkingsTest::RunTest(const FString& Parameters)
{
	// Part 0's Local triangle lies nearer the authored surface than part 1's, but the authored
	// triangle rides part 1, so its texels take part 1's paint.
	const TArray<FAcMarkingTriangle> Local = {AcMarkingTestTriangle(0.04f, 0, 0), AcMarkingTestTriangle(0.1f, 1, 1)};
	const FAcCreatureMarkingMap Map = AcBuildCreatureMarkingMap({AcMarkingTestTriangle(0.05f, 1, INDEX_NONE)}, Local, 16);
	TestEqual(TEXT("the map covers the requested texels"), Map.Slots.Num(), 16 * 16);
	const int32 Inside = 2 * 16 + 3;   // row 2 (V), column 3 (U): inside the lower-left half
	TestEqual(TEXT("an authored texel takes the Local triangle of its own part"), static_cast<int32>(Map.Slots[Inside]), 1);
	TestTrue(TEXT("its Local UV is the matching point"), Map.Uvs[Inside].Equals(FVector2f(3.5f / 16.0f, 2.5f / 16.0f), 0.001f));
	TestEqual(TEXT("texels far past the authored chart stay empty"), static_cast<int32>(Map.Slots[15 * 16 + 15]),
		static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("a chart grows a texel past its edge"), Map.Slots[9 * 16 + 8] != INDEX_NONE);
	// An authored part twice as tall as its Local part (a longer snout and jaw under the same eyes) keeps its
	// heights: a point takes the Local paint at its own height, so the band under retail's eyes stays under
	// the authored eyes rather than sliding down to the mouth with a stretched part.
	auto Upright = [](const FAcMarkingTriangle& Flat, float Y, float Height)
	{
		// The flat triangle stood up in the XZ plane at depth Y, Height tall; UVs unchanged.
		FAcMarkingTriangle Out = Flat;
		for (FVector3f* Corner : {&Out.A, &Out.B, &Out.C}) { *Corner = FVector3f(Corner->X, Y, Corner->Y * Height); }
		return Out;
	};
	const FAcMarkingTriangle Retail = Upright(AcMarkingTestTriangle(0.0f, 1, 1), 0.1f, 1.0f);
	const FAcCreatureMarkingMap Taller = AcBuildCreatureMarkingMap({Upright(AcMarkingTestTriangle(0.0f, 1, INDEX_NONE), 0.05f, 2.0f)},
		{Retail}, 16);
	const int32 Up = 1 * 16 + 11;   // u = 0.72, v = 0.09: authored height 0.19, so 0.19 up the Local part too
	TestTrue(*FString::Printf(TEXT("a taller authored part takes paint at its own height (%s)"), *Taller.Uvs[Up].ToString()),
		Taller.Uvs[Up].Equals(FVector2f(11.5f / 16.0f, 3.0f / 16.0f), 0.001f));
	// A part's mark shift reads its paint that much higher: a texel at height 0.19 takes the Local paint at 0.44.
	const FAcCreatureMarkingMap Shifted = AcBuildCreatureMarkingMap({Upright(AcMarkingTestTriangle(0.0f, 1, INDEX_NONE), 0.05f, 2.0f)},
		{Retail}, 16, TMap<int32, float>{{1, 0.25f}});
	const int32 LowTexel = 1 * 16 + 3;   // u = 0.22, v = 0.09
	TestTrue(*FString::Printf(TEXT("a shifted part reads its paint higher (%s)"), *Shifted.Uvs[LowTexel].ToString()),
		Shifted.Uvs[LowTexel].Equals(FVector2f(3.5f / 16.0f, 3.0f / 16.0f + 0.25f), 0.001f));
	const FAcCreatureMarkingMap Orphan = AcBuildCreatureMarkingMap({AcMarkingTestTriangle(0.05f, 5, INDEX_NONE)}, Local, 16);
	TestEqual(TEXT("a part with no Local triangles takes the nearest of any"), static_cast<int32>(Orphan.Slots[Inside]), 0);
	TestTrue(TEXT("nothing to project onto builds nothing"), AcBuildCreatureMarkingMap({AcMarkingTestTriangle(0.0f, 0, 0)}, {}, 16).IsEmpty());

	// Slot 0 is a mark (index 100) left and plain skin (index 1500) right; slot 1 is all skin.
	FAcRuntimePaletteIndexMap Painted;
	Painted.Width = 2; Painted.Height = 1;
	Painted.Indices = {100, 1500};
	FAcRuntimePaletteIndexMap Plain;
	Plain.Width = 1; Plain.Height = 1;
	Plain.Indices = {1500};
	TArray<uint32> Colors;
	Colors.Init(0xFF404040u, 2048);
	Colors[100] = 0xFF808080u;   // a mid-grey mark
	FAcCreatureMarkingMap Probe;
	Probe.Size = 2;
	Probe.Slots = {0, 0, 1, INDEX_NONE};
	// The left retail texel's centre, the boundary between the two, and anywhere on the plain slot.
	Probe.Uvs = {FVector2f(0.25f, 0.5f), FVector2f(0.5f, 0.5f), FVector2f(0.5f, 0.5f), FVector2f::ZeroVector};
	const TArray<FAcMarkingSlotPaint> Slots = {{&Painted, Colors, false}, {&Plain, Colors, false}};
	const TArray<TRange<int32>> Marks = {TRange<int32>(TRangeBound<int32>::Inclusive(96), TRangeBound<int32>::Exclusive(256))};
	TArray<FColor> Pixels;
	TestTrue(TEXT("a marked variant paints"), AcComposeCreatureMarkings(Probe, Slots, Marks, 1.0f, Pixels));
	TestEqual(TEXT("a texel on a mark is opaque"), static_cast<int32>(Pixels[0].A), 255);
	TestEqual(TEXT("in the mark's colour"), Pixels[0].R, static_cast<uint8>(0x80));
	TestTrue(TEXT("half a mark draws half covered"), FMath::Abs(static_cast<int32>(Pixels[1].A) - 128) <= 1);
	TestEqual(TEXT("plain skin draws no mark"), static_cast<int32>(Pixels[2].A), 0);
	TestEqual(TEXT("an empty texel draws no mark"), static_cast<int32>(Pixels[3].A), 0);
	AcComposeCreatureMarkings(Probe, Slots, Marks, 2.0f, Pixels);
	TestTrue(TEXT("brightness lifts the mark into the authored exposure"), Pixels[0].R > 0x80);
	TestFalse(TEXT("no marks, no overlay"), AcComposeCreatureMarkings(Probe, Slots, {}, 1.0f, Pixels));
	const TArray<FAcMarkingSlotPaint> Unpainted = {{&Plain, Colors, false}, {&Plain, Colors, false}};
	TestFalse(TEXT("a variant that paints no mark range draws nothing"), AcComposeCreatureMarkings(Probe, Unpainted, Marks, 1.0f, Pixels));
	FAcRuntimePaletteIndexMap Keyed;
	Keyed.Width = 1; Keyed.Height = 1;
	Keyed.Indices = {3};
	const TArray<TRange<int32>> Low = {TRange<int32>(TRangeBound<int32>::Inclusive(0), TRangeBound<int32>::Exclusive(8))};
	const TArray<FAcMarkingSlotPaint> Clipped = {{&Keyed, Colors, true}, {&Keyed, Colors, true}};
	TestFalse(TEXT("a clip map's key indices are transparent, never marks"), AcComposeCreatureMarkings(Probe, Clipped, Low, 1.0f, Pixels));
	return true;
}
#endif
