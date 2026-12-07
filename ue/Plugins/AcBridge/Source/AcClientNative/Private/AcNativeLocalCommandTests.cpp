#include "AcNativeGameplay.h"
#include "AcNativeChatRooms.h"
#include "AcNativeLocalCommands.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDatChatPoses.h"
#include "Misc/AutomationTest.h"

// Local chat replies, including /endurance (#5969), use the chat window without sending a packet.

static TOptional<FAcNativeLocalCommand> ParseLocal(const TCHAR* Line)
{
	FAcNativeChatCommand Command;
	return AcParseNativeChatCommand(Line, Command) == EAcNativeGameplayResult::Queued ? Command.Local : TOptional<FAcNativeLocalCommand>();
}

static TArray<FString> Texts(const TArray<FAcNativeGameplayText>& Lines)
{
	TArray<FString> Out;
	for (const FAcNativeGameplayText& Line : Lines)
	{
		Out.Add(Line.Text);
	}
	return Out;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocalCommandParseTest,
	"Mattekar.NativeCore.Gameplay.LocalCommands.Parse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocalCommandParseTest::RunTest(const FString& Parameters)
{
	const TOptional<FAcNativeLocalCommand> Version = ParseLocal(TEXT("/version"));
	TestTrue(TEXT("/version is local"), Version && Version->Kind == EAcNativeLocalCommand::Version && !Version->bHasArguments);
	const TOptional<FAcNativeLocalCommand> VersionArgs = ParseLocal(TEXT("@VERSION now"));
	TestTrue(TEXT("@version with arguments"), VersionArgs && VersionArgs->bHasArguments);
	const TOptional<FAcNativeLocalCommand> Emotes = ParseLocal(TEXT("/emotes list"));
	TestTrue(TEXT("/emotes ignores its arguments"), Emotes && Emotes->Kind == EAcNativeLocalCommand::Emotes);
	FAcNativeChatCommand Endurance;
	TestTrue(TEXT("/endurance is local"),
		AcParseNativeChatCommand(TEXT("/endurance"), Endurance) == EAcNativeGameplayResult::Queued &&
		Endurance.Local && Endurance.Local->Kind == EAcNativeLocalCommand::Endurance &&
		AcEncodeNativeChatCommand(7, Endurance).empty());
	const TOptional<FAcNativeLocalCommand> EnduranceWithArgs = ParseLocal(TEXT("@ENDURANCE extra"));
	TestTrue(TEXT("@endurance accepts extra arguments"),
		EnduranceWithArgs && EnduranceWithArgs->Kind == EAcNativeLocalCommand::Endurance);
	const TOptional<FAcNativeLocalCommand> Index = ParseLocal(TEXT("/help"));
	TestTrue(TEXT("/help alone is the index"), Index && Index->Kind == EAcNativeLocalCommand::Help && Index->Topic.IsEmpty());
	const TOptional<FAcNativeLocalCommand> Question = ParseLocal(TEXT("/? @Loc extra"));
	TestTrue(TEXT("/? takes the first word as its topic"), Question && Question->Topic == TEXT("loc"));

	FAcNativeChatCommand Commands;
	TestTrue(TEXT("bare /commands is not help: it falls through to the server, as stock's help-only record"),
		AcParseNativeChatCommand(TEXT("/commands"), Commands) == EAcNativeGameplayResult::Queued && !Commands.Local &&
		Commands.Text == TEXT("@commands"));
	FAcNativeChatCommand Local;
	AcParseNativeChatCommand(TEXT("/help"), Local);
	TestTrue(TEXT("a local command sends nothing"), AcEncodeNativeChatCommand(7, Local).empty());
	for (const TCHAR* Alias : {TEXT("/corpse"), TEXT("@COR list")})
	{
		FAcNativeChatCommand Corpse;
		TestTrue(Alias, AcParseNativeChatCommand(Alias, Corpse) == EAcNativeGameplayResult::Queued &&
			Corpse.Local && Corpse.Local->Kind == EAcNativeLocalCommand::Corpse &&
			AcEncodeNativeChatCommand(7, Corpse).empty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocalCommandAnswerTest,
	"Mattekar.NativeCore.Gameplay.LocalCommands.Answer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocalCommandAnswerTest::RunTest(const FString& Parameters)
{
	FAcNativeLocalCommand Version;
	Version.Kind = EAcNativeLocalCommand::Version;
	FAcNativeLocalContext Release;
	Release.ClientVersion = TEXT("0.12.3 (stable)");
	Release.bUsingTurbineChat = true;
	TestEqual(TEXT("retail's two lines, with the running release"), Texts(AcAnswerNativeLocalCommand(Version, Release)),
		TArray<FString>{TEXT("Using Turbine Chat."), TEXT("Client version Mattekar 0.12.3 (stable)")});
	TestEqual(TEXT("a development build says so"), Texts(AcAnswerNativeLocalCommand(Version, FAcNativeLocalContext{})),
		TArray<FString>{TEXT("Client version Mattekar development build")});
	Version.bHasArguments = true;
	const TArray<FAcNativeGameplayText> Refused = AcAnswerNativeLocalCommand(Version, Release);
	TestTrue(TEXT("arguments are retail's screen notice"), Refused.Num() == 1 &&
		Refused[0].Text == TEXT("Unexpected arguments to @version") && Refused[0].ChatType == 0x1A && Refused[0].bScreen);

	FAcNativeLocalCommand Emotes;
	Emotes.Kind = EAcNativeLocalCommand::Emotes;
	const TArray<FAcNativeGameplayText> NoCatalog = AcAnswerNativeLocalCommand(Emotes, FAcNativeLocalContext{});
	TestTrue(TEXT("no pose catalog is said locally"), NoCatalog.Num() == 1 && NoCatalog[0].ChatType == 0 &&
		NoCatalog[0].Text.Contains(TEXT("could not be read")));
	// A one-pose table: header, one alias, one pose (packed strings aligned to four).
	const uint8 TableBytes[] = {0x07, 0, 0, 0x0E, 1, 0, 1, 0, 4, 0, 'W', 'a', 'v', 'e', 0, 0, 4, 0, 'W', 'a', 'v', 'e',
		0, 0, 1, 0, 1, 0, 4, 0, 'W', 'a', 'v', 'e', 0, 0, 2, 0, 'H', 'i', 0, 0, 0, 0};
	AcCore::FDatChatPoseTable Table;
	FAcNativeLocalContext WithPoses;
	WithPoses.Poses = &Table;
	if (TestTrue(TEXT("the fixture decodes"), Table.Decode(TableBytes, sizeof(TableBytes))))
	{
		const TArray<FAcNativeGameplayText> List = AcAnswerNativeLocalCommand(Emotes, WithPoses);
		TestTrue(TEXT("the usable poses, under retail's heading, in chat type 0"), List.Num() == 1 && List[0].ChatType == 0 &&
			List[0].Text.StartsWith(TEXT("Standard Emotes:\n")) && List[0].Text.EndsWith(TEXT("\nwave")));
	}

	FAcNativeLocalCommand Help;
	Help.Kind = EAcNativeLocalCommand::Help;
	const TArray<FAcNativeGameplayText> IndexLines = AcAnswerNativeLocalCommand(Help, FAcNativeLocalContext{});
	TestTrue(TEXT("the index: retail's note, then the topics"), IndexLines.Num() == 2 &&
		IndexLines[0].Text.Contains(TEXT("substitute a forward slash")) && IndexLines[1].Text.StartsWith(TEXT("Available help:")) &&
		IndexLines[1].Text.EndsWith(TEXT("@help commands - Lists all commands.")));
	Help.Topic = TEXT("say");
	const TArray<FAcNativeGameplayText> Say = AcAnswerNativeLocalCommand(Help, FAcNativeLocalContext{});
	TestTrue(TEXT("a command's entry"), Say.Num() == 2 && Say[1].Text.StartsWith(TEXT("For more information, type @help <command>.\n@say")));
	Help.Topic = TEXT("endurance");
	const TArray<FAcNativeGameplayText> EnduranceHelp = AcAnswerNativeLocalCommand(Help, FAcNativeLocalContext{});
	TestTrue(TEXT("/help knows /endurance"), EnduranceHelp.Num() == 2 && EnduranceHelp[1].Text.Contains(TEXT("@endurance")));
	FAcNativeLocalCommand Endurance;
	Endurance.Kind = EAcNativeLocalCommand::Endurance;
	const TArray<FAcNativeGameplayText> Explanation = AcAnswerNativeLocalCommand(Endurance, FAcNativeLocalContext{});
	TestTrue(TEXT("endurance prints one ordinary chat message"),
		Explanation.Num() == 1 && Explanation[0].ChatType == 0 && !Explanation[0].bScreen && !Explanation[0].Text.IsEmpty());
	Endurance.bHasArguments = true;
	TestEqual(TEXT("endurance ignores trailing arguments"),
		Texts(AcAnswerNativeLocalCommand(Endurance, FAcNativeLocalContext{})), Texts(Explanation));
	Help.Topic = TEXT("chatting");
	const FString Chatting = AcAnswerNativeLocalCommand(Help, FAcNativeLocalContext{}).Last().Text;
	TestTrue(TEXT("a topic lists its commands"), Chatting.Contains(TEXT("@tell <name>, <text>")) && Chatting.Contains(TEXT("@reply")));
	Help.Topic = TEXT("commands");
	const FString All = AcAnswerNativeLocalCommand(Help, FAcNativeLocalContext{}).Last().Text;
	int32 Entries = 0;
	for (int32 Index = All.Find(TEXT("\n@")); Index != INDEX_NONE; Index = All.Find(TEXT("\n@"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Index + 1))
	{
		++Entries;
	}
	TestEqual(TEXT("@help commands lists every entry"), Entries, AcNativeHelpExamples().Num());
	Help.Topic = TEXT("zzz");
	const TArray<FAcNativeGameplayText> Unknown = AcAnswerNativeLocalCommand(Help, FAcNativeLocalContext{});
	TestTrue(TEXT("an unknown topic is retail's type 26 failure, alone"), Unknown.Num() == 1 &&
		Unknown[0].Text == TEXT("Unknown command") && Unknown[0].ChatType == 0x1A);

	FAcNativeLocalCommand Corpse;
	Corpse.Kind = EAcNativeLocalCommand::Corpse;
	Corpse.bHasArguments = true;
	FAcNativeLocalContext Death;
	const TArray<FAcNativeGameplayText> NoRecord = AcAnswerNativeLocalCommand(Corpse, Death);
	TestTrue(TEXT("no record is a local type-0 line even with arguments"), NoRecord.Num() == 1 &&
		NoRecord[0].Text.Contains(TEXT("no record")) && NoRecord[0].ChatType == 0 && !NoRecord[0].bScreen);
	Death.LastOutdoorDeathCell = 0xC98C0028;
	const TArray<FAcNativeGameplayText> Rithwic = AcAnswerNativeLocalCommand(Corpse, Death);
	TestTrue(TEXT("the recorded cell is formatted north first in normal chat"), Rithwic.Num() == 1 &&
		Rithwic[0].Text.EndsWith(TEXT("(10.8N, 59.3E).")) && Rithwic[0].ChatType == 0 && !Rithwic[0].bScreen);
	Death.LastOutdoorDeathCell = 0x00000001;
	TestTrue(TEXT("south and west coordinates use positive magnitudes"),
		AcAnswerNativeLocalCommand(Corpse, Death).Last().Text.EndsWith(TEXT("(101.9S, 101.9W).")));
	Death.LastOutdoorDeathCell = 0x5D4C0251;
	TestEqual(TEXT("an indoor cell does not produce outdoor coordinates"),
		Texts(AcAnswerNativeLocalCommand(Corpse, Death)), Texts(NoRecord));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocalHelpSupportedTest,
	"Mattekar.NativeCore.Gameplay.LocalCommands.HelpListsSupported", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocalHelpSupportedTest::RunTest(const FString& Parameters)
{
	// The guide lists only what the native client does: each example is taken by one of the session's parsers
	// (FAcNativeSessionWorker::SubmitChatCommand's order) and neither refused nor passed to the server as Talk.
	for (const FString& Example : AcNativeHelpExamples())
	{
		const bool bClientQuestion = Example.Equals(TEXT("/die"), ESearchCase::IgnoreCase);
		FAcNativeSocialCommand Social;
		const bool bSocial = AcParseNativeSocialCommand(Example, Social);
		const bool bRoomOption = AcParseNativeRoomOption(Example).IsSet();
		FAcNativeChatCommand Chat;
		const EAcNativeGameplayResult Result = AcParseNativeChatCommand(Example, Chat);
		const bool bTalkFallback = Result == EAcNativeGameplayResult::Queued && Chat.Text.StartsWith(TEXT("@"));
		const bool bChat = Result == EAcNativeGameplayResult::Queued && !bTalkFallback;
		TestTrue(*FString::Printf(TEXT("%s is a native command"), *Example), bClientQuestion || bSocial || bRoomOption || bChat);
	}
	return true;
}

#endif
