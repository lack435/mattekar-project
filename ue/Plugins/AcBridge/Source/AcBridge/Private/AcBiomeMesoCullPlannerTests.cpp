#include "AcBiomeMesoCullPlanner.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

static FAcBiomeDigest MakeKey(uint8 Value)
{
	FAcBiomeDigest Result;
	Result.Bytes[0] = Value;
	return Result;
}

static FAcBiomeMesoPlacementInput MakePlacement(
	uint8 Key, int64 Xcm, int64 Ycm, int32 Zcm = 0)
{
	FAcBiomeMesoPlacementInput Result;
	Result.PlacementKey = MakeKey(Key);
	Result.WorldXcm = Xcm;
	Result.WorldYcm = Ycm;
	Result.WorldZcm = Zcm;
	return Result;
}

static FAcBiomeMesoObjectInput MakeCircle(
	uint32 ObjectId, uint64 ObjectEpoch, uint32 HomeLandblock,
	int64 Xcm, int64 Ycm, uint32 RadiusCm, bool bPlayerLocal = false)
{
	FAcBiomeMesoObjectInput Result;
	Result.ObjectId = ObjectId;
	Result.ObjectEpoch = ObjectEpoch;
	Result.HomeLandblock = HomeLandblock;
	Result.StartXcm = Xcm;
	Result.StartYcm = Ycm;
	Result.EndXcm = Xcm;
	Result.EndYcm = Ycm;
	Result.RadiusCm = RadiusCm;
	Result.MinimumZcm = -100;
	Result.MaximumZcm = 100;
	Result.bPlayerLocal = bPlayerLocal;
	return Result;
}

static bool Drain(FAcBiomeMesoCullPlanner& Planner, int32 MaximumTicks = 64)
{
	for (int32 Tick = 0; Tick < MaximumTicks && Planner.GetPendingLandblockCount() > 0; ++Tick)
	{
		Planner.Tick();
	}
	return Planner.GetPendingLandblockCount() == 0;
}

static FAcBiomeMesoCullLimits SmallLimits()
{
	FAcBiomeMesoCullLimits Result;
	Result.MaximumActiveLandblocks = 4;
	Result.MaximumPlacementsPerLandblock = 16;
	Result.MaximumPlacementsResident = 32;
	Result.MaximumObjectsResident = 8;
	Result.MaximumOverflowObjectsResident = 8;
	Result.MaximumSpatialCells = 32;
	Result.MaximumOverflowSpatialCells = 32;
	Result.MaximumCellReferences = 64;
	Result.MaximumOverflowCellReferences = 64;
	Result.MaximumCellsPerObject = 16;
	Result.CellSizeCm = 100;
	Result.MaximumCoordinateMagnitudeCm = 10000;
	Result.MaximumObjectsPerTick = 8;
	Result.MaximumQueriesPerTick = 8;
	Result.MaximumPlacementsPerTick = 16;
	Result.MaximumCullUpdatesPerTick = 16;
	return Result;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeMesoCullPlannerDeterminismTest,
	"Mattekar.Biome.MesoCullPlanner.Determinism",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeMesoCullPlannerDeterminismTest::RunTest(const FString&)
{
	const uint64 WorldEpoch = 7;
	const uint32 Landblock = 0x0F5A;
	const TArray<FAcBiomeMesoPlacementInput> Forward = {
		MakePlacement(1, 0, 0), MakePlacement(2, 80, 0), MakePlacement(3, 240, 0)};
	const TArray<FAcBiomeMesoPlacementInput> Reverse = {
		Forward[2], Forward[1], Forward[0]};
	FAcBiomeMesoObjectInput LowObject = MakeCircle(10, 1, Landblock, 0, 0, 100);
	FAcBiomeMesoObjectInput HighObject = MakeCircle(20, 1, Landblock, 240, 0, 20);
	FAcBiomeMesoCullPlanner First(SmallLimits());
	FAcBiomeMesoCullPlanner Second(SmallLimits());
	First.BeginWorld(WorldEpoch);
	Second.BeginWorld(WorldEpoch);
	FString Error;
	TestTrue(TEXT("forward registration succeeds"),
		First.RegisterLandblock(WorldEpoch, Landblock, 1, Forward, Error));
	TestTrue(TEXT("reverse registration succeeds"),
		Second.RegisterLandblock(WorldEpoch, Landblock, 1, Reverse, Error));
	TestTrue(TEXT("first initial plan drains"), Drain(First));
	TestTrue(TEXT("second initial plan drains"), Drain(Second));
	TestTrue(TEXT("first high-id object succeeds"), First.UpsertObject(WorldEpoch, HighObject, Error));
	TestTrue(TEXT("first low-id object succeeds"), First.UpsertObject(WorldEpoch, LowObject, Error));
	TestTrue(TEXT("second low-id object succeeds"), Second.UpsertObject(WorldEpoch, LowObject, Error));
	TestTrue(TEXT("second high-id object succeeds"), Second.UpsertObject(WorldEpoch, HighObject, Error));
	TestTrue(TEXT("first object plan drains"), Drain(First));
	TestTrue(TEXT("second object plan drains"), Drain(Second));
	TestEqual(TEXT("first plan reaches Ready"),
		static_cast<uint8>(First.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	TestEqual(TEXT("second plan reaches Ready"),
		static_cast<uint8>(Second.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	for (const FAcBiomeMesoPlacementInput& Placement : Forward)
	{
		TestEqual(TEXT("permuted inputs produce the same committed mask"),
			First.IsPlacementCulled(Landblock, Placement.PlacementKey),
			Second.IsPlacementCulled(Landblock, Placement.PlacementKey));
	}
	TestTrue(TEXT("first placement is culled"),
		First.IsPlacementCulled(Landblock, MakeKey(1)));
	TestTrue(TEXT("second placement is culled"),
		First.IsPlacementCulled(Landblock, MakeKey(2)));
	TestTrue(TEXT("third placement is culled"),
		First.IsPlacementCulled(Landblock, MakeKey(3)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeMesoCullPlannerBudgetTest,
	"Mattekar.Biome.MesoCullPlanner.BudgetsAndPriority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeMesoCullPlannerBudgetTest::RunTest(const FString&)
{
	FAcBiomeMesoCullLimits Limits = SmallLimits();
	Limits.MaximumObjectsPerTick = 1;
	Limits.MaximumQueriesPerTick = 1;
	Limits.MaximumPlacementsPerTick = 1;
	Limits.MaximumCullUpdatesPerTick = 1;
	FAcBiomeMesoCullPlanner Planner(Limits);
	Planner.BeginWorld(11);
	FString Error;
	const TArray<FAcBiomeMesoPlacementInput> LowPlacements = {
		MakePlacement(1, 0, 0), MakePlacement(2, 10, 0)};
	const TArray<FAcBiomeMesoPlacementInput> HighPlacements = {
		MakePlacement(3, 1000, 0)};
	TestTrue(TEXT("low-priority block registers"),
		Planner.RegisterLandblock(11, 0x0101, 1, LowPlacements, Error));
	TestTrue(TEXT("player-local block registers"),
		Planner.RegisterLandblock(11, 0x0202, 1, HighPlacements, Error));
	TestTrue(TEXT("initial priority plans drain"), Drain(Planner));
	TestTrue(TEXT("nonlocal object queues"),
		Planner.UpsertObject(11, MakeCircle(1, 1, 0x0101, 0, 0, 50), Error));
	TestTrue(TEXT("player-local object queues"),
		Planner.UpsertObject(11, MakeCircle(2, 1, 0x0202, 1000, 0, 50, true), Error));
	TestEqual(TEXT("pending work is fail-hidden"),
		static_cast<uint8>(Planner.GetReadiness(0x0101).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	for (int32 Tick = 0; Tick < 16 &&
		Planner.GetReadiness(0x0202).Status != EAcBiomeMesoCullReadiness::Ready; ++Tick)
	{
		Planner.Tick();
	}
	TestEqual(TEXT("player-local dirty block is serviced first"),
		static_cast<uint8>(Planner.GetReadiness(0x0202).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	TestEqual(TEXT("nonlocal block remains fail-hidden"),
		static_cast<uint8>(Planner.GetReadiness(0x0101).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	Planner.Tick();
	TestEqual(TEXT("partial placement pass remains fail-hidden"),
		static_cast<uint8>(Planner.GetReadiness(0x0101).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestTrue(TEXT("bounded pass drains"), Drain(Planner));
	TestEqual(TEXT("bounded pass eventually reaches Ready"),
		static_cast<uint8>(Planner.GetReadiness(0x0101).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeMesoCullPlannerInvalidationTest,
	"Mattekar.Biome.MesoCullPlanner.InvalidationAndGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeMesoCullPlannerInvalidationTest::RunTest(const FString&)
{
	FAcBiomeMesoCullLimits Limits = SmallLimits();
	Limits.MaximumPlacementsPerTick = 1;
	FAcBiomeMesoCullPlanner Planner(Limits);
	Planner.BeginWorld(21);
	const uint32 Landblock = 0x0303;
	const TArray<FAcBiomeMesoPlacementInput> Placements = {
		MakePlacement(1, 0, 0, 0),
		MakePlacement(2, 100, 0, 0),
		MakePlacement(3, 150, 0, 100),
		MakePlacement(4, 150, 0, 101)};
	FString Error;
	TestTrue(TEXT("landblock registers"),
		Planner.RegisterLandblock(21, Landblock, 5, Placements, Error));
	TestTrue(TEXT("initial invalidation fixture drains"), Drain(Planner));
	const TArray<FAcBiomeMesoPlacementInput> InvalidPlacements = {
		MakePlacement(1, 0, 0), MakePlacement(1, 100, 0)};
	TestFalse(TEXT("invalid newer stream generation is rejected"),
		Planner.RegisterLandblock(21, Landblock, 6, InvalidPlacements, Error));
	TestEqual(TEXT("failed newer registration invalidates the old committed plan"),
		static_cast<uint8>(Planner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestFalse(TEXT("unrelated oversized object creates a removable overflow hold"),
		Planner.UpsertObject(21, MakeCircle(77, 1, Landblock, 0, 0, 2000), Error));
	TestTrue(TEXT("unrelated overflow record removes"), Planner.RemoveObject(21, 77, 1));
	TestEqual(TEXT("overflow removal preserves the failed-registration hold"),
		static_cast<uint8>(Planner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestTrue(TEXT("corrected newer stream generation registers"),
		Planner.RegisterLandblock(21, Landblock, 6, Placements, Error));
	TestTrue(TEXT("corrected registration drains"), Drain(Planner));
	FAcBiomeMesoObjectInput Capsule = MakeCircle(9, 3, Landblock, 0, 0, 50);
	Capsule.Shape = EAcBiomeMesoCullShape::Capsule;
	Capsule.EndXcm = 100;
	TestTrue(TEXT("capsule queues"), Planner.UpsertObject(21, Capsule, Error));
	Planner.Tick();
	FAcBiomeMesoObjectInput Moved = Capsule;
	Moved.StartXcm = 150;
	Moved.EndXcm = 150;
	Moved.MinimumZcm = 100;
	Moved.MaximumZcm = 101;
	TestTrue(TEXT("same object epoch may move"), Planner.UpsertObject(21, Moved, Error));
	TestEqual(TEXT("move invalidates the partial plan"),
		static_cast<uint8>(Planner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestTrue(TEXT("moved object plan drains"), Drain(Planner));
	TestFalse(TEXT("old capsule result does not leak through invalidation"),
		Planner.IsPlacementCulled(Landblock, MakeKey(1)));
	TestFalse(TEXT("unrelated Z interval remains visible"),
		Planner.IsPlacementCulled(Landblock, MakeKey(2)));
	TestTrue(TEXT("moved circle culls its exact Z interval"),
		Planner.IsPlacementCulled(Landblock, MakeKey(3)));
	TestFalse(TEXT("half-open Z maximum excludes the boundary"),
		Planner.IsPlacementCulled(Landblock, MakeKey(4)));
	TestFalse(TEXT("stale object epoch is rejected"),
		Planner.UpsertObject(21, MakeCircle(9, 2, Landblock, 0, 0, 50), Error));
	TestFalse(TEXT("stale world epoch is rejected"),
		Planner.UpsertObject(20, MakeCircle(10, 1, Landblock, 0, 0, 50), Error));
	TestFalse(TEXT("stale removal is rejected"), Planner.RemoveObject(21, 9, 2));
	TestTrue(TEXT("matching removal succeeds"), Planner.RemoveObject(21, 9, 3));
	TestTrue(TEXT("removal plan drains"), Drain(Planner));
	TestFalse(TEXT("removal restores the placement"),
		Planner.IsPlacementCulled(Landblock, MakeKey(3)));
	Planner.StreamOutLandblock(21, Landblock, 4);
	TestEqual(TEXT("stale stream-out is ignored"), Planner.GetRegisteredLandblockCount(), 1);
	Planner.StreamOutLandblock(21, Landblock, 6);
	TestEqual(TEXT("matching stream-out invalidates the block"),
		static_cast<uint8>(Planner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Invalid));
	Planner.BeginWorld(22);
	TestEqual(TEXT("world epoch change clears every index"), Planner.GetRegisteredPlacementCount(), 0);
	TestEqual(TEXT("world epoch change clears objects"), Planner.GetRegisteredObjectCount(), 0);
	Planner.Reset();
	TestFalse(TEXT("epoch zero cannot admit objects after Reset"),
		Planner.UpsertObject(0, MakeCircle(10, 1, Landblock, 0, 0, 50), Error));
	TestFalse(TEXT("epoch zero cannot remove objects after Reset"),
		Planner.RemoveObject(0, 10, 1));
	Planner.BeginWorld(0);
	TestEqual(TEXT("BeginWorld zero leaves the planner reset"), Planner.GetRegisteredObjectCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeMesoCullPlannerOverflowTest,
	"Mattekar.Biome.MesoCullPlanner.FailHiddenOverflow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeMesoCullPlannerOverflowTest::RunTest(const FString&)
{
	FAcBiomeMesoCullLimits Limits = SmallLimits();
	Limits.MaximumObjectsResident = 1;
	Limits.MaximumCellsPerObject = 2;
	FAcBiomeMesoCullPlanner Planner(Limits);
	Planner.BeginWorld(31);
	const uint32 Landblock = 0x0404;
	const uint32 OtherLandblock = 0x0505;
	const TArray<FAcBiomeMesoPlacementInput> Placements = {MakePlacement(1, 0, 0)};
	const TArray<FAcBiomeMesoPlacementInput> OtherPlacements = {MakePlacement(2, 500, 0)};
	FString Error;
	TestTrue(TEXT("overflow fixture registers"),
		Planner.RegisterLandblock(31, Landblock, 1, Placements, Error));
	TestTrue(TEXT("second overflow fixture registers"),
		Planner.RegisterLandblock(31, OtherLandblock, 1, OtherPlacements, Error));
	TestTrue(TEXT("overflow fixtures drain"), Drain(Planner));
	TestTrue(TEXT("first object is admitted"),
		Planner.UpsertObject(31, MakeCircle(1, 1, Landblock, 50, 50, 10), Error));
	TestFalse(TEXT("object cap rejects the second object"),
		Planner.UpsertObject(31, MakeCircle(2, 1, Landblock, 50, 50, 10), Error));
	TestEqual(TEXT("object overflow is fail-hidden"),
		static_cast<uint8>(Planner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestTrue(TEXT("overflowed block has no schedulable work"), Drain(Planner));
	TestEqual(TEXT("overflow never promotes itself to Ready"),
		static_cast<uint8>(Planner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestFalse(TEXT("moving the rejected object remains rejected at the object cap"),
		Planner.UpsertObject(31, MakeCircle(2, 1, OtherLandblock, 500, 0, 10), Error));
	TestTrue(TEXT("old overflow block rebuild drains"), Drain(Planner));
	TestEqual(TEXT("moving an overflow record releases its old block"),
		static_cast<uint8>(Planner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	TestEqual(TEXT("moving an overflow record hides its new block"),
		static_cast<uint8>(Planner.GetReadiness(OtherLandblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestTrue(TEXT("new stream generation registers while overflow remains recorded"),
		Planner.RegisterLandblock(31, OtherLandblock, 2, OtherPlacements, Error));
	TestTrue(TEXT("streamed overflow block has no schedulable work"), Drain(Planner));
	TestEqual(TEXT("stream registration cannot forget the rejected object"),
		static_cast<uint8>(Planner.GetReadiness(OtherLandblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestTrue(TEXT("removing the rejected object clears its overflow record"),
		Planner.RemoveObject(31, 2, 1));
	TestTrue(TEXT("overflow removal rebuild drains"), Drain(Planner));
	TestEqual(TEXT("overflow removal allows a fresh atomic plan"),
		static_cast<uint8>(Planner.GetReadiness(OtherLandblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	FAcBiomeMesoObjectInput Oversized = MakeCircle(1, 1, Landblock, 0, 0, 500);
	TestFalse(TEXT("oversized spatial query is rejected"),
		Planner.UpsertObject(31, Oversized, Error));
	TestEqual(TEXT("failed update retains only the overflow state"),
		Planner.GetRegisteredObjectCount(), 0);
	TestEqual(TEXT("spatial overflow is fail-hidden"),
		static_cast<uint8>(Planner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));

	FAcBiomeMesoCullLimits GlobalLimits = SmallLimits();
	GlobalLimits.MaximumObjectsResident = 1;
	GlobalLimits.MaximumOverflowObjectsResident = 1;
	FAcBiomeMesoCullPlanner GlobalPlanner(GlobalLimits);
	GlobalPlanner.BeginWorld(41);
	TestTrue(TEXT("global-overflow first block registers"),
		GlobalPlanner.RegisterLandblock(41, Landblock, 1, Placements, Error));
	TestTrue(TEXT("global-overflow second block registers"),
		GlobalPlanner.RegisterLandblock(41, OtherLandblock, 1, OtherPlacements, Error));
	TestTrue(TEXT("global-overflow fixtures drain"), Drain(GlobalPlanner));
	TestTrue(TEXT("global-overflow accepted object is admitted"),
		GlobalPlanner.UpsertObject(41, MakeCircle(10, 1, Landblock, 0, 0, 10), Error));
	TestFalse(TEXT("first rejected object consumes the overflow-record bound"),
		GlobalPlanner.UpsertObject(41, MakeCircle(11, 1, Landblock, 0, 0, 10), Error));
	TestFalse(TEXT("second rejected object latches global fail-hidden"),
		GlobalPlanner.UpsertObject(41, MakeCircle(12, 1, OtherLandblock, 500, 0, 10), Error));
	TestEqual(TEXT("global overflow hides the first block"),
		static_cast<uint8>(GlobalPlanner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestEqual(TEXT("global overflow hides the second block"),
		static_cast<uint8>(GlobalPlanner.GetReadiness(OtherLandblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
	TestEqual(TEXT("global overflow exposes no schedulable work"),
		GlobalPlanner.GetPendingLandblockCount(), 0);
	GlobalPlanner.BeginWorld(42);
	TestTrue(TEXT("new epoch accepts a fresh block after global overflow"),
		GlobalPlanner.RegisterLandblock(42, Landblock, 1, Placements, Error));
	TestTrue(TEXT("new epoch drains after global overflow"), Drain(GlobalPlanner));
	TestEqual(TEXT("new epoch clears the global fail-hidden latch"),
		static_cast<uint8>(GlobalPlanner.GetReadiness(Landblock).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	return true;
}

#endif
