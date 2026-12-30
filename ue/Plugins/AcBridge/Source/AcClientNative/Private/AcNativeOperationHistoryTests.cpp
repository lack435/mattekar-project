#include "AcNativeOperationHistory.h"
#include "AcNativeOperationText.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #8679: a /bug report's operation history. It holds a bounded number of entries, keeps the newest, and records the
// raises, casts and server answers a triager needs, never a chat line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeOperationHistoryTest,
	"Mattekar.NativeCore.Feedback.OperationHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static TArray<uint8> MessageWords(std::initializer_list<uint32> Words)
{
	TArray<uint8> Bytes;
	for (const uint32 Word : Words)
	{
		Bytes.Append(reinterpret_cast<const uint8*>(&Word), sizeof(Word));
	}
	return Bytes;
}

bool FAcNativeOperationHistoryTest::RunTest(const FString& Parameters)
{
	FAcOperationHistory History(3);
	const FDateTime Start(2026, 12, 17, 17, 0, 0);
	for (int32 Index = 1; Index <= 5; ++Index)
	{
		History.Record(FString::Printf(TEXT("entry %d"), Index), Start + FTimespan::FromSeconds(Index));
	}
	const TArray<FString> Lines = History.ReadLines();
	if (TestEqual(TEXT("the history holds at most its capacity"), Lines.Num(), 3))
	{
		TestTrue(TEXT("the oldest kept comes first"), Lines[0].EndsWith(TEXT("UTC entry 3")));
		TestTrue(TEXT("the newest comes last"), Lines[2].EndsWith(TEXT("UTC entry 5")));
		TestTrue(TEXT("each entry carries its time"), Lines[2].StartsWith(TEXT("2026-12-17 17:00:05.000 UTC")));
	}

	FString Text;
	const TArray<uint8> Raise = MessageWords({0xF7B1u, 7u, 0x0044u, 3u, 1234u});
	TestTrue(TEXT("a raise is kept"), AcNativeOperationText::DescribeGameAction(Raise.GetData(), Raise.Num(), Text));
	TestEqual(TEXT("a raise names the vital and its cost"), Text,
		FString(TEXT("Sent RaiseVital (action 0x0044, seq 7) vital=0x00000003 xp=1234")));
	const TArray<uint8> Talk = MessageWords({0xF7B1u, 8u, 0x0015u, 0x00410005u});
	TestFalse(TEXT("a chat line is never kept"), AcNativeOperationText::DescribeGameAction(Talk.GetData(), Talk.Num(), Text));
	const TArray<uint8> UseDone = MessageWords({0xF7B0u, 0x50000001u, 9u, 0x01C7u, 0x0402u});
	TestTrue(TEXT("a UseDone is kept"), AcNativeOperationText::DescribeGameEvent(UseDone.GetData(), UseDone.Num(), Text));
	TestEqual(TEXT("a UseDone names its error"), Text, FString(TEXT("Got UseDone error 0x0402")));
	const TArray<uint8> Gift = MessageWords({0xF7B1u, 9u, 0x00CDu, 0x80000001u, 0x80000002u, 25u});
	TestTrue(TEXT("a gift is kept"), AcNativeOperationText::DescribeGameAction(Gift.GetData(), Gift.Num(), Text));
	TestEqual(TEXT("a gift names who gets what, and how many"), Text,
		FString(TEXT("Sent GiveObject (action 0x00CD, seq 9) target=0x80000001 item=0x80000002 amount=25")));
	const TArray<uint8> Refused = MessageWords({0xF7B0u, 0x50000001u, 10u, 0x00A0u, 0x80000002u, 0x003Du});
	TestTrue(TEXT("a refused item move is kept"), AcNativeOperationText::DescribeGameEvent(Refused.GetData(), Refused.Num(), Text));
	TestEqual(TEXT("it names the item and why"), Text,
		FString(TEXT("Got InventoryServerSaveFailed item=0x80000002 error 0x003D")));
	return true;
}

#endif
