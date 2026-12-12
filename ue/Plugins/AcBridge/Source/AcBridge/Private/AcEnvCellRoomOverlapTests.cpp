#if WITH_DEV_AUTOMATION_TESTS
#include "AcEnvCellRoomOverlap.h"
#include "AcWorldStreamerTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvCellRoomOverlapTest, "Mattekar.Streaming.WorldStreamer.OverlappingInterior",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Retail places two hilltop sanctuaries at 0xCE94, one turned about 180 deg, whose lower halls
// overlap (#7837). From inside one, the other's overlapping rooms are left out; rooms that only
// meet it, or stand apart, stream as before.
bool FAcEnvCellRoomOverlapTest::RunTest(const FString&)
{
	FAcEnvCellRoomOverlap Overlap;
	// The hall shape's mesh box (0x03F40000) runs back from the hilltop's door, below ground; the
	// upper room sits under the hilltop. Measured from the live shells.
	const FBox Hall = FBox::BuildAABB(FVector(0.0, -1385.0, -357.0), FVector(610.0, 893.0, 286.0));
	const FBox Upper = FBox::BuildAABB(FVector(0.0, 0.0, 197.0), FVector(368.0, 368.0, 206.0));
	const FTransform Hilltop(FRotator::ZeroRotator, FVector(-10.0, 1346.0, 2000.0));
	const FTransform Turned(FRotator(0.0, -178.1, 0.0), FVector(0.0, 0.0, 2000.0));
	constexpr uint32 OtherHall = 0xCE940102;
	constexpr uint32 OtherUpper = 0xCE940105;
	constexpr uint32 OwnHall = 0xCE940107;
	constexpr uint32 OwnUpper = 0xCE94010A;
	Overlap.Record(OtherHall, Hilltop, Hall);
	Overlap.Record(OtherUpper, Hilltop, Upper);
	Overlap.Record(OwnHall, Turned, Hall);
	Overlap.Record(OwnUpper, Turned, Upper);
	// A neighbour whose wall meets the own upper room's, 5 cm into it (a shared wall, the depth nudge).
	constexpr uint32 Neighbour = 0xCE940120;
	Overlap.Record(Neighbour, FTransform(FVector(0.0, -731.0, 2000.0)), Upper);
	// A building down the street, and a cell never built, which has no room to measure.
	constexpr uint32 Distant = 0xCE940130;
	Overlap.Record(Distant, FTransform(FVector(5000.0, 0.0, 2000.0)), Hall);
	constexpr uint32 Unbuilt = 0xCE940140;

	const TArray<uint32> Found = Overlap.FindOverlapping({OwnHall, OwnUpper},
		{OtherHall, OtherUpper, OwnHall, OwnUpper, Neighbour, Distant, Unbuilt});
	TestTrue(TEXT("the other sanctuary's hall, running through the own hall, is left out"), Found.Contains(OtherHall));
	TestFalse(TEXT("the other sanctuary's upper room, clear of the own rooms, still streams"), Found.Contains(OtherUpper));
	TestFalse(TEXT("the player's own rooms always stream"), Found.Contains(OwnHall) || Found.Contains(OwnUpper));
	TestFalse(TEXT("a room sharing a wall still streams"), Found.Contains(Neighbour));
	TestFalse(TEXT("a distant building still streams"), Found.Contains(Distant));
	TestFalse(TEXT("an unmeasured cell still streams"), Found.Contains(Unbuilt));

	// From the other sanctuary's hall, its building is its visible cells; the turned hall goes.
	FAcEnvCell Standing;
	Standing.Visible = {0x0105};
	TSet<uint32> Desired = {OtherHall, OtherUpper, OwnHall, OwnUpper, Distant};
	TSet<uint32> PortalRequired = {OwnHall, Distant};
	Overlap.Prune(OtherHall, &Standing, Desired, PortalRequired);
	TestTrue(TEXT("only the overlapping hall leaves the desired cells"), Desired.Num() == 4 && !Desired.Contains(OwnHall));
	TestTrue(TEXT("and the portal release does not wait for it"), PortalRequired.Num() == 1 && PortalRequired.Contains(Distant));

	// A retired room is still known; one forgotten (its record changed) streams until built again.
	Overlap.Forget(OtherHall);
	TestTrue(TEXT("a forgotten room is not left out"), Overlap.FindOverlapping({OwnHall}, {OtherHall}).IsEmpty());
	return true;
}
#endif
