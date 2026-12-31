#include "AcCaptureStreaming.h"
#include "AcCharacterLod.h"
#include "AcCreaturePilotComponent.h"
#include "AcCreaturePilotPayloadLoads.h"
#include "AcCreaturePilotSeams.h"
#include "MattekarPlayerSettings.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Scalability.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLodChooseTest,
	"AcBridge.CharacterLod.Choose", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLodLevelsTest,
	"AcBridge.CharacterLod.Levels", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLodResidencyTest,
	"AcBridge.CharacterLod.PayloadResidency", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLodPoseRateTest,
	"AcBridge.CharacterLod.PoseRate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterLodViewDistanceTest,
	"AcBridge.CharacterLod.ViewDistance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static FAcCharacterLodCandidate AcLodTestCandidate(double ScreenSize, int32 Previous = INDEX_NONE)
{
	FAcCharacterLodCandidate Candidate;
	Candidate.ScreenSize = ScreenSize;
	Candidate.Triangles = {100000, 35000, 12000, 4000};
	Candidate.Previous = Previous;
	return Candidate;
}

bool FAcCharacterLodChooseTest::RunTest(const FString& Parameters)
{
	// By screen size alone: full detail close up, coarser as it shrinks, the coarsest when not drawn lately.
	TestTrue(TEXT("levels by screen size"), AcCharacterLod::Choose({AcLodTestCandidate(0.6), AcLodTestCandidate(0.2),
		AcLodTestCandidate(0.08), AcLodTestCandidate(0.01), AcLodTestCandidate(0)}, 0) == TArray<int32>({0, 1, 2, 3, 3}));
	// A creature standing near a threshold keeps its level until it is 15% past it.
	TestTrue(TEXT("hysteresis holds the level drawn"), AcCharacterLod::Choose({AcLodTestCandidate(0.29, 0),
		AcLodTestCandidate(0.31, 1)}, 0) == TArray<int32>({0, 1}));
	TestTrue(TEXT("past the band it moves"), AcCharacterLod::Choose({AcLodTestCandidate(0.25, 0),
		AcLodTestCandidate(0.36, 1)}, 0) == TArray<int32>({1, 0}));
	// A fourth coarse level (the payload allows four) takes over below half the last threshold.
	FAcCharacterLodCandidate Deep = AcLodTestCandidate(0.01);
	Deep.Triangles.Add(1000);
	TestEqual(TEXT("a fourth coarse level draws when small enough"), AcCharacterLod::Choose({Deep}, 0)[0], 4);
	Deep.ScreenSize = 0.03;
	TestEqual(TEXT("and not above half the last threshold"), AcCharacterLod::Choose({Deep}, 0)[0], 3);
	// A payload without coarser levels always draws its one level.
	FAcCharacterLodCandidate Single = AcLodTestCandidate(0.01);
	Single.Triangles = {50000};
	TestTrue(TEXT("a single level stays"), AcCharacterLod::Choose({Single}, 1) == TArray<int32>({0}));

	// A crowd: ten big on screen would draw a million triangles. The budget steps the least prominent down first,
	// each to its coarsest before the next moves; the most prominent keep full detail.
	TArray<FAcCharacterLodCandidate> Crowd;
	for (int32 Index = 0; Index < 10; ++Index) { Crowd.Add(AcLodTestCandidate(0.5 + 0.01 * Index)); }
	const TArray<int32> Levels = AcCharacterLod::Choose(Crowd, 700000);
	int64 Total = 0;
	for (int32 Index = 0; Index < Levels.Num(); ++Index) { Total += Crowd[Index].Triangles[Levels[Index]]; }
	TestTrue(TEXT("the crowd fits the budget"), Total <= 700000);
	TestEqual(TEXT("the smallest steps down to its coarsest first"), Levels[0], 3);
	TestEqual(TEXT("the largest keeps full detail"), Levels[9], 0);
	for (int32 Index = 1; Index < Levels.Num(); ++Index)
	{
		TestTrue(TEXT("a larger creature never draws coarser than a smaller one"), Levels[Index] <= Levels[Index - 1]);
	}
	TestTrue(TEXT("no budget leaves the screen-size levels"), AcCharacterLod::Choose(Crowd, 0) == TArray<int32>({0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));

	// Measured floors (lods.json): a body whose coarse levels show holes up close may not draw them there, whatever the
	// budget wants, and its own thresholds move out to the floors; off screen it still takes the coarsest.
	TArray<FAcCharacterLodCandidate> Floored = Crowd;
	for (FAcCharacterLodCandidate& Candidate : Floored) { Candidate.Floors = {2.0, 0.45, 0.2}; }
	const TArray<int32> Held = AcCharacterLod::Choose(Floored, 1);
	TestTrue(TEXT("a floor holds the level a tight budget wants past it"), Held == TArray<int32>({1, 1, 1, 1, 1, 1, 1, 1, 1, 1}));
	FAcCharacterLodCandidate Small = AcLodTestCandidate(0.15);
	Small.Floors = {2.0, 0.1, 0.05};
	TestEqual(TEXT("a floor keeps the screen-size level finer"), AcCharacterLod::Choose({Small}, 0)[0], 1);
	Small.ScreenSize = 0;
	TestEqual(TEXT("off screen no floor applies"), AcCharacterLod::Choose({Small}, 0)[0], 3);

	// Character Detail tiers (#4534): a lower distance scale steps a character down sooner, a floor relax lets it draw
	// a coarse level nearer, and a lower tier never allows more than a higher one.
	FAcCharacterLodTier Tier;
	Tier.TriangleBudget = 0;
	TestEqual(TEXT("at full scale a 0.2 creature draws level 1"), AcCharacterLod::Choose({AcLodTestCandidate(0.2)}, Tier)[0], 1);
	Tier.DistanceScale = 0.4;
	TestEqual(TEXT("at 0.4 it steps down to level 2"), AcCharacterLod::Choose({AcLodTestCandidate(0.2)}, Tier)[0], 2);
	FAcCharacterLodCandidate Floored3 = AcLodTestCandidate(0.15);
	Floored3.Floors = {2.0, 0.45, 0.1};
	Tier.DistanceScale = 1.0;
	Tier.TriangleBudget = 1;
	TestEqual(TEXT("its floor holds level 2 against the budget"), AcCharacterLod::Choose({Floored3}, Tier)[0], 2);
	Tier.FloorScale = 2.0;
	TestEqual(TEXT("a relaxed floor lets it reach level 3"), AcCharacterLod::Choose({Floored3}, Tier)[0], 3);
	const EAcCharacterDetail Order[] = {EAcCharacterDetail::Low, EAcCharacterDetail::Medium, EAcCharacterDetail::High, EAcCharacterDetail::Ultra};
	for (int32 Index = 1; Index < UE_ARRAY_COUNT(Order); ++Index)
	{
		const FAcCharacterLodTier Lower = AcCharacterLod::TierFor(Order[Index - 1]), Higher = AcCharacterLod::TierFor(Order[Index]);
		TestTrue(TEXT("a higher tier allows at least as much"), Higher.TriangleBudget >= Lower.TriangleBudget &&
			Higher.DistanceScale >= Lower.DistanceScale && Higher.FloorScale <= Lower.FloorScale);
	}
	TestTrue(TEXT("High and Ultra keep the measured floors"), AcCharacterLod::TierFor(EAcCharacterDetail::High).FloorScale == 1.0 &&
		AcCharacterLod::TierFor(EAcCharacterDetail::Ultra).FloorScale == 1.0);

	FAcCharacterLodRule Rule;
	FString Error;
	TestTrue(TEXT("a measured rule reads"), AcCharacterLod::ReadRule(
		TEXT(R"({"format":"mattekar-authored-creature-lods-1","radius_cm":95.5,"min_screen_sizes":[1.4,0.22,0.095]})"), 3, Rule, Error));
	TestTrue(TEXT("its floors"), Rule.RadiusCm == 95.5 && Rule.MinScreenSizes.Num() == 3 && Rule.MinScreenSizes[2] == 0.095);
	for (const TCHAR* Invalid : {TEXT(R"({"format":"mattekar-authored-creature-lods-1","radius_cm":95.5,"min_screen_sizes":[1.4,0.22]})"),
		TEXT(R"({"format":"mattekar-authored-creature-lods-1","radius_cm":0,"min_screen_sizes":[1.4,0.22,0.095]})"),
		TEXT(R"({"format":"mattekar-authored-creature-lods-1","radius_cm":95.5,"min_screen_sizes":[0.2,0.3,0.1]})"),
		TEXT(R"({"format":"mattekar-authored-creature-lods-0","radius_cm":95.5,"min_screen_sizes":[1.4,0.22,0.095]})")})
	{
		TestFalse(TEXT("a malformed rule is refused"), AcCharacterLod::ReadRule(Invalid, 3, Rule, Error));
	}
	return true;
}

/** A two-bone body (Body, Head): four vertices, one blended by HeadWeight toward the head, in two triangles. */
static FAcRuntimeSkeletalMeshData AcLodTestMesh(float HeadWeight)
{
	FAcRuntimeSkeletalMeshData Mesh;
	Mesh.Bones.Add({TEXT("Body"),INDEX_NONE,FTransform(FVector(0,0,100))});
	Mesh.Bones.Add({TEXT("Head"),0,FTransform(FVector(0,0,40))});
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = FVector3f(Index * 10.0f, 0.0f, 100.0f + Index * 15.0f);
		Vertex.BoneIndex = Index < 2 ? 0 : 1;
		Mesh.Vertices.Add(Vertex);
	}
	// One vertex blends both bones, the share toward the head varying by level.
	Mesh.Vertices[1].AdditionalBoneIndices[0] = 1;
	Mesh.Vertices[1].BoneWeights[0] = 1.0f - HeadWeight;
	Mesh.Vertices[1].BoneWeights[1] = HeadWeight;
	Mesh.Indices = {0, 1, 2, 1, 3, 2};
	return Mesh;
}

bool FAcCharacterLodLevelsTest::RunTest(const FString& Parameters)
{
	// Every level is cut onto one ghost set, so all of them draw on one skeleton: the detail level blends toward the
	// body (a head ghost serves its body island), the coarse level toward the head (a body ghost serves the head).
	FAcRuntimeSkeletalMeshData Detail = AcLodTestMesh(0.3f);
	Detail.Indices = {0, 1, 2};
	TArray<FAcRuntimeSkeletalMeshData> Coarser = {AcLodTestMesh(0.7f)};
	Coarser[0].Indices = {1, 3, 2};
	FAcCreaturePilotSplit Split;
	FString Error;
	if (!TestTrue(TEXT("split with a coarser level"), AcCreaturePilotSeams::Split(Detail, Coarser, {0, 1}, Split, Error))) { return false; }
	TestEqual(TEXT("one level split beside the detail"), Split.Coarser.Num(), 1);
	TestEqual(TEXT("ghosts from both levels"), Split.Ghosts.Num(), 2);
	TestTrue(TEXT("every level on the same bones"), Split.Coarser[0].Bones.Num() == Split.Render.Bones.Num());
	for (int32 Bone = 0; Bone < Split.Render.Bones.Num(); ++Bone)
	{
		TestEqual(TEXT("the same bone on every level"), Split.Coarser[0].Bones[Bone].Name, Split.Render.Bones[Bone].Name);
	}
	FAcRuntimeSkeletalMeshData Elsewhere = AcLodTestMesh(0.7f);
	Elsewhere.Bones[1].Name = TEXT("Neck");
	TestFalse(TEXT("a level on other bones is refused"), AcCreaturePilotSeams::Split(Detail, {Elsewhere}, {0, 1}, Split, Error));

	// The drawn mesh carries every level, and ray tracing draws a coarse one.
	TArray<FAcRuntimeSkeletalMeshData> Levels = {AcLodTestMesh(0.5f), AcLodTestMesh(0.5f), AcLodTestMesh(0.5f)};
	for (int32 Level = 0; Level < Levels.Num(); ++Level) { Levels[Level].Indices.SetNum(3); }
	FAcCharacterLodRule Rule;
	Rule.RadiusCm = 50;
	Rule.MinScreenSizes = {2.0, 0.05, 0.05};
	USkeletalMesh* Mesh = AcCharacterLod::BuildMesh(Detail, Levels, Rule, {}, nullptr, Error);
	if (!TestNotNull(TEXT("built with its levels"), Mesh)) { return false; }
	TestEqual(TEXT("four levels"), Mesh->GetLODNum(), 4);
	TestEqual(TEXT("ray tracing draws level 2 at the finest"), Mesh->GetRayTracingMinLOD(), AcCharacterLod::RayTracingMinLevel);
	// The engine's thresholds: the finer of the table and the floor, each below the last.
	TestEqual(TEXT("level 1 keeps the table"), Mesh->GetLODInfo(1)->ScreenSize.Default, 0.30f, 0.0001f);
	TestEqual(TEXT("level 2 moves out to its floor"), Mesh->GetLODInfo(2)->ScreenSize.Default, 0.05f, 0.0001f);
	TestTrue(TEXT("level 3 stays below level 2"), Mesh->GetLODInfo(3)->ScreenSize.Default < 0.05f);
	// A review capture draws the finest level whatever the play camera forced, and hands that level back (#10272).
	USkeletalMeshComponent* Leader = NewObject<USkeletalMeshComponent>();
	USkeletalMeshComponent* Worn = NewObject<USkeletalMeshComponent>();
	for (USkeletalMeshComponent* Drawn : {Leader, Worn})
	{
		Drawn->SetSkeletalMeshAsset(Mesh);
		Drawn->SetForcedLOD(4);
	}
	Worn->SetLeaderPoseComponent(Leader);
	Leader->UpdateLODStatus();
	TestTrue(TEXT("both forced to the coarsest"), Leader->GetPredictedLODLevel() == 3 && Worn->GetPredictedLODLevel() == 3);
	{
		// Only the worn layer is drawn: its hidden leader keeps its own level.
		const FAcCaptureDetailScope Scope({Worn});
		TestTrue(TEXT("the drawn one at full detail"), Leader->GetPredictedLODLevel() == 3 && Worn->GetPredictedLODLevel() == 0);
	}
	TestTrue(TEXT("and back to the forced level"), Worn->GetForcedLOD() == 4 && Worn->GetPredictedLODLevel() == 3);
	USkeletalMesh* Lone = AcCharacterLod::BuildMesh(Detail, {}, {}, {}, nullptr, Error);
	if (TestNotNull(TEXT("built without levels"), Lone))
	{
		TestEqual(TEXT("one level, traced as it draws"), Lone->GetRayTracingMinLOD(), 0);
	}
	return true;
}

// #10479: nothing forces a level on the player's own figure, so the engine picks it and adds this bias.
bool FAcCharacterLodViewDistanceTest::RunTest(const FString& Parameters)
{
	const IConsoleVariable* Bias = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkeletalMeshLODBias"));
	if (!TestNotNull(TEXT("the engine's level bias exists"), Bias)) { return false; }
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	ON_SCOPE_EXIT { Scalability::SetQualityLevels(Original, true); };
	Scalability::FQualityLevels Quality = Original;
	for (int32 Tier = 0; Tier <= 4; ++Tier) // Low to Cinematic
	{
		Quality.SetViewDistanceQuality(Tier);
		Scalability::SetQualityLevels(Quality, true);
		TestEqual(FString::Printf(TEXT("view distance %d leaves the player's level alone"), Tier), Bias->GetInt(), 0);
	}
	return true;
}

// ADR 0057: a payload is Near while a creature drawing it would draw finer than its coarsest level, as Choose places it.
bool FAcCharacterLodResidencyTest::RunTest(const FString& Parameters)
{
	FAcCharacterLodRule Rule;
	Rule.RadiusCm = 80.0;
	Rule.MinScreenSizes = {0.2, 0.05, 0.02};
	const FAcCharacterLodTier Tier = AcCharacterLod::TierFor(EAcCharacterDetail::High);
	const double Coarsest = AcCharacterLod::CoarsestScreenSize(Rule, Tier);
	const auto Level = [&Rule](double ScreenSize)
	{
		FAcCharacterLodCandidate Candidate = AcLodTestCandidate(ScreenSize);
		Candidate.Floors.Append(Rule.MinScreenSizes);
		return AcCharacterLod::Choose({Candidate}, 0)[0];
	};
	TestTrue(TEXT("below the threshold a creature draws its coarsest level"), Level(Coarsest * 0.8) == 3);
	TestTrue(TEXT("above it, a finer one"), Level(Coarsest * 1.2) < 3);
	FAcCharacterLodRule Single;
	TestEqual(TEXT("a payload without levels takes the last comfort threshold"), AcCharacterLod::CoarsestScreenSize(Single, Tier),
		AcCharacterLod::ScreenSizes[UE_ARRAY_COUNT(AcCharacterLod::ScreenSizes) - 1]);

	// A creature wants its payload Near past the band, and anything unmeasured lately does too.
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>();
	TestTrue(TEXT("unmeasured wants Near"), Pilot->WantsNearPayload(false, 100.0));
	Pilot->NoteDetailScreenSize(Coarsest * 1.1, Coarsest, 100.0);
	TestFalse(TEXT("inside the band a Far payload stays Far"), Pilot->WantsNearPayload(false, 100.5));
	TestTrue(TEXT("and a Near one stays Near"), Pilot->WantsNearPayload(true, 100.5));
	Pilot->NoteDetailScreenSize(Coarsest * 1.2, Coarsest, 100.0);
	TestTrue(TEXT("past it Near is wanted"), Pilot->WantsNearPayload(false, 100.5));
	Pilot->NoteDetailScreenSize(Coarsest * 0.8, Coarsest, 100.0);
	TestFalse(TEXT("below it Far"), Pilot->WantsNearPayload(true, 100.5));
	Pilot->NoteDetailScreenSize(0.0, Coarsest, 100.0);
	TestFalse(TEXT("not drawn lately, Far"), Pilot->WantsNearPayload(true, 100.5));
	TestTrue(TEXT("a measure gone stale wants Near"), Pilot->WantsNearPayload(false, 102.0));

	// The payload follows its creatures: Far until one wants it Near, Near for the hold after the last did (with room in
	// the budget: AcBridge.CreaturePilot.NearBudget).
	FAcCreaturePilotPayloadLoads Loads;
	constexpr int64 Unbounded = 1ll << 40;
	TestTrue(TEXT("Far at first"), Loads.WantedTier(TEXT("x")) == EAcCreaturePayloadTier::Far);
	Loads.NoteNearWanted(TEXT("x"), 50.0, 0.5);
	Loads.Update(51.0, Unbounded);
	TestTrue(TEXT("Near once wanted"), Loads.WantedTier(TEXT("x")) == EAcCreaturePayloadTier::Near);
	Loads.Update(50.0 + FAcCreaturePilotPayloadLoads::NearHoldSeconds, Unbounded);
	TestTrue(TEXT("for the hold"), Loads.WantedTier(TEXT("x")) == EAcCreaturePayloadTier::Near);
	Loads.Update(51.0 + FAcCreaturePilotPayloadLoads::NearHoldSeconds, Unbounded);
	TestTrue(TEXT("then Far"), Loads.WantedTier(TEXT("x")) == EAcCreaturePayloadTier::Far);
	TestTrue(TEXT("each payload its own"), Loads.WantedTier(TEXT("y")) == EAcCreaturePayloadTier::Far);
	return true;
}

bool FAcCharacterLodPoseRateTest::RunTest(const FString& Parameters)
{
	// A character the budget does not place takes its level from the comfort thresholds.
	TestEqual(TEXT("filling the screen"), AcCharacterLod::ComfortLevel(0.6), 0);
	TestEqual(TEXT("below the first threshold"), AcCharacterLod::ComfortLevel(0.2), 1);
	TestEqual(TEXT("below the second"), AcCharacterLod::ComfortLevel(0.08), 2);
	TestEqual(TEXT("below the last"), AcCharacterLod::ComfortLevel(0.01), 3);
	// Near characters pose every frame, far ones less often, one out of view least.
	TestEqual(TEXT("unplaced, drawn"), AcCharacterLod::PoseInterval(INDEX_NONE, true), 1);
	TestEqual(TEXT("level 1"), AcCharacterLod::PoseInterval(1, true), 1);
	TestEqual(TEXT("level 2 (a walk on 2s read as stepped)"), AcCharacterLod::PoseInterval(2, true), 1);
	TestEqual(TEXT("level 3"), AcCharacterLod::PoseInterval(3, true), 4);
	TestEqual(TEXT("not drawn lately, even close"), AcCharacterLod::PoseInterval(0, false), 4);
	// A creature whose payload ends at level 2 still poses at the rate of its distance (#10480).
	const TArray<FAcRuntimeSkeletalMeshData> Coarser = {AcLodTestMesh(0.5f), AcLodTestMesh(0.5f)};
	FString Error;
	USkeletalMesh* Mesh = AcCharacterLod::BuildMesh(AcLodTestMesh(0.5f), Coarser, {}, {}, nullptr, Error);
	if (!TestNotNull(TEXT("a mesh of three levels"), Mesh)) { return false; }
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>();
	Pilot->SetSkinnedAssetAndUpdate(Mesh);
	Pilot->SetForcedLOD(3);
	TestEqual(TEXT("it draws its coarsest level"), Pilot->GetForcedLOD(), 3);
	Pilot->NotePoseLevel(AcCharacterLod::ComfortLevel(0.08));
	TestEqual(TEXT("at its coarsest level, not yet far"), AcCharacterLod::PoseInterval(Pilot->GetPoseLevel(), true), 1);
	Pilot->NotePoseLevel(AcCharacterLod::ComfortLevel(0.01));
	TestEqual(TEXT("far away with no coarser level to draw"), AcCharacterLod::PoseInterval(Pilot->GetPoseLevel(), true), 4);
	Pilot->SetForcedLOD(0);
	TestEqual(TEXT("not placed by the budget"), AcCharacterLod::PoseInterval(Pilot->GetPoseLevel(), true), 1);
	// Each character poses exactly once per interval, and a crowd's poses spread over the frames.
	int32 Due = 0;
	TSet<uint64> FramesPosed;
	for (uint64 Frame = 100; Frame < 104; ++Frame)
	{
		Due += AcCharacterLod::IsPoseDue(Frame, 7, 4) ? 1 : 0;
		for (uint32 ObjectId = 0; ObjectId < 4; ++ObjectId)
		{
			if (AcCharacterLod::IsPoseDue(Frame, 0x50000000u + ObjectId, 4)) { FramesPosed.Add(Frame); }
		}
	}
	TestEqual(TEXT("once in four frames"), Due, 1);
	TestEqual(TEXT("four characters on four different frames"), FramesPosed.Num(), 4);
	TestTrue(TEXT("interval 1 is every frame"), AcCharacterLod::IsPoseDue(101, 7, 1));
	return true;
}
#endif
