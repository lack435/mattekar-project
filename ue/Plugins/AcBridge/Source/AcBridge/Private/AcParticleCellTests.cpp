#include "AcParticleCells.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcPresentationFrame.h"
#include "AcWorldStreamer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleCellStateTest, "Mattekar.Particles.Cells.Snapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleCellStateTest::RunTest(const FString&)
{
	FAcParticleCells State;
	TUniquePtr<AcParticleCellFrame> Frame = MakeUnique<AcParticleCellFrame>();
	Frame->epoch = 7;
	Frame->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	Frame->count = 2;
	Frame->cells[0] = {0x00AF0118, AC_PARTICLE_CELL_ELIGIBLE};
	Frame->cells[1] = {0xA9B40001, 0};
	TestFalse(TEXT("Unknown cell is not assumed present"), State.IsEligible(0x00AF0118));
	const uint32 InitialRevision = State.GetRevision();
	TestTrue(TEXT("Complete sorted snapshot accepted"), State.Consume(*Frame, 7, 3, 9));
	TestTrue(TEXT("Env cell eligible"), State.IsEligible(0x00AF0118));
	TestFalse(TEXT("Hidden land cell ineligible"), State.IsEligible(0xA9B40001));
	TestTrue(TEXT("New membership advances the revision"), State.GetRevision() != InitialRevision);
	const uint32 SettledRevision = State.GetRevision();
	TestTrue(TEXT("Identical snapshot accepted"), State.Consume(*Frame, 7, 3, 9));
	TestEqual(TEXT("Identical membership keeps the revision"), State.GetRevision(), SettledRevision);
	Frame->cells[1].flags = AC_PARTICLE_CELL_ELIGIBLE;
	TestTrue(TEXT("Grown snapshot accepted"), State.Consume(*Frame, 7, 3, 9));
	TestTrue(TEXT("Added cell advances the revision"), State.GetRevision() != SettledRevision);
	Frame->cells[1].flags = 0;
	State.Consume(*Frame, 7, 3, 9);
	TestEqual(TEXT("Restored membership is one revision further"), State.NumEligible(), 1);
	for (uint32 Failure : {AC_PARTICLE_CELLS_FAULT, AC_PARTICLE_CELLS_TRUNCATED})
	{
		Frame->flags = AC_PARTICLE_CELLS_READY | Failure;
		Frame->count = 0;
		TestFalse(TEXT("Incomplete snapshot rejected"), State.Consume(*Frame, 7, 3, 9));
		TestTrue(TEXT("Incomplete does not mean absent"), State.IsEligible(0x00AF0118));
	}
	Frame->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	Frame->count = 2;
	Frame->cells[1] = Frame->cells[0];
	TestFalse(TEXT("Duplicate rows rejected atomically"), State.Consume(*Frame, 7, 3, 9));
	TestEqual(TEXT("Malformed snapshot retains good set"), State.NumEligible(), 1);
	Frame->count = AC_BRIDGE_MAX_PARTICLE_CELLS + 1;
	TestFalse(TEXT("Overflow rejected before indexing"), State.Consume(*Frame, 7, 3, 9));
	Frame->count = 0;
	const uint32 BeforeEmpty = State.GetRevision();
	TestTrue(TEXT("Complete empty snapshot is authoritative"), State.Consume(*Frame, 7, 3, 9));
	TestEqual(TEXT("Empty replaces previous eligibility"), State.NumEligible(), 0);
	TestTrue(TEXT("Emptying advances the revision"), State.GetRevision() != BeforeEmpty);
	TestTrue(TEXT("Repeated empty snapshot accepted"), State.Consume(*Frame, 7, 3, 9));
	TestEqual(TEXT("Empty on empty keeps the revision"), State.GetRevision(), BeforeEmpty + 1);
	Frame->count = 1;
	State.Consume(*Frame, 7, 3, 9);
	Frame->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_FAULT;
	const uint32 BeforeWorldChange = State.GetRevision();
	State.Consume(*Frame, 7, 3, 10);
	TestEqual(TEXT("World change cannot retain old cells"), State.NumEligible(), 0);
	TestTrue(TEXT("Epoch reset of a populated set advances the revision"), State.GetRevision() != BeforeWorldChange);
	Frame->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	State.Consume(*Frame, 7, 3, 10);
	TestFalse(TEXT("Mismatched particle epoch rejected"), State.Consume(*Frame, 8, 3, 10));
	TestEqual(TEXT("Particle reset clears old cells"), State.NumEligible(), 0);
	State.Consume(*Frame, 7, 3, 10);
	Frame->flags = 0;
	State.Consume(*Frame, 7, 4, 10);
	TestEqual(TEXT("Bridge reset clears old cells"), State.NumEligible(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleResidencyTest, "Mattekar.Particles.Cells.NativeResidency",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleResidencyTest::RunTest(const FString&)
{
	FAcParticleCells State;
	TSet<uint32> Blocks;
	Blocks.Add(0xDA55u);
	TSet<uint32> Rooms;
	Rooms.Add(0xDA5501EBu);
	State.ConsumeRealized(Blocks, Rooms, 3, 9);
	TestTrue(TEXT("Built room admitted"), State.IsEligible(0xDA5501EBu));
	TestTrue(TEXT("Realized exterior block includes its last tile"), State.IsEligible(0xDA550040u));
	TestFalse(TEXT("Another room in the same block still needs its own build"), State.IsEligible(0xDA5501ECu));
	TestFalse(TEXT("Tile number outside the 8 by 8 grid is rejected"), State.IsEligible(0xDA550041u));
	TestFalse(TEXT("Neighboring exterior block is ineligible"), State.IsEligible(0xDA560001u));
	TestEqual(TEXT("Counts the 64 exterior cells and the separate room"), State.NumEligible(), 65);
	const uint32 Revision = State.GetRevision();
	State.ConsumeRealized(Blocks, Rooms, 3, 9);
	TestEqual(TEXT("Steady membership keeps its revision"), State.GetRevision(), Revision);

	Blocks.Reset();
	Rooms.Remove(0xDA5501EBu);
	Rooms.Add(0xA9B40141u);
	State.ConsumeRealized(Blocks, Rooms, 3, 10);
	TestTrue(TEXT("The newly built destination is admitted"), State.IsEligible(0xA9B40141u));
	TestFalse(TEXT("The old room retires"), State.IsEligible(0xDA5501EBu));
	TestFalse(TEXT("An enclosed destination can omit exterior blocks"), State.IsEligible(0xDA550040u));
	TestTrue(TEXT("Room transition advances the revision"), State.GetRevision() != Revision);

	TUniquePtr<AcParticleCellFrame> Retail = MakeUnique<AcParticleCellFrame>();
	Retail->epoch = 1;
	Retail->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	TestTrue(TEXT("Switch accepts the retail census"), State.Consume(*Retail, 1, 3, 10));
	TestEqual(TEXT("Retail census replaces native membership"), State.NumEligible(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleParentCellTest, "Mattekar.Particles.Cells.ParentPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleParentCellTest::RunTest(const FString&)
{
	TestEqual(TEXT("Parent tile is x-major"), FAcParticleCells::OutdoorParentCell(0xA9B4, FVector(25, 49, 999)), 0xA9B4000bu);
	TestEqual(TEXT("Exact boundary enters next tile"), FAcParticleCells::OutdoorParentCell(0xA9B4, FVector(24, 0, 0)), 0xA9B40009u);
	TestEqual(TEXT("Tiny negative snaps to zero like retail"), FAcParticleCells::OutdoorParentCell(0xA9B4, FVector(-0.0001, 0, 0)), 0xA9B40001u);
	TestEqual(TEXT("Placement crossing a block uses the destination cell"), FAcParticleCells::OutdoorParentCell(0xA9B4, FVector(-1, 192, 0)), 0xA8B50039u);
	TestEqual(TEXT("Off-map parent has no cell"), FAcParticleCells::OutdoorParentCell(0, FVector(-1, 0, 0)), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleRoomAdmissionTest, "Mattekar.Particles.Cells.NativeRoomAdmission",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcNativeParticleRoomAdmissionTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("World for realized room actor"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Room = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Realized room actor"), Room))
	{
		return false;
	}

	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	FWorldPresentationContextV1 Context;
	Context.SourceEpoch = {3, 9, 0};
	Context.bSuppressOverworld = true;
	constexpr uint32 BuiltCell = 0xDA5501EBu;
	constexpr uint32 MissingCell = 0xDA5501ECu;
	constexpr uint32 ReplacementCell = 0xDA5501EDu;
	Streamer->EnvCellsByCell.Add(BuiltCell, FAcEnvCell{});
	Streamer->EnvCellActors.FindOrAdd(BuiltCell).Add(Room);
	Streamer->EnvCellActors.FindOrAdd(MissingCell);

	FAcParticleCells Admission;
	Streamer->PublishParticleCellAdmission(Context, Admission);
	TestTrue(TEXT("Completed room with data is admitted"), Admission.IsEligible(BuiltCell));
	TestFalse(TEXT("Missing-cell readiness placeholder is excluded"), Admission.IsEligible(MissingCell));

	Streamer->EnvCellActors.Remove(BuiltCell);
	Streamer->EnvCellActors.FindOrAdd(ReplacementCell);
	Streamer->PublishParticleCellAdmission(Context, Admission);
	TestEqual(TEXT("Same-size placeholder replacement retires a formerly eligible room"), Admission.NumEligible(), 0);

	Streamer->EnvCellsByCell.Add(ReplacementCell, FAcEnvCell{});
	Streamer->EnvCellActors[ReplacementCell].Add(Room);
	Streamer->PublishParticleCellAdmission(Context, Admission);
	TestTrue(TEXT("Completed replacement room is admitted"), Admission.IsEligible(ReplacementCell));
	Streamer->EnvCellsByCell.Remove(ReplacementCell);
	Streamer->PublishParticleCellAdmission(Context, Admission);
	TestFalse(TEXT("Evicted data revokes admission even while an actor awaits retirement"),
		Admission.IsEligible(ReplacementCell));
	return true;
}
#endif
