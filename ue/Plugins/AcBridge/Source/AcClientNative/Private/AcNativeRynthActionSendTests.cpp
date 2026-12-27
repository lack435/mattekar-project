#include "AcNativeDecalSessionTestAccess.h"
#include "AcNativeCharacterData.h"
#include "AcNativeRynthLink.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcRynthLink.h"

#if WITH_DEV_AUTOMATION_TESTS

// Rynth's actions that draft 0.5 of its spec does not list (#9128, #9234), up to the datagram the server gets.

// #9128: Rynth's raises and trains take the sheet's one slot and are answered when sent.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthAdvanceTest,
	"Mattekar.NativeCore.RynthLink.Advance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRynthAdvanceTest>
{
	static bool Run(FAcNativeRynthAdvanceTest& Test);
};

bool FAcNativeRynthAdvanceTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeRynthAdvanceTest>::Run(*this);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeRynthAdvanceTest>::Run(FAcNativeRynthAdvanceTest& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	using AcCore::RynthLink::EActionStatus;
	namespace Types = AcCore::RynthLink::ActionType;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("The loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	const double Now = FPlatformTime::Seconds();
	const auto Run = [&](uint32 Type, uint32 Target, uint32 Amount)
	{
		AcCore::RynthLink::FAction Action{};
		Action.Type = Type;
		Action.Object = Target;
		Action.Second = Amount;
		return Worker.RunRynthAction(Action, Now);
	};
	const auto WasSent = [&](uint32 Type, uint32 Target, uint32 Amount)
	{
		const uint32 Expected[] = {0xF7B1, Worker.LastActionSequence.load(), Type, Target, Amount};
		uint8 Datagram[512]{};
		int32 Read = 0;
		return Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
			&& Session.Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
			&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0;
	};
	const auto Update = [&](uint32 Opcode, std::initializer_list<uint32> Words)
	{
		TArray<uint8> Packet;
		Packet.Append(reinterpret_cast<const uint8*>(&Opcode), sizeof(Opcode));
		Packet.Add(1);
		Packet.Append(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32));
		Worker.HandleMessage(Packet.GetData(), Packet.Num(), 0, Now);
		Worker.PumpCharacterAdvance(Now);
	};

	Test.TestEqual(TEXT("Nothing is raised before the character is known"), Run(Types::RaiseAttribute, 1, 110), EActionStatus::Refused);
	AcCore::FQualityTables& Tables = Worker.QualityTables.emplace();
	Tables.AttributeExperience = {0, 110, 277, 500};
	Tables.Skills.emplace(7, AcCore::FSkillFormula{});
	// Strength at no ranks, and 1100 XP to spend.
	const uint32 Login[] = {0xF7B0, Fixture::Player, 1, 0x13, 0x80, 1, 0x00080001, 2, 1100, 0,
		1, Fixture::Player, 1, 0, 90, 0, 0, 0, 0, 0, 0};
	Worker.HandleMessage(reinterpret_cast<const uint8*>(Login), sizeof(Login), 0, Now);

	Test.TestEqual(TEXT("More XP than there is"), Run(Types::RaiseAttribute, 1, 1101), EActionStatus::Refused);
	Test.TestEqual(TEXT("An unknown attribute"), Run(Types::RaiseAttribute, 9, 110), EActionStatus::Refused);
	Test.TestEqual(TEXT("An untrained skill"), Run(Types::RaiseSkill, 7, 110), EActionStatus::Refused);
	Test.TestEqual(TEXT("More credits than there are"), Run(Types::TrainSkill, 7, 4), EActionStatus::Refused);
	Test.TestFalse(TEXT("A refusal holds no slot"), Worker.PendingCharacterAdvance.IsSet());

	// Two ranks' worth and some over, more than any one quote: it goes as asked.
	Test.TestEqual(TEXT("A raise of any amount"), Run(Types::RaiseAttribute, 1, 300), EActionStatus::Accepted);
	Test.TestTrue(TEXT("The raise reaches the server"), WasSent(Types::RaiseAttribute, 1, 300));
	Test.TestEqual(TEXT("A second one waits for the first"), Run(Types::RaiseAttribute, 1, 100), EActionStatus::Busy);
	FAcNativeCharacterAdvanceRequest Sheet{1, 1, Fixture::Player, Worker.CharacterRevision,
		AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1, 1, 200};
	uint32 Sequence = 0;
	Test.TestFalse(TEXT("So does the sheet's"), Worker.RequestCharacterAdvance(Sheet, Sequence));
	Update(0x02CF, {2, 800, 0});
	Update(0x02E3, {1, 2, 90, 300});
	uint32 Cursor = 0;
	FAcNativeCharacterAdvanceResult Result;
	Test.TestFalse(TEXT("Rynth's raise is no result of the sheet's"), Worker.CopyCharacterAdvanceResult(Cursor, Result));

	// A Decal raise of the same stat, still in flight when the sheet's goes, is not the sheet's raise.
	AcDecal::FRequest Decal{};
	Decal.Action = AcDecal::EAction::AddAttributeExp;
	Decal.First = 1;
	Decal.Second = 30;
	Test.TestEqual(TEXT("A Decal raise goes"), Worker.SendDecalExperience(Decal), AcDecal::EResult::Succeeded);
	Test.TestTrue(TEXT("It reaches the server"), WasSent(Types::RaiseAttribute, 1, 30));
	Sheet.Revision = Worker.CharacterRevision;
	Test.TestTrue(TEXT("The sheet raises again once it landed"), Worker.RequestCharacterAdvance(Sheet, Sequence));
	Test.TestEqual(TEXT("Rynth waits for the sheet's raise"), Run(Types::RaiseAttribute, 1, 100), EActionStatus::Busy);
	Worker.PumpCharacterAdvance(Now);
	Test.TestTrue(TEXT("The sheet's raise reaches the server"), WasSent(Types::RaiseAttribute, 1, 200));
	Update(0x02E3, {1, 2, 90, 330});
	Test.TestFalse(TEXT("The earlier Decal raise does not confirm the sheet's"), Worker.CopyCharacterAdvanceResult(Cursor, Result));
	// Nor is one sent during the wait.
	Decal.Second = 50;
	Test.TestEqual(TEXT("A Decal raise still goes"), Worker.SendDecalExperience(Decal), AcDecal::EResult::Succeeded);
	Test.TestTrue(TEXT("It reaches the server too"), WasSent(Types::RaiseAttribute, 1, 50));
	Update(0x02E3, {1, 2, 90, 380});
	Test.TestFalse(TEXT("The Decal raise does not confirm the sheet's"), Worker.CopyCharacterAdvanceResult(Cursor, Result));
	Update(0x02E3, {1, 3, 90, 580});
	Test.TestTrue(TEXT("The sheet gets its own result"), Worker.CopyCharacterAdvanceResult(Cursor, Result)
		&& Result.Request.RequestId == Sheet.RequestId && Result.State == AC_CHARACTER_TERMINAL_SUCCEEDED);
	Test.TestEqual(TEXT("A capped attribute"), Run(Types::RaiseAttribute, 1, 100), EActionStatus::Refused);

	// A server whose raises are free: the Decal raise landed as a rank alone, so the sheet's own rank is its raise.
	Update(0x02E3, {1, 0, 90, 0});
	Test.TestEqual(TEXT("A free Decal raise goes"), Worker.SendDecalExperience(Decal), AcDecal::EResult::Succeeded);
	Test.TestTrue(TEXT("It reaches the server as well"), WasSent(Types::RaiseAttribute, 1, 50));
	Update(0x02E3, {1, 1, 90, 0});
	const std::optional<AcCore::FCharacterAdvanceQuote> Quote = AcCore::QuoteCharacterAdvance(
		*Worker.WorldState.GetQualities(), Tables, AcCore::ECharacterAdvanceAction::RaiseAttribute, 1, 1);
	if (!Test.TestTrue(TEXT("The next rank has a quote"), Quote.has_value()))
	{
		return false;
	}
	Sheet = {2, 1, Fixture::Player, Worker.CharacterRevision, AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1, 1, Quote->Cost};
	Test.TestTrue(TEXT("The sheet raises after it"), Worker.RequestCharacterAdvance(Sheet, Sequence));
	Worker.PumpCharacterAdvance(Now);
	Test.TestTrue(TEXT("The sheet's free raise reaches the server"), WasSent(Types::RaiseAttribute, 1, Quote->Cost));
	Test.TestFalse(TEXT("It is not done yet"), Worker.CopyCharacterAdvanceResult(Cursor, Result));
	Update(0x02E3, {1, 2, 90, 0});
	Test.TestTrue(TEXT("The sheet's free raise is confirmed"), Worker.CopyCharacterAdvanceResult(Cursor, Result)
		&& Result.Request.RequestId == Sheet.RequestId && Result.State == AC_CHARACTER_TERMINAL_SUCCEEDED);

	// #9131: an unaffordable Decal raise still forwards to the server, but does not inflate DecalAdvances and mask a sheet raise.
	Worker.DecalAdvances.Reset();
	Update(0x02E3, {1, 0, 90, 0});
	const std::optional<AcCore::FCharacterAdvanceQuote> SheetQuote = AcCore::QuoteCharacterAdvance(
		*Worker.WorldState.GetQualities(), Tables, AcCore::ECharacterAdvanceAction::RaiseAttribute, 1, 1);
	if (!Test.TestTrue(TEXT("The reset rank has a quote"), SheetQuote.has_value()))
	{
		return false;
	}
	Decal.Action = AcDecal::EAction::AddAttributeExp;
	Decal.First = 1;
	Decal.Second = 900; // Available XP is 800.
	Test.TestEqual(TEXT("Unaffordable Decal raise still forwards"), Worker.SendDecalExperience(Decal), AcDecal::EResult::Succeeded);
	Test.TestTrue(TEXT("Unaffordable Decal raise reaches the server"), WasSent(Types::RaiseAttribute, 1, 900));
	Sheet = {3, 1, Fixture::Player, Worker.CharacterRevision, AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1, 1, SheetQuote->Cost};
	Test.TestTrue(TEXT("The sheet raises after an unaffordable Decal raise"), Worker.RequestCharacterAdvance(Sheet, Sequence));
	Worker.PumpCharacterAdvance(Now);
	Test.TestTrue(TEXT("The sheet raise reaches the server"), WasSent(Types::RaiseAttribute, 1, SheetQuote->Cost));
	Update(0x02E3, {1, 1, 90, SheetQuote->Cost});
	Test.TestTrue(TEXT("Unaffordable Decal raise does not mask the sheet's raise"),
		Worker.CopyCharacterAdvanceResult(Cursor, Result) &&
		Result.Request.RequestId == Sheet.RequestId && Result.State == AC_CHARACTER_TERMINAL_SUCCEEDED);

	// #9131: back-to-back Decal raises before the snapshot updates count unreflected spends against available XP (800).
	Worker.DecalAdvances.Reset();
	Update(0x02E3, {1, 0, 90, 0});
	Decal.Second = 500;
	Test.TestEqual(TEXT("First 500 XP Decal raise forwards"), Worker.SendDecalExperience(Decal), AcDecal::EResult::Succeeded);
	Test.TestTrue(TEXT("First 500 XP Decal raise reaches the server"), WasSent(Types::RaiseAttribute, 1, 500));
	Test.TestEqual(TEXT("Second 500 XP Decal raise still forwards"), Worker.SendDecalExperience(Decal), AcDecal::EResult::Succeeded);
	Test.TestTrue(TEXT("Second 500 XP Decal raise reaches the server"), WasSent(Types::RaiseAttribute, 1, 500));
	const auto* TrackedAttr = Worker.DecalAdvances.Find({static_cast<uint32>(AcCore::ECharacterAdvanceAction::RaiseAttribute), 1u});
	Test.TestTrue(TEXT("Only the affordable first 500 XP raise is accumulated in DecalAdvances"),
		TrackedAttr && TrackedAttr->ExpectedXp == 500u);

	// #9131: a Decal raise on an untrained skill does not inflate DecalAdvances either.
	AcDecal::FRequest UntrainedDecal{};
	UntrainedDecal.Action = AcDecal::EAction::AddSkillExp;
	UntrainedDecal.First = 7;
	UntrainedDecal.Second = 100;
	Test.TestEqual(TEXT("Untrained Decal skill raise forwards"), Worker.SendDecalExperience(UntrainedDecal), AcDecal::EResult::Succeeded);
	Test.TestTrue(TEXT("Untrained Decal skill raise reaches the server"), WasSent(Types::RaiseSkill, 7, 100));
	Test.TestFalse(TEXT("Untrained Decal skill raise is not recorded in DecalAdvances"),
		Worker.DecalAdvances.Contains({static_cast<uint32>(AcCore::ECharacterAdvanceAction::RaiseSkill), 7u}));

	Test.TestEqual(TEXT("A free train"), Run(Types::TrainSkill, 7, 0), EActionStatus::Accepted);
	Test.TestTrue(TEXT("The train reaches the server"), WasSent(Types::TrainSkill, 7, 0));
	// The server never answers: the slot frees at its deadline.
	Worker.PumpCharacterAdvance(Now + 11.0);
	Test.TestFalse(TEXT("An unanswered train frees the slot"), Worker.PendingCharacterAdvance.IsSet());
	Update(0x02DD, {7, 0x00010000, AC_CHARACTER_CLASS_TRAINED, 0, 0, 0, 0, 0});
	Test.TestEqual(TEXT("A trained skill is not trained again"), Run(Types::TrainSkill, 7, 0), EActionStatus::Refused);
	Test.TestEqual(TEXT("But it can be raised"), Run(Types::RaiseSkill, 7, 100), EActionStatus::Accepted);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthDropTest,
	"Mattekar.NativeCore.RynthLink.Drop", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRynthDropTest>
{
	static bool Run(FAcNativeRynthDropTest& Test);
};

bool FAcNativeRynthDropTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeRynthDropTest>::Run(*this);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeRynthDropTest>::Run(FAcNativeRynthDropTest& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	using AcCore::RynthLink::EActionStatus;
	constexpr uint32 Stack = 0x80001230;
	constexpr uint32 Grounded = 0x80001231;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("The loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	// An inventory action is answered by what the session's link saw it send, as RunRynthActions sets it up.
	Worker.RynthLink = MakeUnique<FAcNativeRynthLink>(*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM),
		FAcRynthLinkHello{}, FString());
	const auto Drop = [&](uint32 Item)
	{
		Worker.RynthSend = {};
		Worker.RynthSend.bActive = true;
		AcCore::RynthLink::FAction Action{};
		Action.Type = AcCore::RynthLink::ActionType::Drop;
		Action.Object = Item;
		return Worker.RunRynthAction(Action, FPlatformTime::Seconds());
	};
	Fixture::SalvageInbound(Worker, {AcCore::CreatePlayerMessageType, Fixture::Player});
	for (const uint32 Item : {Stack, Grounded})
	{
		// A stack of 5 of 10 (weenie flags 0x1000 and 0x2000).
		Fixture::SalvageInbound(Worker, {AcCore::CreateObjectMessageType, Item, 0x11, 0, 0, 0, 0, 0, 0, 0,
			0x3000, 0, 0, 0x20, 0, (10u << 16) | 5u});
	}
	Fixture::SalvageInbound(Worker, {0xF7B0, Fixture::Player, 1, 0x0022, Stack, Fixture::Player, 0, 0});

	Test.TestEqual(TEXT("An item the player does not hold"), Drop(Grounded), EActionStatus::Refused);
	Test.TestEqual(TEXT("An unknown item"), Drop(0x80001239), EActionStatus::Refused);
	Test.TestEqual(TEXT("A held stack"), Drop(Stack), EActionStatus::Accepted);
	const uint32 Expected[] = {0xF7B1, Worker.LastActionSequence.load(), 0x001B, Stack};
	uint8 Datagram[512]{};
	int32 Read = 0;
	Test.TestTrue(TEXT("The whole stack goes to the server as one drop"),
		Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
		&& Session.Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
		&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0);
	Test.TestEqual(TEXT("A second drop waits for the first"), Drop(Stack), EActionStatus::Busy);
	return true;
}

// #9234: each recall goes out as the player's typed command does, through the gameplay queue.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthRecallTest,
	"Mattekar.NativeCore.RynthLink.Recall", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRynthRecallTest>
{
	static bool Run(FAcNativeRynthRecallTest& Test);
};

bool FAcNativeRynthRecallTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeRynthRecallTest>::Run(*this);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeRynthRecallTest>::Run(FAcNativeRynthRecallTest& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	using AcCore::RynthLink::EActionStatus;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("The loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	const double Now = FPlatformTime::Seconds();
	// The first pump sends the session's own login queries: take those off the wire.
	Worker.PumpGameplay(Now);
	while (Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(100)))
	{
		uint8 Login[512]{};
		int32 Read = 0;
		if (!Session.Peer->Recv(Login, sizeof(Login), Read))
		{
			break;
		}
	}
	AcCore::RynthLink::FAction Recall{};
	for (const uint32 Type : {0x0063u, 0x0262u, 0x0278u, 0x028Du, 0x02ABu})
	{
		Recall.Type = Type;
		Test.TestEqual(FString::Printf(TEXT("Recall 0x%04X is accepted"), Type), Worker.RunRynthAction(Recall, Now),
			EActionStatus::Accepted);
		Worker.PumpGameplay(Now);
		const uint32 Expected[] = {0xF7B1, Worker.LastActionSequence.load(), Type};
		uint8 Datagram[512]{};
		int32 Read = 0;
		Test.TestTrue(FString::Printf(TEXT("Recall 0x%04X reaches the server with no payload"), Type),
			Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
			&& Session.Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
			&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0);
	}
	// #9569: RynthHost turns a plugin's "/house recall" into a Talk of "@house recall". Retail's own commands are the
	// client's to run: the server knows none of them.
	// Its emotes go out as emotes, not as speech.
	struct FChatLine
	{
		uint32 Type = 0;
		const char* Text = nullptr;
		uint32 Sent = 0;
	};
	namespace Types = AcCore::RynthLink::ActionType;
	const FChatLine Lines[] = {{Types::Talk, "@house recall", 0x0262u}, {Types::Talk, "@house mansion_recall", 0x0278u},
		{Types::Talk, "@allegiance hometown", 0x02ABu}, {Types::Talk, "@mp", 0x028Du}, {Types::Talk, "@acehelp", 0x0015u},
		{Types::Emote, "waves.", 0x01DFu}, {Types::SoulEmote, "bows.", 0x01E1u}};
	for (const FChatLine& Line : Lines)
	{
		AcCore::RynthLink::FAction Talk{};
		Talk.Type = Line.Type;
		Talk.Text = Line.Text;
		const FString Name(Line.Text);
		Test.TestEqual(Name + TEXT(" is accepted"), Worker.RunRynthAction(Talk, Now), EActionStatus::Accepted);
		Worker.PumpGameplay(Now);
		const uint32 Expected[] = {0xF7B1, Worker.LastActionSequence.load(), Line.Sent};
		uint8 Datagram[512]{};
		int32 Read = 0;
		bool bFound = false;
		if (Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
			&& Session.Peer->Recv(Datagram, sizeof(Datagram), Read))
		{
			for (int32 Offset = 0; Offset + static_cast<int32>(sizeof(Expected)) <= Read && !bFound; Offset += 4)
			{
				bFound = FMemory::Memcmp(Datagram + Offset, Expected, sizeof(Expected)) == 0;
			}
		}
		Test.TestTrue(FString::Printf(TEXT("%s goes out as 0x%04X"), *Name, Line.Sent), bFound);
	}
	// A plugin's tell leaves the player's /retell alone.
	Worker.LastNamedTellRecipient = TEXT("Friend");
	AcCore::RynthLink::FAction PluginTell{};
	PluginTell.Type = Types::Talk;
	PluginTell.Text = "@tell Stranger, hello";
	Test.TestEqual(TEXT("a plugin's @tell is accepted"), Worker.RunRynthAction(PluginTell, Now), EActionStatus::Accepted);
	Test.TestEqual(TEXT("a plugin's @tell keeps the player's retell name"), Worker.LastNamedTellRecipient, FString(TEXT("Friend")));
	Worker.PumpGameplay(Now);
	// A full command queue is the player's "busy" too.
	EActionStatus Status = EActionStatus::Accepted;
	for (int32 Index = 0; Index < 64 && Status == EActionStatus::Accepted; ++Index)
	{
		Status = Worker.RunRynthAction(Recall, Now);
	}
	Test.TestEqual(TEXT("A recall behind a full queue is busy"), Status, EActionStatus::Busy);
	return true;
}

// #9533: Rynth's use with target goes out at once, as a Decal plugin's does, where the player's own click asks first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthUseWithTargetTest,
	"Mattekar.NativeCore.RynthLink.UseWithTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRynthUseWithTargetTest>
{
	static bool Run(FAcNativeRynthUseWithTargetTest& Test);
};

bool FAcNativeRynthUseWithTargetTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeRynthUseWithTargetTest>::Run(*this);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeRynthUseWithTargetTest>::Run(FAcNativeRynthUseWithTargetTest& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	using AcCore::RynthLink::EActionStatus;
	namespace Types = AcCore::RynthLink::ActionType;
	constexpr uint32 Player = Fixture::Player;
	constexpr uint32 Stone = 0x80001234;
	constexpr uint32 Salvage = 0x80001235;
	constexpr uint32 Sword = 0x80002345;
	constexpr uint32 Shirt = 0x80002346;
	constexpr uint32 CraftQuestion = 5;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("The loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	Worker.RynthLink = MakeUnique<FAcNativeRynthLink>(*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM),
		FAcRynthLinkHello{}, FString());
	double Now = FPlatformTime::Seconds();
	const auto Run = [&](uint32 Type, uint32 Object, uint32 Second, uint32 Third = 0)
	{
		Now += 1.0;
		Worker.RynthSend = {};
		Worker.RynthSend.bActive = true;
		AcCore::RynthLink::FAction Action{};
		Action.Type = Type;
		Action.Object = Object;
		Action.Second = Second;
		Action.Third = Third;
		const EActionStatus Status = Worker.RunRynthAction(Action, Now);
		Worker.RynthSend = {};
		return Status;
	};
	const auto WasSent = [&](std::initializer_list<uint32> Action)
	{
		TArray<uint32> Expected{0xF7B1, Worker.LastActionSequence.load()};
		Expected.Append(Action);
		const int32 Size = Expected.Num() * sizeof(uint32);
		uint8 Datagram[512]{};
		int32 Read = 0;
		return Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
			&& Session.Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= Size
			&& FMemory::Memcmp(Datagram + Read - Size, Expected.GetData(), Size) == 0;
	};
	const auto Inbound = [&](std::initializer_list<uint32> Words) { Fixture::SalvageInbound(Worker, Words); };
	const auto EndUse = [&] { Inbound({0xF7B0, Player, 1, 0x01C7, 0}); };
	const auto Ask = [&](uint32 Context) { Inbound({0xF7B0, Player, 1, 0x0274, CraftQuestion, Context, 0x3F410002}); };
	const auto IsFree = [&]
	{
		return !Worker.bInventoryQueued && !Worker.CraftingPrompt.bActive
			&& Worker.PendingInventory.Type == AcCore::EInventoryActionType::None;
	};

	Inbound({AcCore::CreatePlayerMessageType, Player});
	Inbound({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	// An uncharged mana stone and a salvage bag, both for weapons held in the pack; a weapon and a piece of clothing.
	Inbound({AcCore::CreateObjectMessageType, Stone, 0x11, 0, 0, 0, 0, 0, 0, 0,
		0x00080010, 0x74530005, 0x00656E6F, 1, 0x00080000, 0, 0x00080008, 1});
	Inbound({AcCore::CreateObjectMessageType, Salvage, 0x11, 0, 0, 0, 0, 0, 0, 0,
		0x00080010, 0x72490004, 0x00006E6F, 1, 0x40000000, 0, 0x00080008, 1});
	Inbound({AcCore::CreateObjectMessageType, Sword, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0x77530005, 0x0064726F, 1, 1, 0});
	Inbound({AcCore::CreateObjectMessageType, Shirt, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0x68530005, 0x00747269, 1, 4, 0});
	for (const uint32 Item : {Stone, Salvage, Sword, Shirt})
	{
		Inbound({0xF7B0, Player, 1, 0x0022, Item, Player, 0, 0});
	}
	const auto SetChanceDialog = [&](bool bEnabled)
	{
		if (Worker.PlayerState)
		{
			Worker.PlayerState->SetPlayerOption(AC_PLAYER_OPTION_USE_CRAFT_SUCCESS_DIALOG, bEnabled, 0.0);
		}
		return Worker.PlayerState.has_value()
			&& Worker.IsPlayerOptionEnabled(AC_PLAYER_OPTION_USE_CRAFT_SUCCESS_DIALOG) == bEnabled;
	};

	if (!Test.TestTrue(TEXT("The chance dialog is off"), SetChanceDialog(false)))
	{
		return false;
	}
	Test.TestEqual(TEXT("Salvage on a weapon, option off"), Run(Types::UseWithTarget, Salvage, Sword), EActionStatus::Accepted);
	Test.TestTrue(TEXT("goes to the server at once"), WasSent({Types::UseWithTarget, Salvage, Sword}));
	Test.TestTrue(TEXT("and nobody is asked"), Fixture::LocalCraftQuestion(Worker).IsEmpty());
	EndUse();
	Test.TestTrue(TEXT("Its UseDone ends it"), IsFree());

	Test.TestEqual(TEXT("An empty mana stone"), Run(Types::UseWithTarget, Stone, Sword), EActionStatus::Accepted);
	Test.TestTrue(TEXT("drains at once too"), WasSent({Types::UseWithTarget, Stone, Sword}));
	Test.TestTrue(TEXT("unasked"), Fixture::LocalCraftQuestion(Worker).IsEmpty());
	EndUse();

	const uint32 Unsent = Worker.LastActionSequence.load();
	Test.TestEqual(TEXT("Salvage for weapons on clothing"), Run(Types::UseWithTarget, Salvage, Shirt), EActionStatus::Refused);
	Test.TestEqual(TEXT("sends nothing"), Worker.LastActionSequence.load(), Unsent);
	Test.TestTrue(TEXT("and holds nothing"), IsFree());

	Test.TestTrue(TEXT("The chance dialog is on"), SetChanceDialog(true));
	Test.TestEqual(TEXT("Salvage, option on"), Run(Types::UseWithTarget, Salvage, Sword), EActionStatus::Accepted);
	Test.TestTrue(TEXT("goes at once as well"), WasSent({Types::UseWithTarget, Salvage, Sword}));
	Ask(41);
	EndUse();
	Test.TestEqual(TEXT("Behind the server's question another use is busy"), Run(Types::UseWithTarget, Stone, Sword),
		EActionStatus::Busy);
	Test.TestEqual(TEXT("Rynth answers it"), Run(Types::AnswerConfirmation, CraftQuestion, 41, 1), EActionStatus::Accepted);
	Test.TestTrue(TEXT("and the server hears yes"), WasSent({Types::AnswerConfirmation, CraftQuestion, 41, 1}));
	Test.TestEqual(TEXT("once"), Run(Types::AnswerConfirmation, CraftQuestion, 41, 1), EActionStatus::Refused);
	Worker.ExpireCraftingPrompt(Now);
	// The craft fails and destroys the weapon.
	Inbound({AcCore::DeleteObjectMessageType, Sword, 0});
	EndUse();
	Test.TestTrue(TEXT("A failed craft leaves nothing busy"), IsFree());

	Inbound({AcCore::CreateObjectMessageType, Sword, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0x77530005, 0x0064726F, 1, 1, 0});
	Inbound({0xF7B0, Player, 1, 0x0022, Sword, Player, 0, 0});
	Test.TestEqual(TEXT("The next craft goes"), Run(Types::UseWithTarget, Salvage, Sword), EActionStatus::Accepted);
	Test.TestTrue(TEXT("to the server"), WasSent({Types::UseWithTarget, Salvage, Sword}));
	Ask(42);
	EndUse();
	Worker.SendConfirmation({Worker.CraftingPrompt.Generation, CraftQuestion, 42, false}, Now);
	Test.TestTrue(TEXT("The player can decline it on screen"), WasSent({Types::AnswerConfirmation, CraftQuestion, 42, 0}));
	Worker.ExpireCraftingPrompt(Now);
	Test.TestTrue(TEXT("A declined craft leaves nothing busy"), IsFree());

	Test.TestEqual(TEXT("One nobody answers"), Run(Types::UseWithTarget, Salvage, Sword), EActionStatus::Accepted);
	Test.TestTrue(TEXT("goes out"), WasSent({Types::UseWithTarget, Salvage, Sword}));
	Ask(43);
	EndUse();
	Worker.ExpireCraftingPrompt(Now + 31.0);
	Test.TestTrue(TEXT("is declined at its deadline"), WasSent({Types::AnswerConfirmation, CraftQuestion, 43, 0}));
	Test.TestTrue(TEXT("and leaves nothing busy"), IsFree());

	// The player's own click still asks first with the option off.
	SetChanceDialog(false);
	Now += 1.0;
	const uint32 BeforeClick = Worker.LastActionSequence.load();
	Worker.SendInventory(FAcNativeInventoryCommand{{AcCore::EInventoryIntent::UseOnTarget, Salvage, Sword}, 7}, Now);
	Test.TestTrue(TEXT("The player is asked"), Fixture::LocalCraftQuestion(Worker).Contains(TEXT("Are you sure")));
	Test.TestEqual(TEXT("before anything is sent"), Worker.LastActionSequence.load(), BeforeClick);
	return true;
}

#endif
