#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

// #5934: the session opens its Decal endpoint wherever Decal is installed, so a Load Decal ticked at character
// select can still start the plugin host. While no host runs, nothing waits for plugins to see a line or a prompt.
// #5956: at the character list the host may ask to enter a character (a filter's character-select clicks).

#include "AcNativeDecalSessionTestAccess.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalFellowshipTest,
	"Mattekar.NativeCore.Gameplay.DecalFellowship", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalFellowshipTest::RunTest(const FString& Parameters)
{
	using AcDecal::EAction;
	using AcDecal::EResult;
	using Access = FAcNativeDecalSessionTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(true);
	AcDecal::FRequest Request{};
	Request.Action = EAction::FellowshipRecruit;
	TestEqual(TEXT("unknown recruit is a local no-send refusal"), Access::Fellowship(*Worker, Request), EResult::Refused);
	TestTrue(TEXT("known target is decoded"), Access::AddKnownFellowshipTarget(*Worker));
	Request.First = 0x50004321;
	TestEqual(TEXT("known recruit reaches unavailable transport"), Access::Fellowship(*Worker, Request), EResult::Unavailable);
	Request.Action = EAction::FellowshipSetOpen;
	Request.First = 2;
	TestEqual(TEXT("noncanonical transport boolean is malformed"), Access::Fellowship(*Worker, Request), EResult::InvalidArgument);
	Request.First = 1;
	TestEqual(TEXT("openness reaches transport without a UI membership guard"), Access::Fellowship(*Worker, Request), EResult::Unavailable);
	Request.First = 0;
	Request.Action = EAction::FellowshipQuit;
	Request.Second = 1;
	TestEqual(TEXT("unused arguments are rejected"), Access::Fellowship(*Worker, Request), EResult::InvalidArgument);
	Request.Second = 0;
	TestEqual(TEXT("solo quit returns transport failure normally"), Access::Fellowship(*Worker, Request), EResult::Unavailable);
	Request.Action = EAction::FellowshipDisband;
	TestEqual(TEXT("solo disband returns transport failure normally"), Access::Fellowship(*Worker, Request), EResult::Unavailable);
	for (const EAction Action : {EAction::FellowshipDismiss, EAction::FellowshipAssignLeader, EAction::SwearAllegiance,
		EAction::BreakAllegiance})
	{
		Request.Action = Action;
		Request.First = 0;
		TestEqual(TEXT("a target is required"), Access::Fellowship(*Worker, Request), EResult::InvalidArgument);
		Request.First = 0x50004321;
		TestEqual(TEXT("a target reaches transport"), Access::Fellowship(*Worker, Request), EResult::Unavailable);
	}
	TestFalse(TEXT("requests never invent a fellowship"), Access::HasFellowship(*Worker));
	TestEqual(TEXT("raw sends leave no queued UI action"), Access::GameplayCommandCount(*Worker), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalNoHostTest,
	"Mattekar.NativeCore.Gameplay.DecalNoHost", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalNoHostTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Idle = Access::MakeWorker(false);
	TestTrue(TEXT("with no host a typed line goes straight to the session"),
		Idle->RequestChatCommand(TEXT("/say Hi")) == EAcNativeGameplayResult::Queued &&
		Access::QueuedOffers(*Idle) == 0 && Access::GameplayCommandCount(*Idle) == 1);
	TestFalse(TEXT("and no plugin takes a link click"), Idle->RequestChatLinkClick(1, TEXT("Hi")));
	uint32 IdleRevision = 0;
	Access::Question(*Idle, 40, 100);
	TestTrue(TEXT("and a server question shows at once"), Access::QuestionShown(*Idle, IdleRevision));

	TUniquePtr<FAcNativeSessionWorker> Hosted = Access::MakeWorker(true);
	TestTrue(TEXT("with a host the plugins see a typed line first"),
		Hosted->RequestChatCommand(TEXT("/say Hi")) == EAcNativeGameplayResult::Queued &&
		Access::QueuedOffers(*Hosted) == 1 && Access::GameplayCommandCount(*Hosted) == 0);
	uint32 HostedRevision = 0;
	Access::Question(*Hosted, 40, 100);
	TestFalse(TEXT("and a server question waits for them"), Access::QuestionShown(*Hosted, HostedRevision));

	// The host exits: the session stops waiting for it.
	Hosted->SetDecalHostActive(false);
	TestTrue(TEXT("once the host stops, lines go straight on again"),
		Hosted->RequestChatCommand(TEXT("/say Hi")) == EAcNativeGameplayResult::Queued &&
		Access::QueuedOffers(*Hosted) == 1 && Access::GameplayCommandCount(*Hosted) == 1);
	return true;
}

#if PLATFORM_WINDOWS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalServerChatTest,
	"Mattekar.NativeCore.Gameplay.DecalServerChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalServerChatTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("local endpoint"), Worker.Get()))
	{
		return false;
	}
	Access::EnterWorld(*Worker);
	const uint32 First = Access::QueueServerText(*Worker, 'A', 5.0);
	const uint32 Second = Access::QueueServerText(*Worker, 'B', 5.0);
	TestEqual(TEXT("later uneaten answer accepted"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, Second), EResult::Succeeded);
	Access::TickServerText(*Worker, 5.0);
	TestTrue(TEXT("later line waits behind the earlier filter"), Access::ServerLines(*Worker).IsEmpty());
	TestEqual(TEXT("pickup acknowledged"), Access::Exchange(*Worker, EAction::ServerChatResult,
		Access::Player, First, AcDecal::ChatCommandHandling), EResult::Succeeded);
	TestEqual(TEXT("eaten answer accepted"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, First, 1), EResult::Succeeded);
	Access::TickServerText(*Worker, 5.0);
	TestTrue(TEXT("only the uneaten line publishes"), Access::ServerLines(*Worker) == TArray<FString>{TEXT("B")});
	TestEqual(TEXT("duplicate cannot hide a published line"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, First, 1), EResult::StaleConfirmation);
	const uint32 Missing = Access::QueueServerText(*Worker, 'C', 10.0);
	// #8062: the host has answered, so a two-second stall on its thread does not show the line uneaten.
	Access::TickServerText(*Worker, 12.0);
	TestEqual(TEXT("a responsive host's line waits out a stall"), Access::ServerLines(*Worker).Last(), FString(TEXT("B")));
	Access::TickServerText(*Worker, 13.01);
	TestEqual(TEXT("missing pickup releases"), Access::ServerLines(*Worker).Last(), FString(TEXT("C")));
	// After a timeout the next line gets the short window until the host is heard from again.
	Access::QueueServerText(*Worker, 'F', 13.01);
	Access::TickServerText(*Worker, 13.32);
	TestEqual(TEXT("a timed-out host gets the short window"), Access::ServerLines(*Worker).Last(), FString(TEXT("F")));
	TestEqual(TEXT("late answer is stale"), Access::Exchange(*Worker, EAction::ServerChatResult,
		Access::Player, Missing, 1, 13.4), EResult::StaleConfirmation);
	// #8419: any request shows the host's pump is running, even one that answers no offer. UtilityBelt types
	// /myquests at login before the host has answered a chat line, and the reply must wait out its busy start.
	Access::QueueServerText(*Worker, 'G', 15.0);
	Access::TickServerText(*Worker, 15.31);
	TestEqual(TEXT("a host heard from again gets the stall window"), Access::ServerLines(*Worker).Last(),
		FString(TEXT("F")));
	Access::TickServerText(*Worker, 18.01);
	TestEqual(TEXT("then an unanswered line shows"), Access::ServerLines(*Worker).Last(), FString(TEXT("G")));
	const uint32 Stalled = Access::QueueServerText(*Worker, 'D', 20.0);
	TestEqual(TEXT("slow callback pickup"), Access::Exchange(*Worker, EAction::ServerChatResult,
		Access::Player, Stalled, AcDecal::ChatCommandHandling, 20.0), EResult::Succeeded);
	Access::TickServerText(*Worker, 21.0);
	TestEqual(TEXT("acknowledged callback waits"), Access::ServerLines(*Worker).Last(), FString(TEXT("G")));
	Access::TickServerText(*Worker, 37.01);
	TestEqual(TEXT("stalled callback eventually releases"), Access::ServerLines(*Worker).Last(), FString(TEXT("D")));
	Worker->SetDecalHostActive(false);
	Access::QueueServerText(*Worker, 'E', 40.0);
	TestEqual(TEXT("absent host publishes immediately"), Access::ServerLines(*Worker).Last(), FString(TEXT("E")));
	Worker->SetDecalHostActive(true);
	Access::StartEntry(*Worker);
	const double EntryTime = FPlatformTime::Seconds();
	const uint32 EatenEntry = Access::QueueServerText(*Worker, 'M', EntryTime);
	TestEqual(TEXT("entry text filter answer is serviced before world entry"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, EatenEntry, 1), EResult::Succeeded);
	const uint32 AllowedEntry = Access::QueueServerText(*Worker, 'N', FPlatformTime::Seconds());
	TestEqual(TEXT("uneaten entry text answer"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, AllowedEntry), EResult::Succeeded);
	Access::EnterWorld(*Worker);
	TestTrue(TEXT("entry replay contains only its allowed line"),
		Access::ServerLines(*Worker) == TArray<FString>{TEXT("B"), TEXT("C"), TEXT("F"), TEXT("G"), TEXT("D"), TEXT("E"), TEXT("N")});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalChatWindowTest,
	"Mattekar.NativeCore.Gameplay.DecalChatWindow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalChatWindowTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("The local endpoint is open"), Worker.Get()))
	{
		return false;
	}
	Access::EnterWorld(*Worker);
	uint32 LastSequence = 0;
	uint32 Dropped = 0;
	for (const uint32 Window : {0u, 1u, 5u, 8u, 257u})
	{
		AcDecal::FRequest Request{};
		Request.PlayerId = Access::Player;
		Request.Action = AcDecal::EAction::ChatText;
		Request.First = 3;
		Request.Second = Window;
		TestEqual(TEXT("ChatText accepts the window argument"),
			Access::ExchangeRequest(*Worker, Request, 5.0, TEXT("plugin line")), AcDecal::EResult::Succeeded);

		TArray<FAcNativeUiEvent> Events;
		Worker->ReadUiEvents(LastSequence, Events, Dropped);
		if (TestEqual(TEXT("The request publishes one UI event"), Events.Num(), 1))
		{
			const FAcNativeGameplayText* Line = std::get_if<FAcNativeGameplayText>(&Events[0].Payload);
			if (TestNotNull(TEXT("The event is gameplay text"), Line))
			{
				TestEqual(TEXT("The event preserves the full Decal target"), Line->DecalChatTarget, Window);
				TestTrue(TEXT("The event is marked as a plugin's line"), Line->bDecalPlugin);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalChatLineTest,
	"Mattekar.NativeCore.Gameplay.DecalChatLine", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7502: a line the chat prints whole (an emote, channel or room speech, an error sentence) is offered to the plugins
// as finished text with its chat type, and an eaten one is never shown; speech the chat formats itself and
// centre-screen text are not offered.
bool FAcNativeDecalChatLineTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("local endpoint"), Worker.Get()))
	{
		return false;
	}
	const FString RingName = FString(AcDecal::MessagesPrefix) + Access::Endpoint(*Worker);
	HANDLE Mapping = OpenFileMappingW(FILE_MAP_READ, false, *RingName);
	if (!TestTrue(TEXT("reader opens the ring"), Mapping != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { CloseHandle(Mapping); };
	const auto* Ring = static_cast<const AcDecal::FNativeMessageSection*>(
		MapViewOfFile(Mapping, FILE_MAP_READ, 0, 0, sizeof(AcDecal::FNativeMessageSection)));
	if (!TestTrue(TEXT("reader maps the ring"), Ring != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { UnmapViewOfFile(Ring); };
	AcMessageRingReader Reader{};
	AcMessageRecord Record{};
	uint8 Bytes[256]{};
	Access::EnterWorld(*Worker);

	FAcNativeGameplayText Emote;
	Emote.Text = TEXT("Example waves.");
	Emote.ChatType = 0x0C;
	Emote.bSpeech = true;
	Emote.Emote = EAcNativeEmote::Text;
	const uint32 EmoteOffer = Access::QueueLine(*Worker, Emote, 5.0);
	AcDecal::FNotice Notice{};
	uint32 ChatType = 0;
	if (!TestEqual(TEXT("the emote reaches the ring"), AcMessageRing_ReadNextSized(&Ring->Header, Ring->Data,
			AcDecal::NativeMessageDataBytes, &Reader, &Record, Bytes, sizeof(Bytes)), AC_MESSAGE_READ_RECORD)
		|| !TestEqual(TEXT("as a notice with its chat type and line"), Record.payload_bytes,
			static_cast<uint32>(sizeof(Notice) + sizeof(ChatType) + Emote.Text.Len() * sizeof(uint16))))
	{
		return false;
	}
	FMemory::Memcpy(&Notice, Bytes, sizeof(Notice));
	FMemory::Memcpy(&ChatType, Bytes + sizeof(Notice), sizeof(ChatType));
	FString Line;
	for (int32 Index = 0; Index < Emote.Text.Len(); ++Index)
	{
		uint16 Unit = 0;
		FMemory::Memcpy(&Unit, Bytes + sizeof(Notice) + sizeof(ChatType) + Index * sizeof(Unit), sizeof(Unit));
		Line.AppendChar(static_cast<TCHAR>(Unit));
	}
	TestTrue(TEXT("a chat line notice"), Notice.Kind == AcDecal::ENotice::ServerChatLine);
	TestEqual(TEXT("carrying its offer"), Notice.ObjectId, EmoteOffer);
	TestEqual(TEXT("its chat type"), ChatType, 0x0Cu);
	TestEqual(TEXT("and the printed line"), Line, Emote.Text);
	TestEqual(TEXT("eaten answer accepted"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, EmoteOffer, 1), EResult::Succeeded);
	Access::TickServerText(*Worker, 5.0);
	TestTrue(TEXT("an eaten line is not shown"), Access::ServerLines(*Worker).IsEmpty());

	FAcNativeGameplayText Channel;
	Channel.Text = TEXT("[Fellowship] Example says, \"Ready\"");
	Channel.DecalText = TEXT("[Fellowship] <Tell:IIDString:0:Example>Example<\\Tell> says, \"Ready\"");
	Channel.ChatType = 0x13;
	Channel.bChannelBroadcast = true;
	const uint32 ChannelOffer = Access::QueueLine(*Worker, Channel, 6.0);
	// #8321: plugins read the line with retail's sender link; the chat window shows it without.
	const int32 ChannelBytes = static_cast<int32>(sizeof(Notice) + sizeof(ChatType) + Channel.DecalText.Len() * sizeof(uint16));
	if (TestEqual(TEXT("the channel line reaches the ring"), AcMessageRing_ReadNextSized(&Ring->Header, Ring->Data,
			AcDecal::NativeMessageDataBytes, &Reader, &Record, Bytes, sizeof(Bytes)), AC_MESSAGE_READ_RECORD)
		&& TestEqual(TEXT("with the linked line's length"), static_cast<int32>(Record.payload_bytes), ChannelBytes))
	{
		FString Linked;
		for (int32 Index = 0; Index < Channel.DecalText.Len(); ++Index)
		{
			uint16 Unit = 0;
			FMemory::Memcpy(&Unit, Bytes + sizeof(Notice) + sizeof(ChatType) + Index * sizeof(Unit), sizeof(Unit));
			Linked.AppendChar(static_cast<TCHAR>(Unit));
		}
		TestEqual(TEXT("the plugin line carries the sender link"), Linked, Channel.DecalText);
	}
	TestEqual(TEXT("uneaten answer accepted"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, ChannelOffer), EResult::Succeeded);
	Access::TickServerText(*Worker, 6.0);
	TestTrue(TEXT("an uneaten line is shown"), Access::ServerLines(*Worker) == TArray<FString>{Channel.Text});

	FAcNativeGameplayText Speech;
	Speech.Text = TEXT("Hi");
	Speech.bSpeech = true;
	FAcNativeGameplayText Screen;
	Screen.Text = TEXT("The Portal Storm has subsided");
	Screen.bScreen = true;
	Access::QueueLine(*Worker, Speech, 7.0);
	const uint32 LastOffer = Access::QueueLine(*Worker, Screen, 7.0);
	TestEqual(TEXT("formatted speech and screen text make no offer"), LastOffer, ChannelOffer);
	TestEqual(TEXT("and show at once"), Access::ServerLines(*Worker).Num(), 3);

	// The notice carries no final line break (the host adds one) and never ends inside a surrogate pair.
	auto ReadLineUnits = [&](uint32 Offer, int32& OutUnits, uint16& OutLast) -> bool
	{
		TArray<uint8> Payload;
		Payload.SetNumZeroed(sizeof(Notice) + sizeof(ChatType) + AcDecal::ChatTextMaxChars * sizeof(uint16));
		while (AcMessageRing_ReadNextSized(&Ring->Header, Ring->Data, AcDecal::NativeMessageDataBytes, &Reader, &Record,
			Payload.GetData(), static_cast<uint32>(Payload.Num())) == AC_MESSAGE_READ_RECORD)
		{
			FMemory::Memcpy(&Notice, Payload.GetData(), sizeof(Notice));
			if (Notice.Kind == AcDecal::ENotice::ServerChatLine && Notice.ObjectId == Offer)
			{
				OutUnits = static_cast<int32>((Record.payload_bytes - sizeof(Notice) - sizeof(ChatType)) / sizeof(uint16));
				FMemory::Memcpy(&OutLast, Payload.GetData() + Record.payload_bytes - sizeof(uint16), sizeof(OutLast));
				return true;
			}
		}
		return false;
	};
	FAcNativeGameplayText Listing;
	Listing.Text = TEXT("Channels:\nGeneral\n");
	Listing.ChatType = 0x1B;
	const uint32 ListingOffer = Access::QueueLine(*Worker, Listing, 8.0);
	int32 Units = 0;
	uint16 Last = 0;
	if (TestTrue(TEXT("a terminated line reaches the ring"), ReadLineUnits(ListingOffer, Units, Last)))
	{
		TestEqual(TEXT("without its own final break"), Units, Listing.Text.Len() - 1);
		TestEqual(TEXT("ending in its last character"), Last, static_cast<uint16>(TEXT('l')));
	}
	FAcNativeGameplayText Long;
	Long.Text = FString::ChrN(AcDecal::ChatTextMaxChars - 1, TEXT('a')) + FString(TEXT("\xD83D\xDE00"));
	Long.ChatType = 0x1B;
	const uint32 LongOffer = Access::QueueLine(*Worker, Long, 8.0);
	if (TestTrue(TEXT("a long line reaches the ring"), ReadLineUnits(LongOffer, Units, Last)))
	{
		TestEqual(TEXT("cut before a split surrogate pair"), Units, static_cast<int32>(AcDecal::ChatTextMaxChars) - 1);
		TestEqual(TEXT("so it ends in a whole character"), Last, static_cast<uint16>(TEXT('a')));
	}
	Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, ListingOffer, 1);
	Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, LongOffer, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalCombatChatLineTest,
	"Mattekar.NativeCore.Gameplay.DecalCombatChatLine", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalCombatChatLineTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::ENotice;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("local endpoint"), Worker.Get()))
	{
		return false;
	}
	const FString RingName = FString(AcDecal::MessagesPrefix) + Access::Endpoint(*Worker);
	const HANDLE Mapping = OpenFileMappingW(FILE_MAP_READ, false, *RingName);
	if (!TestTrue(TEXT("reader opens the ring"), Mapping != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { CloseHandle(Mapping); };
	const auto* Ring = static_cast<const AcDecal::FNativeMessageSection*>(
		MapViewOfFile(Mapping, FILE_MAP_READ, 0, 0, sizeof(AcDecal::FNativeMessageSection)));
	if (!TestTrue(TEXT("reader maps the ring"), Ring != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { UnmapViewOfFile(Ring); };
	Access::EnterWorld(*Worker);

	AcMessageRingReader Reader{};
	AcDecal::FNotice Notice{};
	TArray<uint8> Payload;
	const auto ReadOffer = [&]()
	{
		uint8 Bytes[256]{};
		AcMessageRecord Record{};
		while (AcMessageRing_ReadNextSized(&Ring->Header, Ring->Data, AcDecal::NativeMessageDataBytes,
			&Reader, &Record, Bytes, sizeof(Bytes)) == AC_MESSAGE_READ_RECORD)
		{
			if (Record.payload_bytes < sizeof(Notice))
			{
				continue;
			}
			FMemory::Memcpy(&Notice, Bytes, sizeof(Notice));
			if (Notice.Kind == ENotice::ServerChat || Notice.Kind == ENotice::ServerChatLine)
			{
				Payload.Reset(Record.payload_bytes - sizeof(Notice));
				Payload.Append(Bytes + sizeof(Notice), Record.payload_bytes - sizeof(Notice));
				return true;
			}
		}
		return false;
	};
	const double Now = FPlatformTime::Seconds();
	const auto CheckLine = [&](const auto& Packet, uint32 ExpectedColor, const TCHAR* ExpectedLine, bool bEat)
	{
		Access::CombatPacket(*Worker, reinterpret_cast<const uint8*>(Packet), sizeof(Packet), Now);
		if (!TestTrue(TEXT("combat line reaches the ring"), ReadOffer())
			|| !TestTrue(TEXT("locally formatted combat uses the line notice"), Notice.Kind == ENotice::ServerChatLine)
			|| !TestEqual(TEXT("color and text fill the payload"), Payload.Num(),
				static_cast<int32>(sizeof(uint32) + FCString::Strlen(ExpectedLine) * sizeof(uint16))))
		{
			return;
		}
		uint32 Color = 0;
		FMemory::Memcpy(&Color, Payload.GetData(), sizeof(Color));
		FString Line;
		for (int32 Offset = sizeof(Color); Offset < Payload.Num(); Offset += sizeof(uint16))
		{
			uint16 Unit = 0;
			FMemory::Memcpy(&Unit, Payload.GetData() + Offset, sizeof(Unit));
			Line.AppendChar(static_cast<TCHAR>(Unit));
		}
		TestEqual(TEXT("retail combat color"), Color, ExpectedColor);
		TestEqual(TEXT("retail combat sentence"), Line, FString(ExpectedLine));
		TestEqual(TEXT("combat filter decision accepted"),
			Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, Notice.ObjectId, bEat ? 1 : 0, Now),
			EResult::Succeeded);
	};

	const uint32 Attacker[] = {0xF7B0, Access::Player, 1, 0x01B1, 0x00420001, 4, 0, 0x3FE00000, 42, 1, 8};
	const uint32 Defender[] = {0xF7B0, Access::Player, 2, 0x01B2, 0x00420001, 1, 0, 0x3FD00000, 10, 3, 0, 0};
	const uint32 Evasion[] = {0xF7B0, Access::Player, 3, 0x01B3, 0x00420001};
	CheckLine(Attacker, 22, TEXT("Critical hit!  Overpower! You smash B for 42 points of bludgeoning damage!"), true);
	CheckLine(Defender, 21, TEXT("B cuts your upper arm for 10 points of slashing damage!"), false);
	CheckLine(Evasion, 22, TEXT("B evaded your attack."), false);
	Access::TickServerText(*Worker, Now);
	const TArray<FAcNativeCombatFeedback> Feedback = Access::CombatFeedback(*Worker);
	if (TestEqual(TEXT("combat consumers receive all three events"), Feedback.Num(), 3))
	{
		TestTrue(TEXT("only the eaten hit is hidden in chat"), Feedback[0].bChatHidden);
		TestEqual(TEXT("the eaten hit retains its damage"), Feedback[0].Amount, 42);
		TestFalse(TEXT("the allowed hit shows in chat"), Feedback[1].bChatHidden);
		TestFalse(TEXT("the allowed evasion shows in chat"), Feedback[2].bChatHidden);
	}

	// Spell drains arrive as complete Magic text. The raw offer preserves the spell name and wire color.
	const uint32 Textbox = 0xF7E0;
	const ANSICHAR Drain[] = "B casts Mana Drain I and drains 12 points of your mana.";
	const uint16 TextLength = sizeof(Drain) - 1;
	const uint32 MagicColor = 7;
	TArray<uint8> Packet;
	Packet.Append(reinterpret_cast<const uint8*>(&Textbox), sizeof(Textbox));
	Packet.Append(reinterpret_cast<const uint8*>(&TextLength), sizeof(TextLength));
	Packet.Append(reinterpret_cast<const uint8*>(Drain), TextLength);
	Packet.SetNumZeroed(Align(Packet.Num(), 4));
	Packet.Append(reinterpret_cast<const uint8*>(&MagicColor), sizeof(MagicColor));
	Access::CombatPacket(*Worker, Packet.GetData(), Packet.Num(), Now);
	if (TestTrue(TEXT("drain reaches the ring"), ReadOffer()))
	{
		TestTrue(TEXT("drain uses the existing raw offer"), Notice.Kind == ENotice::ServerChat);
		TestTrue(TEXT("drain retains its original payload"), Payload.Num() == Packet.Num()
			&& FMemory::Memcmp(Payload.GetData(), Packet.GetData(), Packet.Num()) == 0);
	}

	Access::CombatText(*Worker, 0x1B4, 'B', Now);
	if (TestTrue(TEXT("incoming evasion reaches the ring"), ReadOffer()))
	{
		TestTrue(TEXT("incoming evasion keeps its existing raw offer"), Notice.Kind == ENotice::ServerChat);
	}
	Access::CombatText(*Worker, 0x1AD, 'B', Now);
	if (TestTrue(TEXT("killer notification reaches the ring"), ReadOffer()))
	{
		TestTrue(TEXT("killer notification keeps its existing raw offer"), Notice.Kind == ENotice::ServerChat);
	}
	TestFalse(TEXT("every combat line was offered once"), ReadOffer());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalCombatChatTest,
	"Mattekar.NativeCore.Gameplay.DecalCombatChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalCombatChatTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("local endpoint"), Worker.Get()))
	{
		return false;
	}
	Access::EnterWorld(*Worker);
	const uint32 Killer = Access::CombatText(*Worker, 0x1AD, 'K', 5.0);
	TestTrue(TEXT("kill text waits for its filter"), Killer != 0 && Access::CombatFeedback(*Worker).IsEmpty());
	TestEqual(TEXT("kill filter eats its line"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, Killer, 1), EResult::Succeeded);
	Access::TickServerText(*Worker, 5.0);
	// #7834: the eaten line leaves chat, but the kill still reaches the skull and the other combat consumers.
	TArray<FAcNativeCombatFeedback> Feedback = Access::CombatFeedback(*Worker);
	if (TestEqual(TEXT("eaten kill text keeps its combat event"), Feedback.Num(), 1))
	{
		TestTrue(TEXT("eaten kill text is hidden in chat"), Feedback[0].bChatHidden);
		TestEqual(TEXT("eaten kill keeps its flags"), Feedback[0].Flags,
			static_cast<uint32>(AC_UI_COMBAT_TEXT | AC_UI_COMBAT_OUTGOING));
	}
	const uint32 Victim = Access::CombatText(*Worker, 0x1AC, 'V', 6.0);
	TestTrue(TEXT("victim text has its own offer"), Victim != Killer && Access::CombatFeedback(*Worker).Num() == 1);
	TestEqual(TEXT("victim filter allows its line"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, Victim, 0, 6.0), EResult::Succeeded);
	Access::TickServerText(*Worker, 6.0);
	Feedback = Access::CombatFeedback(*Worker);
	if (TestEqual(TEXT("then one allowed combat line"), Feedback.Num(), 2))
	{
		TestEqual(TEXT("victim sentence preserved"), Feedback[1].Text, FString(TEXT("V")));
		TestEqual(TEXT("victim flags preserved"), Feedback[1].Flags, static_cast<uint32>(AC_UI_COMBAT_TEXT));
		TestFalse(TEXT("allowed victim line shows in chat"), Feedback[1].bChatHidden);
	}
	TestEqual(TEXT("another player's feedback creates no offer"),
		Access::CombatText(*Worker, 0x1AD, 'N', 7.0, Access::Player + 1), Victim);
	Worker->SetDecalHostActive(false);
	Access::CombatText(*Worker, 0x1AD, 'U', 8.0);
	Feedback = Access::CombatFeedback(*Worker);
	if (TestEqual(TEXT("absent host publishes immediately"), Feedback.Num(), 3))
	{
		TestEqual(TEXT("kill sentence preserved"), Feedback[2].Text, FString(TEXT("U")));
		TestEqual(TEXT("outgoing kill flags preserved"), Feedback[2].Flags,
			static_cast<uint32>(AC_UI_COMBAT_TEXT | AC_UI_COMBAT_OUTGOING));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalEvasionChatTest,
	"Mattekar.NativeCore.Gameplay.DecalEvasionChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalEvasionChatTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("local endpoint"), Worker.Get()))
	{
		return false;
	}
	Access::EnterWorld(*Worker);
	const uint32 Eaten = Access::CombatText(*Worker, 0x1B4, 'E', 5.0);
	TestTrue(TEXT("incoming evasion waits for its filter"), Eaten != 0 && Access::CombatFeedback(*Worker).IsEmpty());
	TestEqual(TEXT("filter eats incoming evasion"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, Eaten, 1), EResult::Succeeded);
	Access::TickServerText(*Worker, 5.0);
	// #7834: an eaten evasion still floats "Evaded"; only its chat line goes.
	TArray<FAcNativeCombatFeedback> Feedback = Access::CombatFeedback(*Worker);
	if (TestEqual(TEXT("eaten evasion keeps its combat event"), Feedback.Num(), 1))
	{
		TestTrue(TEXT("eaten evasion is hidden in chat"), Feedback[0].bChatHidden);
		TestEqual(TEXT("eaten evasion name preserved"), Feedback[0].Name, FString(TEXT("E")));
	}
	const uint32 Allowed = Access::CombatText(*Worker, 0x1B4, 'A', 6.0);
	TestTrue(TEXT("next evasion has its own offer"), Allowed != Eaten && Access::CombatFeedback(*Worker).Num() == 1);
	TestEqual(TEXT("filter allows incoming evasion"),
		Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, Allowed, 0, 6.0), EResult::Succeeded);
	Access::TickServerText(*Worker, 6.0);
	Feedback = Access::CombatFeedback(*Worker);
	if (TestEqual(TEXT("then one allowed evasion"), Feedback.Num(), 2))
	{
		TestEqual(TEXT("evasion name preserved"), Feedback[1].Name, FString(TEXT("A")));
		TestEqual(TEXT("incoming evasion flags preserved"), Feedback[1].Flags, static_cast<uint32>(AC_UI_COMBAT_EVASION));
		TestFalse(TEXT("allowed evasion shows in chat"), Feedback[1].bChatHidden);
	}
	TestEqual(TEXT("another player's evasion creates no offer"),
		Access::CombatText(*Worker, 0x1B4, 'N', 7.0, Access::Player + 1), Allowed);
	Worker->SetDecalHostActive(false);
	Access::CombatText(*Worker, 0x1B4, 'U', 8.0);
	TestEqual(TEXT("absent host publishes evasion immediately"), Access::CombatFeedback(*Worker).Num(), 3);
	return true;
}

// #7834: on Dark Destiny with Virindi Chat System, whose filter eats every line it re-routes, the incoming
// evades never floated. Each combat line a filter eats keeps its event for floating text, with chat hidden.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalEatenCombatFeedbackTest,
	"Mattekar.NativeCore.Gameplay.DecalEatenCombatFeedback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalEatenCombatFeedbackTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("local endpoint"), Worker.Get()))
	{
		return false;
	}
	Access::EnterWorld(*Worker);
	const auto AppendWord = [](TArray<uint8>& Bytes, uint32 Word)
	{
		Bytes.Append(reinterpret_cast<const uint8*>(&Word), sizeof(Word));
	};
	const auto AppendName = [](TArray<uint8>& Bytes, const ANSICHAR* Name)
	{
		const uint16 Length = static_cast<uint16>(FCStringAnsi::Strlen(Name));
		Bytes.Append(reinterpret_cast<const uint8*>(&Length), sizeof(Length));
		Bytes.Append(reinterpret_cast<const uint8*>(Name), Length);
		Bytes.SetNumZeroed(Align(Bytes.Num(), 4));
	};
	const auto Eat = [&](TArray<uint8> Packet, double Now)
	{
		const uint32 Before = Access::LastServerChatOffer(*Worker);
		Access::CombatPacket(*Worker, Packet.GetData(), Packet.Num(), Now);
		const uint32 Offer = Access::LastServerChatOffer(*Worker);
		TestTrue(TEXT("the line waits for its filter"), Offer != Before);
		TestEqual(TEXT("the filter eats the line"),
			Access::Exchange(*Worker, EAction::ServerChatResult, Access::Player, Offer, 1, Now), EResult::Succeeded);
		Access::TickServerText(*Worker, Now);
	};

	// Dark Destiny's DefenderNotification as its server writes it: attack conditions as a u64.
	TArray<uint8> Defender;
	for (const uint32 Word : {0xF7B0u, Access::Player, 1u, 0x01B2u})
	{
		AppendWord(Defender, Word);
	}
	AppendName(Defender, "Drudge Skulker");
	const double Fraction = 0.02;
	AppendWord(Defender, 0x2); // piercing
	Defender.Append(reinterpret_cast<const uint8*>(&Fraction), sizeof(Fraction));
	for (const uint32 Word : {7u, 6u, 0u, 0u, 0u}) // damage, hand, not critical, u64 conditions
	{
		AppendWord(Defender, Word);
	}
	Eat(Defender, 5.0);

	// Its EvasionDefenderNotification: the dodge the maintainer saw go missing.
	TArray<uint8> Evasion;
	for (const uint32 Word : {0xF7B0u, Access::Player, 2u, 0x01B4u})
	{
		AppendWord(Evasion, Word);
	}
	AppendName(Evasion, "Drudge Skulker");
	Eat(Evasion, 6.0);

	// A spell hit on you arrives as Magic text.
	TArray<uint8> Magic;
	AppendWord(Magic, 0xF7E0);
	AppendName(Magic, "Drudge Skulker burns you for 12 points with Flame Bolt I.");
	AppendWord(Magic, 7);
	Eat(Magic, 7.0);

	const TArray<FAcNativeCombatFeedback> Feedback = Access::CombatFeedback(*Worker);
	if (!TestEqual(TEXT("every eaten combat line keeps its event"), Feedback.Num(), 3))
	{
		return false;
	}
	for (const FAcNativeCombatFeedback& Hit : Feedback)
	{
		TestTrue(TEXT("an eaten line is hidden in chat"), Hit.bChatHidden);
	}
	TestEqual(TEXT("the hit's damage"), Feedback[0].Amount, 7);
	TestEqual(TEXT("the hit's attacker"), Feedback[0].Name, FString(TEXT("Drudge Skulker")));
	TestEqual(TEXT("the hit is incoming"), Feedback[0].Flags & AC_UI_COMBAT_OUTGOING, 0u);
	TestEqual(TEXT("the dodge is an incoming evasion"), Feedback[1].Flags, static_cast<uint32>(AC_UI_COMBAT_EVASION));
	TestEqual(TEXT("the dodge names the attacker"), Feedback[1].Name, FString(TEXT("Drudge Skulker")));
	TestEqual(TEXT("the spell hit's damage"), Feedback[2].Amount, 12);
	TestEqual(TEXT("the spell hit is incoming"), Feedback[2].Flags & AC_UI_COMBAT_OUTGOING, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalEnterCharacterTest,
	"Mattekar.NativeCore.Gameplay.DecalEnterCharacter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalEnterCharacterTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("the endpoint opens"), Worker.Get()))
	{
		return false;
	}
	TestEqual(TEXT("nothing but an entry is served at the character list"),
		Access::Exchange(*Worker, EAction::Appraise, 0, 0x50000001u), EResult::StaleSession);
	TestEqual(TEXT("an entry names no logged-in player"),
		Access::Exchange(*Worker, EAction::EnterCharacter, 0x50000001u, 0x50000001u), EResult::StaleSession);
	TestEqual(TEXT("a character awaiting deletion is not entered"),
		Access::Exchange(*Worker, EAction::EnterCharacter, 0, 0x50000002u), EResult::Refused);
	TestEqual(TEXT("nor a deleted one"), Access::Exchange(*Worker, EAction::EnterCharacter, 0, 0x50000003u), EResult::Refused);
	TestEqual(TEXT("nor one off the list"), Access::Exchange(*Worker, EAction::EnterCharacter, 0, 0x50000009u), EResult::Refused);
	TestEqual(TEXT("nothing was asked of the server"), Access::RequestedCharacter(*Worker), 0u);
	TestEqual(TEXT("an eligible character is entered"),
		Access::Exchange(*Worker, EAction::EnterCharacter, 0, 0x50000001u), EResult::Succeeded);
	TestEqual(TEXT("through the roster's Enter"), Access::RequestedCharacter(*Worker), 0x50000001u);
	TestEqual(TEXT("one entry at a time"), Access::Exchange(*Worker, EAction::EnterCharacter, 0, 0x50000001u), EResult::Busy);
	Access::SetPhase(*Worker, EAcNativeSessionPhase::Entering);
	TestEqual(TEXT("while entering, a request is answered at once"),
		Access::Exchange(*Worker, EAction::EnterCharacter, 0, 0x50000001u), EResult::StaleSession);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalLogoutTest,
	"Mattekar.NativeCore.Gameplay.DecalLogout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalLogoutTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("the endpoint opens"), Worker.Get()))
	{
		return false;
	}
	TestEqual(TEXT("logoff is unavailable at the roster"),
		Access::Exchange(*Worker, EAction::Logout, 0, 0), EResult::StaleSession);
	Access::EnterWorld(*Worker);
	TestEqual(TEXT("logoff arguments are reserved"),
		Access::Exchange(*Worker, EAction::Logout, Access::Player, 1), EResult::InvalidArgument);
	TestEqual(TEXT("another character cannot log this one off"),
		Access::Exchange(*Worker, EAction::Logout, Access::Player + 1, 0), EResult::StaleSession);
	TestFalse(TEXT("refused requests leave the normal logoff owner idle"), Access::IsLogoffRequested(*Worker));
	TestEqual(TEXT("the hook request is acknowledged before the server completes"),
		Access::Exchange(*Worker, EAction::Logout, Access::Player, 0), EResult::Succeeded);
	TestTrue(TEXT("the existing character logoff owner receives it"), Access::IsLogoffRequested(*Worker));
	// The existing CharacterLogoff session test covers sending to and returning from the server.
	// Here the server deliberately remains pending, so the normal worker pump must keep answering the pipe.
	Access::AwaitLogoffServer(*Worker);
	TestEqual(TEXT("a duplicate pending request is answered promptly"),
		Access::Exchange(*Worker, EAction::Logout, Access::Player, 0), EResult::Busy);
	TestEqual(TEXT("new gameplay requests are stale while logging off"),
		Access::Exchange(*Worker, EAction::Appraise, Access::Player, Access::Player), EResult::StaleSession);
	// The command that called Logout still needs to return its chat-parser answer on this pipe.
	// An unknown offer is invalid, rather than hanging until the server logs the character off.
	TestEqual(TEXT("chat answers are serviced during the pending logoff"),
		Access::Exchange(*Worker, EAction::ChatCommandResult, Access::Player, 0), EResult::StaleConfirmation);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalAutoWieldSwapTest,
	"Mattekar.NativeCore.Gameplay.DecalAutoWieldSwap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalAutoWieldSwapTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	const FUniqueSocket& Peer = Session.Peer;
	const TUniquePtr<FAcNativeSessionWorker>& Worker = Session.Worker;
	Access::SalvageInbound(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 1, 0x0226, 0});
	constexpr uint32 Dagger = 0x80001241;
	constexpr uint32 Sword = 0x80001242;
	// The player's pack capacities, so the planner can stow into the main pack.
	Access::SalvageInbound(*Worker, {AcCore::CreateObjectMessageType, Access::Player, 0x11, 0, 0, 0, 0, 0, 0, 1, 6,
		0x784F0002, 0x0031000A, 0x10, 8, 0xFFFF});
	// A dagger in the main pack and a wielded sword, both valid at the melee weapon location.
	Access::SalvageInbound(*Worker, {AcCore::CreateObjectMessageType, Dagger, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x14000,
		0x784F0002, 0x0031000A, 1, 0, Access::Player, 0x00100000});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 2, 0x0022, Dagger, Access::Player, 0, 0});
	Access::SalvageInbound(*Worker, {AcCore::CreateObjectMessageType, Sword, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x38000,
		0x784F0002, 0x0031000A, 1, 0, Access::Player, 0x00100000, 0x00100000});
	const auto Receives = [&](std::initializer_list<uint32> Expected)
	{
		uint8 Datagram[512]{};
		int32 Read = 0;
		const int32 Bytes = static_cast<int32>(Expected.size() * sizeof(uint32));
		return Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
			&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= Bytes
			&& FMemory::Memcmp(Datagram + Read - Bytes, Expected.begin(), Bytes) == 0;
	};
	// #8069: stock answers a move or wield once it is sent, so the plugin's thread never waits on the server.
	AcDecal::FRequest Move{};
	Move.PlayerId = Access::Player;
	Move.Action = EAction::MoveItem;
	Move.First = Dagger;
	Move.Second = Access::Player;
	Move.Third = 1;
	Move.Quantity = 1;
	TestTrue(TEXT("a move is answered once it is sent"), Access::ExchangeRequest(*Worker, Move) == EResult::Succeeded);
	TestTrue(TEXT("the move goes to the server"), Receives({0xF7B1, 1, 0x0019, Dagger, Access::Player, 1}));
	TestTrue(TEXT("a request behind it waits for the inventory lane"), Access::ExchangeRequest(*Worker, Move) == EResult::Busy);
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 3, 0x0022, Dagger, Access::Player, 1, 0});
	Access::PumpGameplay(*Worker);
	TestTrue(TEXT("the swap is acknowledged when its stow is sent"),
		Access::Exchange(*Worker, EAction::AutoWield, Access::Player, Dagger) == EResult::Succeeded);
	TestTrue(TEXT("the wielded sword goes to the main pack first"), Receives({0xF7B1, 2, 0x0019, Sword, Access::Player, 0}));
	TestTrue(TEXT("a second wield waits for the inventory lane"),
		Access::Exchange(*Worker, EAction::AutoWield, Access::Player, Dagger) == EResult::Busy);
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 4, 0x0022, Sword, Access::Player, 0, 0});
	Access::PumpGameplay(*Worker);
	TestTrue(TEXT("the confirmed stow continues to the dagger's wield"), Receives({0xF7B1, 3, 0x001A, Dagger, 0x00100000}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalUseHeldCasterTest,
	"Mattekar.NativeCore.Gameplay.DecalUseHeldCaster", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalUseHeldCasterTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	constexpr uint32 Wand = 0x80001243;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("the sidecar pipe opens"), Worker.Get()))
	{
		return false;
	}
	Access::EnterWorld(*Worker);
	Access::SalvageInbound(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::SalvageInbound(*Worker, {AcCore::CreateObjectMessageType, Access::Player, 0x11, 0, 0, 0, 0, 0, 0, 1, 6,
		0x784F0002, 0x0031000A, 0x10, 8, 0xFFFF});
	// A held caster with useability 1 (not directly usable).
	Access::SalvageInbound(*Worker, {AcCore::CreateObjectMessageType, Wand, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x38010,
		0x61570004, 0x0000646E, 1, 0x8000, 0, 1, Access::Player, 0x01000000, 0x01000000});
	TestTrue(TEXT("using the already-wielded wand succeeds without a server connection"),
		Access::Exchange(*Worker, AcDecal::EAction::UseItem, Access::Player, Wand) == AcDecal::EResult::Succeeded);
	return true;
}

// #8420: a plugin's ApplyItem of an empty mana stone on a weapon is retail's ItemHolder::UseObject on a selected
// target, which sends the use at once. Only the player's cursor pick (TargetAcquired) asks before the drain: VTank
// drains its loot into empty stones unattended, and the question it could not answer stopped its mana stones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalApplyItemDrainTest,
	"Mattekar.NativeCore.Gameplay.DecalApplyItemDrain", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalApplyItemDrainTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	constexpr uint32 Stone = 0x80001234;
	constexpr uint32 Sword = 0x80002345;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	const FUniqueSocket& Peer = Session.Peer;
	const TUniquePtr<FAcNativeSessionWorker>& Worker = Session.Worker;
	Access::SalvageInbound(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 1, 0x0226, 0});
	// An uncharged mana stone that targets weapons, and a sword.
	Access::SalvageInbound(*Worker, {AcCore::CreateObjectMessageType, Stone, 0x11, 0, 0, 0, 0, 0, 0, 0,
		0x00080010, 0x74530005, 0x00656E6F, 1, 0x00080000, 0, 0x00100010, 1});
	Access::SalvageInbound(*Worker, {AcCore::CreateObjectMessageType, Sword, 0x11, 0, 0, 0, 0, 0, 0, 0,
		0, 0x77530005, 0x0064726F, 1, 1, 0});
	TestTrue(TEXT("the plugin's ApplyItem returns once the use is sent"),
		Access::Exchange(*Worker, AcDecal::EAction::ApplyItem, Access::Player, Stone, Sword) == AcDecal::EResult::Succeeded);
	uint8 Datagram[512]{};
	int32 Read = 0;
	const uint32 Expected[] = {0xF7B1, 1, 0x0035, Stone, Sword};
	TestTrue(TEXT("the drain goes to the server as UseWithTarget"),
		Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
		&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
		&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0);
	TestTrue(TEXT("nobody is asked first"), Access::LocalCraftQuestion(*Worker).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalFellowshipCreateTest,
	"Mattekar.NativeCore.Gameplay.DecalFellowshipCreate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalFellowshipCreateTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	const FUniqueSocket& Peer = Session.Peer;
	const TUniquePtr<FAcNativeSessionWorker>& Worker = Session.Worker;
	Access::SalvageInbound(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 1, 0x0226, 0});
	AcDecal::FRequest Request{};
	Request.PlayerId = Access::Player;
	Request.Action = EAction::FellowshipCreate;
	Request.First = 1;
	// A text request without its name is malformed transport: the pipe drops it and no reply arrives.
	TestTrue(TEXT("a name is required"), Access::ExchangeRequest(*Worker, Request) == EResult::Unavailable);
	Request.First = 2;
	TestTrue(TEXT("a noncanonical share flag is malformed"),
		Access::ExchangeRequest(*Worker, Request, 5.0, TEXT("ab")) == EResult::InvalidArgument);
	Request.First = 1;
	// The name goes out as given (no name formatting), then the share flag: CreateFellowship 0x00A2.
	TestTrue(TEXT("the create is acknowledged"), Access::ExchangeRequest(*Worker, Request, 5.0, TEXT("ab")) == EResult::Succeeded);
	uint8 Datagram[512]{};
	int32 Read = 0;
	const uint32 Expected[] = {0xF7B1, 1, 0x00A2, 0x62610002, 1};
	TestTrue(TEXT("the peer receives the raw create with its share flag"),
		Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
		&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
		&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0);
	TestFalse(TEXT("the request never invents a fellowship"), Access::HasFellowship(*Worker));
	return true;
}

// #9614: UtilityBelt's player option, allegiance, fellowship leader and professor commands.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalUtilityCallsTest,
	"Mattekar.NativeCore.Gameplay.DecalUtilityCalls", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalUtilityCallsTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	const FUniqueSocket& Peer = Session.Peer;
	const TUniquePtr<FAcNativeSessionWorker>& Worker = Session.Worker;
	const auto Sent = [&Peer](TConstArrayView<uint32> Expected)
	{
		uint8 Datagram[1024]{};
		int32 Read = 0;
		const int32 Size = Expected.Num() * sizeof(uint32);
		return Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
			&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= Size
			&& FMemory::Memcmp(Datagram + Read - Size, Expected.GetData(), Size) == 0;
	};
	constexpr uint32 Target = 0x50004321;
	AcDecal::FRequest Request{};
	Request.PlayerId = Access::Player;
	uint32 Detail = 0;
	const auto Ask = [&](EAction Action, uint32 First, uint32 Second = 0, const FString& Text = FString())
	{
		Request.Action = Action;
		Request.First = First;
		Request.Second = Second;
		return Access::ExchangeRequest(*Worker, Request, 5.0, Text, &Detail);
	};
	constexpr uint32 ShareExperience = AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP;
	TestTrue(TEXT("no options before the description"), Ask(EAction::GetPlayerOption, ShareExperience) == EResult::Unavailable);
	Access::BeginPlayerState(*Worker);
	TestTrue(TEXT("an option reads as off"), Ask(EAction::GetPlayerOption, ShareExperience) == EResult::Succeeded && Detail == 0);
	TestTrue(TEXT("an option past the last is malformed"),
		Ask(EAction::GetPlayerOption, AC_PLAYER_OPTION_COUNT) == EResult::InvalidArgument);
	TestTrue(TEXT("a value past one is malformed"), Ask(EAction::SetPlayerOption, ShareExperience, 2) == EResult::InvalidArgument);
	TestTrue(TEXT("an option turns on"), Ask(EAction::SetPlayerOption, ShareExperience, 1) == EResult::Succeeded && Detail == 1);
	TestTrue(TEXT("the server hears of it"), Sent({0xF7B1, 1, 0x0005, ShareExperience, 1}));
	TestTrue(TEXT("and it reads as on"), Ask(EAction::GetPlayerOption, ShareExperience) == EResult::Succeeded && Detail == 1);
	while (Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::Zero()))
	{
		uint8 Saved[1024]; // The option save, whose layout the player state tests cover.
		int32 Read = 0;
		Peer->Recv(Saved, sizeof(Saved), Read);
	}
	const uint32 Next = Access::NextActionSequence(*Worker);
	TestTrue(TEXT("swear is acknowledged"), Ask(EAction::SwearAllegiance, Target) == EResult::Succeeded);
	TestTrue(TEXT("swear is sent"), Sent({0xF7B1, Next, 0x001D, Target}));
	TestTrue(TEXT("a tell needs its text"), Ask(EAction::TalkDirect, Target) == EResult::Unavailable);
	TestTrue(TEXT("a tell is acknowledged"), Ask(EAction::TalkDirect, Target, 0, TEXT("ab")) == EResult::Succeeded);
	TestTrue(TEXT("a tell carries its text and target"), Sent({0xF7B1, Next + 1, 0x0032, 0x62610002, Target}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalAbortAttackTest,
	"Mattekar.NativeCore.Gameplay.DecalAbortAttack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalAbortAttackTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("the action pipe opens"), Worker.Get()))
	{
		return false;
	}
	Access::EnterWorld(*Worker);
	AcDecal::FRequest Request{};
	Request.RequestId = 1;
	Request.PlayerId = Access::Player;
	Request.Action = AcDecal::EAction::AbortAutomaticAttack;
	TestTrue(TEXT("idle abort succeeds"), Access::ExchangeRequest(*Worker, Request) == EResult::Succeeded);
	for (uint32 AcDecal::FRequest::* Word : {&AcDecal::FRequest::First, &AcDecal::FRequest::Second,
		&AcDecal::FRequest::Third, &AcDecal::FRequest::ConfirmationRecord,
		&AcDecal::FRequest::Quantity, &AcDecal::FRequest::AutoStack})
	{
		++Request.RequestId;
		Request.*Word = 1;
		TestTrue(TEXT("all reserved arguments are rejected"),
			Access::ExchangeRequest(*Worker, Request) == EResult::InvalidArgument);
		Request.*Word = 0;
	}
	++Request.RequestId;
	++Request.PlayerId;
	TestTrue(TEXT("a stale player cannot abort"), Access::ExchangeRequest(*Worker, Request) == EResult::StaleSession);
	Request.PlayerId = Access::Player;
	TestTrue(TEXT("character logoff starts cleanly"), Worker->RequestCharacterLogoff());
	++Request.RequestId;
	TestTrue(TEXT("abort during in-world logoff succeeds as a no-op"),
		Access::ExchangeRequest(*Worker, Request) == EResult::Succeeded);
	++Request.RequestId;
	Request.First = 1;
	TestTrue(TEXT("abort during logoff still rejects reserved arguments"),
		Access::ExchangeRequest(*Worker, Request) == EResult::InvalidArgument);
	Request.First = 0;
	++Request.RequestId;
	++Request.PlayerId;
	TestTrue(TEXT("abort during logoff still rejects a stale player"),
		Access::ExchangeRequest(*Worker, Request) == EResult::StaleSession);
	Request.PlayerId = Access::Player;
	Access::SetPhase(*Worker, EAcNativeSessionPhase::ReturningToCharacterList);
	++Request.RequestId;
	TestTrue(TEXT("abort while returning to the roster succeeds as a no-op for the departing character"),
		Access::ExchangeRequest(*Worker, Request) == EResult::Succeeded);
	++Request.RequestId;
	Request.First = 1;
	TestTrue(TEXT("abort while returning to the roster still rejects reserved arguments"),
		Access::ExchangeRequest(*Worker, Request) == EResult::InvalidArgument);
	Request.First = 0;
	++Request.RequestId;
	++Request.PlayerId;
	TestTrue(TEXT("abort while returning to the roster rejects another player"),
		Access::ExchangeRequest(*Worker, Request) == EResult::StaleSession);
	Request.PlayerId = Access::Player;
	++Request.RequestId;
	Access::SetPhase(*Worker, EAcNativeSessionPhase::CharacterList);
	TestTrue(TEXT("the roster cannot abort"), Access::ExchangeRequest(*Worker, Request) == EResult::StaleSession);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalAttackRequestTest,
	"Mattekar.NativeCore.Gameplay.DecalAttackRequest", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalAttackRequestTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("the action pipe opens"), Worker.Get()))
	{
		return false;
	}
	Access::EnterWorld(*Worker);
	const auto Bits = [](float Value)
	{
		uint32 Result = 0;
		FMemory::Memcpy(&Result, &Value, sizeof(Result));
		return Result;
	};
	AcDecal::FRequest Request{};
	Request.PlayerId = Access::Player;
	const auto Call = [&](AcDecal::EAction Action, uint32 Height, float Power)
	{
		++Request.RequestId;
		Request.Action = Action;
		Request.First = Height;
		Request.Second = Bits(Power);
		return Access::ExchangeRequest(*Worker, Request);
	};
	using AcDecal::EAction;
	// VTank's sequence: its requested power, set height, then end with -1. Out of combat the press is refused. The
	// plugin's power is its own attack's: the player's power slider never moves (#8316).
	TestTrue(TEXT("a press out of combat is refused"),
		Call(EAction::AttackRequestBegin, AC_ATK_HEIGHT_MEDIUM, 0.8f) == EResult::Refused);
	TestEqual(TEXT("the plugin's power leaves the player's slider"), Access::DesiredAttackPower(*Worker), 0.5f);
	TestTrue(TEXT("the -1 release succeeds"), Call(EAction::AttackRequestEnd, AC_ATK_HEIGHT_MEDIUM, -1.0f) == EResult::Succeeded);
	TestTrue(TEXT("height zero is rejected"), Call(EAction::AttackRequestBegin, 0, 0.5f) == EResult::InvalidArgument);
	TestTrue(TEXT("height four is rejected"), Call(EAction::AttackRequestEnd, 4, -1.0f) == EResult::InvalidArgument);
	TestTrue(TEXT("power above one is rejected"),
		Call(EAction::AttackRequestBegin, AC_ATK_HEIGHT_LOW, 1.5f) == EResult::InvalidArgument);
	TestTrue(TEXT("a NaN power is rejected"),
		Call(EAction::AttackRequestBegin, AC_ATK_HEIGHT_LOW, std::numeric_limits<float>::quiet_NaN()) == EResult::InvalidArgument);
	TestTrue(TEXT("an explicit release power is unsupported input"),
		Call(EAction::AttackRequestEnd, AC_ATK_HEIGHT_LOW, 0.5f) == EResult::InvalidArgument);
	TestEqual(TEXT("rejected requests leave the slider"), Access::DesiredAttackPower(*Worker), 0.5f);
	for (uint32 AcDecal::FRequest::* Word : {&AcDecal::FRequest::Third, &AcDecal::FRequest::ConfirmationRecord,
		&AcDecal::FRequest::Quantity, &AcDecal::FRequest::AutoStack})
	{
		Request.*Word = 1;
		TestTrue(TEXT("reserved arguments are rejected"),
			Call(EAction::AttackRequestEnd, AC_ATK_HEIGHT_HIGH, -1.0f) == EResult::InvalidArgument);
		Request.*Word = 0;
	}
	++Request.PlayerId;
	TestTrue(TEXT("a stale player cannot attack"),
		Call(EAction::AttackRequestBegin, AC_ATK_HEIGHT_HIGH, 0.2f) == EResult::StaleSession);
	TestEqual(TEXT("a stale request leaves the slider"), Access::DesiredAttackPower(*Worker), 0.5f);

	// The player's slider reaches the plugin host's receiver through the ring, as retail's slider writes
	// m_rUIRequestedPower that VTank's attack reads (MATTEKAR-2G).
	const FString Name = FString(AcDecal::MessagesPrefix) + Access::Endpoint(*Worker);
	HANDLE Mapping = OpenFileMappingW(FILE_MAP_READ, 0, *Name);
	if (!TestNotNull(TEXT("the message section opens by name"), Mapping))
	{
		return false;
	}
	const auto* Section = static_cast<const AcDecal::FNativeMessageSection*>(
		MapViewOfFile(Mapping, FILE_MAP_READ, 0, 0, sizeof(AcDecal::FNativeMessageSection)));
	if (TestNotNull(TEXT("the message section maps"), Section))
	{
		float Published = 0.5f;
		TestFalse(TEXT("nothing is published before the slider moves"), AcDecal::ReadRequestedAttackPower(*Section, Published));
		Access::PublishSliderPower(*Worker, 1.0f);
		TestTrue(TEXT("the player's full slider is published"),
			AcDecal::ReadRequestedAttackPower(*Section, Published) && Published == 1.0f);
		Access::PublishSliderPower(*Worker, 0.0f);
		TestTrue(TEXT("zero reads back as a published zero"),
			AcDecal::ReadRequestedAttackPower(*Section, Published) && Published == 0.0f);
		// A character change publishes the next character's default, not the last one's slider.
		Access::PublishSliderPower(*Worker, 1.0f);
		Access::ResetCharacter(*Worker);
		TestTrue(TEXT("a character change publishes the default power"),
			AcDecal::ReadRequestedAttackPower(*Section, Published) && Published == 0.5f);
		UnmapViewOfFile(Section);
	}
	CloseHandle(Mapping);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalFaceHeadingTest,
	"Mattekar.NativeCore.Gameplay.DecalFaceHeading", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalFaceHeadingTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("the action pipe opens"), Worker.Get()))
	{
		return false;
	}
	AcDecal::FRequest Request{};
	Request.PlayerId = Access::Player;
	Request.Action = AcDecal::EAction::FaceHeading;
	Request.First = 0x42B40000u; // 90 degrees
	TestTrue(TEXT("the roster cannot turn"), Access::ExchangeRequest(*Worker, Request) == EResult::StaleSession);

	Access::EnterWorld(*Worker);
	TestTrue(TEXT("an unresolved body declines a finite turn"),
		Access::ExchangeRequest(*Worker, Request) == EResult::Refused);
	Request.Second = 1;
	TestTrue(TEXT("both flag values use movement readiness"),
		Access::ExchangeRequest(*Worker, Request) == EResult::Refused);
	Request.Second = 2;
	TestTrue(TEXT("a malformed flag is rejected"),
		Access::ExchangeRequest(*Worker, Request) == EResult::InvalidArgument);
	Request.Second = 0;
	Request.First = 0x7F800000u; // positive infinity
	TestTrue(TEXT("a nonfinite heading is rejected"),
		Access::ExchangeRequest(*Worker, Request) == EResult::InvalidArgument);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalBusyStateTest,
	"Mattekar.NativeCore.Gameplay.DecalBusyState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalBusyStateTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcCore::EInventoryActionType;
	using AcDecal::EBusyState;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeCharacterListWorker();
	if (!TestNotNull(TEXT("the endpoint opens"), Worker.Get()))
	{
		return false;
	}
	const FString Name = FString(AcDecal::MessagesPrefix) + Access::Endpoint(*Worker);
	// The atomic read is a compare-exchange, so it needs a writable view, as the sidecar maps one.
	HANDLE Mapping = OpenFileMappingW(FILE_MAP_WRITE, 0, *Name);
	if (!TestNotNull(TEXT("the message section opens by name"), Mapping))
	{
		return false;
	}
	const auto* Section = static_cast<const AcDecal::FNativeMessageSection*>(
		MapViewOfFile(Mapping, FILE_MAP_WRITE, 0, 0, sizeof(AcDecal::FNativeMessageSection)));
	if (TestNotNull(TEXT("the message section maps"), Section))
	{
		const auto Reads = [this, Section](const TCHAR* What, EBusyState State, uint32 ItemId)
		{
			const AcDecal::FBusyState Busy = AcDecal::ReadBusyState(*Section);
			TestTrue(What, Busy.State == State && Busy.ItemId == ItemId);
		};
		Reads(TEXT("a new session is idle"), EBusyState::Idle, 0);
		constexpr uint32 Item = 0x80000777;
		Access::PublishPendingItem(*Worker, EInventoryActionType::Drop, Item);
		Reads(TEXT("a drop awaiting the server"), EBusyState::Drop, Item);
		Access::PublishPendingItem(*Worker, EInventoryActionType::PutInContainer, Item);
		Reads(TEXT("stowing an object the player does not own picks it up"), EBusyState::PickUp, Item);
		Access::PublishPendingItem(*Worker, EInventoryActionType::UseWithTarget, Item);
		Reads(TEXT("an action Decal gives no value is idle with no item"), EBusyState::Idle, 0);
		Access::PublishPendingItem(*Worker, EInventoryActionType::MergeStacks, Item);
		Access::PublishPendingItem(*Worker, EInventoryActionType::MergeStacks, 0);
		Reads(TEXT("the answered request clears it"), EBusyState::Idle, 0);
		UnmapViewOfFile(Section);
	}
	CloseHandle(Mapping);

	TestTrue(TEXT("merge, split, move, equip"),
		AcNativeDecalBusyState(EInventoryActionType::MergeStacks, true) == EBusyState::CombineStack
		&& AcNativeDecalBusyState(EInventoryActionType::SplitToGround, true) == EBusyState::SplitStack
		&& AcNativeDecalBusyState(EInventoryActionType::SplitToWield, true) == EBusyState::SplitStack
		&& AcNativeDecalBusyState(EInventoryActionType::PutInContainer, true) == EBusyState::Move
		&& AcNativeDecalBusyState(EInventoryActionType::GetAndWield, false) == EBusyState::Equip);
	TestTrue(TEXT("give and vendor trade await a stock measurement"),
		AcNativeDecalBusyState(EInventoryActionType::Give, true) == EBusyState::Idle
		&& AcNativeDecalBusyState(EInventoryActionType::Buy, false) == EBusyState::Idle
		&& AcNativeDecalBusyState(EInventoryActionType::Sell, true) == EBusyState::Idle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalTradeAcceptanceTest,
	"Mattekar.NativeCore.Gameplay.DecalTradeAcceptance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalTradeAcceptanceTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	const FUniqueSocket& Peer = Session.Peer;
	const TUniquePtr<FAcNativeSessionWorker>& Worker = Session.Worker;
	constexpr uint32 Partner = 0x50004321;
	constexpr uint32 Offered = 0x80001251;
	Access::SalvageInbound(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 1, 0x0226, 0});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 2, 0x01FD, Access::Player, Partner, 0, 0x40080000});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 3, 0x0200, Offered, 1, 0});

	uint32 Revision = 0;
	AcTradeSession Snapshot{};
	TArray<AcInventoryNode> SelfItems;
	TArray<AcInventoryNode> PartnerItems;
	uint32 CompletionCount = 0;
	TestTrue(TEXT("initial open trade snapshot reads"), Worker->CopyTrade(Revision, Snapshot, SelfItems, PartnerItems, CompletionCount));
	TestEqual(TEXT("trade starts unaccepted"), Snapshot.flags & AC_TRADE_SESSION_ACCEPTED, 0u);

	TestTrue(TEXT("Decal TradeAccept sends and succeeds"),
		Access::Exchange(*Worker, EAction::TradeAccept, Access::Player, 0) == EResult::Succeeded);
	TestTrue(TEXT("Decal TradeAccept advances trade revision without server echo"),
		Worker->CopyTrade(Revision, Snapshot, SelfItems, PartnerItems, CompletionCount));
	TestTrue(TEXT("Decal TradeAccept marks local trade accepted immediately"),
		(Snapshot.flags & AC_TRADE_SESSION_ACCEPTED) != 0u);

	TestTrue(TEXT("Decal TradeDecline sends and succeeds"),
		Access::Exchange(*Worker, EAction::TradeDecline, Access::Player, 0) == EResult::Succeeded);
	TestTrue(TEXT("Decal TradeDecline advances trade revision without server echo"),
		Worker->CopyTrade(Revision, Snapshot, SelfItems, PartnerItems, CompletionCount));
	TestEqual(TEXT("Decal TradeDecline clears local trade acceptance immediately"),
		Snapshot.flags & AC_TRADE_SESSION_ACCEPTED, 0u);
	return true;
}

// MATTEKAR-15: the plugin host's one thread waits on this pipe's reply, so a cast answered only at ACE's UseDone froze
// the player's chat and plugin windows for every cast of a VTank buff sequence. Retail Decal's CastSpell returns once
// the cast is handed to the client; the use slot stays held until UseDone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalCastAnswersOnSendTest,
	"Mattekar.NativeCore.Gameplay.DecalCastAnswersOnSend",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalCastAnswersOnSendTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	const FUniqueSocket& Peer = Session.Peer;
	const TUniquePtr<FAcNativeSessionWorker>& Worker = Session.Worker;
	constexpr uint32 SpellId = 33;
	Access::LoadSelfSpell(*Worker, SpellId);
	Access::SalvageInbound(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::SalvageInbound(*Worker, {0xF745, Access::Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 4});
	// The player description: components not required (0x44 = 0) and the spell in the spellbook.
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 1, 0x13, 2, 1, 0x00010001, 0x44, 0, 0x100,
		Access::Player, 0x00010001, SpellId, 0x40000000, 0, 0, 0, 0, 0});

	// #9043: a cast in peace is the server's to decide. #8665: ACE drops it with a bare UseDone, so the session says why.
	TestEqual(TEXT("a cast in peace is sent"),
		Access::Exchange(*Worker, EAction::CastSpell, Access::Player, SpellId), EResult::Succeeded);
	Access::SalvageInbound(*Worker, {0xF755, Access::Player, 1, 0x3F800000});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 2, 0x01C7, 0});
	TestEqual(TEXT("a server that casts it gets no notice"), Access::LastNotice(*Worker), FString());
	TestEqual(TEXT("a second cast in peace is sent"),
		Access::Exchange(*Worker, EAction::CastSpell, Access::Player, SpellId), EResult::Succeeded);
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 2, 0x01B8}); // A combat event that is not the cast's.
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 2, 0x01C7, 0});
	TestEqual(TEXT("a bare UseDone says why in chat"), Access::LastNotice(*Worker),
		FString(TEXT("Enter magic combat mode before casting a spell.")));
	// A held caster makes the stance key ask for magic. Until the combat pump sends it the player is not in magic, and
	// a cast that reached the server first would be dropped: a plugin's is busy, the player's waits.
	constexpr uint32 Wand = 0x80004321u;
	Access::SalvageInbound(*Worker, {0xF745, Wand, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x8000, 0});
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 3, 0x23, Wand, 1u << 24});
	if (!TestTrue(TEXT("the stance key asks for magic"), Access::ToggleStance(*Worker)))
	{
		return false;
	}
	TestEqual(TEXT("a plugin cast waits for the unsent magic stance"),
		Access::Exchange(*Worker, EAction::CastSpell, Access::Player, SpellId), EResult::Busy);
	TestTrue(TEXT("the player's cast is queued"), Access::QueueSpellCast(*Worker, SpellId));
	TestEqual(TEXT("the player's cast is held, not sent"), Access::CastAwaitingDone(*Worker), 0u);
	TestTrue(TEXT("a second cast is queued"), Access::QueueSpellCast(*Worker, SpellId + 1));
	TestEqual(TEXT("a second cast while one waits is too busy"), Access::LastNotice(*Worker),
		FString(TEXT("You're too busy!")));
	if (!TestTrue(TEXT("the sent stance puts the player in magic"), Access::SetCombatMode(*Worker, AcCore::ECombatMode::Magic)))
	{
		return false;
	}
	Access::PumpGameplay(*Worker);
	TestEqual(TEXT("the held cast goes once the stance is sent"), Access::CastAwaitingDone(*Worker), SpellId);
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 4, 0x01C7, 0});
	TestEqual(TEXT("its UseDone ends it"), Access::CastAwaitingDone(*Worker), 0u);
	TestEqual(TEXT("the cast is answered in the same exchange it was sent"),
		Access::Exchange(*Worker, EAction::CastSpell, Access::Player, SpellId), EResult::Succeeded);
	TestEqual(TEXT("a second cast before UseDone finds the use slot held"),
		Access::Exchange(*Worker, EAction::CastSpell, Access::Player, SpellId), EResult::Busy);
	Access::SalvageInbound(*Worker, {0xF7B0, Access::Player, 5, 0x01C7, 0});
	TestEqual(TEXT("UseDone frees the slot for the next cast"),
		Access::Exchange(*Worker, EAction::CastSpell, Access::Player, SpellId), EResult::Succeeded);
	return true;
}

// #8694: a plugin (VTank looting) retried UseItem on a vanished item every ~300 ms, hundreds of times. Every retry
// must be refused at once without a server round trip, and only the first of the run reaches chat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalRefusedRetryBurstTest,
	"Mattekar.NativeCore.Gameplay.DecalRefusedRetryBurst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalRefusedRetryBurstTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	const FUniqueSocket& Peer = Session.Peer;
	const TUniquePtr<FAcNativeSessionWorker>& Worker = Session.Worker;
	Access::SalvageInbound(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	constexpr uint32 Gone = 0x80077314;
	constexpr uint32 OtherGone = 0x80077315;
	constexpr int32 Burst = 200;
	const auto CountNotices = [&Worker]()
	{
		int32 Count = 0;
		for (const FString& Line : Access::ServerLines(*Worker))
		{
			Count += Line.Contains(TEXT("no longer available")) ? 1 : 0;
		}
		return Count;
	};

	int32 Refused = 0;
	double Slowest = 0.0;
	double Now = 5.0;
	for (int32 Index = 0; Index < Burst; ++Index)
	{
		const double Start = FPlatformTime::Seconds();
		Refused += Access::Exchange(*Worker, EAction::UseItem, Access::Player, Gone, 0, Now) == EResult::Refused ? 1 : 0;
		Slowest = FMath::Max(Slowest, FPlatformTime::Seconds() - Start);
		Now += 0.033;
	}
	TestEqual(TEXT("every retry for the vanished item is refused"), Refused, Burst);
	// Each exchange is one pipe round trip in-process; a wait on the server would take seconds.
	TestTrue(FString::Printf(TEXT("each refusal is answered at once (slowest %.1f ms)"), Slowest * 1000.0), Slowest < 0.25);
	uint32 Pending = 0;
	TestFalse(TEXT("nothing is sent to the server"), Peer->HasPendingData(Pending));
	TestEqual(TEXT("only the first refusal of the run reaches chat"), CountNotices(), 1);

	TestEqual(TEXT("a different vanished item is refused"),
		Access::Exchange(*Worker, EAction::UseItem, Access::Player, OtherGone, 0, Now), EResult::Refused);
	TestEqual(TEXT("and starts its own run in chat"), CountNotices(), 2);
	TestEqual(TEXT("the same item after a long quiet gap"),
		Access::Exchange(*Worker, EAction::UseItem, Access::Player, OtherGone, 0, Now + 30.0), EResult::Refused);
	TestEqual(TEXT("is shown again"), CountNotices(), 3);
	return true;
}
#endif

#endif
