#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

using FAcNativeSquelchTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeSquelchTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeSquelchTestAccessTag>
{
	static constexpr uint32 Player = 0x50001001;
	static constexpr uint32 Speaker = 0x50001002;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static void SetDatabase(FAcNativeSessionWorker& Worker, AcCore::FSquelchDatabase Database, uint32 Target = Player)
	{
		AcCore::FCommunicationEvent Event;
		Event.Envelope.emplace().ObjectId = Target;
		Event.Type = AcCore::ECommunicationEventType::SetSquelchDatabase;
		Event.Payload = MoveTemp(Database);
		AcCore::FInboundMessage Message;
		Message.Payload = MoveTemp(Event);
		Worker.ObserveSocial(Message);
	}

	static void Tell(FAcNativeSessionWorker& Worker)
	{
		const uint32 Packet[] = {0x02BDu, 0x00410001u, 0x00420001u, Speaker, Player, 3u, 0u};
		Worker.HandleGameplayText(reinterpret_cast<const uint8*>(Packet), sizeof(Packet));
	}

	static void ChannelMessage(FAcNativeSessionWorker& Worker, uint32 Channel)
	{
		const uint32 Packet[] = {0x0147u, Channel, 0x00420001u, 0x00410001u};
		Worker.HandleGameplayText(reinterpret_cast<const uint8*>(Packet), sizeof(Packet));
	}

	static void Emote(FAcNativeSessionWorker& Worker)
	{
		const uint32 Packet[] = {0x01E0u, Speaker, 0x00420001u, 0x00410001u};
		Worker.HandleGameplayText(reinterpret_cast<const uint8*>(Packet), sizeof(Packet));
	}

	static uint32 EventCount(const FAcNativeSessionWorker& Worker)
	{
		return Worker.UiEventSequence;
	}

	static void Close(FAcNativeSessionWorker& Worker)
	{
		Worker.Publish(EAcNativeSessionPhase::Closing);
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSquelchTest,
	"Mattekar.NativeCore.Gameplay.Squelch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSquelchTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSquelchTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FAcNativeSocialSnapshot Snapshot;
	uint32 Revision = 0;
	TestTrue(TEXT("entry has a usable empty list if ACE omits the initial packet"),
		Worker->CopySocial(Revision, Snapshot) && Snapshot.Squelch && Snapshot.Squelch->Characters.empty());
	Access::Tell(*Worker);
	TestEqual(TEXT("unfiltered peer tell appears"), Access::EventCount(*Worker), 1u);

	AcCore::FSquelchDatabase Database;
	Database.Characters.emplace(Access::Speaker, AcCore::FSquelchInfo{{1u << 3}, "B", 0});
	Access::SetDatabase(*Worker, Database, 0x50001003);
	Access::Tell(*Worker);
	TestEqual(TEXT("another character's snapshot cannot filter this one's chat"), Access::EventCount(*Worker), 2u);
	Access::SetDatabase(*Worker, MoveTemp(Database));
	Access::Tell(*Worker);
	TestEqual(TEXT("character Tell mask drops the next message"), Access::EventCount(*Worker), 2u);

	Database = {};
	Database.Accounts.push_back({"b", 1});
	Access::SetDatabase(*Worker, MoveTemp(Database));
	Access::Tell(*Worker);
	TestEqual(TEXT("account identity hides the sender without a character row"), Access::EventCount(*Worker), 2u);
	Database = {};
	Database.Global.ChatTypeMaskWords = {1u << 3};
	Access::SetDatabase(*Worker, MoveTemp(Database));
	Access::Tell(*Worker);
	TestEqual(TEXT("global Tell mask hides the sender without an individual row"), Access::EventCount(*Worker), 2u);
	Access::SetDatabase(*Worker, {});
	Access::Tell(*Worker);
	TestEqual(TEXT("server removal restores delivery"), Access::EventCount(*Worker), 3u);

	Database = {};
	Database.Characters.emplace(Access::Speaker, AcCore::FSquelchInfo{{1u << 19}, "B", 0});
	Database.Accounts.push_back({"b", 1});
	Access::SetDatabase(*Worker, Database);
	Access::ChannelMessage(*Worker, 0x0800u);
	TestEqual(TEXT("legacy Fellowship ignores personal squelches like retail"), Access::EventCount(*Worker), 4u);
	Database.Global.ChatTypeMaskWords = {1u << 19};
	Access::SetDatabase(*Worker, MoveTemp(Database));
	Access::ChannelMessage(*Worker, 0x0800u);
	TestEqual(TEXT("global Fellowship mask suppresses a legacy broadcast"), Access::EventCount(*Worker), 4u);
	Access::SetDatabase(*Worker, {});

	Access::Emote(*Worker);
	TestEqual(TEXT("an unfiltered custom emote appears"), Access::EventCount(*Worker), 5u);
	Database = {};
	Database.Characters.emplace(Access::Speaker, AcCore::FSquelchInfo{{1u << 12}, "B", 0});
	Access::SetDatabase(*Worker, MoveTemp(Database));
	Access::Emote(*Worker);
	TestEqual(TEXT("personal Emote mask suppresses a custom emote"), Access::EventCount(*Worker), 5u);
	Database = {};
	Database.Global.ChatTypeMaskWords = {1u << 18};
	Access::SetDatabase(*Worker, Database);
	Access::ChannelMessage(*Worker, 0x02000000u);
	TestEqual(TEXT("Allegiance filter leaves legacy Social text visible"), Access::EventCount(*Worker), 6u);
	Database.Global.ChatTypeMaskWords.assign(4, MAX_uint32);
	Access::SetDatabase(*Worker, MoveTemp(Database));
	Access::ChannelMessage(*Worker, 0x0800u);
	TestEqual(TEXT("global All suppresses filterable Fellowship text"), Access::EventCount(*Worker), 6u);
	Access::ChannelMessage(*Worker, 0x02000000u);
	TestEqual(TEXT("stock All filter also leaves legacy Social text visible"), Access::EventCount(*Worker), 7u);
	Access::SetDatabase(*Worker, {});

	FAcNativeSocialCommand Parsed;
	TestTrue(TEXT("account command is typed by the social path"),
		AcParseNativeSocialCommand(TEXT("@unsquelch -ACCOUNT Two Words"), Parsed) &&
		Parsed.Kind == EAcNativeSocialCommandKind::Squelch && Parsed.Squelch.Kind == EAcNativeSquelchKind::Account &&
		!Parsed.Squelch.bAdd && Parsed.Squelch.Name == TEXT("Two Words"));
	TestTrue(TEXT("global Tell category uses its wire ID"),
		AcParseNativeSocialCommand(TEXT("/filter -Tell"), Parsed) &&
		Parsed.Squelch.Kind == EAcNativeSquelchKind::Global && Parsed.Squelch.bAdd && Parsed.Squelch.ChatType == 3u);
	// #5964: retail's own words for a filter's errors.
	const auto FilterError = [&Parsed](const TCHAR* Command)
	{
		return AcParseNativeSocialCommand(Command, Parsed) ? Parsed.Squelch.UsageError : FString(TEXT("not parsed"));
	};
	TestEqual(TEXT("an unknown category names the word as typed"), FilterError(TEXT("/filter -Foo")),
		FString(TEXT("\"-Foo\" is not a valid squelch category.")));
	TestEqual(TEXT("an unknown category after a known one"), FilterError(TEXT("@unfilter -Tell -Bar")),
		FString(TEXT("\"-Bar\" is not a valid squelch category.")));
	TestEqual(TEXT("a squelch's unknown category reads the same"), FilterError(TEXT("/squelch -Foo Bob")),
		FString(TEXT("\"-Foo\" is not a valid squelch category.")));
	const FString IncorrectUsage(TEXT("Incorrect usage, use @help for proper arguements."));
	TestEqual(TEXT("a filter takes no name"), FilterError(TEXT("/filter -Tell Bob")), IncorrectUsage);
	TestEqual(TEXT("a filter takes no account"), FilterError(TEXT("/unfilter -account -Tell")), IncorrectUsage);
	TestEqual(TEXT("a filter without a dashed type"), FilterError(TEXT("/filter Tell")),
		FString(TEXT("You must specify a valid message type prefixed by a dash.")));
	TestEqual(TEXT("a well-formed filter has no error"), FilterError(TEXT("/filter -Tell -Emote")), FString());
	Worker->CopySocial(Revision, Snapshot);
	const uint32 IdleStatus = Snapshot.StatusGeneration;
	TestTrue(TEXT("server-backed mutation queues through ordinary chat"),
		Worker->RequestChatCommand(TEXT("/squelch -reply")) == EAcNativeGameplayResult::Queued &&
		Worker->RequestChatCommand(TEXT("/filter -Tell")) == EAcNativeGameplayResult::Unavailable);
	TestTrue(TEXT("a request's status is a new line"), Worker->CopySocial(Revision, Snapshot) &&
		Snapshot.bSquelchPending && Snapshot.StatusGeneration != IdleStatus);
	const uint32 PendingStatus = Snapshot.StatusGeneration;
	Access::SetDatabase(*Worker, {});
	TestTrue(TEXT("a later roster update carries the same line, not a new one (#9647)"),
		Worker->CopySocial(Revision, Snapshot) && Snapshot.StatusGeneration == PendingStatus);
	Access::Close(*Worker);
	TestTrue(TEXT("closing clears the server snapshot and pending request"),
		Worker->CopySocial(Revision, Snapshot) && !Snapshot.Squelch && !Snapshot.bSquelchPending);
	return true;
}

#endif
