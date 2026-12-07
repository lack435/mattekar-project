#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicTestBank.h"
#include "Misc/AutomationTest.h"

TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> LoadAcMusicTestBank(FAutomationTestBase& Test)
{
	FString Error;
	EAcMusicBankLoadFailure Failure = EAcMusicBankLoadFailure::None;
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::LoadShipped(Error, &Failure);
	if (Failure == EAcMusicBankLoadFailure::NotFetched)
	{
		Test.AddWarning(TEXT("Skipped: ") + Error);
	}
	else if (!Bank)
	{
		Test.AddError(TEXT("The shipped bank is malformed: ") + Error);
	}
	return Bank;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicShippedBankFetchedTest,
	"Mattekar.Audio.Music.Samples.ShippedBankIsFetched",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicShippedBankFetchedTest::RunTest(const FString&)
{
	FString Error;
	if (!FAcMusicSampleBank::LoadShipped(Error))
	{
		// Names the missing recording and the fetch command.
		AddError(Error);
		return false;
	}
	return true;
}
#endif
