#include "AcNativeGameplay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcSocialActions.h"
#include "AcNativeChatRooms.h"
#include "AcNativeCommerce.h"
#include "AcNativeWireText.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"

#include <vector>
#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeChannelDirectoryTest,
	"Mattekar.NativeCore.Gameplay.ChannelDirectory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeChannelDirectoryTest::RunTest(const FString& Parameters)
{
	FAcNativeChatCommand Command;
	const std::vector<uint8_t> IndexAction = {0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x49, 1, 0, 0};
	TestTrue(TEXT("index sends only the action even with extra arguments"),
		AcParseNativeChatCommand(TEXT("/index ignored text"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == IndexAction);
	const std::vector<uint8_t> ListAction = {0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x48, 1, 0, 0, 0, 8, 0, 0};
	TestTrue(TEXT("clist resolves the fellowship alias case-insensitively"),
		AcParseNativeChatCommand(TEXT("@CLIST   F"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == ListAction);
	TestTrue(TEXT("allegiance uses the legacy directory ID"),
		AcParseNativeChatCommand(TEXT("/clist ab"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == AcCore::EncodeChannelList(9, 0x02000000));
	TestTrue(TEXT("say preserves command-looking speech"),
		AcParseNativeChatCommand(TEXT("/say /index"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == AcCore::EncodeTalk(9, "/index"));
	for (const TCHAR* Input : {TEXT("/clist"), TEXT("/clist f extra")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			Command.ChannelDirectory == EAcNativeChannelDirectory::WrongArity && AcEncodeNativeChatCommand(9, Command).empty());
	}
	for (const TCHAR* Input : {TEXT("/clist General"), TEXT("/clist \"f\""), TEXT("/clist f,")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			Command.ChannelDirectory == EAcNativeChannelDirectory::UnknownName && AcEncodeNativeChatCommand(9, Command).empty());
	}

	// #5899: /on and /off edit legacy channel membership with the same lookup: AddToChannel (0x0145) and
	// RemoveFromChannel (0x0146), one u32 channel ID, 16 bytes as stock sent them on ACE.
	const std::vector<uint8_t> OnHelp = {0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x45, 1, 0, 0, 0, 4, 0, 0};
	TestTrue(TEXT("/on help adds the help channel"),
		AcParseNativeChatCommand(TEXT("/on help"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == OnHelp);
	const std::vector<uint8_t> OffHelp = {0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x46, 1, 0, 0, 0, 4, 0, 0};
	TestTrue(TEXT("@OFF HELP removes it, either prefix and case"),
		AcParseNativeChatCommand(TEXT("@OFF HELP"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == OffHelp);
	TestTrue(TEXT("/on resolves the fellowship alias as /clist does"),
		AcParseNativeChatCommand(TEXT("/on f"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == AcCore::EncodeAddToChannel(9, 0x800));
	for (const TCHAR* Input : {TEXT("/on"), TEXT("/off help extra")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			Command.ChannelDirectory == EAcNativeChannelDirectory::WrongArity && AcEncodeNativeChatCommand(9, Command).empty());
	}
	TestTrue(TEXT("/off of an unknown channel says so and sends nothing"),
		AcParseNativeChatCommand(TEXT("/off General"), Command) == EAcNativeGameplayResult::Queued &&
		Command.ChannelDirectory == EAcNativeChannelDirectory::UnknownName && AcEncodeNativeChatCommand(9, Command).empty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocationChatTest,
	"Mattekar.NativeCore.Gameplay.LocationChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocationChatTest::RunTest(const FString& Parameters)
{
	FAcNativeChatCommand Command;
	for (const TCHAR* Input : {TEXT("/loc"), TEXT(" @LOC,,, ")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			Command.LocationReadout == EAcNativeLocationReadout::Position && AcEncodeNativeChatCommand(9, Command).empty());
	}
	TestTrue(TEXT("Location arguments are refused locally"),
		AcParseNativeChatCommand(TEXT("/loc here"), Command) == EAcNativeGameplayResult::Queued &&
		Command.LocationReadout == EAcNativeLocationReadout::UnexpectedArguments && AcEncodeNativeChatCommand(9, Command).empty());
	TestTrue(TEXT("A location command quoted in speech stays speech"),
		AcParseNativeChatCommand(TEXT("/say /loc"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == AcCore::EncodeTalk(9, "/loc"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCorpsePermissionTest,
	"Mattekar.NativeCore.Gameplay.CorpsePermissions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCorpsePermissionTest::RunTest(const FString& Parameters)
{
	FAcNativeChatCommand Command;
	const auto ExpectAction = [this, &Command](const TCHAR* Input, uint8 Opcode, std::initializer_list<uint8> Body)
	{
		std::vector<uint8_t> Expected = {0xB1, 0xF7, 0, 0, 9, 0, 0, 0, Opcode, 2, 0, 0};
		Expected.insert(Expected.end(), Body);
		TestTrue(Input, AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			AcEncodeNativeChatCommand(9, Command) == Expected);
	};
	ExpectAction(TEXT("/consent clear"), 0x16, {});
	ExpectAction(TEXT("/consent who extra"), 0x17, {});
	ExpectAction(TEXT("/consent remove A B"), 0x18, {3, 0, 'A', ' ', 'B', 0, 0, 0});
	ExpectAction(TEXT("@PeRmiT add   +Ab  C"), 0x19, {4, 0, 'A', 'b', ' ', 'C', 0, 0});
	ExpectAction(TEXT("/permit remove \"AB\""), 0x1A, {4, 0, '"', 'A', 'B', '"', 0, 0});

	AcCore::FPlayerStateActions PlayerState({});
	for (const bool bEnable : {true, false})
	{
		const TCHAR* Input = bEnable ? TEXT("/consent on") : TEXT("/consent off");
		const EAcNativeGameplayResult Result = AcParseNativeChatCommand(Input, Command);
		const AcCore::FPlayerOptionChange* Change = Command.CorpsePermission
			? std::get_if<AcCore::FPlayerOptionChange>(&Command.CorpsePermission->Action) : nullptr;
		if (TestTrue(Input, Result == EAcNativeGameplayResult::Queued && Change &&
			Change->OptionId == 16 && Change->WireEnabled == (bEnable ? 1 : 0) && AcEncodeNativeChatCommand(9, Command).empty()))
		{
			const std::vector<AcCore::FPlayerStateAction> Actions = PlayerState.SetPlayerOption(16, bEnable, 0.0);
			const std::vector<uint8_t> Expected = {0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 5, 0, 0, 0,
				16, 0, 0, 0, static_cast<uint8>(bEnable), 0, 0, 0};
			TestTrue(TEXT("Consent uses the immediate character option action"), Actions.size() == 1 &&
				AcCore::EncodePlayerStateAction(9, Actions.front()) == Expected);
		}
	}

	for (const TCHAR* Input : {TEXT("/consent"), TEXT("/consent remove"), TEXT("/permit who"), TEXT("/permit add +")})
	{
		const EAcNativeGameplayResult Result = AcParseNativeChatCommand(Input, Command);
		TestTrue(Input, Result == EAcNativeGameplayResult::Queued && Command.CorpsePermission &&
			std::holds_alternative<const TCHAR*>(Command.CorpsePermission->Action) &&
			AcEncodeNativeChatCommand(9, Command).empty());
	}
	TestTrue(TEXT("Ordinary speech containing a permission command stays speech"),
		AcParseNativeChatCommand(TEXT("/say /permit add AB"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == AcCore::EncodeTalk(9, "/permit add AB"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePlayerKillerChatTest,
	"Mattekar.NativeCore.Gameplay.PlayerKillerChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePlayerKillerChatTest::RunTest(const FString& Parameters)
{
	struct FRoute
	{
		const TCHAR* Input;
		uint8 ActionLow;
		uint8 ActionHigh;
	};
	const FRoute Routes[] = {{TEXT("/pklite"), 0x8F, 0x02}, {TEXT("@PKL"), 0x8F, 0x02},
		{TEXT("/pklarena"), 0x26, 0}, {TEXT("@PLA"), 0x26, 0},
		{TEXT("/pkarena"), 0x27, 0}, {TEXT("@PKA"), 0x27, 0}};
	FAcNativeChatCommand Command;
	for (const FRoute& Route : Routes)
	{
		const std::vector<uint8_t> Expected = {0xB1, 0xF7, 0, 0, 9, 0, 0, 0, Route.ActionLow, Route.ActionHigh, 0, 0};
		TestTrue(Route.Input, AcParseNativeChatCommand(Route.Input, Command) == EAcNativeGameplayResult::Queued &&
			AcEncodeNativeChatCommand(9, Command) == Expected);
	}
	TestTrue(TEXT("An arena command with arguments is local only"),
		AcParseNativeChatCommand(TEXT("/pla extra"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command).empty());
	TestTrue(TEXT("Command-looking speech stays speech"),
		AcParseNativeChatCommand(TEXT("/say /pklite"), Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Command) == AcCore::EncodeTalk(9, "/pklite"));

	for (const uint32 Code : {0x508u, 0x55Du})
	{
		const uint32 Reply[] = {0x028Au, Code};
		FAcNativeGameplayText Line;
		TestTrue(TEXT("Stock PK responses stay in ordinary chat"),
			AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Reply), sizeof(Reply), Line) &&
			!Line.bScreen && Line.ChatType == 0 &&
			Line.Text.Contains(Code == 0x508u ? TEXT("now a Player Killer Lite") : TEXT("exit the Training Academy")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAccentedChatTest,
	"Mattekar.NativeCore.Gameplay.AccentedChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAccentedChatTest::RunTest(const FString& Parameters)
{
	// #9712: the wire's text is Windows-1252, one byte a character, as retail types and shows it.
	const FString Accented = TEXT("caf\u00E9 5\u20AC \u201Cok\u201D");
	const std::string Wire = "caf\xe9 5\x80 \x93ok\x94";
	FAcNativeChatCommand Command;
	TestTrue(TEXT("accented speech goes out in the game's code page"),
		AcParseNativeChatCommand(Accented, Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(2, Command) == AcCore::EncodeTalk(2, Wire));
	TestTrue(TEXT("so do a tell's words"),
		AcParseNativeChatCommand(TEXT("/tell A Friend, ") + Accented, Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(2, Command) == AcCore::EncodeTalkDirectByName(2, Wire, "A Friend"));
	TestTrue(TEXT("an emote's"),
		AcParseNativeChatCommand(TEXT(":") + Accented, Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(2, Command) == AcCore::EncodeEmote(2, Wire));
	TestTrue(TEXT("a server command's"),
		AcParseNativeChatCommand(TEXT("@name ") + Accented, Command) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(2, Command) == AcCore::EncodeTalk(2, "@name " + Wire));
	TestTrue(TEXT("and an AFK message's"),
		AcParseNativeChatCommand(TEXT("/afk msg ") + Accented, Command) == EAcNativeGameplayResult::Queued &&
		Command.Afk.IsSet() && Command.Afk->Message == Wire + "\n");
	FAcNativeSocialCommand Social;
	TestTrue(TEXT("a friend's name too"), AcParseNativeSocialCommand(TEXT("/friends add Jos\u00E9"), Social) &&
		Social.Action.Text == "Jos\xe9");

	// Nothing the code page lacks is sent: a letter of another alphabet, an emoji, a control character.
	for (const TCHAR* Input : {TEXT("\u0142"), TEXT("hi \u041F\u0440"), TEXT("\U0001F600"), TEXT("a\tb"), TEXT("a\u0085b"),
		TEXT("a\u007Fb")})
	{
		TestTrue(TEXT("a character the game cannot carry is refused"),
			AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::InvalidText);
	}
	TestTrue(TEXT("text from elsewhere becomes question marks, never other bytes"),
		AcEncodeNativeWireText(TEXT("a\u0142\u20AC")) == "a?\x80");

	// Every byte but the terminator survives a round trip, so a plugin's text goes out as it came.
	std::string Bytes;
	for (int32 Byte = 1; Byte < 256; ++Byte)
	{
		Bytes.push_back(static_cast<char>(Byte));
	}
	TestTrue(TEXT("every byte round-trips"), AcEncodeNativeWireText(AcDecodeNativeWireText(Bytes)) == Bytes);

	// The same bytes back from the server: a transient line holding "caf" and 0xE9, 0x80.
	const uint8 Received[] = {0xEB, 0x02, 0, 0, 5, 0, 'c', 'a', 'f', 0xE9, 0x80, 0};
	FAcNativeGameplayText Shown;
	TestTrue(TEXT("received text shows its accents"),
		AcDecodeNativeGameplayText(Received, sizeof(Received), Shown) && Shown.Text == TEXT("caf\u00E9\u20AC"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGameplayRouteTest,
	"Mattekar.NativeCore.Gameplay.ChatRoute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGameplayRouteTest::RunTest(const FString& Parameters)
{
	FAcNativeChatCommand Talk;
	TestTrue(TEXT("local speech is supported"),
		AcParseNativeChatCommand(TEXT("/say Good day"), Talk) == EAcNativeGameplayResult::Queued);
	TestTrue(TEXT("local speech is a retail Talk action at the requested sequence"),
		AcEncodeNativeChatCommand(2, Talk) == AcCore::EncodeTalk(2, "Good day"));

	FAcNativeChatCommand Tell;
	TestTrue(TEXT("tell from the chat entry is supported"),
		AcParseNativeChatCommand(TEXT("/tell A Friend, Good day"), Tell) == EAcNativeGameplayResult::Queued);
	TestTrue(TEXT("the recipient is sent by name through the core's tell encoder"),
		AcEncodeNativeChatCommand(3, Tell) == AcCore::EncodeTalkDirectByName(3, "Good day", "A Friend"));
	TestTrue(TEXT("retail tell aliases accept either prefix and mixed case"),
		AcParseNativeChatCommand(TEXT("@Whisper A Friend, Other words"), Tell) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(4, Tell) == AcCore::EncodeTalkDirectByName(4, "Other words", "A Friend"));
	// #8433: a tell naming the selected NPC goes to its IID; a player, or a name that is not the selection, by name.
	constexpr uint32 PlayerId = 0x50000002u;
	constexpr uint32 NpcId = 0x7A9B4012u;
	FAcNativeChatCommand NpcTell;
	AcParseNativeChatCommand(TEXT("/tell arwic, level one"), NpcTell);
	AcResolveNativeSelectedTell(NpcTell, NpcId, PlayerId, TEXT("Arwic"));
	TestTrue(TEXT("a tell naming the selected NPC is TalkDirect to its IID"),
		AcEncodeNativeChatCommand(5, NpcTell) == AcCore::EncodeTalkDirect(5, "level one", NpcId));
	FAcNativeChatCommand OtherTell;
	AcParseNativeChatCommand(TEXT("/tell A Friend, hi"), OtherTell);
	AcResolveNativeSelectedTell(OtherTell, NpcId, PlayerId, TEXT("Arwic"));
	TestTrue(TEXT("a tell naming someone other than the selection stays by name"),
		AcEncodeNativeChatCommand(6, OtherTell) == AcCore::EncodeTalkDirectByName(6, "hi", "A Friend"));
	FAcNativeChatCommand PlayerTell;
	AcParseNativeChatCommand(TEXT("/tell A Friend, hi"), PlayerTell);
	AcResolveNativeSelectedTell(PlayerTell, 0x50000009u, PlayerId, TEXT("A Friend"));
	TestTrue(TEXT("a tell to a selected player stays by name"),
		AcEncodeNativeChatCommand(7, PlayerTell) == AcCore::EncodeTalkDirectByName(7, "hi", "A Friend"));

	for (const TCHAR* Input : {TEXT("@create   7"), TEXT("/create   7")})
	{
		TestTrue(TEXT("unhandled commands reach retail Talk with an at prefix and original spacing"),
			AcParseNativeChatCommand(Input, Talk) == EAcNativeGameplayResult::Queued &&
			AcEncodeNativeChatCommand(5, Talk) == AcCore::EncodeTalk(5, "@create   7"));
	}
	TestTrue(TEXT("a help-only entry still falls through to Talk"),
		AcParseNativeChatCommand(TEXT("/commands"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(6, Talk) == AcCore::EncodeTalk(6, "@commands"));

	const std::vector<uint8_t> Lifestone = {0xB1, 0xF7, 0, 0, 0x78, 0x56, 0x34, 0x12, 0x63, 0, 0, 0};
	const std::vector<uint8_t> Marketplace = {0xB1, 0xF7, 0, 0, 0x78, 0x56, 0x34, 0x12, 0x8D, 0x02, 0, 0};
	const TPair<const TCHAR*, const std::vector<uint8_t>*> RecallRoutes[] = {
		{TEXT("/lifestone"), &Lifestone}, {TEXT("@LiF"), &Lifestone}, {TEXT("/ls,"), &Lifestone},
		{TEXT("/marketplace"), &Marketplace}, {TEXT("@MaR"), &Marketplace}, {TEXT("/mp"), &Marketplace},
	};
	for (const TPair<const TCHAR*, const std::vector<uint8_t>*>& Route : RecallRoutes)
	{
		TestTrue(FString::Printf(TEXT("Recall %s sends its exact header-only action"), Route.Key),
			AcParseNativeChatCommand(Route.Key, Talk) == EAcNativeGameplayResult::Queued &&
			AcEncodeNativeChatCommand(0x12345678, Talk) == *Route.Value);
	}
	for (const TCHAR* Name : {TEXT("lifestone"), TEXT("marketplace")})
	{
		TestTrue(FString::Printf(TEXT("/%s with a word sends nothing and names its help page"), Name),
			AcParseNativeChatCommand(FString::Printf(TEXT("/%s now"), Name), Talk) == EAcNativeGameplayResult::Queued &&
			!Talk.Recall.IsSet() && Talk.Local.IsSet() && AcEncodeNativeChatCommand(9, Talk).empty() &&
			AcAnswerNativeLocalCommand(*Talk.Local, FAcNativeLocalContext{})[0].Text == FString::Printf(
				TEXT("Please see @help %s for more information on how to use this command."), Name));
	}
	TestTrue(TEXT("/say rejoins its words with single spaces"),
		AcParseNativeChatCommand(TEXT("/say  one   two "), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Talk) == AcCore::EncodeTalk(9, "one two"));
	TestTrue(TEXT("saying a recall command does not recall and clears the previous typed route"),
		AcParseNativeChatCommand(TEXT("/say @mp"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(9, Talk) == AcCore::EncodeTalk(9, "@mp"));

	const TPair<const TCHAR*, EAcNativeChatRoom> RoomRoutes[] = {
		{TEXT("/A hello"), EAcNativeChatRoom::Allegiance},
		{TEXT("@general hello"), EAcNativeChatRoom::General},
		{TEXT("/ct hello"), EAcNativeChatRoom::Trade},
		{TEXT("/lfg hello"), EAcNativeChatRoom::LookingForGroup},
		{TEXT("/roleplay hello"), EAcNativeChatRoom::Roleplay},
		{TEXT("/society hello"), EAcNativeChatRoom::Society},
		{TEXT("/o hello"), EAcNativeChatRoom::Olthoi},
	};
	for (const TPair<const TCHAR*, EAcNativeChatRoom>& Route : RoomRoutes)
	{
		FAcNativeChatCommand Room;
		TestTrue(FString::Printf(TEXT("A room command routes by membership for %s"), Route.Key),
			AcParseNativeChatCommand(Route.Key, Room) == EAcNativeGameplayResult::Queued &&
			Room.Room == Route.Value && Room.Text == TEXT("hello"));
		TestTrue(TEXT("A room command stays out of the local speech encoder"), AcEncodeNativeChatCommand(7, Room).empty());
	}

	FAcNativeChatCommand Invalid;
	for (const TCHAR* Input : {TEXT("/fillcomps"), TEXT("@FiLlCoMpS tapers 100"), TEXT("/fillcomps clear")})
	{
		TestTrue(TEXT("component restock is a local intent and never a Talk action"),
			AcParseNativeChatCommand(Input, Talk) == EAcNativeGameplayResult::Queued && Talk.Restock.IsSet() &&
			AcEncodeNativeChatCommand(7, Talk).empty());
	}
	// #5779: retail's @afk arguments become the AFK GameActions, never Talk.
	FAcNativeChatCommand Afk;
	TestTrue(TEXT("/afk msg is an AFK message"),
		AcParseNativeChatCommand(TEXT("/AFK msg  be right back"), Afk) == EAcNativeGameplayResult::Queued && Afk.Afk.IsSet() &&
		Afk.Afk->Kind == AcCore::EAfkCommand::Message && Afk.Afk->Message == "be right back\n" &&
		AcEncodeNativeChatCommand(7, Afk).empty());
	TestTrue(TEXT("/afk alone turns AFK on"), AcParseNativeChatCommand(TEXT("@afk"), Afk) == EAcNativeGameplayResult::Queued &&
		Afk.Afk.IsSet() && Afk.Afk->Kind == AcCore::EAfkCommand::On);
	TestTrue(TEXT("/afk off turns it off"), AcParseNativeChatCommand(TEXT("/afk off"), Afk) == EAcNativeGameplayResult::Queued &&
		Afk.Afk.IsSet() && Afk.Afk->Kind == AcCore::EAfkCommand::Off);
	TestTrue(TEXT("invalid restock budget cannot fall through to Talk"),
		AcParseNativeChatCommand(TEXT("/fillcomps -1"), Invalid) == EAcNativeGameplayResult::InvalidText);
	for (const TCHAR* Input : {TEXT("/title Window"), TEXT("/allegiance chat")})
	{
		TestTrue(FString::Printf(TEXT("A dedicated retail route refuses Talk fallback for %s"), Input),
			AcParseNativeChatCommand(Input, Invalid) == EAcNativeGameplayResult::Unsupported && Invalid.Text.IsEmpty());
	}
	for (const TCHAR* Input : {TEXT("/tell Name"), TEXT("@WHISPER ,message")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Invalid) == EAcNativeGameplayResult::Queued &&
			Invalid.Usage == EAcNativeChatUsage::TellRecipient && AcEncodeNativeChatCommand(7, Invalid).empty());
	}
	TestTrue(TEXT("empty speech requests message text without a send"),
		AcParseNativeChatCommand(TEXT("/s"), Invalid) == EAcNativeGameplayResult::Queued &&
		Invalid.Usage == EAcNativeChatUsage::EmptySpeech && AcEncodeNativeChatCommand(7, Invalid).empty());

	// A code without a stock switch case is silent, as the shared error-handler default is.
	const uint32 ErrorMessage[] = {static_cast<uint32>(AcCore::ECommunicationEventType::WeenieError), 0x7FFF};
	FAcNativeGameplayText Refusal;
	TestFalse(TEXT("an uncased bare error produces no chat line"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(ErrorMessage), sizeof(ErrorMessage), Refusal));
	TestTrue(TEXT("an uncased bare error leaves no display text"), Refusal.Text.IsEmpty());
	const std::vector<uint8_t> AgeAction{0xB1, 0xF7, 0, 0, 7, 0, 0, 0, 0xC2, 1, 0, 0, 0, 0, 0, 0};
	const std::vector<uint8_t> BirthAction{0xB1, 0xF7, 0, 0, 7, 0, 0, 0, 0xC4, 1, 0, 0, 0, 0, 0, 0};
	TestTrue(TEXT("age sends the local-player query, even with ignored arguments"),
		AcParseNativeChatCommand(TEXT("/AgE ignored"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(7, Talk) == AgeAction);
	TestTrue(TEXT("birth uses its own query instead of ordinary speech"),
		AcParseNativeChatCommand(TEXT("@BiRtH"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(7, Talk) == BirthAction);
	TestTrue(TEXT("ordinary speech clears the previous time query"),
		AcParseNativeChatCommand(TEXT("/say /age"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(8, Talk) == AcCore::EncodeTalk(8, "/age"));
	const std::vector<uint8_t> CottageAction{0xB1, 0xF7, 0, 0, 7, 0, 0, 0, 0x70, 2, 0, 0, 1, 0, 0, 0};
	for (const TCHAR* Input : {TEXT("@hslist cottage"), TEXT("/HoU   AVAILABLE Cottage"), TEXT("/hslist cottage extra")})
	{
		TestTrue(TEXT("both housing-list routes send the exact cottage query"),
			AcParseNativeChatCommand(Input, Talk) == EAcNativeGameplayResult::Queued &&
			AcEncodeNativeChatCommand(7, Talk) == CottageAction);
	}
	for (const TCHAR* Input : {TEXT("/hslist castle"), TEXT("/house available")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Invalid) == EAcNativeGameplayResult::Queued &&
			Invalid.Usage == EAcNativeChatUsage::HouseList && AcEncodeNativeChatCommand(7, Invalid).empty());
	}
	for (const TCHAR* Input : {TEXT("/hou"), TEXT("/house bogus")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Invalid) == EAcNativeGameplayResult::Queued && Invalid.House &&
			Invalid.House->Notice == AcCore::EHouseCommandNotice::Usage && AcEncodeNativeChatCommand(7, Invalid).empty());
	}
	TestTrue(TEXT("speaking about a house list leaves the request unset"),
		AcParseNativeChatCommand(TEXT("/say @hslist cottage"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(8, Talk) == AcCore::EncodeTalk(8, "@hslist cottage"));
	// #5904: stock `@house storage add -all` sends Add All Named Storage, as retail's builder writes it.
	const std::vector<uint8_t> AddAllStorage{0xB1, 0xF7, 0, 0, 7, 0, 0, 0, 0x5C, 2, 0, 0};
	TestTrue(TEXT("house storage add -all sends the all-guest storage grant"),
		AcParseNativeChatCommand(TEXT("/house STORAGE add -ALL"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(7, Talk) == AddAllStorage);
	TestTrue(TEXT("a storage add without a name sends nothing and keeps retail's notice"),
		AcParseNativeChatCommand(TEXT("@house storage add"), Talk) == EAcNativeGameplayResult::Queued && Talk.House &&
		Talk.House->Notice == AcCore::EHouseCommandNotice::NameRequired && AcEncodeNativeChatCommand(7, Talk).empty());
	TestTrue(TEXT("guest removal sends the named access action"),
		AcParseNativeChatCommand(TEXT("/hou GUEST remove Someone Else"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(7, Talk) == AcCore::EncodeHousingManagement(
			7, AcCore::EHousingActionType::RemoveGuest, 0, "Someone Else"));
	TestTrue(TEXT("a guest removal without a name is local"),
		AcParseNativeChatCommand(TEXT("/house guest remove"), Talk) == EAcNativeGameplayResult::Queued && Talk.House &&
		Talk.House->Notice == AcCore::EHouseCommandNotice::GuestNameRequired && AcEncodeNativeChatCommand(7, Talk).empty());
	const std::vector<uint8_t> HouseRecallAction{0xB1, 0xF7, 0, 0, 7, 0, 0, 0, 0x62, 2, 0, 0};
	for (const TCHAR* Input : {TEXT("/house recall"), TEXT("@HoU re"), TEXT("/hor"), TEXT("/HR")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Talk) == EAcNativeGameplayResult::Queued &&
			AcEncodeNativeChatCommand(7, Talk) == HouseRecallAction);
	}
	// The player report on beta 2026.12.13.3: /hom answered "unavailable in the native client".
	const std::vector<uint8_t> MansionRecallAction{0xB1, 0xF7, 0, 0, 7, 0, 0, 0, 0x78, 2, 0, 0};
	for (const TCHAR* Input : {TEXT("/hom"), TEXT("@HoA"), TEXT("/hom,"), TEXT("/house mansion_recall"),
		TEXT("@hou ALLEG_RECALL"), TEXT("/house ma")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Talk) == EAcNativeGameplayResult::Queued &&
			AcEncodeNativeChatCommand(7, Talk) == MansionRecallAction);
	}
	for (const TCHAR* Input : {TEXT("/hom now"), TEXT("/hr now"), TEXT("/house recall now"),
		TEXT("/house mansion_recall now")})
	{
		TestTrue(FString::Printf(TEXT("%s refuses extra words with the House help pointer"), Input),
			AcParseNativeChatCommand(Input, Talk) == EAcNativeGameplayResult::Queued && Talk.House &&
			Talk.House->Notice == AcCore::EHouseCommandNotice::Usage && AcEncodeNativeChatCommand(7, Talk).empty());
	}
	TestTrue(TEXT("saying a mansion recall does not recall"),
		AcParseNativeChatCommand(TEXT("/say /hom"), Talk) == EAcNativeGameplayResult::Queued &&
		AcEncodeNativeChatCommand(8, Talk) == AcCore::EncodeTalk(8, "/hom"));
	TestTrue(TEXT("abandonment keeps its separate two-question UI route"),
		AcParseNativeChatCommand(TEXT("/house abandon"), Talk) == EAcNativeGameplayResult::Unsupported);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHouseManagementCommandsTest,
	"Mattekar.NativeCore.Gameplay.HouseManagementCommands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeHouseManagementCommandsTest::RunTest(const FString& Parameters)
{
	struct FCommandCase
	{
		const TCHAR* Input;
		AcCore::EHousingActionType Type;
		int32 Value;
		const char* Name;
	};
	const FCommandCase Commands[] = {
		{TEXT("/house open"), AcCore::EHousingActionType::SetOpenHouseStatus, 1, ""},
		{TEXT("@HoU CLOSE ignored"), AcCore::EHousingActionType::SetOpenHouseStatus, 0, ""},
		{TEXT("/house hooks off"), AcCore::EHousingActionType::SetHooksVisible, 0, ""},
		{TEXT("/HOUSE HOOKS ON ignored"), AcCore::EHousingActionType::SetHooksVisible, 1, ""},
		{TEXT("/house boot Someone   Else"), AcCore::EHousingActionType::BootGuest, 0, "Someone Else"},
		{TEXT("@hou boot all"), AcCore::EHousingActionType::BootGuest, 0, "all"},
		{TEXT("/house boot -ALL"), AcCore::EHousingActionType::BootAll, 0, ""},
		{TEXT("/house boot -all Else"), AcCore::EHousingActionType::BootGuest, 0, "-all Else"},
	};
	FAcNativeChatCommand Command{};
	for (const FCommandCase& Entry : Commands)
	{
		TestTrue(Entry.Input, AcParseNativeChatCommand(Entry.Input, Command) == EAcNativeGameplayResult::Queued &&
			Command.House && Command.House->Notice == AcCore::EHouseCommandNotice::None &&
			AcEncodeNativeChatCommand(7, Command) == AcCore::EncodeHousingManagement(7, Entry.Type, Entry.Value, Entry.Name));
	}
	for (const TCHAR* Input : {TEXT("/house hooks"), TEXT("/house hooks bogus"), TEXT("/house boot   ")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			Command.House && Command.House->Notice == AcCore::EHouseCommandNotice::Usage &&
			AcEncodeNativeChatCommand(7, Command).empty());
	}
	TestTrue(TEXT("ordinary speech clears the previous housing intent"),
		AcParseNativeChatCommand(TEXT("/say /house open"), Command) == EAcNativeGameplayResult::Queued &&
		!Command.House && AcEncodeNativeChatCommand(8, Command) == AcCore::EncodeTalk(8, "/house open"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAllegianceCommandsTest,
	"Mattekar.NativeCore.Gameplay.AllegianceCommands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAllegianceCommandsTest::RunTest(const FString& Parameters)
{
	const auto MatchesAction = [](const TCHAR* Input, const std::vector<uint8_t>& Expected)
	{
		FAcNativeSocialCommand Command{};
		if (!AcParseNativeSocialCommand(Input, Command) || Command.Kind != EAcNativeSocialCommandKind::Action)
		{
			return false;
		}
		const AcCore::FSocialActionPlan Plan = AcCore::PlanSocialAction({}, Command.Action);
		return Plan.First && AcCore::EncodeSocialAction(9, *Plan.First) == Expected;
	};
	const std::vector<uint8_t> Recall{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0xAB, 2, 0, 0};
	for (const TCHAR* Input : {TEXT("/alh"), TEXT("/ah"), TEXT("@allegiance hometown"), TEXT("/all ho"),
		TEXT("/allegiance hometown unused")})
	{
		TestTrue(Input, MatchesAction(Input, Recall));
	}
	const std::vector<uint8_t> ListBans{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0xA3, 2, 0, 0};
	for (const TCHAR* Input : {TEXT("/allegiance ban list"), TEXT("/all ban list unused")})
	{
		TestTrue(Input, MatchesAction(Input, ListBans));
	}
	const auto House = [](uint8 Selector)
	{
		return std::vector<uint8_t>{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x42, 0, 0, 0, Selector, 0, 0, 0};
	};
	TestTrue(TEXT("/allegiance house"), MatchesAction(TEXT("/allegiance house"), House(1)));
	TestTrue(TEXT("one word is the status request"), MatchesAction(TEXT("/all house storage"), House(1)));
	TestTrue(TEXT("@allegiance house GUEST Open"), MatchesAction(TEXT("@allegiance house GUEST Open"), House(2)));
	TestTrue(TEXT("/all house storage close"), MatchesAction(TEXT("/all house storage close"), House(5)));
	TestTrue(TEXT("Ban add packs the full character name"), MatchesAction(TEXT("/allegiance ban add Ivy Vale"),
		{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0xA1, 2, 0, 0, 8, 0, 'I', 'v', 'y', ' ', 'V', 'a', 'l', 'e', 0, 0}));
	TestTrue(TEXT("Ban remove accepts the alias and a quoted name"), MatchesAction(TEXT("/all BAN REMOVE \"Ivy Vale\""),
		{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0xA2, 2, 0, 0, 8, 0, 'I', 'v', 'y', ' ', 'V', 'a', 'l', 'e', 0, 0}));
	FAcNativeSocialCommand Social{};
	TestTrue(TEXT("an unknown house pair sends nothing and shows the help line"),
		AcParseNativeSocialCommand(TEXT("/allegiance house guest maybe"), Social) &&
		Social.Kind == EAcNativeSocialCommandKind::AllegianceHelp);
	TestTrue(TEXT("an unknown ban verb sends nothing and shows the help line"),
		AcParseNativeSocialCommand(TEXT("/all ban clear"), Social) &&
		Social.Kind == EAcNativeSocialCommandKind::AllegianceHelp);
	FAcNativeChatCommand Chat{};
	for (const TCHAR* Input : {TEXT("/allegiance ban add"), TEXT("/all ban remove")})
	{
		TestTrue(Input, AcParseNativeSocialCommand(Input, Social) && Social.Kind == EAcNativeSocialCommandKind::Action &&
			AcCore::PlanSocialAction({}, Social.Action).Refusal == AcCore::ESocialActionRefusal::EmptyName);
	}
	TestTrue(TEXT("extra arguments to /alh send nothing and keep retail's local reply"),
		!AcParseNativeSocialCommand(TEXT("/alh unused"), Social) &&
		AcParseNativeChatCommand(TEXT("/alh unused"), Chat) == EAcNativeGameplayResult::Queued && Chat.Local &&
		Chat.Local->Topic == TEXT("This command takes no arguments!") && AcEncodeNativeChatCommand(9, Chat).empty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeInformationalNoticeTest,
	"Mattekar.NativeCore.Gameplay.InformationalNotices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeInformationalNoticeTest::RunTest(const FString& Parameters)
{
	FAcNativeGameplayText Text;
	const uint8 Age[] = {0xC3, 1, 0, 0, 1, 0, 0, 0, 2, 0, '1', 'h'};
	TestTrue(TEXT("self age is formatted from the server's duration"),
		AcDecodeNativeGameplayText(Age, sizeof(Age), Text) && Text.Text == TEXT("You have played for 1h.\n") && !Text.bScreen);
	const uint8 NamedAge[] = {0xC3, 1, 0, 0, 1, 0, 'X', 0, 2, 0, '2', 'h'};
	TestTrue(TEXT("one-letter names do not become self responses"),
		AcDecodeNativeGameplayText(NamedAge, sizeof(NamedAge), Text) && Text.Text == TEXT("X has played for 2h.\n"));
	const uint8 Alias[] = {0x17, 3, 0, 0, 2, 0, 'o', 'k'};
	TestTrue(TEXT("new transient alias reaches the existing screen route"),
		AcDecodeNativeGameplayText(Alias, sizeof(Alias), Text) && Text.Text == TEXT("ok") && Text.bScreen && Text.ChatType == 0x1A);
	const uint32 Types[] = {0x02C9, 0x02CA, 0x02CB, 0x02CC};
	const TCHAR* Lines[] = {TEXT("This area is getting too crowded - a Portal Storm is brewing."),
		TEXT("A Portal Storm is imminent - leave this crowded area!"),
		TEXT("The Portal Storm has teleported you away from the crowded area!\n"), TEXT("The Portal Storm has subsided")};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const uint32 Message[] = {Types[Index], 0x3F000000};
		const size_t Size = Index < 2 ? sizeof(Message) : sizeof(uint32);
		TestTrue(TEXT("each storm phase selects retail's text and display type"),
			AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Message), Size, Text) &&
			Text.Text == Lines[Index] && Text.bScreen == (Index != 2) && Text.ChatType == (Index != 2 ? 0x1Au : 0u));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDaylightCommandTest,
	"Mattekar.NativeCore.Gameplay.DaylightCommand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDaylightCommandTest::RunTest(const FString&)
{
	FAcNativeChatCommand Command{};
	for (const TCHAR* Line : {TEXT("/day"), TEXT("/DAY ignored")})
	{
		TestTrue(Line, AcParseNativeChatCommand(Line, Command) == EAcNativeGameplayResult::Queued &&
			Command.bToggleDaylight && AcEncodeNativeChatCommand(1, Command).empty());
	}
	TestTrue(TEXT("plain day is still speech"),
		AcParseNativeChatCommand(TEXT("day"), Command) == EAcNativeGameplayResult::Queued &&
		!Command.bToggleDaylight && AcEncodeNativeChatCommand(1, Command) == AcCore::EncodeTalk(1, "day"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeChatFileCommandTest,
	"Mattekar.NativeCore.Gameplay.ChatFileCommands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeChatFileCommandTest::RunTest(const FString&)
{
	// #5983, #5984: the chat domain does the file's work; nothing is sent.
	FAcNativeChatCommand Command{};
	TestTrue(TEXT("/loadfile rejoins its words"),
		AcParseNativeChatCommand(TEXT("/loadfile  my   script.txt"), Command) == EAcNativeGameplayResult::Queued &&
		Command.LoadFile.IsSet() && *Command.LoadFile == TEXT("my script.txt") && !Command.ChatLog.IsSet() &&
		AcEncodeNativeChatCommand(1, Command).empty());
	TestTrue(TEXT("a bare @loadfile asks with no name"),
		AcParseNativeChatCommand(TEXT("@LOADFILE"), Command) == EAcNativeGameplayResult::Queued &&
		Command.LoadFile.IsSet() && Command.LoadFile->IsEmpty());
	TestTrue(TEXT("/log keeps its argument as typed (the line's ends trimmed)"),
		AcParseNativeChatCommand(TEXT("/log  my log "), Command) == EAcNativeGameplayResult::Queued &&
		Command.ChatLog.IsSet() && *Command.ChatLog == TEXT(" my log") && !Command.LoadFile.IsSet() &&
		AcEncodeNativeChatCommand(1, Command).empty());
	TestTrue(TEXT("a bare /log stops logging"),
		AcParseNativeChatCommand(TEXT("/log"), Command) == EAcNativeGameplayResult::Queued &&
		Command.ChatLog.IsSet() && Command.ChatLog->IsEmpty());
	TestTrue(TEXT("plain log is still speech"),
		AcParseNativeChatCommand(TEXT("log"), Command) == EAcNativeGameplayResult::Queued &&
		!Command.ChatLog.IsSet() && AcEncodeNativeChatCommand(1, Command) == AcCore::EncodeTalk(1, "log"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLegacyChannelReplyTest,
	"Mattekar.NativeCore.Gameplay.LegacyChannelReplies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLegacyChannelReplyTest::RunTest(const FString& Parameters)
{
	const uint8 Index[] = {0xB0, 0xF7, 0, 0, 1, 0, 0, 0x50, 7, 0, 0, 0, 0x49, 1, 0, 0,
		2, 0, 0, 0, 3, 0, 'O', 'n', 'e', 0, 0, 0, 3, 0, 'T', 'w', 'o', 0, 0, 0};
	FAcNativeGameplayText Text;
	TestTrue(TEXT("a channel index preserves the header, order, and indentation in system chat"),
		AcDecodeNativeGameplayText(Index, sizeof(Index), Text) &&
		Text.Text == TEXT("The following channels are available to you:\n   One\n   Two\n") &&
		Text.ChatType == 0 && !Text.bScreen && !Text.bSpeech && !Text.bChannelBroadcast);
	const uint8 EmptyList[] = {0x48, 1, 0, 0, 0, 0, 0, 0};
	TestTrue(TEXT("an empty bare member list still displays the retail header"),
		AcDecodeNativeGameplayText(EmptyList, sizeof(EmptyList), Text) &&
		Text.Text == TEXT("The following characters are currently listening on the channel:\n") &&
		Text.ChatType == 0 && !Text.bScreen);
	TestFalse(TEXT("a cut-off list does not emit a partial reply"),
		AcDecodeNativeGameplayText(Index, sizeof(Index) - 1, Text));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTextEmoteTest,
	"Mattekar.NativeCore.Gameplay.TextEmote",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTextEmoteTest::RunTest(const FString& Parameters)
{
	FAcNativeChatCommand Command;
	const std::vector<uint8_t> Action{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0xDF, 0x01, 0, 0,
		7, 0, 'a', ' ', 'w', 'a', 'v', 'e', '.', 0, 0, 0};
	for (const TCHAR* Input : {TEXT("/emote a   wave."), TEXT("@e, a wave."), TEXT("/EM a wave."),
		TEXT("/me a wave."), TEXT(":a wave."), TEXT("; a wave.")})
	{
		TestTrue(FString::Printf(TEXT("%s sends the stock emote action"), Input),
			AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			AcEncodeNativeChatCommand(9, Command) == Action);
	}
	TestTrue(TEXT("Empty text emote is consumed without emitting an action"),
		AcParseNativeChatCommand(TEXT("/me"), Command) == EAcNativeGameplayResult::Queued &&
		Command.Emote == EAcNativeEmote::Text && AcEncodeNativeChatCommand(9, Command).empty());

	const uint8 Event[] = {0xE0, 0x01, 0, 0, 0x2A, 0, 0, 0x50,
		3, 0, 'R', 'a', 'e', 0, 0, 0, 8, 0, '\'', 's', ' ', 'p', 'a', 'c', 'k', '.', 0, 0};
	FAcNativeGameplayText Line;
	TestTrue(TEXT("HearEmote renders as the sender's action with a speaker link"),
		AcDecodeNativeGameplayText(Event, sizeof(Event), Line) && Line.Emote == EAcNativeEmote::Text &&
		Line.ChatType == 0x0C && Line.SpeakerId == 0x5000002A && Line.SpeakerName == TEXT("Rae") &&
		Line.SpeakerStart == 0 && Line.Text == TEXT("Rae's pack."));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeChatPoseTest,
	"Mattekar.NativeCore.Gameplay.ChatPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeChatPoseTest::RunTest(const FString& Parameters)
{
	const uint8 Record[] = {7, 0, 0, 0x0E, 1, 0, 1, 0,
		4, 0, 'b', 'o', 'w', 's', 0, 0, 4, 0, 'B', 'e', 'n', 'd', 0, 0,
		1, 0, 1, 0, 4, 0, 'B', 'e', 'n', 'd', 0, 0,
		4, 0, 'b', 'o', 'w', '.', 0, 0, 5, 0, 'b', 'o', 'w', 's', '.', 0};
	AcCore::FDatChatPoseTable Table;
	TestTrue(TEXT("The installed record shape decodes both pose tables"), Table.Decode(Record, sizeof(Record)));
	FAcNativeChatCommand Command;
	TestTrue(TEXT("The explicit Say route allows a chat pose"),
		AcParseNativeChatCommand(TEXT("/say before *BoWs* after"), Command) == EAcNativeGameplayResult::Queued &&
		Command.bAllowChatPose);
	const TArray<FAcNativeChatPose> Poses = AcTakeNativeChatPoses(Table, Command.Text);
	TestTrue(TEXT("Alias lookup retains both phrases and removes only the marked pose"),
		Poses.Num() == 1 && Poses[0].MotionName == "Bend" && Poses[0].Pose->LocalText == "bow." &&
		Poses[0].Pose->BroadcastText == "bows." && Command.Text == TEXT("before  after"));
	struct FMarked
	{
		const TCHAR* Text;
		int32 Poses;
		const TCHAR* Left;
	};
	for (const FMarked& Marked : {FMarked{TEXT("*unknown* *bows*"), 0, TEXT("*unknown* *bows*")},
		FMarked{TEXT("hi <bows>"), 1, TEXT("hi")}, FMarked{TEXT("*bows* and <bows>"), 2, TEXT("and")},
		FMarked{TEXT("<no> <bows> a <bows>"), 2, TEXT("<no>  a")}, FMarked{TEXT("1 < 2 *"), 0, TEXT("1 < 2 *")},
		FMarked{TEXT("<>**"), 0, TEXT("<>**")}, FMarked{TEXT("<bows>"), 1, TEXT("")}})
	{
		FString Text = Marked.Text;
		TestEqual(FString::Printf(TEXT("Poses in %s"), Marked.Text), AcTakeNativeChatPoses(Table, Text).Num(), Marked.Poses);
		TestEqual(FString::Printf(TEXT("Text left of %s"), Marked.Text), Text, FString(Marked.Left));
	}
	TestTrue(TEXT("A custom text emote treats the pose spelling as literal text"),
		AcParseNativeChatCommand(TEXT("/me *bows*"), Command) == EAcNativeGameplayResult::Queued &&
		!Command.bAllowChatPose && Command.Text == TEXT("*bows*"));
	TestFalse(TEXT("A truncated second table is rejected"), Table.Decode(Record, sizeof(Record) - 1));

	const uint8 Event[] = {0xE2, 0x01, 0, 0, 0x2A, 0, 0, 0x50,
		4, 0, 'R', 'a', 'e', '^', 0, 0, 5, 0, 'b', 'o', 'w', 's', '.', 0};
	FAcNativeGameplayText Line;
	TestTrue(TEXT("HearSoulEmote retains the sender and uses the same emote presentation"),
		AcDecodeNativeGameplayText(Event, sizeof(Event), Line) && Line.Emote == EAcNativeEmote::Soul &&
		Line.SpeakerId == 0x5000002A && Line.SpeakerName == TEXT("Rae") && Line.ChatType == 0x0C &&
		Line.Text == TEXT("Rae bows."));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGameplayQueueTest,
	"Mattekar.NativeCore.Gameplay.SessionQueue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGameplayQueueTest::RunTest(const FString& Parameters)
{
	FAcNativeGameplayQueue Queue;
	FAcNativeGameplayCommand Command;
	TestTrue(TEXT("commands cannot queue before entry"),
		Queue.Enqueue(FAcNativeChatCommand{TEXT("before entry"), {}}) == EAcNativeGameplayResult::Unavailable);
	Queue.Open();
	TestTrue(TEXT("in-world commands can queue"),
		Queue.Enqueue(FAcNativeChatCommand{TEXT("first"), {}}) == EAcNativeGameplayResult::Queued);
	Queue.Enqueue(FAcNativeInventoryCommand{});
	TestTrue(TEXT("the worker can take a command"), Queue.Dequeue(Command));
	const FAcNativeChatCommand* First = std::get_if<FAcNativeChatCommand>(&Command);
	TestTrue(TEXT("commands are taken in order"), First && First->Text == TEXT("first"));
	TestEqual(TEXT("the second command is pending"), Queue.Num(), 1);

	Queue.Close();
	TestEqual(TEXT("closing clears pending commands"), Queue.Num(), 0);
	TestTrue(TEXT("commands cannot queue during close"),
		Queue.Enqueue(FAcNativeChatCommand{TEXT("during close"), {}}) == EAcNativeGameplayResult::Unavailable);
	Queue.Open();
	TestFalse(TEXT("the next world cannot dispatch the old command"), Queue.Dequeue(Command));
	TestEqual(TEXT("the new world starts without recent player activity"), Queue.GetLastPlayerCommandSeconds(), 0.0);
	TestTrue(TEXT("background appraisal can queue"),
		Queue.Enqueue(FAcNativeAppraiseCommand{1, true}) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("background appraisal does not count as player activity"), Queue.GetLastPlayerCommandSeconds(), 0.0);
	TestTrue(TEXT("keyboard selection can queue"),
		Queue.Enqueue(FAcNativeSelectionKeyCommand{}) == EAcNativeGameplayResult::Queued);
	const double SelectionSeconds = Queue.GetLastPlayerCommandSeconds();
	TestTrue(TEXT("keyboard selection counts as player activity"), SelectionSeconds > 0.0);
	Queue.Enqueue(FAcNativeAppraiseCommand{2, true});
	TestEqual(TEXT("background appraisals preserve the player activity time"),
		Queue.GetLastPlayerCommandSeconds(), SelectionSeconds);

	// The server's last-appraised object: what target-using admin commands act on, so background appraisals hold off it.
	Queue.Enqueue(FAcNativeAppraiseCommand{3, false});
	Queue.Enqueue(FAcNativeChatCommand{TEXT("hello"), {}});
	TestEqual(TEXT("an appraisal or speech before any admin command does not hold the target"),
		Queue.GetLastAdminTargetSeconds(), 0.0);
	// #8754: Player-level commands, non-targeting admin commands, and typos cannot act on the target, so they hold nothing.
	Queue.Enqueue(FAcNativeChatCommand{TEXT("@pop"), {}});
	Queue.Enqueue(FAcNativeChatCommand{TEXT("@Config ShowCloaks on"), {}});
	Queue.Enqueue(FAcNativeChatCommand{TEXT("@tele 0 0"), {}});
	Queue.Enqueue(FAcNativeChatCommand{TEXT("@god"), {}});
	Queue.Enqueue(FAcNativeChatCommand{TEXT("@ci 123"), {}});
	Queue.Enqueue(FAcNativeChatCommand{TEXT("@time"), {}});
	Queue.Enqueue(FAcNativeChatCommand{TEXT("@vt start"), {}});
	Queue.Enqueue(FAcNativeChatCommand{TEXT("@notacommand"), {}});
	Queue.Enqueue(FAcNativeAppraiseCommand{3, false});
	TestEqual(TEXT("non-targeting commands and the examine after them do not hold the target"),
		Queue.GetLastAdminTargetSeconds(), 0.0);
	TestFalse(TEXT("a bare @ is not a command"), AcIsNativeAdminCommandText(TEXT("@")));
	TestFalse(TEXT("speech is not a command"), AcIsNativeAdminCommandText(TEXT("delete it")));
	TestFalse(TEXT("a non-targeting admin command does not hold"), AcIsNativeAdminCommandText(TEXT("@tele 0 0")));
	TestFalse(TEXT("a Player-level command does not hold"), AcIsNativeAdminCommandText(TEXT("@reportbug test")));
	TestTrue(TEXT("a target-using admin command holds"), AcIsNativeAdminCommandText(TEXT("@delete")));
	TestTrue(TEXT("target-using command matching is case-insensitive"), AcIsNativeAdminCommandText(TEXT("@SetProperty PropertyInt.Value 1")));
	TestTrue(TEXT("a target-using command alias holds"), AcIsNativeAdminCommandText(TEXT("@de_s hi")));
	TestTrue(TEXT("forcelogout alias holds"), AcIsNativeAdminCommandText(TEXT("@forcelogout")));
	TestTrue(TEXT("rotate-x alias holds"), AcIsNativeAdminCommandText(TEXT("@rotate-x 10")));

	// Plugin-sent commands, emotes, and direct tells by IID never arm the admin hold.
	FAcNativeChatCommand PluginDelete;
	PluginDelete.Text = TEXT("@delete");
	PluginDelete.bFromPlugin = true;
	Queue.Enqueue(MoveTemp(PluginDelete));
	FAcNativeChatCommand EmoteDelete;
	EmoteDelete.Text = TEXT("@delete");
	EmoteDelete.Emote = EAcNativeEmote::Text;
	Queue.Enqueue(MoveTemp(EmoteDelete));
	FAcNativeChatCommand DirectTellDelete;
	DirectTellDelete.Text = TEXT("@delete");
	DirectTellDelete.RecipientId = 0x50001234u;
	Queue.Enqueue(MoveTemp(DirectTellDelete));
	TestEqual(TEXT("plugin-sent commands, emotes, and IID tells do not hold the target"),
		Queue.GetLastAdminTargetSeconds(), 0.0);

	// Drain pending commands before testing real admin holds (Queue Capacity is 16).
	while (Queue.Dequeue(Command)) {}

	Queue.Enqueue(FAcNativeChatCommand{TEXT("@delete"), {}});
	const double AdminSeconds = Queue.GetLastAdminTargetSeconds();
	TestTrue(TEXT("a target-using admin command holds the target"), AdminSeconds > 0.0);
	Queue.Enqueue(FAcNativeAppraiseCommand{4, true});
	TestEqual(TEXT("a background appraisal does not extend the hold"), Queue.GetLastAdminTargetSeconds(), AdminSeconds);
	FPlatformProcess::Sleep(0.01f);
	// #8754: no sticky re-arm -- ordinary foreground examines (including selection-driven ones) do not extend the hold.
	Queue.Enqueue(FAcNativeAppraiseCommand{5, false});
	TestEqual(TEXT("an ordinary foreground examine does not extend the hold"),
		Queue.GetLastAdminTargetSeconds(), AdminSeconds);
	// Explicit dev/MCP admin appraise (ac.Native.Appraise) still holds the target for the command that follows.
	Queue.Enqueue(FAcNativeAppraiseCommand{6, false, true});
	TestTrue(TEXT("an explicit admin appraise holds the target"),
		Queue.GetLastAdminTargetSeconds() > AdminSeconds);
	Queue.Close();
	Queue.Open();
	Queue.Enqueue(FAcNativeAppraiseCommand{7, false});
	TestEqual(TEXT("a new world starts with no admin hold"), Queue.GetLastAdminTargetSeconds(), 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRoomChatTest,
	"Mattekar.NativeCore.Gameplay.RoomChat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRoomChatTest::RunTest(const FString& Parameters)
{
	using ERoom = EAcNativeChatRoom;
	AcCore::FChatRoomTracker Tracker{};
	Tracker.GeneralRoomId = 41;
	Tracker.RoleplayRoomId = 42;
	Tracker.OlthoiRoomId = 43;
	AcCore::FPlayerStateActions PlayerOptions(AcCore::FPlayerDescriptionOptions{});
	constexpr uint32 RoleplayOption = 0x26;
	const TOptional<FAcNativeRoomOption> Join = AcParseNativeRoomOption(TEXT("/join Roleplay"));
	if (!TestTrue(TEXT("Join resolves the room's listening option"), Join && Join->Room == ERoom::Roleplay && Join->bListen))
	{
		return false;
	}
	const TOptional<FAcNativeRoomOption> Leave = AcParseNativeRoomOption(TEXT("@leave roleplay"));
	TestTrue(TEXT("Leave clears the same option"), Leave && Leave->Room == Join->Room && !Leave->bListen);
	FAcNativeChatCommand Command;
	for (const TCHAR* Input : {TEXT("/join oldchannel"), TEXT("@leave"), TEXT("/ab")})
	{
		TestTrue(Input, !AcParseNativeRoomOption(Input) &&
			AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			Command.Usage == EAcNativeChatUsage::InvalidRoom && AcEncodeNativeChatCommand(7, Command).empty());
	}
	for (const TCHAR* Input : {TEXT("/a"), TEXT("@ct"), TEXT("/o")})
	{
		TestTrue(Input, AcParseNativeChatCommand(Input, Command) == EAcNativeGameplayResult::Queued &&
			Command.Usage == EAcNativeChatUsage::EmptyRoomSpeech && Command.Room == ERoom::None &&
			AcEncodeNativeChatCommand(7, Command).empty());
	}
	TestTrue(TEXT("A nonempty room message retains the room route"),
		AcParseNativeChatCommand(TEXT("/cg hello"), Command) == EAcNativeGameplayResult::Queued &&
		Command.Room == ERoom::General && Command.Text == TEXT("hello") && Command.Usage == EAcNativeChatUsage::None);
	TestEqual(TEXT("Roleplay is unavailable with its listening option off"),
		AcResolveNativeRoom(Tracker, ERoom::Roleplay, AcCore::GetPlayerOptionBits(PlayerOptions.GetOptions()), false), 0u);
	TestTrue(TEXT("The entered notice turns on the selected listening option"), PlayerOptions.ObservePlayerOption(RoleplayOption, true));
	TestEqual(TEXT("The confirmed option uses the server's dynamic room ID"),
		AcResolveNativeRoom(Tracker, ERoom::Roleplay, AcCore::GetPlayerOptionBits(PlayerOptions.GetOptions()), false), 42u);
	TestTrue(TEXT("The left notice clears the selected listening option"), PlayerOptions.ObservePlayerOption(RoleplayOption, false));
	TestEqual(TEXT("A left room keeps its ID but cannot send"),
		AcResolveNativeRoom(Tracker, ERoom::Roleplay, AcCore::GetPlayerOptionBits(PlayerOptions.GetOptions()), false), 0u);
	TestFalse(TEXT("The observed changes do not schedule any options save"), PlayerOptions.TickOptions(1000.0).has_value());
	TestEqual(TEXT("Olthoi requires the player to be Olthoi"), AcResolveNativeRoom(Tracker, ERoom::Olthoi, 0, false), 0u);
	TestEqual(TEXT("An Olthoi player uses its tracked room"), AcResolveNativeRoom(Tracker, ERoom::Olthoi, 0, true), 43u);
	TestEqual(TEXT("Leaving an allegiance clears the resolved room"),
		AcResolveNativeRoom(Tracker, ERoom::Allegiance, uint64{1} << 0x1B, false), 0u);

	const auto Refusal = [&Tracker](ERoom Room)
	{
		uint32 ChatType = 0;
		const FString Text = AcNativeRoomRefusal(Tracker, Room, ChatType);
		return FString::Printf(TEXT("%s [%u]"), *Text, ChatType);
	};
	TestEqual(TEXT("A room not listened to"), Refusal(ERoom::Roleplay),
		FString(TEXT("You are not listening to the Roleplay channel! [0]")));
	TestEqual(TEXT("A room the server gave no ID"), Refusal(ERoom::Trade), FString(TEXT("Turbine chat is not available. [0]")));
	TestEqual(TEXT("No allegiance"), Refusal(ERoom::Allegiance), FString(TEXT("You are not in an allegiance! [26]")));

	const uint32 Header[] = {0xF7DE, 66, 1, 1, 1, 0xB00B5, 1, 0xB00B5, 0, 34, 41};
	const uint8 Body[] = {1, 'N', 0, 1, 0xA9, 3, 12, 0, 0, 0, 42, 0, 0, 0x50, 0, 0, 0, 0, 2, 0, 0, 0};
	TArray<uint8> Message;
	Message.Append(reinterpret_cast<const uint8*>(Header), sizeof(Header));
	Message.Append(Body, UE_ARRAY_COUNT(Body));
	FAcNativeGameplayText Line;
	TestTrue(TEXT("A current-room broadcast decodes"), AcDecodeNativeRoomChat(Tracker, Message.GetData(), Message.Num(), Line));
	TestEqual(TEXT("The channel category is the retail General text type"), Line.ChatType, 0x1Bu);
	TestEqual(TEXT("The sender stays linkable in the channel line"), Line.SpeakerId, 0x5000002Au);
	TestEqual(TEXT("The channel payload preserves wide text"), Line.Text, FString(TEXT("[General] N says, \"\u03A9\"")));
	// Retail resolves the room by its ID, whatever chat type the message names, and labels an Olthoi's as Allegiance.
	Tracker.GeneralRoomId = 0;
	Tracker.OlthoiRoomId = 41;
	TestTrue(TEXT("An Olthoi room line has retail's category"), AcDecodeNativeRoomChat(Tracker, Message.GetData(), Message.Num(), Line) &&
		Line.ChatType == 0x12u && Line.Text == TEXT("[Olthoi] N says, \"\u03A9\""));
	Tracker.OlthoiRoomId = 43;
	Tracker.EldrytchWebRoomId = 41;
	TestTrue(TEXT("A society's own room carries its name"), AcDecodeNativeRoomChat(Tracker, Message.GetData(), Message.Num(), Line) &&
		Line.ChatType == 0x20u && Line.Text == TEXT("[Eldrytch Web] N says, \"\u03A9\""));
	Tracker.SocietyRoomId = 41;
	TestTrue(TEXT("A member's own society keeps retail's generic label"),
		AcDecodeNativeRoomChat(Tracker, Message.GetData(), Message.Num(), Line) && Line.Text.StartsWith(TEXT("[Society] ")));
	Tracker.SocietyRoomId = 0;
	Tracker.EldrytchWebRoomId = 0;
	Tracker.GeneralRoomId = 41;
	TArray<uint8> Forged = Message;
	Forged[sizeof(Header) + 4] = '\n';
	Forged[sizeof(Header) + 5] = 0;
	TestFalse(TEXT("A room line with a line feed is dropped, as retail does"),
		AcDecodeNativeRoomChat(Tracker, Forged.GetData(), Forged.Num(), Line));
	Tracker.GeneralRoomId = 44;
	TestFalse(TEXT("A late broadcast for a replaced room is ignored"),
		AcDecodeNativeRoomChat(Tracker, Message.GetData(), Message.Num(), Line));
	Tracker.AllegianceRoomId = 41;
	Message.Last(3) = 1; // Allegiance wire route. The text category is independent of the route.
	TestTrue(TEXT("A current allegiance room broadcast decodes"),
		AcDecodeNativeRoomChat(Tracker, Message.GetData(), Message.Num(), Line));
	TestTrue(TEXT("Allegiance uses the stock text category and retains its speaker"),
		Line.ChatType == 0x12u && Line.SpeakerId == 0x5000002Au &&
		Line.Text == TEXT("[Allegiance] N says, \"\u03A9\""));

	// Recorded GDLE bare 0x0295 ChatRoomTracker (44 bytes, no 0xF7B0 envelope, rooms 1..10).
	constexpr uint32 Player = 0x50000005;
	constexpr uint32 OtherPlayer = 0x50000007;
	const uint8 BareGdleTracker[] = {
		0x95, 0x02, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
		0x03, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
		0x06, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
		0x09, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x00
	};
	AcCore::FShadowState World;
	AcCore::FInboundMessage DecodedTracker{};
	AcCore::FChatRoomTracker ObservedRooms{};
	TestEqual(TEXT("Bare GDLE ChatRoomTracker decodes cleanly"),
		World.Consume(BareGdleTracker, sizeof(BareGdleTracker), DecodedTracker),
		AcCore::EInboundDecode::Decoded);
	TestFalse(TEXT("Bare ChatRoomTracker updates rooms without touching player options"),
		AcObserveNativeRoomMembership(DecodedTracker, Player, ObservedRooms, &PlayerOptions));
	TestTrue(TEXT("Bare GDLE ChatRoomTracker populates all ten room IDs"),
		ObservedRooms.AllegianceRoomId == 1u && ObservedRooms.GeneralRoomId == 2u &&
		ObservedRooms.TradeRoomId == 3u && ObservedRooms.LookingForGroupRoomId == 4u &&
		ObservedRooms.RoleplayRoomId == 5u && ObservedRooms.OlthoiRoomId == 6u &&
		ObservedRooms.SocietyRoomId == 7u && ObservedRooms.CelestialHandRoomId == 8u &&
		ObservedRooms.EldrytchWebRoomId == 9u && ObservedRooms.RadiantBloodRoomId == 10u);

	const uint32 ForeignWrappedTracker[] = {
		0xF7B0u, OtherPlayer, 1u, 0x0295u, 91u, 92u, 93u, 94u, 95u, 96u, 97u, 98u, 99u, 100u
	};
	TestEqual(TEXT("Enveloped ChatRoomTracker for another character decodes"),
		World.Consume(reinterpret_cast<const uint8*>(ForeignWrappedTracker),
			sizeof(ForeignWrappedTracker), DecodedTracker),
		AcCore::EInboundDecode::Decoded);
	AcObserveNativeRoomMembership(DecodedTracker, Player, ObservedRooms, &PlayerOptions);
	TestEqual(TEXT("Another character's enveloped ChatRoomTracker does not overwrite local rooms"),
		ObservedRooms.GeneralRoomId, 2u);

	const uint32 OwnWrappedTracker[] = {
		0xF7B0u, Player, 2u, 0x0295u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u
	};
	TestEqual(TEXT("Enveloped ACE ChatRoomTracker for the local player decodes"),
		World.Consume(reinterpret_cast<const uint8*>(OwnWrappedTracker),
			sizeof(OwnWrappedTracker), DecodedTracker),
		AcCore::EInboundDecode::Decoded);
	AcObserveNativeRoomMembership(DecodedTracker, Player, ObservedRooms, &PlayerOptions);
	TestEqual(TEXT("Enveloped ACE ChatRoomTracker updates local rooms"), ObservedRooms.GeneralRoomId, 12u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTradeNoticeTest,
	"Mattekar.NativeCore.Gameplay.TradeNotices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTradeNoticeTest::RunTest(const FString& Parameters)
{
	FAcNativeGameplayText Line;
	const uint32 Completed[] = {0x028Au, 0x529u};
	TestTrue(TEXT("trade completion produces a notice"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Completed), sizeof(Completed), Line));
	TestEqual(TEXT("retail completion text"), Line.Text, FString(TEXT("Trade Complete!")));
	TestTrue(TEXT("completion is a screen notice"), Line.bScreen && Line.ChatType == 0x1Au);

	const uint32 Closed[] = {0x028Au, 0x451u};
	TestFalse(TEXT("the bare closure notification is silent"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Closed), sizeof(Closed), Line));

	const uint32 Refused[] = {0x028Au, 0x455u};
	TestFalse(TEXT("an uncased trade error is silent"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Refused), sizeof(Refused), Line));
	TestTrue(TEXT("an uncased error clears the prior trade completion text"), Line.Text.IsEmpty() && !Line.bScreen);

	const uint32 WithText[] = {0x028Bu, 0x451u, 0x00410001u};
	TestFalse(TEXT("an uncased WithString closure is silent too"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(WithText), sizeof(WithText), Line));
	TestTrue(TEXT("an uncased server argument is not displayed"), Line.Text.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeWeenieErrorTextTest,
	"Mattekar.NativeCore.Gameplay.WeenieErrorText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeWeenieErrorTextTest::RunTest(const FString& Parameters)
{
	// #5925: a WithString code prints retail's sentence with the server's string in it ("Help", packed).
	FAcNativeGameplayText Line;
	const uint32 Entered[] = {0x028Bu, 0x051Bu, 0x65480004u, 0x0000706Cu};
	TestTrue(TEXT("the entered-channel notice decodes"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Entered), sizeof(Entered), Line));
	TestEqual(TEXT("retail's entered sentence"), Line.Text, FString(TEXT("You have entered the Help channel.\n")));
	TestTrue(TEXT("printed as retail prints it, in chat"), Line.ChatType == 0u && !Line.bScreen);
	const uint32 Left[] = {0x028Bu, 0x051Cu, 0x65480004u, 0x0000706Cu};
	TestTrue(TEXT("the left-channel notice decodes"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Left), sizeof(Left), Line) &&
		Line.Text == TEXT("You have left the Help channel.\n"));

	const uint32 Bare[] = {0x028Au, 0x050Fu};
	TestTrue(TEXT("a bare code prints its sentence as a screen notice"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Bare), sizeof(Bare), Line) &&
		Line.Text == TEXT("You do not belong to a Fellowship.") && Line.ChatType == 0x1Au && Line.bScreen);

	// Both wire forms use the same silent default, regardless of the argument.
	const uint32 Unknown[] = {0x028Bu, 0x7FFFu, 0x65480004u, 0x0000706Cu};
	TestFalse(TEXT("an unknown code does not show its argument"),
		AcDecodeNativeGameplayText(reinterpret_cast<const uint8*>(Unknown), sizeof(Unknown), Line));
	TestTrue(TEXT("a silent error clears previously formatted output"), Line.Text.IsEmpty() && !Line.bScreen);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCommerceRepliesTest,
	"Mattekar.NativeCore.Gameplay.CommerceReplies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCommerceRepliesTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Partner = 0x50004321;
	constexpr uint32 VendorId = 0x70001234;
	constexpr uint32 Pack = 0x80000031;
	constexpr uint32 Offered = 0x80000032;
	constexpr uint32 Other = 0x80000033;
	AcCore::FShadowState World;
	FAcNativeVendorStatus Vendor;
	FAcNativeTradeStatus Trade;
	TArray<FAcNativeGameplayText> TradeNotices;
	const auto Apply = [this, &World, &Vendor, &Trade, &TradeNotices](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		if (TestTrue(TEXT("the native session receives a decoded ACE event"),
			World.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32),
				Message) == AcCore::EInboundDecode::Decoded))
		{
			AcObserveNativeCommerce(World, Vendor, Trade, Message);
			FAcNativeGameplayText Notice;
			TestFalse(TEXT("Another player's commerce event cannot print a local trade notice"),
				AcProjectNativeTradeCloseNotice(Message, Partner, Notice));
			if (AcProjectNativeTradeCloseNotice(Message, Player, Notice))
			{
				TradeNotices.Add(MoveTemp(Notice));
			}
		}
	};
	Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	Apply({0xF7B0, Player, 2, 0x62, VendorId, 1, 0, 25000, 1, 0x3F800000, 0x3F800000, 0, 0, 0, 0});
	const uint32 VendorResponse = Vendor.Response;
	Apply({0xF7B0, Player, 3, 0x196, Pack, 0});
	TestTrue(TEXT("opening a pack keeps the vendor and does not confirm an order"),
		World.GetVendor() && Vendor.Id == VendorId && Vendor.Response == VendorResponse);

	// A carried item's new value reaches the open sell list, and only a carried one's.
	const auto ApplyValue = [&](uint32 ItemId)
	{
		std::vector<uint8> Packet{0xCE, 0x02, 0, 0, 1};
		for (const uint32 Word : {ItemId, 19u, 750u})
		{
			for (uint32 Shift = 0; Shift < 32; Shift += 8)
			{
				Packet.push_back(static_cast<uint8>(Word >> Shift));
			}
		}
		AcCore::FInboundMessage Message;
		TestTrue(TEXT("the value update decodes"),
			World.Consume(Packet.data(), Packet.size(), Message) == AcCore::EInboundDecode::Decoded);
		AcObserveNativeCommerce(World, Vendor, Trade, Message);
	};
	Apply({0xF7B0, Player, 3, 0x22, Pack, Player, 0, 0});
	const uint32 VendorRevision = Vendor.Revision;
	ApplyValue(Other);
	TestEqual(TEXT("an item the player does not carry leaves the vendor list"), Vendor.Revision, VendorRevision);
	ApplyValue(Pack);
	TestTrue(TEXT("a carried item's new value refreshes the vendor list"), Vendor.Revision != VendorRevision);

	Apply({0xF7B0, Player, 4, 0x01FD, Player, Partner, 0, 0x40080000});
	const uint32 Generation = World.GetTrade().Generation;
	Trade.bQueued = true;
	Trade.Pending = FAcNativeTradeCommand{AC_TRADE_OP_ADD, Offered, Generation, 7};
	Apply({0xF7B0, Player, 5, 0x0200, Other, 2, 0});
	TestTrue(TEXT("a partner add leaves the local request outstanding"),
		Trade.Pending.has_value() && Trade.bQueued && Trade.Request == 0);
	Apply({0xF7B0, Player, 6, 0x0200, Offered, 1, 0});
	TestTrue(TEXT("the matching self add resolves after updating the offer"),
		!Trade.Pending && !Trade.bQueued && Trade.Request == 7 && Trade.Result == AC_TRADE_RESULT_SENT &&
		World.GetTrade().SelfItems.count(Offered) == 1);

	Trade.bQueued = true;
	Trade.Pending = FAcNativeTradeCommand{AC_TRADE_OP_ADD, Pack, Generation, 8};
	Apply({0xF7B0, Player, 7, 0x0207, Pack, 42});
	TestTrue(TEXT("a server rejection resolves the exact pending add as refused"),
		!Trade.Pending && !Trade.bQueued && Trade.Request == 8 && Trade.Result == AC_TRADE_RESULT_REFUSED &&
		Trade.Refusal == static_cast<uint32>(AcCore::ETradeRefusal::ServerRejected));
	Trade.bQueued = true;
	Trade.Pending = FAcNativeTradeCommand{AC_TRADE_OP_ADD, Pack, Generation, 9};
	Trade.Deadline = 3.0;
	AcExpireNativeTrade(World, Trade, 2.9);
	TestTrue(TEXT("the request remains pending before its deadline"), Trade.Pending.has_value());
	AcExpireNativeTrade(World, Trade, 3.0);
	TestTrue(TEXT("an unconfirmed offer times out and requires a new trade"),
		!Trade.Pending && Trade.bRequiresClose && Trade.Request == 9 && Trade.Result == AC_TRADE_RESULT_REFUSED &&
		Trade.Refusal == static_cast<uint32>(AcCore::ETradeRefusal::ResponseTimeout));
	Apply({0xF7B0, Player, 8, 0x01FF, 0});
	TestFalse(TEXT("an authoritative close clears the requirement"), Trade.bRequiresClose);

	Apply({0xF7B0, Player, 9, 0x01FD, Player, Partner, 0, 0x40080000});
	const uint32 SecondGeneration = World.GetTrade().Generation;
	// GDLE does not echo AcceptTrade/DeclineTrade back to the sender; sending updates acceptance locally without
	// leaving a pending request to time out.
	Trade.bQueued = true;
	AcRecordNativeTradeSend(World, Trade, FAcNativeTradeCommand{AC_TRADE_OP_ACCEPT, 0, SecondGeneration, 10}, 10.0, 6.0);
	TestTrue(TEXT("AcceptTrade sets local acceptance and resolves immediately on send"),
		!Trade.Pending && !Trade.bQueued && Trade.Request == 10 && Trade.Result == AC_TRADE_RESULT_SENT &&
		World.GetTrade().bAccepted);
	AcExpireNativeTrade(World, Trade, 20.0);
	TestFalse(TEXT("AcceptTrade without a server self-echo does not time out or wedge the trade"),
		Trade.bRequiresClose);
	Trade.bQueued = true;
	AcRecordNativeTradeSend(World, Trade, FAcNativeTradeCommand{AC_TRADE_OP_DECLINE, 0, SecondGeneration, 11}, 20.0, 6.0);
	TestTrue(TEXT("DeclineTrade clears local acceptance and resolves immediately on send"),
		!Trade.Pending && !Trade.bQueued && Trade.Request == 11 && Trade.Result == AC_TRADE_RESULT_SENT &&
		!World.GetTrade().bAccepted);
	AcRecordNativeTradeSend(World, Trade, FAcNativeTradeCommand{AC_TRADE_OP_ACCEPT, 0, SecondGeneration, 12}, 21.0, 6.0);
	Apply({0xF7B0, Player, 10, 0x0202, Player}); // ACE self-echo remains idempotent.
	TestTrue(TEXT("An echoed ACE AcceptTrade keeps local acceptance"), World.GetTrade().bAccepted);
	Apply({0xF7B0, Player, 11, 0x0208});
	TestFalse(TEXT("ClearTradeAcceptance clears locally set acceptance"), World.GetTrade().bAccepted);
	TestEqual(TEXT("a capacity refusal does not publish completion"), Trade.CompletionCount, 0u);
	Apply({0xF7B0, Player, 12, 0x028A, 0x529});
	Apply({0xF7B0, Player, 13, 0x0205, Player});
	TestEqual(TEXT("the bare completion notice survives the following reset"), Trade.CompletionCount, 1u);
	if (TestEqual(TEXT("Only the local server CloseTrade prints a cancellation"), TradeNotices.Num(), 1))
	{
		const FAcNativeGameplayText& Notice = TradeNotices[0];
		TestTrue(TEXT("The trade cancellation uses the stock words and centre-screen category"),
			Notice.bScreen && Notice.ChatType == 0x1Au && Notice.Text == TEXT("The trade has been cancelled."));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAllegianceLockTest,
	"Mattekar.NativeCore.Gameplay.AllegianceLock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAllegianceLockTest::RunTest(const FString& Parameters)
{
	const auto EncodesAction = [](const TCHAR* Input, const std::vector<uint8_t>& Expected)
	{
		FAcNativeSocialCommand Command{};
		if (!AcParseNativeSocialCommand(Input, Command) || Command.Kind != EAcNativeSocialCommandKind::Action)
		{
			return false;
		}
		const AcCore::FSocialActionPlan Plan = AcCore::PlanSocialAction({}, Command.Action);
		return Plan.First && AcCore::EncodeSocialAction(9, *Plan.First) == Expected;
	};
	struct FLockExample
	{
		const TCHAR* Input;
		uint8 Selector;
	};
	const FLockExample Examples[] = {
		{TEXT("/allegiance lock off"), 1}, {TEXT("@all LOCK ON"), 2}, {TEXT("/all lock toggle"), 3},
		{TEXT("/allegiance lock"), 4}, {TEXT("/allegiance lock check unused"), 4},
		{TEXT("/all lock bypass"), 5}, {TEXT("/allegiance lock bypass CLEAR"), 6}
	};
	for (const FLockExample& Example : Examples)
	{
		TestTrue(Example.Input, EncodesAction(Example.Input,
			{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x3F, 0, 0, 0, Example.Selector, 0, 0, 0}));
	}
	TestTrue(TEXT("vassal approval preserves case and pads the packed name"),
		EncodesAction(TEXT("/all lock bypass Ligesame"),
			{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x40, 0, 0, 0, 8, 0, 'L', 'i', 'g', 'e', 's', 'a', 'm', 'e', 0, 0}));
	TestTrue(TEXT("vassal approval preserves literal quotes"),
		EncodesAction(TEXT("/allegiance lock bypass \"LIGESAME\""),
			{0xB1, 0xF7, 0, 0, 9, 0, 0, 0, 0x40, 0, 0, 0, 10, 0, '"', 'L', 'I', 'G', 'E', 'S', 'A', 'M', 'E', '"'}));
	FAcNativeSocialCommand Social{};
	TestTrue(TEXT("an unknown lock selector shows the local allegiance help"),
		AcParseNativeSocialCommand(TEXT("/allegiance lock unknown"), Social) &&
		Social.Kind == EAcNativeSocialCommandKind::AllegianceHelp);
	return true;
}

#endif
