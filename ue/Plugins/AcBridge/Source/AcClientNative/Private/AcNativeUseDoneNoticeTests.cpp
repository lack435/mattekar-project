#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

using FAcNativeUseDoneNoticeTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeUseDoneNoticeTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeUseDoneNoticeTestAccessTag>
{
	static constexpr uint32 PlayerId = 0x50001234;
	static constexpr double LateUseDoneSeconds = FAcNativeSessionWorker::LateUseDoneSeconds;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker(bool bWaitingForCast = true)
	{
		FString Credential;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Credential, FString{});
		Worker->PlayerId = PlayerId;
		Worker->SpellDeadline = bWaitingForCast ? 100.0 : 0.0;
		Worker->bInventoryQueued = bWaitingForCast;
		return Worker;
	}

	static void WaitForItem(FAcNativeSessionWorker& Worker)
	{
		Worker.PendingInventory.Type = AcCore::EInventoryActionType::Use;
		Worker.PendingInventoryItem = 0x80001234;
		Worker.PendingInventoryRequestId = 42;
		Worker.bInventoryQueued = true;
	}

	/** A direct Use the server took, whose approach has not ended: SendInventoryDecision's state after the send. */
	static void WaitForSentUse(FAcNativeSessionWorker& Worker, uint64 DecalTicket = 0)
	{
		WaitForItem(Worker);
		Worker.DecalInventoryTicket = DecalTicket;
		Worker.bInventoryUseAwaitingDone = Worker.IsUseAwaitingDone();
		Worker.InventoryDeadline = 20.0;
	}

	static void ReleaseUse(FAcNativeSessionWorker& Worker) { Worker.ReleaseUseAwaitingDone(); }
	static bool IsUsePending(const FAcNativeSessionWorker& Worker)
	{
		return Worker.PendingInventory.Type != AcCore::EInventoryActionType::None;
	}
	/** The gameplay pump's dispatch of the queued item action, without its transport-bound ticks. */
	static bool SendQueued(FAcNativeSessionWorker& Worker, double Now)
	{
		FAcNativeGameplayCommand Command;
		if (!Worker.GameplayCommands.Dequeue(Command))
		{
			return false;
		}
		const FAcNativeInventoryCommand* Inventory = std::get_if<FAcNativeInventoryCommand>(&Command);
		if (Inventory)
		{
			Worker.SendInventory(*Inventory, Now);
		}
		return Inventory != nullptr;
	}
	static void Expire(FAcNativeSessionWorker& Worker, double Now) { Worker.ExpireInventory(Now); }
	static void ExpireCast(FAcNativeSessionWorker& Worker, double Now) { Worker.ExpireSpellCast(Now); }
	/** SendSpellCast's state once a plugin's cast is sent. */
	static void StartCast(FAcNativeSessionWorker& Worker, double Deadline)
	{
		Worker.SpellDeadline = Deadline;
		Worker.bInventoryQueued = true;
	}
	static void SetPendingType(FAcNativeSessionWorker& Worker, AcCore::EInventoryActionType Type)
	{
		Worker.PendingInventory.Type = Type;
	}

	static void Deliver(FAcNativeSessionWorker& Worker, uint32 Error, uint32 Recipient = PlayerId)
	{
		AcCore::FInventoryEvent Event;
		Event.Envelope.ObjectId = Recipient;
		Event.Type = AcCore::EInventoryEventType::UseDone;
		Event.Payload = Error;
		AcCore::FInboundMessage Message;
		Message.Payload = Event;
		Worker.ObserveInventory(Message);
	}

	/** An item used on a target, sent just now to a Classic GDL server, or to one that ends every use itself. */
	static void WaitForTargetedUse(FAcNativeSessionWorker& Worker, bool bClassic)
	{
		if (bClassic)
		{
			Worker.ClientRules.store(&AcCore::ClassicGdlClientRules);
		}
		WaitForSentUse(Worker);
		Worker.PendingInventory.Type = AcCore::EInventoryActionType::UseWithTarget;
		Worker.InventoryDeadline = FPlatformTime::Seconds() + FAcNativeSessionWorker::InventoryResponseSeconds;
	}
	static void RefuseAsBusy(FAcNativeSessionWorker& Worker)
	{
		AcCore::FCommunicationEvent Event;
		Event.Type = AcCore::ECommunicationEventType::WeenieError;
		Event.Payload = AcCore::FCommunicationError{.ErrorCode = AcBusyErrorCode};
		AcCore::FInboundMessage Message;
		Message.Payload = Event;
		Worker.ObserveInventory(Message);
	}
	static void NoteSocialRequest(FAcNativeSessionWorker& Worker) { Worker.LastSocialRequestAt = FPlatformTime::Seconds(); }
	static uint32 ResultState(const FAcNativeSessionWorker& Worker) { return Worker.InventoryResult.State; }

	static const TArray<FAcNativeUiEvent>& Events(const FAcNativeSessionWorker& Worker) { return Worker.UiEvents; }
	static bool PostAppleUse(FAcNativeSessionWorker& Worker, uint16 Count)
	{
		constexpr uint32 Apple = 0x80003456;
		constexpr uint32 StackFields = (1u << 12) | (1u << 13);
		// Create an Apple with the given stack count and no explicit plural.
		const uint32 Words[] = {AcCore::CreateObjectMessageType, Apple, 0x11, 0, 0, 0, 0, 0, 0, 0,
			StackFields, 0x70410005, 0x00656C70, 258, 0x20, 0, Count | (100u << 16)};
		AcCore::FInboundMessage Message;
		if (Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words), sizeof(Words), Message, 5.0) !=
			AcCore::EInboundDecode::Decoded)
		{
			return false;
		}
		Worker.PostInventoryUseNotice(Apple, 0);
		return true;
	}

	static void EnableRequests(FAcNativeSessionWorker& Worker)
	{
		Worker.Update.Phase = EAcNativeSessionPhase::InWorld;
		Worker.GameplayCommands.Open();
	}

	static bool TryManaDrain(FAcNativeSessionWorker& Worker, uint32 TargetFlags)
	{
		const auto Consume = [&Worker](std::initializer_list<uint32> Words)
		{
			AcCore::FInboundMessage Message;
			return Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32),
				Message, 5.0) == AcCore::EInboundDecode::Decoded;
		};
		constexpr uint32 Stone = 0x80001234;
		constexpr uint32 Sword = 0x80002345;
		// A mana stone that targets weapons, with its drain confirmation enabled.
		if (!Consume({AcCore::CreatePlayerMessageType, PlayerId}) ||
			!Consume({AcCore::CreateObjectMessageType, Stone, 0x11, 0, 0, 0, 0, 0, 0, 0,
				0x00080010, 0x74530005, 0x00656E6F, 1, 0x00080000, 0, 0x00100010, 1}) ||
			!Consume({AcCore::CreateObjectMessageType, Sword, 0x11, 0, 0, 0, 0, 0, 0, 0,
				0, 0x77530005, 0x0064726F, 1, 1, TargetFlags}))
		{
			return false;
		}
		Worker.SendInventory({{AcCore::EInventoryIntent::UseOnTarget, Stone, Sword}, 7}, 5.0);
		return true;
	}

	static void AcceptManaDrain(FAcNativeSessionWorker& Worker, uint32 Generation)
	{
		Worker.SendConfirmation({Generation, 0, 0, true}, 5.0);
		Worker.ResumeConfirmedCraftUse(5.0);
	}

	static const FAcNativeGameplayText* OnlyNotice(const FAcNativeSessionWorker& Worker)
	{
		const TArray<FAcNativeUiEvent>& Notices = Events(Worker);
		return Notices.Num() == 1 ? std::get_if<FAcNativeGameplayText>(&Notices[0].Payload) : nullptr;
	}

	static uint32 NoticeSequence(const FAcNativeSessionWorker& Worker) { return Worker.UiEventSequence; }

	static bool IsCastComplete(const FAcNativeSessionWorker& Worker)
	{
		return !Worker.SpellDeadline && !Worker.bInventoryQueued;
	}
	static bool IsItemRefused(const FAcNativeSessionWorker& Worker)
	{
		return Worker.InventoryResult.RequestId == 42 &&
			Worker.InventoryResult.State == AC_INVENTORY_OPERATION_FAILED && Worker.InventoryResult.ServerError == 0x401;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUseDoneNoticeTest,
	"Mattekar.NativeCore.Gameplay.UseDoneNotice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeUseDoneNoticeTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeUseDoneNoticeTestAccess;
	for (const bool bWaitingForCast : {false, true})
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(bWaitingForCast);
		Access::Deliver(*Worker, 0x401);
		const TArray<FAcNativeUiEvent>& Events = Access::Events(*Worker);
		TestEqual(TEXT("one notice with or without a pending plugin cast"), Events.Num(), 1);
		const FAcNativeGameplayText* Notice = Events.Num() == 1 ? std::get_if<FAcNativeGameplayText>(&Events[0].Payload) : nullptr;
		TestTrue(TEXT("server mana error has the stock screen sentence and chat type"), Notice &&
			Notice->Text == TEXT("You don't have enough Mana to cast this spell.") && Notice->ChatType == 0x1A && Notice->bScreen);
		TestTrue(TEXT("the same reply still completes a pending cast"), Access::IsCastComplete(*Worker));
	}
	for (const uint32 Error : {0u, 0x7FFFu})
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		Access::Deliver(*Worker, Error);
		TestTrue(TEXT("success and uncased errors are silent"), Access::Events(*Worker).IsEmpty());
		TestTrue(TEXT("silent results still complete the cast"), Access::IsCastComplete(*Worker));
	}
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::Deliver(*Worker, 0x401, Access::PlayerId + 1);
	TestTrue(TEXT("another player's reply does not notify or finish our cast"),
		Access::Events(*Worker).IsEmpty() && !Access::IsCastComplete(*Worker));
	Worker = Access::MakeWorker(false);
	Access::WaitForItem(*Worker);
	Access::Deliver(*Worker, 0x401);
	TestEqual(TEXT("item refusal has no duplicate generic notice"), Access::Events(*Worker).Num(), 1);
	TestTrue(TEXT("item completion preserves the server error"), Access::IsItemRefused(*Worker));
	Worker = Access::MakeWorker(false);
	Access::WaitForItem(*Worker);
	Access::Deliver(*Worker, 0x437);
	const TArray<FAcNativeUiEvent>& Events = Access::Events(*Worker);
	const FAcNativeGameplayText* Notice = Events.Num() == 1 ? std::get_if<FAcNativeGameplayText>(&Events[0].Payload) : nullptr;
	TestTrue(TEXT("UseDone keeps stock's generic crafting sentence distinct from separate server chat"), Notice &&
		Notice->Text == TEXT("Either you or one of the items involved does not pass the requirements for this craft interaction.") &&
		Notice->ChatType == 0x1A && Notice->bScreen);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLostUseDoneTest,
	"Mattekar.NativeCore.Gameplay.LostUseDone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLostUseDoneTest::RunTest(const FString& Parameters)
{
	// #8312: ACE can drop a cast without a UseDone. The wait for it must end, or every later plugin cast stays busy.
	using Access = FAcNativeUseDoneNoticeTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::ExpireCast(*Worker, 100.0);
	TestTrue(TEXT("a cast past its deadline frees its slot"), Access::IsCastComplete(*Worker));
	Access::StartCast(*Worker, 200.0);
	Access::Deliver(*Worker, 0);
	TestFalse(TEXT("a UseDone soon after the timeout is taken as the late one"), Access::IsCastComplete(*Worker));
	Access::Deliver(*Worker, 0);
	TestTrue(TEXT("the next UseDone completes the newer cast"), Access::IsCastComplete(*Worker));

	Worker = Access::MakeWorker();
	Access::ExpireCast(*Worker, 100.0);
	Access::ExpireCast(*Worker, 100.0 + Access::LateUseDoneSeconds);
	Access::StartCast(*Worker, 200.0);
	Access::Deliver(*Worker, 0);
	TestTrue(TEXT("once no late UseDone came, a new cast completes on its own UseDone"), Access::IsCastComplete(*Worker));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBusyTargetedUseTest,
	"Mattekar.NativeCore.Gameplay.BusyTargetedUse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBusyTargetedUseTest::RunTest(const FString& Parameters)
{
	// Classic GDL refuses a kit or lockpick used during a recall with "You're too busy!" alone. The recall's own UseDone
	// comes seconds later and must not count as the item's.
	using Access = FAcNativeUseDoneNoticeTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(false);
	Access::WaitForTargetedUse(*Worker, true);
	Access::RefuseAsBusy(*Worker);
	TestFalse(TEXT("the refusal ends the use"), Access::IsUsePending(*Worker));
	TestEqual(TEXT("as failed"), Access::ResultState(*Worker), static_cast<uint32>(AC_INVENTORY_OPERATION_FAILED));
	Access::Deliver(*Worker, 0);
	TestEqual(TEXT("the recall's UseDone does not turn it into a success"), Access::ResultState(*Worker),
		static_cast<uint32>(AC_INVENTORY_OPERATION_FAILED));

	// A swing under way: the server sends the refusal and a UseDone together, which must not end the next use.
	Worker = Access::MakeWorker(false);
	Access::WaitForTargetedUse(*Worker, true);
	Access::RefuseAsBusy(*Worker);
	Access::WaitForTargetedUse(*Worker, true);
	Access::Deliver(*Worker, 0);
	TestTrue(TEXT("the refused use's UseDone leaves the next use alone"), Access::IsUsePending(*Worker));
	Access::Deliver(*Worker, 0);
	TestFalse(TEXT("the next use ends on its own"), Access::IsUsePending(*Worker));

	Worker = Access::MakeWorker(false);
	Access::NoteSocialRequest(*Worker);
	Access::WaitForTargetedUse(*Worker, true);
	Access::RefuseAsBusy(*Worker);
	TestTrue(TEXT("a line that may answer a social request ends nothing"), Access::IsUsePending(*Worker));

	Worker = Access::MakeWorker(false);
	Access::WaitForTargetedUse(*Worker, false);
	Access::RefuseAsBusy(*Worker);
	TestTrue(TEXT("other servers end the use themselves"), Access::IsUsePending(*Worker));
	Access::Deliver(*Worker, 0);
	TestEqual(TEXT("with their UseDone"), Access::ResultState(*Worker), static_cast<uint32>(AC_INVENTORY_OPERATION_SUCCEEDED));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeStackUseNoticeTest,
	"Mattekar.NativeCore.Gameplay.UseStackNotice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeStackUseNoticeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcNativeUseDoneNoticeTestAccess;
	for (const uint16 Count : {uint16{1}, uint16{2}})
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(false);
		TestTrue(TEXT("the Apple fixture decodes"), Access::PostAppleUse(*Worker, Count));
		const FAcNativeGameplayText* Notice = Access::OnlyNotice(*Worker);
		const TCHAR* Expected = Count == 1 ? TEXT("Using the Apple") : TEXT("Using the Apples");
		TestTrue(FString::Printf(TEXT("the type-26 screen notice names the selected stack of %d"), Count),
			Notice && Notice->Text == Expected && Notice->bScreen && Notice->ChatType == 26);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTargetedUseNoticeTest,
	"Mattekar.NativeCore.Gameplay.UseTargetNotice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTargetedUseNoticeTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeUseDoneNoticeTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(false);
	constexpr uint32 Retained = 0x01000000;
	TestTrue(TEXT("the retained target fixture decodes"), Access::TryManaDrain(*Worker, Retained));
	FAcNativeInventoryResult Result{};
	TestTrue(TEXT("draining a retained item is refused"), Worker->TakeInventoryResult(Result));
	TestEqual(TEXT("the refusal is local"), Result.Error, static_cast<uint32>(AC_INVENTORY_ERROR_NATIVE_REJECTED));
	const FAcNativeGameplayText* Notice = Access::OnlyNotice(*Worker);
	TestTrue(TEXT("a retained target gets only the local refusal"),
		Notice && Notice->Text == TEXT("You cannot use that item on this target."));

	Worker = Access::MakeWorker(false);
	TestTrue(TEXT("the valid target fixture decodes"), Access::TryManaDrain(*Worker, 0));
	FAcNativeCraftingPrompt Prompt{};
	uint32 Revision = 0;
	TestTrue(TEXT("a valid drain asks for confirmation"), Worker->CopyCraftingPrompt(Revision, Prompt) && Prompt.bActive);
	Notice = Access::OnlyNotice(*Worker);
	TestTrue(TEXT("one type-26 screen notice names both items before the reply"),
		Notice && Notice->Text == TEXT("Using the Stone with the Sword") && Notice->bScreen && Notice->ChatType == 26);
	const uint32 BeforeAnswer = Access::NoticeSequence(*Worker);
	Access::AcceptManaDrain(*Worker, Prompt.Generation);
	FAcNativeSessionUpdate Update{};
	TestTrue(TEXT("accepting resumes the use and reaches the offline transport"),
		Worker->Poll(Update) && Update.Error == EAcNativeSessionError::ConnectionLost);
	// The disconnected fixture clears its UI ring, but keeps the publication sequence.
	TestEqual(TEXT("answering does not repeat the announcement"), Access::NoticeSequence(*Worker), BeforeAnswer);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUseWhileCastingTest,
	"Mattekar.NativeCore.Gameplay.UseWhileCasting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeUseWhileCastingTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeUseDoneNoticeTestAccess;
	using Result = EAcNativeGameplayResult;
	const AcCore::FInventoryIntent Use{AcCore::EInventoryIntent::Use, 0x80001234};
	const AcCore::FInventoryIntent Move{AcCore::EInventoryIntent::Move, 0x80001234};
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::EnableRequests(*Worker);
	TestTrue(TEXT("ordinary Use distinguishes a pending cast"), Worker->RequestInventory(Use, 42) == Result::BusyCasting);
	TestTrue(TEXT("inventory moves still report ordinary item contention"),
		Worker->RequestInventory(Move, 42) == Result::Busy);
	TestEqual(TEXT("refused actions do not enter the queue"), Worker->GetGameplayStatus().PendingCommands, 0);
	Access::Deliver(*Worker, 0);
	TestTrue(TEXT("Use can queue after the cast completes"), Worker->RequestInventory(Use, 42) == Result::Queued);
	TestTrue(TEXT("Use blocked by another item action reports ordinary item contention"),
		Worker->RequestInventory(Use, 43) == Result::Busy);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeStalledUseTest,
	"Mattekar.NativeCore.Gameplay.StalledUse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeStalledUseTest::RunTest(const FString& Parameters)
{
	// #6549: a Use whose approach never ends (a barkeeper behind a counter) must not wedge later item actions.
	using Access = FAcNativeUseDoneNoticeTestAccess;
	using Result = EAcNativeGameplayResult;
	const AcCore::FInventoryIntent OtherUse{AcCore::EInventoryIntent::Use, 0x80005678};
	const AcCore::FInventoryIntent Move{AcCore::EInventoryIntent::Move, 0x80005678};

	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(false);
	Access::EnableRequests(*Worker);
	Access::WaitForSentUse(*Worker);
	TestTrue(TEXT("a Use waiting only for its UseDone accepts the next Use"),
		Worker->RequestInventory(OtherUse, 43) == Result::Queued);
	TestTrue(TEXT("the replacement holds the single item route"), Worker->RequestInventory(Move, 44) == Result::Busy);
	Access::ReleaseUse(*Worker);
	FAcNativeInventoryResult Released{};
	TestTrue(TEXT("sending the replacement reports the abandoned Use as sent"), Worker->TakeInventoryResult(Released) &&
		Released.RequestId == 42 && Released.State == AC_INVENTORY_OPERATION_SUCCEEDED);
	TestFalse(TEXT("the abandoned Use no longer waits"), Access::IsUsePending(*Worker));
	TestTrue(TEXT("the route stays held until the replacement settles"), Worker->RequestInventory(Move, 45) == Result::Busy);
	Access::Deliver(*Worker, 0);
	TestTrue(TEXT("a late UseDone with nothing pending does not free a queued route"),
		Worker->RequestInventory(Move, 46) == Result::Busy);

	Worker = Access::MakeWorker(false);
	Access::EnableRequests(*Worker);
	Access::WaitForSentUse(*Worker);
	TestTrue(TEXT("a move is accepted behind the waiting Use too"), Worker->RequestInventory(Move, 43) == Result::Queued);
	Access::Deliver(*Worker, 0);
	TestTrue(TEXT("UseDone before the replacement is sent keeps the route for it"),
		Worker->RequestInventory(Move, 44) == Result::Busy);
	TestTrue(TEXT("the replacement is the queued item action"), Access::SendQueued(*Worker, 5.0));
	FAcNativeInventoryResult Settled{};
	TestTrue(TEXT("the replacement settles on its own request"), Worker->TakeInventoryResult(Settled) &&
		Settled.RequestId == 43);
	TestTrue(TEXT("the route frees once the replacement settles"), Worker->RequestInventory(Move, 47) == Result::Queued);

	Worker = Access::MakeWorker(false);
	Access::EnableRequests(*Worker);
	Access::WaitForSentUse(*Worker);
	TestTrue(TEXT("a move waits behind the stalled Use"), Worker->RequestInventory(Move, 43) == Result::Queued);
	TestTrue(TEXT("sending it releases the Use and settles the move in one step"), Access::SendQueued(*Worker, 5.0));
	FAcNativeInventoryResult First{};
	FAcNativeInventoryResult Second{};
	TestTrue(TEXT("the abandoned Use's completion survives the replacement's"), Worker->TakeInventoryResult(First) &&
		First.RequestId == 42 && First.State == AC_INVENTORY_OPERATION_SUCCEEDED);
	TestTrue(TEXT("then the replacement's own completion drains"), Worker->TakeInventoryResult(Second) &&
		Second.RequestId == 43);
	TestFalse(TEXT("nothing else is left to drain"), Worker->TakeInventoryResult(Second));

	Worker = Access::MakeWorker(false);
	Access::WaitForSentUse(*Worker);
	Access::Expire(*Worker, 25.0);
	FAcNativeInventoryResult TimedOut{};
	TestTrue(TEXT("a stalled Use still times out for its request"), Worker->TakeInventoryResult(TimedOut) &&
		TimedOut.RequestId == 42 && TimedOut.State == AC_INVENTORY_OPERATION_TIMED_OUT);
	TestTrue(TEXT("retail has no timeout message for a direct Use"), Access::Events(*Worker).IsEmpty());

	Worker = Access::MakeWorker(false);
	Access::EnableRequests(*Worker);
	Access::WaitForSentUse(*Worker, 9);
	TestTrue(TEXT("a plugin's Use keeps the route until its reply"), Worker->RequestInventory(OtherUse, 43) == Result::Busy);
	Worker = Access::MakeWorker(false);
	Access::WaitForSentUse(*Worker);
	Access::SetPendingType(*Worker, AcCore::EInventoryActionType::Drop);
	Access::Expire(*Worker, 25.0);
	const FAcNativeGameplayText* Notice = Access::OnlyNotice(*Worker);
	TestTrue(TEXT("other item actions still report an unconfirmed outcome"),
		Notice && Notice->Text == TEXT("The server did not confirm the item action."));
	return true;
}

#endif
