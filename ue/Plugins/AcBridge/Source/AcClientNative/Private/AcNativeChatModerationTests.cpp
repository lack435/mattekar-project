#include "AcNativeGameplay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeChatModerationCommandsTest,
	"Mattekar.NativeCore.Gameplay.AllegianceChatModeration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeChatModerationCommandsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Action = AcCore::ESocialActionType;
	const auto Matches = [](const TCHAR* Input, Action Type, uint32 Value, std::string_view Name, std::string_view Reason)
	{
		FAcNativeSocialCommand Command;
		if (!AcParseNativeSocialCommand(Input, Command) || Command.Action.Type != Type ||
			Command.Action.Value != Value || Command.Action.Text != Name || Command.Action.Reason != Reason)
		{
			return false;
		}
		const AcCore::FSocialActionPlan Plan = AcCore::PlanSocialAction({}, Command.Action);
		if (!Plan.First)
		{
			return false;
		}
		const std::vector<uint8_t> Bytes = AcCore::EncodeSocialAction(7, *Plan.First);
		AcCore::FSocialActionMessage Decoded;
		return AcCore::DecodeSocialAction(Bytes.data(), Bytes.size(), Decoded) && Decoded.Sequence == 7 &&
			Decoded.Action.Type == Type && Decoded.Action.Text == Name && Decoded.Action.Reason == Reason;
	};
	TestTrue(TEXT("Gag joins the name tokens"), Matches(TEXT("/allegiance chat gag Ada    Vale"),
		Action::SetAllegianceChatGag, 1, "Ada Vale", ""));
	TestTrue(TEXT("Alias and command case fold, quotes remain literal"), Matches(TEXT("/ALL CHAT UNGAG \"Ada Vale\""),
		Action::SetAllegianceChatGag, 0, "\"Ada Vale\"", ""));
	TestTrue(TEXT("Kick without a comma uses the stock reason"), Matches(TEXT("/allegiance chat kick Ada Vale"),
		Action::KickAllegianceChat, 0, "Ada Vale", "No reason given."));
	TestTrue(TEXT("Kick splits only the first comma and trims only the reason"),
		Matches(TEXT("/all chat kick \"Ada Vale\" ,  quiet now, please  "),
			Action::KickAllegianceChat, 0, "\"Ada Vale\" ", "quiet now, please"));
	TestTrue(TEXT("Explicit empty reason remains empty"), Matches(TEXT("/allegiance chat kick Ada Vale,"),
		Action::KickAllegianceChat, 0, "Ada Vale", ""));
	TestTrue(TEXT("Stock lets the server reject an empty kick name"), Matches(TEXT("/allegiance chat kick"),
		Action::KickAllegianceChat, 0, "", "No reason given."));
	FAcNativeSocialCommand Command;
	for (const TCHAR* Input : {TEXT("/allegiance chat gag"), TEXT("/all chat ungag")})
	{
		TestTrue(TEXT("Missing gag names are recognized but never encoded for sending"),
			AcParseNativeSocialCommand(Input, Command) &&
			AcCore::PlanSocialAction({}, Command.Action).Refusal == AcCore::ESocialActionRefusal::EmptyName);
	}
	TestTrue(TEXT("Unknown moderation verb keeps the allegiance help fallback"),
		AcParseNativeSocialCommand(TEXT("/all chat nothing Ada"), Command) &&
		Command.Kind == EAcNativeSocialCommandKind::AllegianceHelp && Command.Action.Text.empty());
	AcCore::FSocialAction Invalid{Action::KickAllegianceChat, 0, "Ada", std::string("a\0b", 3)};
	TestTrue(TEXT("Embedded NUL reason is refused"),
		AcCore::PlanSocialAction({}, Invalid).Refusal == AcCore::ESocialActionRefusal::InvalidText);
	return true;
}

#endif
