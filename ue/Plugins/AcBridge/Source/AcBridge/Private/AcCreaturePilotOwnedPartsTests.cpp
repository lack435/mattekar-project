#include "AcCreaturePilotOwnedParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotOwnedPartsTest,
	"AcBridge.CreaturePilot.OwnedParts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotOwnedPartsTest::RunTest(const FString& Parameters)
{
	// The armoured banderling's look swaps its head (part 14) for the capped head 0x01002C3A.
	const FString Json = TEXT(R"({"format":"mattekar-authored-creature-parts-1","parts":[{"part":14,"gfx":"0x01002C3A"}]})");
	FAcCreaturePilotOwnedParts Parts;
	FString Error;
	TestTrue(TEXT("a listed swap is accepted"), AcReadCreaturePilotOwnedParts(Json, Parts, Error));
	TestEqual(TEXT("part 14 owns the capped head"), Parts.GfxByPart.FindRef(14), 0x01002C3Au);
	// A whole number in decimal form names the same part, as promotion's validator takes it.
	FAcCreaturePilotOwnedParts Decimal;
	TestTrue(TEXT("a whole decimal part is accepted"), AcReadCreaturePilotOwnedParts(Json.Replace(TEXT(":14"), TEXT(":14.0")), Decimal, Error));
	TestEqual(TEXT("as the same part"), Decimal.GfxByPart.FindRef(14), 0x01002C3Au);
	for (const FString& Invalid : {
		Json.Replace(TEXT("parts-1"), TEXT("parts-2")),
		Json.Replace(TEXT("\"format\""), TEXT("\"note\":1,\"format\"")),
		Json.Replace(TEXT("\"part\":14,"), TEXT("\"part\":14,\"palette\":3,")),
		Json.Replace(TEXT(":14"), TEXT(":true")),
		Json.Replace(TEXT(":14"), TEXT(":14.5")),
		Json.Replace(TEXT(":14"), TEXT(":256")),
		Json.Replace(TEXT("0x01002C3A"), TEXT("0x02000E08")),
		Json.Replace(TEXT("0x01002C3A"), TEXT("0x01000000")),
		Json.Replace(TEXT("0x01002C3A"), TEXT("0x01002C3")),
		Json.Replace(TEXT("0x01002C3A"), TEXT("0x0100ZC3A")),
		Json.Replace(TEXT("[{\"part\":14,\"gfx\":\"0x01002C3A\"}]"), TEXT("[]")),
		Json.Replace(TEXT("}]"), TEXT("},{\"part\":14,\"gfx\":\"0x01002C3B\"}]"))})
	{
		FAcCreaturePilotOwnedParts Rejected;
		TestFalse(*FString::Printf(TEXT("rejected: %s"), *Invalid), AcReadCreaturePilotOwnedParts(Invalid, Rejected, Error));
	}

	TArray<uint32> Swaps;
	Swaps.SetNumZeroed(15);
	TestTrue(TEXT("no swaps are owned trivially"), Parts.OwnsEverySwap(Swaps));
	Swaps[14] = 0x01002C3A;
	TestTrue(TEXT("the listed cap is owned"), Parts.OwnsEverySwap(Swaps));
	Swaps[14] = 0x01002C3B;
	TestFalse(TEXT("another GfxObj on the same part is not"), Parts.OwnsEverySwap(Swaps));
	Swaps[14] = 0x01002C3A;
	Swaps[2] = 0x01001234;
	TestFalse(TEXT("an unlisted swapped part keeps the look Local"), Parts.OwnsEverySwap(Swaps));
	return true;
}
#endif
