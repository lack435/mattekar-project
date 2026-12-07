#include "AcNativeServerPath.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcRemoteMovement.h"
#include "Misc/AutomationTest.h"

// #7283 option A: Accurate Creature Paths draw creatures on the server's path; another player keeps the ordinary
// smoother (drawn 0.3 s behind on the server's path, players looked laggy).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeServerPathCreaturesOnlyTest, "Mattekar.Native.ServerPath.CreaturesOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeServerPathCreaturesOnlyTest::RunTest(const FString&)
{
	AcCore::FRemoteMotionProbe Creature;
	Creature.ObjectId = 0x80000007u;
	Creature.bCreature = true;
	Creature.LastServer = AcCore::FObjectPosition{};
	TestTrue(TEXT("A creature with a server position follows the server's path"),
		AcNativeServerPath::FollowsProbe(Creature));

	AcCore::FRemoteMotionProbe Player = Creature;
	Player.ObjectId = 0x50000002u;
	Player.bPlayer = true;
	TestFalse(TEXT("Another player does not"), AcNativeServerPath::FollowsProbe(Player));

	AcCore::FRemoteMotionProbe Unplaced = Creature;
	Unplaced.LastServer.reset();
	TestFalse(TEXT("Nor a creature with no server position yet"), AcNativeServerPath::FollowsProbe(Unplaced));

	AcCore::FRemoteMotionProbe Door = Creature;
	Door.bCreature = false;
	TestFalse(TEXT("Nor an object that is not a creature"), AcNativeServerPath::FollowsProbe(Door));
	return true;
}

#endif
