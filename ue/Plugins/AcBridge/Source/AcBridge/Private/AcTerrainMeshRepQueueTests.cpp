#include "AcTerrainMeshRepQueue.h"

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTerrainMeshRepQueueTest, "Mattekar.Streaming.TerrainFieldsNearestFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FAcTerrainMeshRepQueueTest::RunTest(const FString& Parameters)
{
	FAcTerrainMeshRepQueue Queue;
	TArray<uint32> Built;
	const auto Add = [&Queue, &Built](uint32 Word) { Queue.Add(Word, [&Built, Word]() { Built.Add(Word); }); };
	const auto RunAll = [&Queue]() { while (Queue.RunNearest()) {} };

	// A window left behind, then the player's new one, added west to east as the streamer spawns it.
	for (const uint32 Word : {0xA1B4u, 0xA9B4u, 0x7564u, 0x7C64u, 0x7D64u, 0x7D66u, 0x7E64u})
	{
		Add(Word);
	}
	Queue.Update(0x7D64, [](uint32 Word) { return Word < 0x8000; });
	RunAll();
	TestEqual(TEXT("the player's block first, then outward; blocks left behind are not built"), Built,
		TArray<uint32>{0x7D64, 0x7C64, 0x7E64, 0x7D66, 0x7564});

	// Walking on re-sorts what still waits.
	Built.Reset();
	for (const uint32 Word : {0x7D64u, 0x8064u}) { Add(Word); }
	Queue.Update(0x7D64, [](uint32) { return true; });
	Queue.Update(0x8064, [](uint32) { return true; });
	RunAll();
	TestEqual(TEXT("nearest to where the player is now"), Built, TArray<uint32>{0x8064, 0x7D64});

	// A block spawned again builds once, from its latest geometry.
	int32 First = 0;
	int32 Second = 0;
	Queue.Add(0x7D64, [&First]() { ++First; });
	Queue.Add(0x7D64, [&Second]() { ++Second; });
	RunAll();
	TestTrue(TEXT("only the later build of a block runs"), First == 0 && Second == 1);
	TestFalse(TEXT("a task that finds nothing waiting ends"), Queue.RunNearest());
	return true;
}

#endif
