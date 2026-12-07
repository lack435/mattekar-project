#include "AcNativeGameplay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include <string_view>

static std::vector<uint8> MakeCompoundError(uint32 Code, std::string_view Argument, bool bWithString = true)
{
	std::vector<uint8> Bytes{bWithString ? uint8{0x8B} : uint8{0x8A}, 0x02, 0, 0};
	for (uint32 Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8>(Code >> Shift));
	}
	if (bWithString)
	{
		Bytes.push_back(static_cast<uint8>(Argument.size()));
		Bytes.push_back(static_cast<uint8>(Argument.size() >> 8));
		Bytes.insert(Bytes.end(), Argument.begin(), Argument.end());
		Bytes.resize((Bytes.size() + 3) & ~size_t{3}, 0);
	}
	return Bytes;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCompoundErrorTest,
	"Mattekar.NativeCore.Gameplay.CompoundWeenieError",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCompoundErrorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FCase
	{
		uint32 Code;
		std::string_view Argument;
		uint32 ChatType;
		const TCHAR* Text;
	};
	const FCase Cases[] = {
		{0x001E, "Ada", 0, TEXT("Ada is too busy to accept gifts right now.\n")},
		{0x046A, "Ada", 0, TEXT("Ada doesn't know what to do with that.\n")},
		{0x0052, "Ada %s%n", 7, TEXT("You fail to affect Ada %s%n because Ada %s%n is not a player killer!\n")},
		{0x004F, "Ada", 7, TEXT("You fail to affect Ada because $s cannot be harmed!\n")},
		{0x04BF, "", 0x1A, TEXT("The item was not suitable for salvaging.")},
		{0x04C0, "", 0x1A, TEXT("The item contains the wrong material.")},
		{0x04C0, "Steel", 0x1A, TEXT("The Steel contains the wrong material.")},
		{0x04CA, "Ada", 0x1A, TEXT("Only Ada may use that item's magic.")},
		{0x04D5, "Healing", 0, TEXT("You are currently wielding items which require a certain level of Healing.  Your Healing skill cannot be lowered while you are wielding these items.  Please remove these items and try again.\n")},
		{0x04DE, "A complete server sentence.\n", 0, TEXT("A complete server sentence.\n\n")},
		{0x04DF, "", 0, TEXT("\n")},
		{0x04F8, "Ada", 7, TEXT("Ada fails to affect you because you are not the same sort of player killer as Ada!\n")},
		{0x04FF, "Ada", 0x1A, TEXT("Ada is already at full health!")},
		{0x050B, "Wayfarers", 0, TEXT("Wayfarers is now an open fellowship; anyone may recruit new members.\n")},
		{0x050C, "Wayfarers", 0, TEXT("Wayfarers is now a closed fellowship.\n")},
		{0x050D, "Ada", 0, TEXT("Ada is now the leader of this fellowship.\n")},
		{0x0514, "Shields", 0, TEXT("You now have the maximum number of Shields hooked.  You cannot hook any additional Shields until you remove one or more from your house.\n")},
		{0x0518, "Ada", 0, TEXT("This fellowship is locked; Ada cannot be recruited into the fellowship.\n")},
		{0x051F, "Ada has you squelched.", 0x1A, TEXT("Message Blocked: Ada has you squelched.")},
		{0x0528, "ignored", 0, TEXT("The fellowship is locked; you cannot open locked fellowships.\n")},
		{0x054D, "Chest", 0x1A, TEXT("The Chest is currently in use.\n")},
		{0x055E, "Ada is away: %s%n", 0, TEXT("Ada is away: %s%n")},
		{0x0567, "ignored", 0, TEXT("That allegiance name contains illegal characters. Please choose another name using only letters, spaces, - and '.\n")},
		{0x0580, "Ada", 0, TEXT("Ada is now temporarily unable to view or speak in allegiance chat. The gag will run out in 5 minutes, or Ada may be explicitly ungagged before then.")},
		{0x0583, "Ada", 0, TEXT("You have restored allegiance chat privileges to Ada.")},
		{0x058A, "Ada", 0, TEXT("Ada cowers from you!\n")},
	};
	for (const FCase& Case : Cases)
	{
		const std::vector<uint8> Bytes = MakeCompoundError(Case.Code, Case.Argument);
		FAcNativeGameplayText Line;
		const FString Label = FString::Printf(TEXT("Compound code %04X"), Case.Code);
		TestTrue(Label, AcDecodeNativeGameplayText(Bytes.data(), Bytes.size(), Line));
		TestEqual(Label + TEXT(" text"), Line.Text, FString(Case.Text));
		TestEqual(Label + TEXT(" chat type"), Line.ChatType, Case.ChatType);
		TestEqual(Label + TEXT(" screen destination"), Line.bScreen, Case.ChatType == 0x1A);
	}
	for (const FCase& Case : {
		FCase{0x0037, "", 0x1A, TEXT("Unable to move to object!")},
		FCase{0x0024, "", 0x1A, TEXT("You can't jump while in the air")},
		FCase{0x0048, "", 0x1A, TEXT("You can't jump from this position")},
		FCase{0x0049, "", 0x1A, TEXT("You're too loaded down to jump")}})
	{
		const std::vector<uint8> Bytes = MakeCompoundError(Case.Code, {}, false);
		FAcNativeGameplayText Line;
		TestTrue(TEXT("Bare movement codes use the stock static text"),
			AcDecodeNativeGameplayText(Bytes.data(), Bytes.size(), Line) && Line.Text == Case.Text &&
			Line.ChatType == Case.ChatType && Line.bScreen);
	}
	// #6038: a teleport cancelling a MoveTo (0x3C, and its neighbour 0x3B) shows nothing in stock.
	for (const uint32 Code : {0x003Bu, 0x003Cu})
	{
		const std::vector<uint8> Bytes = MakeCompoundError(Code, {}, false);
		FAcNativeGameplayText Line;
		TestFalse(TEXT("A MoveTo cancel reason never prints a refusal"),
			AcDecodeNativeGameplayText(Bytes.data(), Bytes.size(), Line));
		TestTrue(TEXT("A MoveTo cancel reason leaves empty text"), Line.Text.IsEmpty());
	}
	for (const uint32 Code : {0x04B8u, 0x04B9u, 0x04BAu})
	{
		for (const bool bWithString : {false, true})
		{
			const std::vector<uint8> Bytes = MakeCompoundError(Code, "not chat", bWithString);
			FAcNativeGameplayText Line;
			TestFalse(TEXT("Abuse-panel responses never fabricate a chat refusal"),
				AcDecodeNativeGameplayText(Bytes.data(), Bytes.size(), Line));
			TestTrue(TEXT("A handled non-chat response leaves empty text"), Line.Text.IsEmpty());
		}
	}
	return true;
}

#endif
