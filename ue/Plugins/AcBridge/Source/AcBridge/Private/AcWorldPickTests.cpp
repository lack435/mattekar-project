#include "AcWorldPick.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace AcWorldPickTestPrivate
{
	AcWorldPick::FCandidate Exact(double Distance, bool bVisible = true, bool bSelf = false)
	{
		AcWorldPick::FCandidate Candidate;
		Candidate.bSelf = bSelf;
		Candidate.bExactHit = true;
		Candidate.bExactVisible = bVisible;
		Candidate.HitDistance = Distance;
		return Candidate;
	}

	AcWorldPick::FCandidate Near(double Pixels, double Distance, bool bVisible = true, bool bSelf = false)
	{
		AcWorldPick::FCandidate Candidate;
		Candidate.bSelf = bSelf;
		Candidate.bNearMiss = true;
		Candidate.bNearVisible = bVisible;
		Candidate.MissPixels = Pixels;
		Candidate.NearDistance = Distance;
		return Candidate;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldPickRayShapesTest,
	"AcBridge.WorldPick.RayShapes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWorldPickRayShapesTest::RunTest(const FString& Parameters)
{
	using namespace AcWorldPick;
	const FVector Origin(0.0, 0.0, 0.0);
	const FVector Forward(1.0, 0.0, 0.0);

	// A triangle standing across the X axis at X = 100.
	const FVector A(100.0, -50.0, -50.0);
	const FVector B(100.0, 50.0, -50.0);
	const FVector C(100.0, 0.0, 50.0);
	double T = 0.0;
	TestTrue(TEXT("a ray through a triangle hits it"), IntersectRayTriangle(Origin, Forward, A, B, C, T));
	TestTrue(TEXT("at its distance"), FMath::IsNearlyEqual(T, 100.0, 0.001));
	TestTrue(TEXT("from the far side too (two-sided)"),
		IntersectRayTriangle(FVector(200.0, 0.0, 0.0), -Forward, A, B, C, T) && FMath::IsNearlyEqual(T, 100.0, 0.001));
	TestFalse(TEXT("a ray beside the triangle misses"),
		IntersectRayTriangle(FVector(0.0, 0.0, 60.0), Forward, A, B, C, T));
	TestFalse(TEXT("a triangle behind the eye is not hit"),
		IntersectRayTriangle(FVector(200.0, 0.0, 0.0), Forward, A, B, C, T));

	// A door-like box turned 45 degrees, 300 units out.
	FPickBox Box;
	Box.Center = FVector(300.0, 0.0, 0.0);
	Box.Rotation = FQuat(FVector::UpVector, FMath::DegreesToRadians(45.0));
	Box.Extent = FVector(10.0, 10.0, 100.0);
	TestTrue(TEXT("a ray enters a rotated box at its corner"),
		IntersectRayBox(Origin, Forward, Box, T) && FMath::IsNearlyEqual(T, 300.0 - 10.0 * UE_SQRT_2, 0.01));
	TestFalse(TEXT("a ray above the box misses"), IntersectRayBox(FVector(0.0, 0.0, 150.0), Forward, Box, T));
	TestTrue(TEXT("an eye inside the box enters it at once"),
		IntersectRayBox(Box.Center, Forward, Box, T) && T == 0.0);

	// The near-miss gap: a ray passing 30 units above an axis-aligned box top.
	FPickBox Crate;
	Crate.Center = FVector(500.0, 0.0, 0.0);
	Crate.Extent = FVector(20.0, 20.0, 20.0);
	double RayT = 0.0;
	FVector BoxPoint;
	const double Gap = RayBoxGap(FVector(0.0, 0.0, 50.0), Forward, Crate, RayT, BoxPoint);
	TestTrue(TEXT("the gap is the clearance above the box"), FMath::IsNearlyEqual(Gap, 30.0, 0.1));
	TestTrue(TEXT("measured beside the box"), RayT >= 480.0 && RayT <= 520.0 && FMath::IsNearlyEqual(BoxPoint.Z, 20.0, 0.1));
	TestTrue(TEXT("a ray into the box has no gap"),
		RayBoxGap(Origin, Forward, Crate, RayT, BoxPoint) == 0.0 && FMath::IsNearlyEqual(RayT, 480.0, 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldPickDrawnOffsetTest,
	"AcBridge.WorldPick.DrawnOffset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWorldPickDrawnOffsetTest::RunTest(const FString& Parameters)
{
	using namespace AcWorldPick;
	// #7283: two creatures stand side by side where the game has them. The Modern smoother draws the first one
	// 80 units over, on top of the second. A ray at the second picks the second, as it does unsmoothed.
	const FVector Forward(1.0, 0.0, 0.0);
	const FVector Eye(0.0, 80.0, 0.0);
	const FVector DrawOffset(0.0, 80.0, 0.0);
	FPickBox FirstDrawn;
	FirstDrawn.Center = FVector(500.0, 0.0, 0.0) + DrawOffset;
	FirstDrawn.Extent = FVector(20.0, 20.0, 50.0);
	FPickBox Second;
	Second.Center = FVector(500.0, 80.0, 0.0);
	Second.Extent = FirstDrawn.Extent;

	double RayT = 0.0;
	FVector BoxPoint;
	TestEqual(TEXT("the ray hits the second creature"), RayBoxGap(Eye, Forward, Second, RayT, BoxPoint), 0.0);
	TestTrue(TEXT("unshifted, it would also hit the first one's drawn body"),
		RayBoxGap(Eye, Forward, FirstDrawn, RayT, BoxPoint) == 0.0);
	const double FirstGap = RayBoxGap(RayOriginForDrawnOffset(Eye, DrawOffset), Forward, FirstDrawn, RayT, BoxPoint);
	TestTrue(TEXT("shifted, the first creature is missed by the gap between them"), FMath::IsNearlyEqual(FirstGap, 60.0, 0.1));
	TestTrue(TEXT("at the same distance along the ray"), RayT >= 480.0 && RayT <= 520.0);

	double ShiftedT = 0.0;
	TestTrue(TEXT("a ray at where the game has the first creature still hits its drawn body"),
		IntersectRayBox(RayOriginForDrawnOffset(FVector::ZeroVector, DrawOffset), Forward, FirstDrawn, ShiftedT) &&
		FMath::IsNearlyEqual(ShiftedT, 480.0, 0.01));
	TestTrue(TEXT("no offset leaves the ray alone"), RayOriginForDrawnOffset(Eye, FVector::ZeroVector).Equals(Eye));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldPickChooseTest,
	"AcBridge.WorldPick.Choose", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWorldPickChooseTest::RunTest(const FString& Parameters)
{
	using namespace AcWorldPick;
	using namespace AcWorldPickTestPrivate;
	constexpr double Tolerance = 14.0;

	{
		const TArray<FCandidate> Candidates = {Exact(500.0), Exact(300.0)};
		const FChoice Choice = Choose(Candidates, Tolerance);
		TestEqual(TEXT("the nearest visible exact hit wins, never the one behind it"), Choice.Index, 1);
		TestTrue(TEXT("by the exact rule"), Choice.Rule == ERule::ExactHit);
	}
	{
		const TArray<FCandidate> Candidates = {Exact(300.0, /*bVisible*/ false), Exact(500.0)};
		TestEqual(TEXT("an occluded hit gives way to a visible one"), Choose(Candidates, Tolerance).Index, 1);
	}
	{
		const TArray<FCandidate> Candidates = {Near(2.0, 100.0), Exact(900.0)};
		TestEqual(TEXT("an exact hit beats any near miss"), Choose(Candidates, Tolerance).Index, 1);
	}
	{
		const TArray<FCandidate> Candidates = {Exact(150.0, true, /*bSelf*/ true), Exact(400.0)};
		TestEqual(TEXT("an object behind the player beats the player"), Choose(Candidates, Tolerance).Index, 1);
	}
	{
		// A screen-center ray (mouse-look, F to use) passes through the player in third person.
		const TArray<FCandidate> Candidates = {Exact(150.0, true, /*bSelf*/ true), Near(3.0, 300.0)};
		TestEqual(TEXT("a near miss on another object beats the player under the ray"),
			Choose(Candidates, Tolerance).Index, 1);
	}
	{
		const TArray<FCandidate> Candidates = {Exact(150.0, true, /*bSelf*/ true), Near(30.0, 300.0)};
		const FChoice Choice = Choose(Candidates, Tolerance);
		TestEqual(TEXT("with nothing else near, a click on the player selects the player"), Choice.Index, 0);
		TestTrue(TEXT("by the self rule"), Choice.Rule == ERule::SelfHit);
	}
	{
		const TArray<FCandidate> Candidates = {Near(9.0, 200.0), Near(4.0, 800.0)};
		const FChoice Choice = Choose(Candidates, Tolerance);
		TestEqual(TEXT("the near miss closest to the cursor wins"), Choice.Index, 1);
		TestTrue(TEXT("by the near-miss rule"), Choice.Rule == ERule::NearMiss);
	}
	{
		const TArray<FCandidate> Candidates = {Near(4.5, 800.0), Near(4.0, 200.0), Near(4.8, 100.0)};
		TestEqual(TEXT("within a pixel the nearer object wins"), Choose(Candidates, Tolerance).Index, 2);
	}
	{
		const TArray<FCandidate> Candidates = {Near(20.0, 100.0), Near(2.0, 100.0, /*bVisible*/ false),
			Near(1.0, 100.0, true, /*bSelf*/ true)};
		TestEqual(TEXT("out-of-tolerance, occluded and self near misses pick nothing"),
			Choose(Candidates, Tolerance).Index, static_cast<int32>(INDEX_NONE));
	}

	// Self-first (#3499): an object dropped onto the character, with the dragged object at its feet.
	{
		const TArray<FCandidate> Candidates = {Near(3.0, 300.0), Exact(150.0, true, /*bSelf*/ true), Exact(400.0)};
		const FChoice Choice = Choose(Candidates, Tolerance, /*bSelfFirst*/ true);
		TestEqual(TEXT("self-first: the player beats a near miss and an exact hit behind it"), Choice.Index, 1);
		TestTrue(TEXT("by the self rule"), Choice.Rule == ERule::SelfHit);
		TestEqual(TEXT("the click pick still defers the player"), Choose(Candidates, Tolerance).Index, 2);
	}
	{
		const TArray<FCandidate> Candidates = {Exact(150.0, true, /*bSelf*/ true), Exact(120.0)};
		TestEqual(TEXT("self-first: an object standing in front of the player still wins"),
			Choose(Candidates, Tolerance, /*bSelfFirst*/ true).Index, 1);
	}
	{
		const TArray<FCandidate> Candidates = {Exact(150.0, /*bVisible*/ false, /*bSelf*/ true), Exact(400.0)};
		TestEqual(TEXT("self-first: an occluded player is not under the cursor"),
			Choose(Candidates, Tolerance, /*bSelfFirst*/ true).Index, 1);
	}
	{
		const TArray<FCandidate> Candidates = {Near(1.0, 150.0, true, /*bSelf*/ true)};
		TestEqual(TEXT("self-first: a near miss on the player is not a hit"),
			Choose(Candidates, Tolerance, /*bSelfFirst*/ true).Index, static_cast<int32>(INDEX_NONE));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldPickTargetedUseTest,
	"AcBridge.WorldPick.TargetedUse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWorldPickTargetedUseTest::RunTest(const FString& Parameters)
{
	using namespace AcWorldPick;
	using namespace AcWorldPickTestPrivate;
	constexpr double Tolerance = 14.0;

	TestTrue(TEXT("a targeted use aimed by the cursor ranks the player first"),
		RanksSelfFirst(EPurpose::TargetedUse, /*bCursorRay*/ true));
	TestFalse(TEXT("a targeted use at the screen center (mouse-look) keeps the player last"),
		RanksSelfFirst(EPurpose::TargetedUse, /*bCursorRay*/ false));
	TestFalse(TEXT("a click keeps the player last"), RanksSelfFirst(EPurpose::Use, /*bCursorRay*/ true));
	TestFalse(TEXT("a give pick never ranks the player"), RanksSelfFirst(EPurpose::GiveTarget, /*bCursorRay*/ true));
	TestTrue(TEXT("a player check always ranks the player first"), RanksSelfFirst(EPurpose::PlayerCheck, /*bCursorRay*/ false));

	// #7464: a healing kit armed, the cursor on the player's torso, a corpse behind the player and a
	// loot item at its feet within the near-miss tolerance.
	{
		const TArray<FCandidate> Candidates = {Exact(400.0), Exact(250.0, true, /*bSelf*/ true), Near(4.0, 260.0)};
		const FChoice Choice = Choose(Candidates, Tolerance, RanksSelfFirst(EPurpose::TargetedUse, true));
		TestEqual(TEXT("the kit targets the player under the cursor, not the corpse or loot"), Choice.Index, 1);
		TestTrue(TEXT("by the self rule"), Choice.Rule == ERule::SelfHit);
		TestEqual(TEXT("an ordinary click there still selects the corpse"),
			Choose(Candidates, Tolerance, RanksSelfFirst(EPurpose::Use, true)).Index, 0);
	}
	{
		// The cursor on the corpse itself: the ray misses the player.
		const TArray<FCandidate> Candidates = {Exact(400.0), Near(9.0, 250.0, true, /*bSelf*/ true), Near(4.0, 260.0)};
		TestEqual(TEXT("a click on the corpse still targets the corpse"),
			Choose(Candidates, Tolerance, RanksSelfFirst(EPurpose::TargetedUse, true)).Index, 0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
