#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcNativeDecalChannel.h"
#include "AcNativeQuestListFilter.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"

// #9821: RynthAi asks for /myquests at each login. Its reply stays out of chat, unless the player asked too.

using FAcNativeQuestListTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeQuestListTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeQuestListTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
		Worker->PlayerId = 0x50001234;
		Worker->GameplayCommands.Open();
		Worker->RynthCommandPrefixes = {"/ra", "/myquests"};
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static void RynthAsks(FAcNativeSessionWorker& Worker)
	{
		AcCore::RynthLink::FAction Ask;
		Ask.Type = AcCore::RynthLink::ActionType::Talk;
		Ask.Text = "@myquests";
		Worker.RunRynthAction(Ask, FPlatformTime::Seconds());
	}

	static void DecalAsks(FAcNativeSessionWorker& Worker) { Worker.RunDecalCommand(TEXT("/myquests")); }

	static void AttachDecalHost(FAcNativeSessionWorker& Worker)
	{
		Worker.Decal = MakeUnique<FAcNativeDecalChannel>();
		Worker.Decal->Open();
		Worker.SetDecalHostActive(true);
	}

	static void AnswerOffers(FAcNativeSessionWorker& Worker, bool bEaten)
	{
		for (FAcNativeSessionWorker::FServerChatOffer& Offer : Worker.PendingServerChatOffers)
		{
			Offer.State = bEaten ? FAcNativeSessionWorker::EChatOfferState::Eaten
				: FAcNativeSessionWorker::EChatOfferState::Release;
		}
		Worker.ReleaseServerChatOffers(FPlatformTime::Seconds());
	}

	/** The server's TextboxString message, as it arrives. */
	static void ServerSays(FAcNativeSessionWorker& Worker, const std::string& Text)
	{
		std::vector<uint8> Bytes = {0xE0, 0xF7, 0, 0, static_cast<uint8>(Text.size() & 0xFF), static_cast<uint8>(Text.size() >> 8)};
		Bytes.insert(Bytes.end(), Text.begin(), Text.end());
		Bytes.resize((Bytes.size() + 3) & ~size_t{3});
		Bytes.insert(Bytes.end(), {0, 0, 0, 0});
		Worker.HandleGameplayText(Bytes.data(), Bytes.size());
	}

	static TArray<FString> TakeChat(FAcNativeSessionWorker& Worker)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		TArray<FString> Lines;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload))
			{
				Lines.Add(Text->Text);
			}
		}
		Worker.UiEvents.Reset();
		return Lines;
	}

	static TArray<FString> SentToServer(FAcNativeSessionWorker& Worker)
	{
		TArray<FString> Lines;
		FAcNativeGameplayCommand Command;
		while (Worker.GameplayCommands.Dequeue(Command))
		{
			if (const FAcNativeChatCommand* Chat = std::get_if<FAcNativeChatCommand>(&Command))
			{
				Lines.Add(Chat->Text);
			}
		}
		return Lines;
	}

	static int32 ForRynth(const FAcNativeSessionWorker& Worker) { return Worker.QueuedRynthCommands.Num(); }
	static void SetLogoffRequested(FAcNativeSessionWorker& Worker, bool bRequested)
	{
		Worker.bCharacterLogoffRequested.store(bRequested);
	}
};

static constexpr int32 LongList = 300;
static const std::string EmptyList = "Quest list is empty.";

// ACE's and GDL's line, "%s - %u solves (%d)" and "\"%s\" %d %d", with a quest text of two lines now and then.
static std::string QuestLine(int32 Index)
{
	const std::string Number = std::to_string(Index);
	return "quest" + Number + " - " + Number + " solves (" + std::to_string(1700000000 + Index) + ")\"Quest " + Number
		+ (Index % 7 ? " text" : " text\nand more") + "\" -1 72000";
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeQuestListOrdersTest,
	"Mattekar.NativeCore.QuestList.Orders", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeQuestListOrdersTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeQuestListTestAccess;
	struct FAsk
	{
		const TCHAR* Name;
		TFunction<void(FAcNativeSessionWorker&)> Run;
	};
	const FAsk PlayerAsks[] = {
		{TEXT("@myquests"), [](FAcNativeSessionWorker& Worker) { Worker.RequestChatCommand(TEXT("@myquests")); }},
		{TEXT("/myquests"), [](FAcNativeSessionWorker& Worker) { Worker.RequestChatCommand(TEXT(" /MyQuests ")); }},
		{TEXT("/ra myquests"), [](FAcNativeSessionWorker& Worker) { Worker.RequestChatCommand(TEXT("/ra myquests")); }},
		{TEXT("Rynth's window"), [](FAcNativeSessionWorker& Worker) { Worker.NotePluginWindowInput(true); }},
		{TEXT("a Decal plugin's chat window"), [](FAcNativeSessionWorker& Worker)
			{ Worker.NotePluginWindowInput(false); Access::DecalAsks(Worker); }},
		{TEXT("a typed Decal plugin command"), [](FAcNativeSessionWorker& Worker)
			{ Worker.RequestChatCommand(TEXT("/ub myquests")); Access::DecalAsks(Worker); }},
	};
	for (const int32 Lines : {LongList, 1})
	{
		const auto Reply = [Lines](FAcNativeSessionWorker& Worker, int32 First, int32 End)
		{
			for (int32 Index = First; Index < End; ++Index)
			{
				Access::ServerSays(Worker, Lines == 1 ? EmptyList : QuestLine(Index));
			}
		};
		const TCHAR* const List = Lines == 1 ? TEXT("empty list") : TEXT("long list");

		TUniquePtr<FAcNativeSessionWorker> Alone = Access::MakeWorker();
		Reply(*Alone, 0, Lines);
		TestEqual(*FString::Printf(TEXT("%s, nobody known to ask: shown"), List), Access::TakeChat(*Alone).Num(), Lines);
		Access::RynthAsks(*Alone);
		Access::ServerSays(*Alone, "Welcome back.");
		Reply(*Alone, 0, Lines);
		Access::ServerSays(*Alone, "The Drudge - 3 solves (4) nothing.");
		const TArray<FString> Others = Access::TakeChat(*Alone);
		TestEqual(*FString::Printf(TEXT("%s, Rynth alone: hidden, other lines shown"), List), Others.Num(), 2);

		// UtilityBelt's own login request is no player's.
		TUniquePtr<FAcNativeSessionWorker> Both = Access::MakeWorker();
		Access::RynthAsks(*Both);
		Access::DecalAsks(*Both);
		Reply(*Both, 0, Lines);
		TestEqual(*FString::Printf(TEXT("%s, Rynth and a Decal plugin by themselves: hidden"), List),
			Access::TakeChat(*Both).Num(), 0);

		for (const FAsk& Ask : PlayerAsks)
		{
			const auto Check = [&](const TCHAR* Order, TFunctionRef<void(FAcNativeSessionWorker&)> Run)
			{
				TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
				Run(*Worker);
				TArray<FString> Chat = Access::TakeChat(*Worker);
				bool bInOrder = Chat.Num() == Lines;
				for (int32 Index = 0; Index < Chat.Num() && bInOrder; ++Index)
				{
					bInOrder = Lines == 1 || Chat[Index].StartsWith(FString::Printf(TEXT("quest%d - "), Index));
				}
				TestTrue(*FString::Printf(TEXT("%s, %s %s: all shown, in order"), List, Ask.Name, Order), bInOrder);
			};
			Check(TEXT("before Rynth's request"), [&](FAcNativeSessionWorker& Worker)
				{ Ask.Run(Worker); Access::RynthAsks(Worker); Reply(Worker, 0, Lines); });
			Check(TEXT("after Rynth's request"), [&](FAcNativeSessionWorker& Worker)
				{ Access::RynthAsks(Worker); Ask.Run(Worker); Reply(Worker, 0, Lines); });
			Check(TEXT("within the reply"), [&](FAcNativeSessionWorker& Worker)
			{
				const int32 Middle = (Lines + 1) / 2;
				Access::RynthAsks(Worker);
				Reply(Worker, 0, Middle);
				Ask.Run(Worker);
				Reply(Worker, Middle, Lines);
			});
			Check(TEXT("while the lines wait for the Decal plugins"), [&](FAcNativeSessionWorker& Worker)
			{
				Access::AttachDecalHost(Worker);
				Access::RynthAsks(Worker);
				Reply(Worker, 0, Lines);
				Ask.Run(Worker);
				Access::AnswerOffers(Worker, false);
			});
		}
	}

	// With a Decal host the plugins still see the lines first, and what none ate is hidden.
	TUniquePtr<FAcNativeSessionWorker> Decal = Access::MakeWorker();
	Access::AttachDecalHost(*Decal);
	Access::RynthAsks(*Decal);
	Access::ServerSays(*Decal, QuestLine(1));
	Access::ServerSays(*Decal, "Welcome back.");
	Access::AnswerOffers(*Decal, false);
	TestTrue(TEXT("with a Decal host only the other line shows"),
		Access::TakeChat(*Decal) == TArray<FString>{TEXT("Welcome back.")});

	// RynthOracle lists /myquests as its own, but no Rynth plugin runs it.
	TUniquePtr<FAcNativeSessionWorker> Typed = Access::MakeWorker();
	Typed->RequestChatCommand(TEXT("/myquests"));
	TestTrue(TEXT("a typed /myquests goes to the server"),
		Access::SentToServer(*Typed) == TArray<FString>{TEXT("@myquests")});
	TestEqual(TEXT("and not to Rynth"), Access::ForRynth(*Typed), 0);

	// #9823: a Rynth @myquests that cannot be queued (e.g. during logoff) must not arm the filter.
	TUniquePtr<FAcNativeSessionWorker> LoggingOff = Access::MakeWorker();
	Access::SetLogoffRequested(*LoggingOff, true);
	Access::RynthAsks(*LoggingOff);
	Access::ServerSays(*LoggingOff, QuestLine(1));
	TestEqual(TEXT("an unqueued Rynth @myquests does not hide server quest lines"),
		Access::TakeChat(*LoggingOff).Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeQuestListTimesTest,
	"Mattekar.NativeCore.QuestList.Times", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeQuestListTimesTest::RunTest(const FString& Parameters)
{
	using FFilter = FAcNativeQuestListFilter;
	FAcNativeGameplayText Line;
	Line.bServerText = true;
	Line.Text = UTF8_TO_TCHAR(QuestLine(1).c_str());
	const auto Hides = [&Line](FFilter& Filter, double Now) { return Filter.TakesReply(Now) && Filter.Hold(Line, Now); };

	FFilter Lost;
	Lost.NotePluginRequest(100.0);
	TestFalse(TEXT("a request whose reply never came hides nothing later"), Hides(Lost, 100.1 + FFilter::ReplySeconds));

	FFilter Slow;
	Slow.NotePluginRequest(100.0);
	bool bHidden = true;
	double Now = 101.0;
	for (int32 Index = 0; Index < 40; ++Index, Now += 1.0)
	{
		bHidden &= Hides(Slow, Now);
	}
	TestTrue(TEXT("a slow list stays hidden to its end"), bHidden);
	TestFalse(TEXT("then a list nobody announced shows"), Hides(Slow, Now + FFilter::QuietSeconds));
	TestEqual(TEXT("and the hidden one is not shown by a later request"), Slow.NotePlayerRequest(Now + 5.0).Num(), 0);
	TestFalse(TEXT("whose own reply shows"), Hides(Slow, Now + 6.0));

	FFilter Late;
	Late.NotePlayerRequest(100.0);
	Late.NotePluginRequest(114.0);
	TestFalse(TEXT("a late reply to the player's request shows"), Hides(Late, 128.0));
	Late.NotePluginRequest(200.0);
	TestTrue(TEXT("a plugin's request long after is hidden again"), Hides(Late, 200.2));

	FAcNativeGameplayText Other = Line;
	Other.bServerText = false;
	TestFalse(TEXT("a player's speech is no reply"), FFilter::IsReply(Other));
	for (const TCHAR* Text : {TEXT("Quest list is empty."), TEXT("The command \"myquests\" is not currently enabled on this server."),
		TEXT("key - 0 solves (-1)\"\" 0 0"), TEXT("key - 1 solves (0)")})
	{
		Line.Text = Text;
		TestTrue(Text, FFilter::IsReply(Line));
	}
	for (const TCHAR* Text : {TEXT("You may complete this quest again in 3h."), TEXT("a key - 1 solves (0)"),
		TEXT("key - solves (0)"), TEXT("key - 1 solves (x)"), TEXT(" - 1 solves (0)"), TEXT("")})
	{
		Line.Text = Text;
		TestFalse(Text, FFilter::IsReply(Line));
	}
	for (const TCHAR* Text : {TEXT("/myquests"), TEXT(" @MyQuests all")})
	{
		TestTrue(Text, FFilter::IsRequest(Text));
	}
	for (const TCHAR* Text : {TEXT("myquests"), TEXT("/myquestsx"), TEXT("/ra myquests"), TEXT("/"), TEXT("")})
	{
		TestFalse(Text, FFilter::IsRequest(Text));
	}
	return true;
}

#endif
