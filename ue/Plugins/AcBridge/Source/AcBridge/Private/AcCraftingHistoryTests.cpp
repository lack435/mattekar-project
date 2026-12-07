#include "AcCraftingModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingResultHistoryTest,
	"Mattekar.Crafting.ResultHistory.SessionBoundaries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingResultHistoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcCraftingModel* Model = NewObject<UAcCraftingModel>();
	Model->ReplaceSession(1u, 2u, 3u, 10u, 4u, true, false);
	for (int32 Index = 1; Index <= 10; ++Index)
	{
		Model->AppendResultHistory(FString::Printf(TEXT("Result %d"), Index));
	}

	TestEqual(TEXT("History remains bounded"),
		Model->GetResultHistory().Num(), UAcCraftingModel::MaxResultHistoryEntries);
	TestEqual(TEXT("Oldest overflow entry is discarded"),
		Model->GetResultHistory()[0], FString(TEXT("Result 3")));
	TestEqual(TEXT("Newest entry is retained"),
		Model->GetResultHistory().Last(), FString(TEXT("Result 10")));

	Model->ReplaceLatestResultHistory(TEXT("Result 10 refined"));
	TestEqual(TEXT("Authoritative refinement replaces only the newest result"),
		Model->GetResultHistory().Last(), FString(TEXT("Result 10 refined")));
	Model->ReplaceSession(1u, 2u, 3u, 11u, 5u, true, false);
	TestEqual(TEXT("A new crafting generation preserves player-session history"),
		Model->GetResultHistory().Num(), UAcCraftingModel::MaxResultHistoryEntries);

	Model->ReplaceSession(1u, 3u, 3u, 1u, 5u, true, false);
	TestTrue(TEXT("A player epoch change clears prior-session history"),
		Model->GetResultHistory().IsEmpty());
	Model->ReplaceLatestResultHistory(TEXT("Stale refinement"));
	TestTrue(TEXT("A refinement cannot create a result in empty history"),
		Model->GetResultHistory().IsEmpty());

	Model->AppendResultHistory(TEXT("Current player result"));
	Model->ReplaceSession(2u, 3u, 3u, 1u, 5u, true, false);
	TestTrue(TEXT("A bridge epoch change clears prior-session history"),
		Model->GetResultHistory().IsEmpty());

	Model->AppendResultHistory(TEXT("Connected result"));
	Model->SetUnavailable();
	TestTrue(TEXT("An unavailable crafting snapshot clears result history"),
		Model->GetResultHistory().IsEmpty());
	return true;
}

#endif
