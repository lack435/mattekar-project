#include "AcNativeGameplay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #5915: retail's legacy channel speech. A channel name with no command of its own, followed by text, sends
// ChannelBroadcast on that channel, and every channel without a presentation of its own displays by its name
// (re/wire/communication-events.md, "Legacy channel speech").

static std::vector<uint8_t> EncodeTypedChat(const TCHAR* Line, EAcNativeGameplayResult& OutResult)
{
	FAcNativeChatCommand Command;
	OutResult = AcParseNativeChatCommand(Line, Command);
	return OutResult == EAcNativeGameplayResult::Queued ? AcEncodeNativeChatCommand(9, Command) : std::vector<uint8_t>{};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLegacyChannelSpeechTest,
	"Mattekar.NativeCore.Gameplay.LegacyChannelSpeech", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLegacyChannelSpeechTest::RunTest(const FString& Parameters)
{
	struct FChannelCase
	{
		const TCHAR* Line;
		uint32 Channel;
	};
	const FChannelCase Cases[] = {
		{TEXT("/celhan hello"), 0x08000000u}, {TEXT("/CelestialHand hello"), 0x08000000u},
		{TEXT("/eldweb hello"), 0x10000000u}, {TEXT("@radblo hello"), 0x20000000u}, {TEXT("/ol hello"), 0x40000000u},
		{TEXT("/admin hello"), 0x2u}, {TEXT("/av hello"), 0x8u}, {TEXT("/av3 hello"), 0x20u}, {TEXT("/sent hello"), 0x200u},
		{TEXT("/abuse hello"), 0x1u},
	};
	EAcNativeGameplayResult Result = EAcNativeGameplayResult::Queued;
	for (const FChannelCase& Case : Cases)
	{
		TestTrue(Case.Line, EncodeTypedChat(Case.Line, Result) == AcCore::EncodeChannelBroadcast(9, Case.Channel, "hello"));
	}
	const std::vector<uint8_t> Society = EncodeTypedChat(TEXT("/celhan hi"), Result);
	const std::vector<uint8_t> SocietyBytes = {0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x47, 1, 0, 0, 0, 0, 0, 0x08, 2, 0, 'h', 'i'};
	TestTrue(TEXT("Celestial Hand speech is stock's ChannelBroadcast"), Society == SocietyBytes);
	TestTrue(TEXT("the words are rejoined with single spaces, quotes and commas literal"),
		EncodeTypedChat(TEXT("/celhan  a   \"b,\"  c"), Result) == AcCore::EncodeChannelBroadcast(9, 0x08000000u, "a \"b,\" c"));
	TestTrue(TEXT("group verbs rejoin the same way"),
		EncodeTypedChat(TEXT("/f a  b"), Result) == AcCore::EncodeChannelBroadcast(9, 0x800u, "a b"));
	TestTrue(TEXT("a channel name alone falls through to Talk, as retail's"),
		EncodeTypedChat(TEXT("/celhan"), Result) == AcCore::EncodeTalk(9, "@celhan"));
	// #5990: /ab's own handler sends the legacy allegiance broadcast, its words rejoined; bare /ab sends nothing.
	TestTrue(TEXT("/ab with text is the legacy allegiance broadcast"),
		EncodeTypedChat(TEXT("/AB  hello   there"), Result) == AcCore::EncodeChannelBroadcast(9, 0x02000000u, "hello there"));
	TestTrue(TEXT("bare /ab sends nothing"), EncodeTypedChat(TEXT("/ab"), Result).empty());
	TestTrue(TEXT("/allegiance keeps its own command"), EncodeTypedChat(TEXT("/allegiance hello"), Result).empty());
	FAcNativeChatCommand Help;
	TestTrue(TEXT("help is its own command, never the Help channel"),
		AcParseNativeChatCommand(TEXT("/help hello"), Help) == EAcNativeGameplayResult::Queued && Help.Local.IsSet() &&
		Help.GroupChannel == EAcNativeGroupChatChannel::None && AcEncodeNativeChatCommand(9, Help).empty());
	FAcNativeChatCommand Olthoi;
	TestTrue(TEXT("/olthoi stays the Turbine Olthoi room"),
		AcParseNativeChatCommand(TEXT("/olthoi hello"), Olthoi) == EAcNativeGameplayResult::Queued &&
		Olthoi.Room == EAcNativeChatRoom::Olthoi && Olthoi.GroupChannel == EAcNativeGroupChatChannel::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLegacyChannelDisplayTest,
	"Mattekar.NativeCore.Gameplay.LegacyChannelDisplay", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLegacyChannelDisplayTest::RunTest(const FString& Parameters)
{
	struct FDisplayCase
	{
		uint32 Channel;
		bool bEcho;
		const TCHAR* Text;
		uint32 ChatType;
	};
	const FDisplayCase Cases[] = {
		{0x08000000u, false, TEXT("B says on the Celestial Hand channel, \"A\""), 0x08},
		{0x08000000u, true, TEXT("You say on the Celestial Hand channel, \"A\""), 0x09},
		{0x10000000u, false, TEXT("B says on the Eldrytch Web channel, \"A\""), 0x08},
		{0x20000000u, false, TEXT("B says on the Radiant Blood channel, \"A\""), 0x08},
		{0x40000000u, true, TEXT("You say on the Olthoi channel, \"A\""), 0x09},
		{0x2u, false, TEXT("B says on the Admin channel, \"A\""), 0x08},
		{0x8u, true, TEXT("You say on the Advocate 1 channel, \"A\""), 0x09},
		{0x1u, true, TEXT("You say on the Abuse channel, \"A\""), 0x0E},
		{0x1u, false, TEXT("B says on the Abuse channel, \"A\""), 0x0E},
		{0x400u, false, TEXT("B says on the Help channel, \"A\""), 0x0F},
		{0x4000000u, false, TEXT("B says on the FellowBroadcast channel, \"A\""), 0x08},
		{0x4000000u, true, TEXT("A"), 0x13},
		{0x80u, false, TEXT("B says on the <unknown> channel, \"A\""), 0x08},
	};
	for (const FDisplayCase& Case : Cases)
	{
		const uint32 Message[] = {0x0147u, Case.Channel, Case.bEcho ? 0u : 0x00420001u, 0x00410001u};
		FAcNativeGameplayText Line;
		const bool bDecoded = AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Message), sizeof(Message), Line);
		const bool bSpeakerRight = Case.bEcho ? Line.SpeakerStart == INDEX_NONE
			: Line.SpeakerStart == 0 && Line.SpeakerName == TEXT("B") && Line.SpeakerId == 0;
		TestTrue(Case.Text, bDecoded && Line.Text == Case.Text && Line.ChatType == Case.ChatType &&
			Line.bChannelBroadcast && !Line.bSpeech && bSpeakerRight);
	}
	return true;
}

#endif
