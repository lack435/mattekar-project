#include "AcChatScript.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatScriptPathTest,
	"Mattekar.UI.Chat.Script.Paths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatScriptPathTest::RunTest(const FString&)
{
	const FString Game = TEXT("C:/Games/AC");
	const FString Documents = TEXT("C:/Users/Player/Documents");
	TestEqual(TEXT("a relative name is in the game folder"),
		FAcChatScript::ResolvePath(TEXT("buffs.txt"), Game, Documents), FString(TEXT("C:/Games/AC/buffs.txt")));
	TestEqual(TEXT("a subfolder of the game folder is fine"),
		FAcChatScript::ResolvePath(TEXT("scripts/../scripts/a.txt"), Game, Documents),
		FString(TEXT("C:/Games/AC/scripts/a.txt")));
	TestTrue(TEXT("a relative name may not climb out"),
		FAcChatScript::ResolvePath(TEXT("../secret.txt"), Game, Documents).IsEmpty());
	TestEqual(TEXT("a full path in the documents is fine"),
		FAcChatScript::ResolvePath(TEXT("C:\\Users\\Player\\Documents\\a.txt"), Game, Documents),
		FString(TEXT("C:/Users/Player/Documents/a.txt")));
	TestTrue(TEXT("a full path elsewhere is refused"),
		FAcChatScript::ResolvePath(TEXT("C:/Windows/win.ini"), Game, Documents).IsEmpty());
	TestTrue(TEXT("a sibling that shares the prefix is elsewhere"),
		FAcChatScript::ResolvePath(TEXT("C:/Games/AC2/a.txt"), Game, Documents).IsEmpty());
	TestTrue(TEXT("no game folder, no relative name"),
		FAcChatScript::ResolvePath(TEXT("a.txt"), FString(), Documents).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatScriptLinesTest,
	"Mattekar.UI.Chat.Script.Lines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatScriptLinesTest::RunTest(const FString&)
{
	const FDateTime Now(2026, 12, 1, 10, 0, 0);
	TestEqual(TEXT("%DATE% is retail's date and weekday"),
		FAcChatScript::Substitute(TEXT("/log chat-%DATE%.txt\r\n"), Now), FString(TEXT("/log chat-2026-12-01-Tue.txt")));
	TestTrue(TEXT("/loadfile and @loadfile are loads"),
		FAcChatScript::IsLoadFileCommand(TEXT(" /LoadFile x")) && FAcChatScript::IsLoadFileCommand(TEXT("@loadfile")));
	TestFalse(TEXT("speech and other verbs are not"),
		FAcChatScript::IsLoadFileCommand(TEXT("loadfile x")) || FAcChatScript::IsLoadFileCommand(TEXT("/loadfiles")));

	FAcChatScript Script;
	bool bCapped = false;
	TestTrue(TEXT("a script starts"), Script.Start(TEXT("C:/AC/a.txt"), {TEXT("one"), TEXT(""), TEXT("/loadfile b.txt"), TEXT("two")}, 0.0));
	TestEqual(TEXT("its first line"), Script.TakeNextLine(Now, 0.0, bCapped).Get(FString()), FString(TEXT("one")));
	TestEqual(TEXT("a blank line is skipped"), Script.TakeNextLine(Now, 0.1, bCapped).Get(FString()), FString(TEXT("/loadfile b.txt")));
	TestFalse(TEXT("it waits for the load its line asked for"), Script.TakeNextLine(Now, 0.2, bCapped).IsSet());
	TestFalse(TEXT("a script that loads itself is refused"), Script.Start(TEXT("c:/ac/A.TXT"), {TEXT("again")}, 0.3));
	TestTrue(TEXT("a script it loads runs in its place"), Script.Start(TEXT("C:/AC/b.txt"), {TEXT("inner")}, 0.3));
	TestEqual(TEXT("inner first"), Script.TakeNextLine(Now, 0.4, bCapped).Get(FString()), FString(TEXT("inner")));
	TestEqual(TEXT("then the rest"), Script.TakeNextLine(Now, 0.5, bCapped).Get(FString()), FString(TEXT("two")));
	TestFalse(TEXT("the chain has ended"), Script.IsRunning(0.6));
	TestTrue(TEXT("a later run of the same file starts afresh"), Script.Start(TEXT("C:/AC/a.txt"), {TEXT("x")}, 0.7));
	Script.Clear();

	TestTrue(TEXT("a load nobody answers"), Script.Start(TEXT("C:/AC/c.txt"), {TEXT("/loadfile gone.txt"), TEXT("after")}, 0.0));
	Script.TakeNextLine(Now, 0.0, bCapped);
	TestEqual(TEXT("goes on after the wait"),
		Script.TakeNextLine(Now, FAcChatScript::NestedLoadWaitSeconds + 0.1, bCapped).Get(FString()), FString(TEXT("after")));

	TestTrue(TEXT("a verb's trailing commas are not part of it, as the parser reads it"),
		FAcChatScript::IsLoadFileCommand(TEXT("/loadfile, inner.txt")));
	Script.Clear();
	Script.Start(TEXT("C:/AC/d.txt"), {TEXT("/loadfile missing.txt"), TEXT("next")}, 0.0);
	Script.TakeNextLine(Now, 0.0, bCapped);
	Script.NoteLoadRequest();
	TestEqual(TEXT("a load that fails releases the wait at once"), Script.TakeNextLine(Now, 0.1, bCapped).Get(FString()),
		FString(TEXT("next")));
	Script.Clear();
	const FString Long = FString::ChrN(FAcChatScript::MaxLineLength, TEXT('a')) + TEXT("tail");
	Script.Start(TEXT("C:/AC/long.txt"), {Long}, 0.0);
	TestEqual(TEXT("a long line runs in retail's fgets pieces"),
		Script.TakeNextLine(Now, 0.0, bCapped).Get(FString()).Len(), FAcChatScript::MaxLineLength);
	TestEqual(TEXT("then its rest"), Script.TakeNextLine(Now, 0.0, bCapped).Get(FString()), FString(TEXT("tail")));

	// Review f1: a file of blank lines costs one pass when it is queued, never a frame's worth of work per line.
	TArray<FString> Blanks;
	Blanks.Init(TEXT(" "), 500000);
	Blanks.Add(TEXT("/version"));
	Script.Clear();
	Script.Start(TEXT("C:/AC/blank.txt"), Blanks, 0.0);
	TestEqual(TEXT("blank lines are dropped when queued"), Script.TakeNextLine(Now, 0.0, bCapped).Get(FString()),
		FString(TEXT("/version")));
	TestFalse(TEXT("and nothing else waits"), Script.IsRunning(0.0));

	TArray<FString> Many;
	Many.Init(TEXT("/emotes"), FAcChatScript::MaxChainLines + 5);
	Script.Clear();
	Script.Start(TEXT("C:/AC/many.txt"), Many, 0.0);
	int32 Ran = 0;
	while (Script.TakeNextLine(Now, 0.0, bCapped))
	{
		++Ran;
	}
	TestTrue(TEXT("the chain stops at its cap"), Ran == FAcChatScript::MaxChainLines && bCapped && !Script.IsRunning(0.0));
	return true;
}

#endif
