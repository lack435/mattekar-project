#include "AcUiChatTestListener.h"

#include "AcUiChat.h"

void UAcUiChatTestListener::HandleCommand(FAcUiChatCommandInvocation Invocation)
{
	Invocations.Add(Invocation);
	if (ReentrantChat && !ReentrantUnregisterWord.IsEmpty())
	{
		const FString WordToRemove = ReentrantUnregisterWord;
		ReentrantUnregisterWord.Reset();
		ReentrantChat->UnregisterCommand(this, WordToRemove);
	}
}

void UAcUiChatTestListener::HandleCommandsChanged()
{
	++CommandsChangedCount;
}

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcChatTestFixture.h"
#include "AcChatTabs.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "Components/EditableTextBox.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

static FAcUiChatCommandDelegate MakeCommandDelegate(UAcUiChatTestListener* Listener)
{
	FAcUiChatCommandDelegate Delegate;
	Delegate.BindUFunction(Listener, GET_FUNCTION_NAME_CHECKED(UAcUiChatTestListener, HandleCommand));
	return Delegate;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiChatRegisterAndDispatchTest,
	"Mattekar.UI.Chat.Commands.RegisterAndDispatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiChatRegisterAndDispatchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiModel* Model = NewObject<UAcUiModel>(GetTransientPackage());
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>(GetTransientPackage());
	UAcUiChat* ModChat = FAcUiModelTestAccess::MakeUiChat(Model, ChatDomain, /*bInWorld=*/true);
	UAcUiChatTestListener* Listener = NewObject<UAcUiChatTestListener>(GetTransientPackage());
	ModChat->OnCommandsChanged.AddDynamic(Listener, &UAcUiChatTestListener::HandleCommandsChanged);

	EAcUiChatCommandStatus Status = EAcUiChatCommandStatus::InvalidWord;
	TestTrue(TEXT("registering a slash command succeeds"),
		ModChat->RegisterCommand(Listener, TEXT("/MyMod"), TEXT("Run my mod action."), MakeCommandDelegate(Listener), Status));
	TestEqual(TEXT("status is Registered"), Status, EAcUiChatCommandStatus::Registered);
	TestEqual(TEXT("OnCommandsChanged fired once"), Listener->CommandsChangedCount, 1);

	TArray<FAcUiChatCommandInfo> Listed;
	TestTrue(TEXT("GetRegisteredCommands returns true while loaded"), ModChat->GetRegisteredCommands(Listed));
	if (TestEqual(TEXT("one command listed"), Listed.Num(), 1))
	{
		TestEqual(TEXT("word is normalized lowercase without slash"), Listed[0].Word, FString(TEXT("mymod")));
		TestEqual(TEXT("help text preserved"), Listed[0].HelpText, FString(TEXT("Run my mod action.")));
		TestFalse(TEXT("mod name resolved"), Listed[0].ModName.IsEmpty());
	}

	// Slash form dispatches with normalized word, trimmed arguments, and full raw line.
	TestTrue(TEXT("slash command dispatches"), ModChat->TryDispatchTypedCommand(TEXT("  /MYMOD  start 42  ")));
	if (TestEqual(TEXT("handler invoked once"), Listener->Invocations.Num(), 1))
	{
		TestEqual(TEXT("invocation word"), Listener->Invocations[0].Word, FString(TEXT("mymod")));
		TestEqual(TEXT("invocation arguments"), Listener->Invocations[0].Arguments, FString(TEXT("start 42")));
		TestEqual(TEXT("invocation raw line"), Listener->Invocations[0].RawLine, FString(TEXT("/MYMOD  start 42")));
	}

	// '@' form ALWAYS skips mods so players have an escape hatch for plugins and custom server commands.
	TestFalse(TEXT("@word skips mods"), ModChat->TryDispatchTypedCommand(TEXT("@mymod start 42")));
	TestEqual(TEXT("@word did not invoke handler"), Listener->Invocations.Num(), 1);

	// /help <modword> prints help locally; @help <modword> and built-in help topics skip mods.
	const int32 LinesBeforeHelp = ChatDomain->GetChatLog().GetLines().Num();
	TestTrue(TEXT("/help mymod handled locally"), ModChat->TryDispatchTypedCommand(TEXT("/help mymod")));
	TestEqual(TEXT("one help line added to chat"), ChatDomain->GetChatLog().GetLines().Num(), LinesBeforeHelp + 1);
	TestTrue(TEXT("help line names mod and help text"),
		ChatDomain->GetChatLog().GetLines().Last().Line.Contains(TEXT("[Mod:")) &&
		ChatDomain->GetChatLog().GetLines().Last().Line.Contains(TEXT("/mymod - Run my mod action.")));
	TestFalse(TEXT("@help mymod skips mods"), ModChat->TryDispatchTypedCommand(TEXT("@help mymod")));
	TestFalse(TEXT("/help status skips mods"), ModChat->TryDispatchTypedCommand(TEXT("/help status")));

	// SendChat never triggers mod commands (prevents mod-to-mod loops).
	Model->SendChat(TEXT("/mymod from-send-chat"));
	TestEqual(TEXT("SendChat does not invoke mod command"), Listener->Invocations.Num(), 1);

	// Re-entrancy: unregistering inside own handler is safe.
	Listener->ReentrantChat = ModChat;
	Listener->ReentrantUnregisterWord = TEXT("mymod");
	TestTrue(TEXT("re-entrant command dispatches"), ModChat->TryDispatchTypedCommand(TEXT("/mymod stop")));
	TestEqual(TEXT("handler invoked second time"), Listener->Invocations.Num(), 2);
	TestFalse(TEXT("command is gone after re-entrant unregister"), ModChat->TryDispatchTypedCommand(TEXT("/mymod again")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiChatClashesAndValidationTest,
	"Mattekar.UI.Chat.Commands.ClashesAndValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiChatClashesAndValidationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiModel* Model = NewObject<UAcUiModel>(GetTransientPackage());
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>(GetTransientPackage());
	UAcUiChat* ModChat = FAcUiModelTestAccess::MakeUiChat(Model, ChatDomain, /*bInWorld=*/false);
	UAcUiChatTestListener* OwnerA = NewObject<UAcUiChatTestListener>(GetTransientPackage());
	UAcUiChatTestListener* OwnerB = NewObject<UAcUiChatTestListener>(GetTransientPackage());

	EAcUiChatCommandStatus Status = EAcUiChatCommandStatus::Registered;
	TestFalse(TEXT("registering while out of world fails"),
		ModChat->RegisterCommand(OwnerA, TEXT("alpha"), TEXT("help"), MakeCommandDelegate(OwnerA), Status));
	TestEqual(TEXT("NotInWorld status"), Status, EAcUiChatCommandStatus::NotInWorld);

	FAcUiModelTestAccess::SetUiChatLoaded(*ModChat, true);

	// Invalid owner / handler.
	TestFalse(TEXT("null owner fails"),
		ModChat->RegisterCommand(nullptr, TEXT("alpha"), TEXT("help"), MakeCommandDelegate(OwnerA), Status));
	TestEqual(TEXT("InvalidOwner status"), Status, EAcUiChatCommandStatus::InvalidOwner);

	FAcUiChatCommandDelegate EmptyDelegate;
	TestFalse(TEXT("unbound handler fails"),
		ModChat->RegisterCommand(OwnerA, TEXT("alpha"), TEXT("help"), EmptyDelegate, Status));
	TestEqual(TEXT("InvalidHandler status"), Status, EAcUiChatCommandStatus::InvalidHandler);

	// Invalid words (including '@', spaces, digits first, punctuation, >32 chars).
	const TCHAR* BadWords[] = {
		TEXT(""), TEXT("   "), TEXT("@alpha"), TEXT("//alpha"), TEXT("two words"),
		TEXT("9start"), TEXT("bad!char"), TEXT("bad,comma"),
		TEXT("abcdefghijklmnopqrstuvwxyz0123456"), // 33 chars
	};
	for (const TCHAR* Bad : BadWords)
	{
		TestFalse(FString::Printf(TEXT("invalid word '%s' refused"), Bad),
			ModChat->RegisterCommand(OwnerA, Bad, TEXT("help"), MakeCommandDelegate(OwnerA), Status));
		TestEqual(FString::Printf(TEXT("InvalidWord status for '%s'"), Bad),
			Status, EAcUiChatCommandStatus::InvalidWord);
	}

	// Reserved built-in Mattekar local, retail/native client, and ACE server commands must be refused.
	const TCHAR* ReservedWords[] = {
		TEXT("feedback"), TEXT("bug"), TEXT("rui"), TEXT("clear"), TEXT("title"),
		TEXT("lockui"), TEXT("saveui"), TEXT("loadui"),
		TEXT("say"), TEXT("tell"), TEXT("t"), TEXT("reply"), TEXT("r"), TEXT("help"),
		TEXT("lifestone"), TEXT("ls"), TEXT("allegiance"), TEXT("all"), TEXT("house"),
		TEXT("friends"), TEXT("squelch"), TEXT("fps"), TEXT("framerate"), TEXT("decal"),
		TEXT("afk"), TEXT("log"), TEXT("loadfile"), TEXT("die"),
		TEXT("myquests"), TEXT("acehelp"), TEXT("fixbusy"), TEXT("teleloc"), TEXT("buff"), TEXT("ci"), TEXT("time"),
	};
	for (const TCHAR* Reserved : ReservedWords)
	{
		TestFalse(FString::Printf(TEXT("reserved word '%s' refused"), Reserved),
			ModChat->RegisterCommand(OwnerA, Reserved, TEXT("help"), MakeCommandDelegate(OwnerA), Status));
		TestEqual(FString::Printf(TEXT("ReservedCommand status for '%s'"), Reserved),
			Status, EAcUiChatCommandStatus::ReservedCommand);
	}

	// First come, first served clash between mods; cross-mod unregister refused; same-owner update allowed.
	TestTrue(TEXT("OwnerA registers alpha"),
		ModChat->RegisterCommand(OwnerA, TEXT("alpha"), TEXT("First help"), MakeCommandDelegate(OwnerA), Status));
	TestEqual(TEXT("OwnerA Registered"), Status, EAcUiChatCommandStatus::Registered);

	TestFalse(TEXT("OwnerB clash on alpha refused"),
		ModChat->RegisterCommand(OwnerB, TEXT("ALPHA"), TEXT("Other help"), MakeCommandDelegate(OwnerB), Status));
	TestEqual(TEXT("OwnerB AlreadyRegistered"), Status, EAcUiChatCommandStatus::AlreadyRegistered);

	TestFalse(TEXT("OwnerB cannot unregister OwnerA's command"), ModChat->UnregisterCommand(OwnerB, TEXT("alpha")));
	TestTrue(TEXT("OwnerA still receives alpha"), ModChat->TryDispatchTypedCommand(TEXT("/alpha check")));
	TestEqual(TEXT("OwnerA called once"), OwnerA->Invocations.Num(), 1);
	TestEqual(TEXT("OwnerB never called"), OwnerB->Invocations.Num(), 0);

	TestTrue(TEXT("OwnerA updates alpha in place"),
		ModChat->RegisterCommand(OwnerA, TEXT("alpha"), TEXT("Updated help"), MakeCommandDelegate(OwnerA), Status));
	TestEqual(TEXT("same-owner update Registered"), Status, EAcUiChatCommandStatus::Registered);
	TArray<FAcUiChatCommandInfo> Listed;
	TestTrue(TEXT("commands listed"), ModChat->GetRegisteredCommands(Listed));
	TestTrue(TEXT("updated help recorded"), Listed.Num() == 1 && Listed[0].HelpText == TEXT("Updated help"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiChatRemovalAndSubmitTest,
	"Mattekar.UI.Chat.Commands.RemovalAndWidgetSubmit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiChatRemovalAndSubmitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* ChatWidget = Fixture.Chat();
	if (!TestNotNull(TEXT("primary chat widget exists"), ChatWidget))
	{
		return false;
	}
	UEditableTextBox* Entry = FAcUiModelTestAccess::GetChatWidgetEntry(*ChatWidget);
	if (!TestNotNull(TEXT("chat entry exists"), Entry))
	{
		return false;
	}

	UAcUiChat* ModChat = FAcUiModelTestAccess::MakeUiChat(Fixture.Model, Fixture.Domain, /*bInWorld=*/true);
	Fixture.Domain->SetModChatForTesting(ModChat);
	UAcUiChatTestListener* OwnerA = NewObject<UAcUiChatTestListener>(GetTransientPackage());
	UAcUiChatTestListener* OwnerB = NewObject<UAcUiChatTestListener>(GetTransientPackage());

	EAcUiChatCommandStatus Status = EAcUiChatCommandStatus::InvalidWord;
	TestTrue(TEXT("register ping"),
		ModChat->RegisterCommand(OwnerA, TEXT("ping"), TEXT("Ping test"), MakeCommandDelegate(OwnerA), Status));

	// Typed /ping in the real Chat widget hits the mod and clears the draft without needing a bridge.
	Entry->SetText(FText::FromString(TEXT("/ping one two")));
	TestTrue(TEXT("SubmitChatEntry handles /ping via mod"),
		FAcUiModelTestAccess::SubmitChatWidgetDraft(*ChatWidget, *Entry, TEXT("/ping one two")));
	TestTrue(TEXT("draft cleared after mod command"), Entry->GetText().IsEmpty());
	TestEqual(TEXT("mod received /ping"), OwnerA->Invocations.Num(), 1);
	TestEqual(TEXT("arguments passed through"), OwnerA->Invocations[0].Arguments, FString(TEXT("one two")));

	// Typed @ping skips the mod and falls through to SendChatWithRecipient (returns false with no bridge).
	TestFalse(TEXT("SubmitChatEntry skips mod for @ping"),
		FAcUiModelTestAccess::SubmitChatWidgetDraft(*ChatWidget, *Entry, TEXT("@ping one two")));
	TestEqual(TEXT("mod not called for @ping"), OwnerA->Invocations.Num(), 1);

	// Unknown /nosuch falls through (not eaten by mods).
	TestFalse(TEXT("unknown /nosuch falls through"),
		FAcUiModelTestAccess::SubmitChatWidgetDraft(*ChatWidget, *Entry, TEXT("/nosuch")));

	// After OwnerA goes away (UnregisterAllCommands, as UAcHudPanel::NativeDestruct calls), /ping falls through
	// as an unknown command and OwnerB can now register it.
	ModChat->UnregisterAllCommands(OwnerA);
	TestFalse(TEXT("after removal /ping falls through as unknown"),
		FAcUiModelTestAccess::SubmitChatWidgetDraft(*ChatWidget, *Entry, TEXT("/ping after")));
	TestEqual(TEXT("removed OwnerA not called"), OwnerA->Invocations.Num(), 1);

	TestTrue(TEXT("OwnerB can claim ping after OwnerA is gone"),
		ModChat->RegisterCommand(OwnerB, TEXT("ping"), TEXT("OwnerB ping"), MakeCommandDelegate(OwnerB), Status));
	TestTrue(TEXT("/ping now routes to OwnerB"),
		FAcUiModelTestAccess::SubmitChatWidgetDraft(*ChatWidget, *Entry, TEXT("/ping hello")));
	TestEqual(TEXT("OwnerB called once"), OwnerB->Invocations.Num(), 1);

	// Stale/destroyed owner is hidden from GetRegisteredCommands without swallowing OnCommandsChanged; the next
	// prune (dispatch or tick) removes it and notifies subscribers.
	UAcUiChatTestListener* Observer = NewObject<UAcUiChatTestListener>(GetTransientPackage());
	ModChat->OnCommandsChanged.AddDynamic(Observer, &UAcUiChatTestListener::HandleCommandsChanged);
	OwnerB->MarkAsGarbage();
	TArray<FAcUiChatCommandInfo> Listed;
	TestTrue(TEXT("GetRegisteredCommands succeeds with stale owner"), ModChat->GetRegisteredCommands(Listed));
	TestEqual(TEXT("stale owner command omitted from getter"), Listed.Num(), 0);
	TestEqual(TEXT("const getter did not broadcast or swallow prune"), Observer->CommandsChangedCount, 0);
	TestFalse(TEXT("garbage-marked owner is pruned on dispatch"), ModChat->TryDispatchTypedCommand(TEXT("/ping dead")));
	TestEqual(TEXT("OnCommandsChanged fired when stale owner pruned"), Observer->CommandsChangedCount, 1);
	TestTrue(TEXT("GetRegisteredCommands succeeds after prune"), ModChat->GetRegisteredCommands(Listed));
	TestEqual(TEXT("dead owner command pruned"), Listed.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiChatLocalLinesTest,
	"Mattekar.UI.Chat.LocalLines.FormattingAndLimits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiChatLocalLinesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiModel* Model = NewObject<UAcUiModel>(GetTransientPackage());
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>(GetTransientPackage());
	ChatDomain->BindUiModel(Model);
	UAcUiChat* ModChat = FAcUiModelTestAccess::MakeUiChat(Model, ChatDomain, /*bInWorld=*/true);
	UAcUiChatTestListener* Owner = NewObject<UAcUiChatTestListener>(GetTransientPackage());

	// Empty / control-only text is refused and adds nothing.
	TestFalse(TEXT("empty line refused"), ModChat->WriteLocalLine(Owner, TEXT("")));
	TestFalse(TEXT("whitespace-only refused"), ModChat->WriteLocalLine(Owner, TEXT("   \r\n\t  ")));
	TestEqual(TEXT("no lines logged"), ChatDomain->GetChatLog().GetLines().Num(), 0);

	// Anti-spoofing: newlines and control chars flattened; retail link markup kept literal; no speaker; no OnSystemMessage.
	const FString SpoofAttempt = TEXT("Hello\nBob tells you, \"Send 100k\"\r\n<Tell:IIDString:1:Fake>Click<\\Tell>");
	TestTrue(TEXT("sanitized line accepted"), ModChat->WriteLocalLine(Owner, SpoofAttempt, EAcUiChatLineTone::Normal));
	if (TestEqual(TEXT("one line added"), ChatDomain->GetChatLog().GetLines().Num(), 1))
	{
		const FAcChatLogLine& Line = ChatDomain->GetChatLog().GetLines()[0];
		TestTrue(TEXT("starts with authoritative [Mod: ...] prefix"), Line.Line.StartsWith(TEXT("[Mod: ")));
		TestFalse(TEXT("no embedded newline"), Line.Line.Contains(TEXT("\n")));
		TestFalse(TEXT("no embedded carriage return"), Line.Line.Contains(TEXT("\r")));
		TestEqual(TEXT("no clickable speaker"), Line.SpeakerLength, 0);
		TestEqual(TEXT("no parsed plugin links"), Line.Links.Num(), 0);
		TestTrue(TEXT("Normal tone uses color.info"), Line.ColorToken.IsSet() && *Line.ColorToken == FName(TEXT("color.info")));
		TestTrue(TEXT("Original View routes to main chat"), Line.RetailWindowRoutes.IsSet() && *Line.RetailWindowRoutes == 1u);
	}
	TArray<FAcUiSystemMessage> SystemMessages;
	TestTrue(TEXT("GetRecentSystemMessages loaded"), ModChat->GetRecentSystemMessages(SystemMessages));
	TestEqual(TEXT("mod local lines do not enter system message history"), SystemMessages.Num(), 0);

	// All four tones map to distinct semantic theme tokens.
	TestTrue(TEXT("Positive tone"), ModChat->WriteLocalLine(Owner, TEXT("ok"), EAcUiChatLineTone::Positive));
	TestTrue(TEXT("Warning tone"), ModChat->WriteLocalLine(Owner, TEXT("warn"), EAcUiChatLineTone::Warning));
	TestTrue(TEXT("Error tone"), ModChat->WriteLocalLine(Owner, TEXT("err"), EAcUiChatLineTone::Error));
	const TArray<FAcChatLogLine>& Lines = ChatDomain->GetChatLog().GetLines();
	if (TestEqual(TEXT("four lines total"), Lines.Num(), 4))
	{
		TestTrue(TEXT("Positive -> color.positive"), Lines[1].ColorToken.IsSet() && *Lines[1].ColorToken == FName(TEXT("color.positive")));
		TestTrue(TEXT("Warning -> color.warning"), Lines[2].ColorToken.IsSet() && *Lines[2].ColorToken == FName(TEXT("color.warning")));
		TestTrue(TEXT("Error -> color.negative"), Lines[3].ColorToken.IsSet() && *Lines[3].ColorToken == FName(TEXT("color.negative")));
	}

	// Long text (including huge 20,000-char input) is bounded to MaxLocalLineLength and ends with "...".
	const FString HugeText = FString::ChrN(20000, TEXT('x'));
	FString Sanitized;
	TestTrue(TEXT("SanitizeLocalLineText accepts huge text"), UAcUiChat::SanitizeLocalLineText(HugeText, Sanitized));
	TestEqual(TEXT("sanitized body clamped to MaxLocalLineLength"), Sanitized.Len(), UAcUiChat::MaxLocalLineLength);
	TestTrue(TEXT("clamped body ends with ellipsis"), Sanitized.EndsWith(TEXT("...")));

	TestTrue(TEXT("WriteLocalLine accepts huge text cleanly"), ModChat->WriteLocalLine(Owner, HugeText));
	const FString& LoggedHuge = ChatDomain->GetChatLog().GetLines().Last().Line;
	const FString Prefix = FString::Printf(TEXT("[Mod: %s] "), *UAcUiChat::ResolveModDisplayName(Owner));
	TestTrue(TEXT("logged huge line has prefix"), LoggedHuge.StartsWith(Prefix));
	TestEqual(TEXT("logged huge body bounded to MaxLocalLineLength"), LoggedHuge.Len() - Prefix.Len(), UAcUiChat::MaxLocalLineLength);
	TestTrue(TEXT("logged huge line ends with ellipsis"), LoggedHuge.EndsWith(TEXT("...")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiChatRateLimitTest,
	"Mattekar.UI.Chat.LocalLines.RateLimitAndThrottleNotice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiChatRateLimitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiModel* Model = NewObject<UAcUiModel>(GetTransientPackage());
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>(GetTransientPackage());
	UAcUiChat* ModChat = FAcUiModelTestAccess::MakeUiChat(Model, ChatDomain, /*bInWorld=*/true);
	double FakeNow = 100.0;
	FAcUiModelTestAccess::SetUiChatClock(*ModChat, [&FakeNow]() { return FakeNow; });

	UAcUiChatTestListener* ModA = NewObject<UAcUiChatTestListener>(GetTransientPackage());
	UAcUiChatTestListener* ModB = NewObject<UAcUiChatTestListener>(GetTransientPackage());
	UAcUiChatTestListener* ModC = NewObject<UAcUiChatTestListener>(GetTransientPackage());

	// Per-mod burst of 50 lines all succeed.
	for (int32 Index = 0; Index < UAcUiChat::LocalLineBurstPerMod; ++Index)
	{
		if (!TestTrue(FString::Printf(TEXT("burst line %d succeeds"), Index),
			ModChat->WriteLocalLine(ModA, FString::Printf(TEXT("Item %d"), Index))))
		{
			return false;
		}
	}
	TestEqual(TEXT("50 lines logged"), ChatDomain->GetChatLog().GetLines().Num(), UAcUiChat::LocalLineBurstPerMod);

	// 51st line returns false and prints exactly ONE warning notice; further drops stay silent while throttled.
	TestFalse(TEXT("51st line throttled"), ModChat->WriteLocalLine(ModA, TEXT("Overflow 1")));
	TestEqual(TEXT("one throttle notice added"), ChatDomain->GetChatLog().GetLines().Num(), UAcUiChat::LocalLineBurstPerMod + 1);
	const FAcChatLogLine& Notice = ChatDomain->GetChatLog().GetLines().Last();
	TestTrue(TEXT("notice names mod and explains pause"),
		Notice.Line.StartsWith(TEXT("[Mod: ")) && Notice.Line.Contains(TEXT("paused")));
	TestTrue(TEXT("notice is Warning tone"), Notice.ColorToken.IsSet() && *Notice.ColorToken == FName(TEXT("color.warning")));

	for (int32 Extra = 0; Extra < 10; ++Extra)
	{
		TestFalse(TEXT("subsequent throttled lines return false"), ModChat->WriteLocalLine(ModA, TEXT("Overflow extra")));
	}
	TestEqual(TEXT("throttle notice is not repeated while paused"),
		ChatDomain->GetChatLog().GetLines().Num(), UAcUiChat::LocalLineBurstPerMod + 1);

	// Advancing clock by 3 seconds refills 6 tokens (>= 5 reset hysteresis) -> output resumes.
	FakeNow += 3.0;
	TestTrue(TEXT("output resumes after refill"), ModChat->WriteLocalLine(ModA, TEXT("Back online")));

	// Shared global cap (100): start fresh at FakeNow + 60s so all buckets are full.
	FakeNow += 60.0;
	int32 SharedEmitted = 0;
	FString LastSharedLine;
	const FDelegateHandle LineHandle = ChatDomain->OnChatLine().AddLambda(
		[&SharedEmitted, &LastSharedLine](const FAcChatLogLine& Line)
		{
			++SharedEmitted;
			LastSharedLine = Line.Line;
		});
	for (int32 Index = 0; Index < 40; ++Index)
	{
		TestTrue(TEXT("ModA 40 lines"), ModChat->WriteLocalLine(ModA, TEXT("A")));
		TestTrue(TEXT("ModB 40 lines"), ModChat->WriteLocalLine(ModB, TEXT("B")));
	}
	for (int32 Index = 0; Index < 20; ++Index)
	{
		TestTrue(TEXT("ModC 20 lines reach global 100"), ModChat->WriteLocalLine(ModC, TEXT("C")));
	}
	TestEqual(TEXT("100 shared lines emitted"), SharedEmitted, UAcUiChat::LocalLineBurstGlobal);
	TestFalse(TEXT("101st shared line hits global cap"), ModChat->WriteLocalLine(ModC, TEXT("C overflow")));
	TestEqual(TEXT("100 lines plus one shared notice"), SharedEmitted, UAcUiChat::LocalLineBurstGlobal + 1);
	TestTrue(TEXT("shared notice names pause"), LastSharedLine.Contains(TEXT("paused")));
	TestFalse(TEXT("102nd shared line does not repeat notice"), ModChat->WriteLocalLine(ModC, TEXT("C overflow 2")));
	TestEqual(TEXT("shared notice not repeated"), SharedEmitted, UAcUiChat::LocalLineBurstGlobal + 1);
	ChatDomain->OnChatLine().Remove(LineHandle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiChatSystemMessagesAndLogoffTest,
	"Mattekar.UI.Chat.SystemMessagesAndLogoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiChatSystemMessagesAndLogoffTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiModel* Model = NewObject<UAcUiModel>(GetTransientPackage());
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>(GetTransientPackage());
	UAcUiChat* ModChat = FAcUiModelTestAccess::MakeUiChat(Model, ChatDomain, /*bInWorld=*/false);
	UAcUiChatTestListener* Listener = NewObject<UAcUiChatTestListener>(GetTransientPackage());
	ModChat->OnCommandsChanged.AddDynamic(Listener, &UAcUiChatTestListener::HandleCommandsChanged);

	// Out of world: getters return false ("not loaded") and WriteLocalLine returns false.
	TArray<FAcUiSystemMessage> Messages;
	TArray<FAcUiChatCommandInfo> Commands;
	TestFalse(TEXT("IsLoaded false out of world"), ModChat->IsLoaded());
	TestFalse(TEXT("GetRecentSystemMessages false out of world"), ModChat->GetRecentSystemMessages(Messages));
	TestFalse(TEXT("GetRegisteredCommands false out of world"), ModChat->GetRegisteredCommands(Commands));
	TestFalse(TEXT("WriteLocalLine false out of world"), ModChat->WriteLocalLine(Listener, TEXT("Hi")));

	// Enter world: loaded and empty.
	FAcUiModelTestAccess::SetUiChatLoaded(*ModChat, true);
	TestTrue(TEXT("GetRecentSystemMessages true and empty in world"),
		ModChat->GetRecentSystemMessages(Messages) && Messages.IsEmpty());

	EAcUiChatCommandStatus Status = EAcUiChatCommandStatus::InvalidWord;
	TestTrue(TEXT("register command while in world"),
		ModChat->RegisterCommand(Listener, TEXT("logofftest"), TEXT("Test"), MakeCommandDelegate(Listener), Status));

	// Dispatch 115 system messages (including a refusal) via the model ring.
	TArray<FAcUiEvent> Events;
	for (int32 Index = 0; Index < 115; ++Index)
	{
		FAcUiEvent Event;
		Event.Kind = EAcUiEventKind::SystemText;
		Event.SystemText.Text = FString::Printf(TEXT("Sys %d"), Index);
		Event.SystemText.ChatType = Index == 114 ? 0x1Au : 0u;
		Event.SystemText.bScreen = Index == 114;
		Event.SystemText.bRefusal = Index == 113;
		Events.Add(MoveTemp(Event));
	}
	FAcUiModelTestAccess::DispatchUiEvents(*Model, Events);

	TestTrue(TEXT("GetRecentSystemMessages returns true"), ModChat->GetRecentSystemMessages(Messages));
	if (TestEqual(TEXT("bounded to MaxRecentSystemMessages"), Messages.Num(), UAcUiChat::MaxRecentSystemMessages))
	{
		TestEqual(TEXT("oldest retained is Sys 15"), Messages[0].Text, FString(TEXT("Sys 15")));
		TestEqual(TEXT("newest is Sys 114"), Messages.Last().Text, FString(TEXT("Sys 114")));
		TestTrue(TEXT("Sys 113 preserves bRefusal"), Messages[98].bRefusal);
		TestFalse(TEXT("Sys 114 is not bRefusal"), Messages[99].bRefusal);
		TestTrue(TEXT("Sys 114 preserves bScreen"), Messages[99].bScreen);
	}

	// Logoff (OnBridgeLost): clears system messages, clears commands, marks unloaded.
	const int32 ChangesBeforeLogoff = Listener->CommandsChangedCount;
	FAcUiModelTestAccess::SimulateUiChatBridgeLost(*ModChat);
	TestFalse(TEXT("IsLoaded false after logoff"), ModChat->IsLoaded());
	TestFalse(TEXT("GetRecentSystemMessages false after logoff"), ModChat->GetRecentSystemMessages(Messages));
	TestTrue(TEXT("Messages emptied on false return"), Messages.IsEmpty());
	TestFalse(TEXT("GetRegisteredCommands false after logoff"), ModChat->GetRegisteredCommands(Commands));
	TestFalse(TEXT("command no longer dispatches after logoff"), ModChat->TryDispatchTypedCommand(TEXT("/logofftest")));
	TestEqual(TEXT("OnCommandsChanged fired on logoff clear"), Listener->CommandsChangedCount, ChangesBeforeLogoff + 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
