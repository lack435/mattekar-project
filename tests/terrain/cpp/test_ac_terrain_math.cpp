// Standalone (no-UE) test of Util/AcTerrainMath.h -- proves the EXTRACTED runtime helpers match the
// Python reference model. Compiles with any C++17 compiler; no engine required (STAGE T4 portable path).
//
//   Windows:  cl /std:c++17 /EHsc /I..\..\..\ue\Plugins\AcBridge\Source\AcBridge\Private ^
//                 test_ac_terrain_math.cpp && test_ac_terrain_math.exe ac_split_golden.txt
//   POSIX:    c++ -std=c++17 -I../../../ue/Plugins/AcBridge/Source/AcBridge/Private \
//                 test_ac_terrain_math.cpp -o t && ./t ac_split_golden.txt
//
// Argv[1] is the golden file (default: ac_split_golden.txt next to the binary). Exit 0 = all pass.

#include "Util/AcTerrainMath.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int g_fail = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::printf("FAIL: %s\n", msg); ++g_fail; } } while (0)
#define CHECK_NEAR(got, expect, eps, msg) CHECK(std::fabs((got) - (expect)) <= (eps), msg)

static void test_split_golden(const char* path)
{
	std::ifstream in(path);
	if (!in)
	{
		std::printf("FAIL: cannot open golden file %s\n", path);
		++g_fail;
		return;
	}
	std::string line;
	int rows = 0, mism = 0;
	while (std::getline(in, line))
	{
		if (line.empty()) continue;
		std::istringstream ss(line);
		int lbx, lby, cx, cy, expect;
		ss >> lbx >> lby >> cx >> cy >> expect;
		const bool got = AcTerrainMath::AcSplitDir(lbx, lby, cx, cy);
		if (static_cast<int>(got) != expect) ++mism;
		++rows;
	}
	std::printf("split golden: %d rows, %d mismatch\n", rows, mism);
	CHECK(rows > 0, "golden file had no rows");
	CHECK(mism == 0, "AcSplitDir disagrees with the Python model");
}

static void test_triangles()
{
	int t[6];
	// Split TRUE -> {LL,LR,TL,LR,TR,TL}
	AcTerrainMath::AcCellTriangles(true, 10, 11, 12, 13, t);
	CHECK(t[0] == 10 && t[1] == 11 && t[2] == 12 && t[3] == 11 && t[4] == 13 && t[5] == 12,
	      "AcCellTriangles split=true winding");
	// Split FALSE -> {LL,LR,TR,TL,LL,TR}
	AcTerrainMath::AcCellTriangles(false, 10, 11, 12, 13, t);
	CHECK(t[0] == 10 && t[1] == 11 && t[2] == 13 && t[3] == 12 && t[4] == 10 && t[5] == 13,
	      "AcCellTriangles split=false winding");
}

static void test_neighbor_vertex()
{
	int bx, by, vx, vy;
	// In range -> unchanged.
	AcTerrainMath::AcNeighborVertex(10, 20, 3, 4, 9, bx, by, vx, vy);
	CHECK(bx == 10 && by == 20 && vx == 3 && vy == 4, "AcNeighborVertex in-range");
	// GX = -1 -> previous block, vertex CellDim-1 = 7.
	AcTerrainMath::AcNeighborVertex(10, 20, -1, 4, 9, bx, by, vx, vy);
	CHECK(bx == 9 && by == 20 && vx == 7 && vy == 4, "AcNeighborVertex west wrap");
	// GY = 9 (== VertexDim) -> next block, vertex 1.
	AcTerrainMath::AcNeighborVertex(10, 20, 3, 9, 9, bx, by, vx, vy);
	CHECK(bx == 10 && by == 21 && vx == 3 && vy == 1, "AcNeighborVertex north wrap");
}

static void test_triangle_interpolation()
{
	// The opposite corner must not leak through the active source triangle.
	CHECK_NEAR(AcTerrainMath::AcTriangleInterpolate(true, 0.2f, 0.3f,
		0.0f, 1.0f, 2.0f, 100.0f), 0.8f, 1.0e-6f,
		"AcTriangleInterpolate split=true lower triangle");
	CHECK_NEAR(AcTerrainMath::AcTriangleInterpolate(false, 0.7f, 0.2f,
		0.0f, 1.0f, 100.0f, 2.0f), 0.9f, 1.0e-6f,
		"AcTriangleInterpolate split=false lower triangle");
	CHECK_NEAR(AcTerrainMath::AcTriangleInterpolate(true, 0.7f, 0.6f,
		100.0f, 1.0f, 2.0f, 3.0f), 1.9f, 1.0e-6f,
		"AcTriangleInterpolate split=true upper triangle");
	CHECK_NEAR(AcTerrainMath::AcTriangleInterpolate(false, 0.2f, 0.7f,
		0.0f, 100.0f, 2.0f, 3.0f), 1.6f, 1.0e-6f,
		"AcTriangleInterpolate split=false upper triangle");
}

static void test_puddle_slope_feather_geometry()
{
	using AcTerrainMath::AcFloat3;
	const AcFloat3 A{0.0f, 0.0f, 0.0f};
	const AcFloat3 B{1.0f, 0.0f, 0.0f};
	const AcFloat3 FlatThird{0.0f, 1.0f, 0.0f};
	const AcFloat3 SlopeThird{0.0f, -1.0f, 2.0f};
	const float FlatGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcTriangleUp(A, B, FlatThird));
	const float SlopeGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcTriangleUp(A, B, SlopeThird));
	CHECK_NEAR(FlatGate, 1.0f, 1.0e-6f, "flat synthetic face is puddle eligible");
	CHECK_NEAR(SlopeGate, 0.0f, 1.0e-6f, "steep synthetic face is puddle ineligible");
	// Every supported winding produces the same up component for one planar heightfield cell.
	const AcFloat3 LL{0.0f, 0.0f, 0.0f};
	const AcFloat3 LR{1.0f, 0.0f, 0.1f};
	const AcFloat3 TL{0.0f, -1.0f, 0.2f};
	const AcFloat3 TR{1.0f, -1.0f, 0.3f};
	const float PlanarUp = AcTerrainMath::AcTriangleUp(LL, LR, TL);
	CHECK_NEAR(AcTerrainMath::AcTriangleUp(LR, TR, TL), PlanarUp, 1.0e-6f,
		"split=true planar winding has identical slope");
	CHECK_NEAR(AcTerrainMath::AcTriangleUp(LL, LR, TR), PlanarUp, 1.0e-6f,
		"split=false first planar winding has identical slope");
	CHECK_NEAR(AcTerrainMath::AcTriangleUp(TL, LL, TR), PlanarUp, 1.0e-6f,
		"split=false second planar winding has identical slope");
	CHECK_NEAR(AcTerrainMath::AcCellRmsUp(1.0f, 0.0f, 0.1f, 0.2f, 0.3f),
		PlanarUp, 1.0e-6f, "cell RMS slope matches either split for a planar quad");

	// The live heightfield is quantized in metres. One diagonal of a visually smoothed cell can be
	// categorically steeper even though the quad-scale gradient is intermediate. The shared center gate
	// must retain that intermediate response rather than turning the whole 24 m cell fully black.
	const float QuantizedUp = AcTerrainMath::AcCellRmsUp(24.0f, 94.0f, 98.0f, 94.0f, 96.0f);
	const float QuantizedGate = AcTerrainMath::AcPuddleSlopeGate(QuantizedUp);
	CHECK_NEAR(QuantizedUp, 0.99087f, 1.0e-5f, "quantized live cell uses its RMS gradient");
	CHECK(QuantizedGate > 0.0f && QuantizedGate < 1.0f,
		"quantized live cell receives an intermediate shared gate");
	CHECK_NEAR(AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcCellRmsUp(24.0f, 0.0f, 6.0f, 0.0f, 6.0f)),
		0.0f, 1.0e-6f, "sustained steep cell remains puddle ineligible");
	const float SaddleUp = AcTerrainMath::AcCellRmsUp(24.0f, 0.0f, 6.0f, 6.0f, 0.0f);
	CHECK_NEAR(SaddleUp, 0.97980f, 1.0e-5f, "saddle twist survives center-gradient cancellation");
	CHECK_NEAR(AcTerrainMath::AcPuddleSlopeGate(SaddleUp), 0.0f, 1.0e-6f,
		"steep saddle remains puddle ineligible");
	CHECK_NEAR(AcTerrainMath::AcCellRmsUp(0.0f, 0.0f, 0.0f, 0.0f, 0.0f),
		0.0f, 1.0e-6f, "invalid cell size fails closed");
	CHECK_NEAR(AcTerrainMath::AcCellTwistUp(24.0f, 0.0f, 6.0f, 6.0f, 0.0f),
		SaddleUp, 1.0e-6f, "twist-only saddle guard retains cancelling relief");
	const float TracedLLGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcVertexReliefUp(24.0f, 96.0f, 94.0f, 100.0f, 98.0f, 94.0f));
	const float TracedLRGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcVertexReliefUp(24.0f, 100.0f, 96.0f, 102.0f, 104.0f, 94.0f));
	const float TracedTLGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcVertexReliefUp(24.0f, 94.0f, 90.0f, 94.0f, 96.0f, 94.0f));
	const float TracedTRGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcVertexReliefUp(24.0f, 94.0f, 94.0f, 94.0f, 100.0f, 94.0f));
	CHECK(TracedLLGate > 0.0f && TracedLRGate == 0.0f &&
		TracedTLGate > 0.0f && TracedTRGate > 0.0f,
		"traced steep-flat cell preserves its smoothed geometric transition");

	// Exact camera-traced cell 0xA9B3:(3,7), split=false. The raw rendered triangles are 16.7 deg and
	// 4.8 deg, but the lighting-smoothed silhouette reads as one transition. The shared-vertex relief
	// field must produce a visible intermediate gate at the reported hit UV with no face-neighbor rule.
	const float TracedHitGate = AcTerrainMath::AcTriangleInterpolate(
		false, 0.819f, 0.528f, TracedLLGate, TracedLRGate, TracedTLGate, TracedTRGate);
	CHECK(TracedHitGate > 0.3f && TracedHitGate < 0.6f,
		"camera-traced black face becomes an intermediate transition");

	// Runtime-path regression: central differences cancel on 0m,6m,0m,6m alternating ridges. Absolute
	// one-sided relief must close the shared vertex directly, without a discontinuous per-face bound.
	const float CancelledCentralGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcVertexGradientUp(24.0f, 6.0f, 6.0f, 0.0f, 0.0f));
	const float SawtoothReliefGate = AcTerrainMath::AcPuddleSlopeGate(
		AcTerrainMath::AcVertexReliefUp(24.0f, 0.0f, 6.0f, 6.0f, 0.0f, 0.0f));
	CHECK_NEAR(CancelledCentralGate, 1.0f, 1.0e-6f,
		"sawtooth demonstrates central-difference cancellation");
	CHECK_NEAR(SawtoothReliefGate, 0.0f, 1.0e-6f,
		"absolute one-sided relief closes central-difference sawtooth");

	const float MonotonicCentralUp =
		AcTerrainMath::AcVertexGradientUp(24.0f, 0.0f, 12.0f, 6.0f, 6.0f);
	const float MonotonicReliefUp =
		AcTerrainMath::AcVertexReliefUp(24.0f, 6.0f, 0.0f, 12.0f, 6.0f, 6.0f);
	CHECK_NEAR(MonotonicReliefUp, MonotonicCentralUp, 1.0e-6f,
		"absolute relief matches central difference on a monotonic plane");
	const AcTerrainMath::AcFloat2 RunoffX =
		AcTerrainMath::AcVertexRunoffVector(24.0f, 6.0f, 0.0f, 12.0f, 6.0f, 6.0f);
	const float RunoffStrength = std::sqrt(1.0f - MonotonicReliefUp * MonotonicReliefUp);
	CHECK_NEAR(RunoffX.X, -RunoffStrength, 1.0e-6f,
		"shared runoff points downhill on UE X");
	CHECK_NEAR(RunoffX.Y, 0.0f, 1.0e-6f, "shared runoff has no cross-slope drift");
	const AcTerrainMath::AcFloat2 RunoffY =
		AcTerrainMath::AcVertexRunoffVector(24.0f, 6.0f, 6.0f, 6.0f, 0.0f, 12.0f);
	CHECK_NEAR(RunoffY.X, 0.0f, 1.0e-6f, "shared runoff has no X drift on a Y slope");
	CHECK_NEAR(RunoffY.Y, RunoffStrength, 1.0e-6f,
		"AC grid Y inversion produces the correct UE downhill direction");
	const AcTerrainMath::AcFloat2 SymmetricRunoff =
		AcTerrainMath::AcVertexRunoffVector(24.0f, 0.0f, 6.0f, 6.0f, 0.0f, 0.0f);
	CHECK_NEAR(SymmetricRunoff.X, 0.0f, 1.0e-6f,
		"symmetric relief does not invent a view-dependent runoff direction");

	// Adjacent cells may use opposite diagonal splits and unrelated outer-corner gates. Their common
	// edge must still interpolate identically from the two shared endpoint values.
	const float RoadBottom = 0.0f;
	const float RoadTop = 0.965256f;
	const float EdgeT = 0.63f;
	const float CellZeroRightEdge = AcTerrainMath::AcTriangleInterpolate(
		true, 1.0f, EdgeT, 0.21f, RoadBottom, 0.47f, RoadTop);
	const float CellOneLeftEdge = AcTerrainMath::AcTriangleInterpolate(
		false, 0.0f, EdgeT, RoadBottom, 0.72f, RoadTop, 0.33f);
	CHECK_NEAR(CellZeroRightEdge, CellOneLeftEdge, 1.0e-6f,
		"opposite-split adjacent cells share one continuous vertex response");
}

int main(int argc, char** argv)
{
	const char* golden = (argc > 1) ? argv[1] : "ac_split_golden.txt";
	test_split_golden(golden);
	test_triangles();
	test_neighbor_vertex();
	test_triangle_interpolation();
	test_puddle_slope_feather_geometry();
	if (g_fail == 0) { std::printf("AcTerrainMath: ALL PASS\n"); return 0; }
	std::printf("AcTerrainMath: %d FAILURE(S)\n", g_fail);
	return 1;
}
