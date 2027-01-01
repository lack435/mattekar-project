#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeAppraisalPacer.h"
#include "AcNativeSessionWorker.h"
#include "AcNativeStageFourTestAccess.h"
#include "Misc/AutomationTest.h"

namespace AcNativeAppraisalPacerTestHelpers
{
	constexpr double Interval = AcCore::ClassicGdlClientRules.AppraisalInterval;

	struct FSentEntry
	{
		uint32 ObjectId = 0;
		bool bIsRetry = false;
	};

	TOptional<FSentEntry> PumpOne(FAcNativeAppraisalPacer& Pacer, double Now, double Spacing = Interval)
	{
		TOptional<FAcNativeAppraisalPacer::FNextRequest> Next = Pacer.TakeNext(Now, Spacing);
		if (!Next)
		{
			return {};
		}
		Pacer.NoteSent(*Next, Now);
		return FSentEntry{Next->ObjectId, Next->bIsRetry};
	}

	uint32 PumpId(FAcNativeAppraisalPacer& Pacer, double Now, double Spacing = Interval)
	{
		const TOptional<FSentEntry> Sent = PumpOne(Pacer, Now, Spacing);
		return Sent ? Sent->ObjectId : 0u;
	}

	bool ReadAppraiseObjectId(FSocket& Peer, uint32& OutObjectId)
	{
		uint8 Datagram[512]{};
		int32 Read = 0;
		if (!Peer.Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(200)) ||
			!Peer.Recv(Datagram, sizeof(Datagram), Read) || Read < 16)
		{
			return false;
		}
		uint32 Words[4]{};
		FMemory::Memcpy(Words, Datagram + Read - sizeof(Words), sizeof(Words));
		if (Words[0] != 0xF7B1u || Words[2] != 0x00C8u)
		{
			return false;
		}
		OutObjectId = Words[3];
		return true;
	}
}

template <>
struct TAcNativeSessionWorkerTestAccess<struct FAcNativeAppraisalPacerTestTag>
{
	static void EnableClassicGdl(FAcNativeSessionWorker& Worker)
	{
		Worker.ApplyClassicGdlRules();
	}

	static EAcNativeGameplayResult RequestAppraiseAt(FAcNativeSessionWorker& Worker, uint32 ObjectId,
		bool bBackground, bool bHover, double Now)
	{
		return Worker.RequestAppraiseAt(ObjectId, bBackground, false, bHover, Now);
	}

	static bool SubmitPluginAppraise(FAcNativeSessionWorker& Worker, uint32 ObjectId, double Now)
	{
		return Worker.SubmitPluginAppraise(ObjectId, Now);
	}

	static EAcNativeGameplayResult RequestModAppraiseAt(FAcNativeSessionWorker& Worker, uint32 ObjectId, double Now)
	{
		return Worker.RequestAppraiseAt(ObjectId, true, false, false, Now, /*bMod=*/true);
	}

	static void PumpGameplayAt(FAcNativeSessionWorker& Worker, double Now)
	{
		Worker.PumpGameplay(Now);
	}

	static void PumpAppraisalsAt(FAcNativeSessionWorker& Worker, double Now)
	{
		Worker.PumpAppraisals(Now);
	}

	static void ResetCharacter(FAcNativeSessionWorker& Worker)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.ResetCharacterLocked();
	}

	static void DisconnectTransport(FAcNativeSessionWorker& Worker)
	{
		Worker.Connection = AcCore::FTransportConnection();
	}
};

using FAcNativeAppraisalPacerWorkerAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeAppraisalPacerTestTag>;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAppraisalPacerUnitTest,
	"Mattekar.NativeCore.Gameplay.AppraisalPacer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAppraisalPacerUnitTest::RunTest(const FString&)
{
	using namespace AcNativeAppraisalPacerTestHelpers;
	using Priority = EAcNativeAppraisePriority;

	// 1. Examine right after a background request waits for the spacing, then jumps ahead of other queues.
	{
		FAcNativeAppraisalPacer Pacer;
		TestTrue(TEXT("background item queues"), Pacer.Enqueue(101, Priority::Background, 10.0));
		const TOptional<FSentEntry> First = PumpOne(Pacer, 10.0);
		TestTrue(TEXT("first background item sends immediately"), First && First->ObjectId == 101 && !First->bIsRetry);
		Pacer.NoteAppraisal(101);

		TestTrue(TEXT("background follow-up queues"), Pacer.Enqueue(102, Priority::Background, 10.1));
		TestTrue(TEXT("plugin request queues"), Pacer.Enqueue(103, Priority::Plugin, 10.1));
		TestTrue(TEXT("hover request queues"), Pacer.Enqueue(104, Priority::Hover, 10.1));
		TestTrue(TEXT("player Examine queues"), Pacer.Enqueue(105, Priority::Player, 10.1));
		TestFalse(TEXT("nothing sends before the spacing passes"), PumpOne(Pacer, 10.0 + Interval - 0.01).IsSet());

		const TOptional<FSentEntry> Second = PumpOne(Pacer, 10.0 + Interval);
		TestTrue(TEXT("player Examine goes first once spacing passes"), Second && Second->ObjectId == 105);
		Pacer.NoteAppraisal(105);
		const TOptional<FSentEntry> Third = PumpOne(Pacer, 10.0 + 2.0 * Interval);
		TestTrue(TEXT("hover goes next"), Third && Third->ObjectId == 104);
		Pacer.NoteAppraisal(104);
		const TOptional<FSentEntry> Fourth = PumpOne(Pacer, 10.0 + 3.0 * Interval);
		TestTrue(TEXT("plugin goes ahead of background"), Fourth && Fourth->ObjectId == 103);
		Pacer.NoteAppraisal(103);
		const TOptional<FSentEntry> Fifth = PumpOne(Pacer, 10.0 + 4.0 * Interval);
		TestTrue(TEXT("background sweep goes after plugin"), Fifth && Fifth->ObjectId == 102);
	}

	// 2. Two quick selections: the newest wins and the replaced older one is never sent.
	{
		FAcNativeAppraisalPacer Pacer;
		Pacer.Enqueue(201, Priority::Background, 0.0);
		PumpOne(Pacer, 0.0);
		Pacer.NoteAppraisal(201);

		Pacer.Enqueue(202, Priority::Player, 0.1);
		Pacer.Enqueue(203, Priority::Player, 0.2);
		TestFalse(TEXT("older selection is no longer queued"), Pacer.IsQueued(202));
		TestTrue(TEXT("newest selection is queued"), Pacer.IsQueued(203));
		const TOptional<FSentEntry> Sent = PumpOne(Pacer, Interval);
		TestTrue(TEXT("newest selection goes out"), Sent && Sent->ObjectId == 203);
		Pacer.NoteAppraisal(203);
		TestFalse(TEXT("older selection is never sent"), PumpOne(Pacer, 2.0 * Interval).IsSet());
	}

	// 3. Lost answer for a player Examine is asked once more after ~1 s, ahead of hover/plugin/background.
	{
		FAcNativeAppraisalPacer Pacer;
		Pacer.Enqueue(301, Priority::Player, 1.0);
		const TOptional<FSentEntry> Sent = PumpOne(Pacer, 1.0);
		TestTrue(TEXT("initial player Examine sends"), Sent && Sent->ObjectId == 301 && !Sent->bIsRetry);
		TestFalse(TEXT("no retry before PlayerRetrySeconds"),
			PumpOne(Pacer, 1.0 + FAcNativeAppraisalPacer::PlayerRetrySeconds - 0.05).IsSet());

		Pacer.Enqueue(302, Priority::Hover, 2.0);
		Pacer.Enqueue(303, Priority::Plugin, 2.0);
		Pacer.Enqueue(304, Priority::Background, 2.0);
		const double RetryAt = 1.0 + FAcNativeAppraisalPacer::PlayerRetrySeconds;
		const TOptional<FSentEntry> Retry = PumpOne(Pacer, RetryAt);
		TestTrue(TEXT("lost player Examine retries ahead of hover/plugin/background"),
			Retry && Retry->ObjectId == 301 && Retry->bIsRetry);
		// Still no answer: drain hover/plugin/background and verify no second retry ever happens.
		TestEqual(TEXT("hover follows retry"), PumpId(Pacer, RetryAt + Interval), 302u);
		TestEqual(TEXT("plugin follows hover"), PumpId(Pacer, RetryAt + 2.0 * Interval), 303u);
		TestEqual(TEXT("background follows plugin"), PumpId(Pacer, RetryAt + 3.0 * Interval), 304u);
		TestFalse(TEXT("lost Examine is never retried a second time"),
			PumpOne(Pacer, RetryAt + 10.0).IsSet());

		// Answered Examine never retries.
		FAcNativeAppraisalPacer AnsweredPacer;
		AnsweredPacer.Enqueue(305, Priority::Player, 5.0);
		PumpOne(AnsweredPacer, 5.0);
		AnsweredPacer.NoteAppraisal(305);
		TestFalse(TEXT("answered Examine does not retry"),
			PumpOne(AnsweredPacer, 5.0 + FAcNativeAppraisalPacer::PlayerRetrySeconds + 1.0).IsSet());
	}

	// 4. Plugin burst vs background fairness: plugins lead, background still gets a turn after PluginFairnessStreak.
	{
		FAcNativeAppraisalPacer Pacer;
		for (uint32 Id = 401; Id <= 406; ++Id)
		{
			TestTrue(TEXT("plugin item queues"), Pacer.Enqueue(Id, Priority::Plugin, 0.0));
		}
		TestTrue(TEXT("background item queues"), Pacer.Enqueue(499, Priority::Background, 0.0));
		TArray<uint32> Order;
		double Now = 0.0;
		for (int32 Step = 0; Step < 7; ++Step)
		{
			const TOptional<FSentEntry> Sent = PumpOne(Pacer, Now);
			if (Sent)
			{
				Order.Add(Sent->ObjectId);
				Pacer.NoteAppraisal(Sent->ObjectId);
			}
			Now += Interval;
		}
		const TArray<uint32> Expected = {401, 402, 403, 499, 404, 405, 406};
		TestEqual(TEXT("background gets a fairness turn during a plugin pack burst"), Order, Expected);
	}

	// 5. Deduplication: waiting and in-flight requests collapse so one wire send serves all callers.
	{
		FAcNativeAppraisalPacer Pacer;
		Pacer.Enqueue(501, Priority::Background, 0.0);
		PumpOne(Pacer, 0.0);
		// 501 is still in flight (unanswered): background and player requests for 501 do not send a second copy.
		TestTrue(TEXT("duplicate background request collapses"), Pacer.Enqueue(501, Priority::Background, 0.1));
		TestTrue(TEXT("player request for in-flight object collapses and arms retry"),
			Pacer.Enqueue(501, Priority::Player, 0.1));
		TestFalse(TEXT("no duplicate queued"), Pacer.IsQueued(501));
		double SentAt = -1.0;
		TestTrue(TEXT("FindSent reports the in-flight send that serves the player"),
			Pacer.FindSent(501, 0.1, SentAt) && FMath::IsNearlyEqual(SentAt, 0.0, 1e-6));
		TestFalse(TEXT("no duplicate goes out at spacing"), PumpOne(Pacer, Interval).IsSet());
		// If the in-flight send goes unanswered, the armed player retry fires once.
		const TOptional<FSentEntry> Retry = PumpOne(Pacer, FAcNativeAppraisalPacer::PlayerRetrySeconds);
		TestTrue(TEXT("armed retry fires if the deduplicated in-flight request was lost"),
			Retry && Retry->ObjectId == 501 && Retry->bIsRetry);
		Pacer.NoteAppraisal(501);

		// Once answered, a fresh request for the same object IS queued again (refresh).
		TestTrue(TEXT("answered object can be requested again"), Pacer.Enqueue(501, Priority::Player, 2.0));
		TestTrue(TEXT("fresh refresh is queued"), Pacer.IsQueued(501));
		TestEqual(TEXT("fresh refresh sends"), PumpId(Pacer, 2.0 + Interval), 501u);

		// Promotion from plugin/background to player drops the lower-priority duplicate.
		Pacer.Enqueue(502, Priority::Plugin, 3.0);
		Pacer.Enqueue(502, Priority::Player, 3.0);
		TestEqual(TEXT("promoted item goes at player priority"), PumpId(Pacer, 3.0 + Interval), 502u);
		Pacer.NoteAppraisal(502);
		TestFalse(TEXT("no duplicate left behind in plugin queue"), PumpOne(Pacer, 3.0 + 2.0 * Interval).IsSet());
	}

	// 6. Bounded plugin queue and Reset clearing everything stale.
	{
		FAcNativeAppraisalPacer Pacer;
		for (uint32 Index = 0; Index < static_cast<uint32>(FAcNativeAppraisalPacer::MaxPluginQueue); ++Index)
		{
			TestTrue(TEXT("plugin queue accepts up to cap"), Pacer.Enqueue(600u + Index, Priority::Plugin, 0.0));
		}
		TestFalse(TEXT("plugin queue refuses past cap"),
			Pacer.Enqueue(600u + static_cast<uint32>(FAcNativeAppraisalPacer::MaxPluginQueue), Priority::Plugin, 0.0));
		Pacer.Enqueue(700, Priority::Player, 0.0);
		Pacer.Enqueue(701, Priority::Hover, 0.0);
		Pacer.Enqueue(702, Priority::Background, 0.0);
		Pacer.Reset();
		TestFalse(TEXT("Reset clears pending work"), Pacer.HasPendingWork());
		TestFalse(TEXT("Reset sends nothing stale"), PumpOne(Pacer, 10.0).IsSet());
	}

	// 7. #9834: multiple unanswered in-flight sends all deduplicate and answer FindSent within PlayerRetrySeconds.
	{
		FAcNativeAppraisalPacer Pacer;
		Pacer.Enqueue(801, Priority::Plugin, 0.0);
		Pacer.Enqueue(802, Priority::Plugin, 0.0);
		TestEqual(TEXT("first plugin sends at 0.0"), PumpId(Pacer, 0.0), 801u);
		TestEqual(TEXT("second plugin sends at 0.6"), PumpId(Pacer, Interval), 802u);

		// At 0.7 (< 1.1s after 801 went out), 801 is still in flight unanswered even though 802 went out after it.
		TestTrue(TEXT("duplicate plugin request for earlier in-flight 801 collapses"),
			Pacer.Enqueue(801, Priority::Plugin, Interval + 0.1));
		TestFalse(TEXT("earlier in-flight 801 is not re-queued"), Pacer.IsQueued(801));
		double SentAt = -1.0;
		TestTrue(TEXT("FindSent still reports earlier unanswered 801"),
			Pacer.FindSent(801, Interval + 0.1, SentAt) && FMath::IsNearlyEqual(SentAt, 0.0, 1e-6));

		// A player Examine for 801 collapses and arms retry anchored to 801's original send time (0.0).
		TestTrue(TEXT("player Examine for earlier in-flight 801 collapses"),
			Pacer.Enqueue(801, Priority::Player, Interval + 0.15));
		TestFalse(TEXT("player Examine for earlier in-flight 801 does not queue duplicate"), Pacer.IsQueued(801));
		const TOptional<FSentEntry> Retry = PumpOne(Pacer, FAcNativeAppraisalPacer::PlayerRetrySeconds + 0.1);
		TestTrue(TEXT("armed retry fires for earlier unanswered 801"),
			Retry && Retry->ObjectId == 801 && Retry->bIsRetry);

		// Answering 801 allows a fresh refresh while 802 remains unanswered.
		Pacer.NoteAppraisal(801);
		TestTrue(TEXT("answered 801 can queue again"), Pacer.Enqueue(801, Priority::Plugin, 1.3));
		TestTrue(TEXT("answered 801 is queued"), Pacer.IsQueued(801));
		TestTrue(TEXT("still-unanswered 802 still deduplicates within retry window"),
			Pacer.Enqueue(802, Priority::Plugin, 1.3));
		TestFalse(TEXT("still-unanswered 802 is not re-queued"), Pacer.IsQueued(802));
	}

	// 8. #9834: BeginSend + FinishSend deduplicates mid-send upgrades, paces failed retries, and ignores Reset completions.
	{
		FAcNativeAppraisalPacer Pacer;
		Pacer.Enqueue(901, Priority::Plugin, 0.0);
		uint64 Gen = 0;
		const TOptional<FAcNativeAppraisalPacer::FNextRequest> Claimed = Pacer.BeginSend(0.0, Interval, &Gen);
		TestTrue(TEXT("BeginSend claims queued plugin"), Claimed && Claimed->ObjectId == 901);
		TestTrue(TEXT("BeginSend keeps item Pending until FinishSend"), Pacer.IsQueued(901));
		double SentAt = -1.0;
		TestFalse(TEXT("unconfirmed BeginSend is not reported Sent"), Pacer.FindSent(901, 0.0, SentAt));

		// A same-object Player request during the send upgrades the in-flight send in place without queuing a duplicate.
		TestTrue(TEXT("mid-send Player upgrade deduplicates"), Pacer.Enqueue(901, Priority::Player, 0.05));
		Pacer.FinishSend(true, 0.0, Interval, Gen);
		TestFalse(TEXT("no duplicate left queued after upgraded FinishSend"), Pacer.IsQueued(901));
		TestTrue(TEXT("upgraded FinishSend records Sent"), Pacer.FindSent(901, 0.0, SentAt) && FMath::IsNearlyEqual(SentAt, 0.0, 1e-6));
		TestFalse(TEXT("no duplicate sends at next spacing"), Pacer.BeginSend(Interval, Interval, &Gen).IsSet());
		const TOptional<FAcNativeAppraisalPacer::FNextRequest> UpgradedRetry =
			Pacer.BeginSend(FAcNativeAppraisalPacer::PlayerRetrySeconds, Interval, &Gen);
		TestTrue(TEXT("mid-send Player upgrade armed single retry"),
			UpgradedRetry && UpgradedRetry->ObjectId == 901 && UpgradedRetry->bIsRetry);
		Pacer.FinishSend(true, FAcNativeAppraisalPacer::PlayerRetrySeconds, Interval, Gen);

		// Reset invalidates an in-flight generation so a late FinishSend does nothing.
		Pacer.Enqueue(902, Priority::Plugin, 2.0);
		const TOptional<FAcNativeAppraisalPacer::FNextRequest> Second = Pacer.BeginSend(2.0, Interval, &Gen);
		TestTrue(TEXT("second BeginSend claims queued plugin"), Second && Second->ObjectId == 902);
		Pacer.Reset();
		Pacer.FinishSend(true, 2.0, Interval, Gen);
		TestFalse(TEXT("stale FinishSend after Reset is ignored"), Pacer.FindSent(902, 2.0, SentAt));

		// Failed send keeps the request Pending and paces its retry by MinIntervalSeconds.
		Pacer.Enqueue(903, Priority::Plugin, 3.0);
		const TOptional<FAcNativeAppraisalPacer::FNextRequest> Third = Pacer.BeginSend(3.0, Interval, &Gen);
		TestTrue(TEXT("third BeginSend claims queued plugin"), Third && Third->ObjectId == 903);
		Pacer.FinishSend(false, 3.0, Interval, Gen);
		TestTrue(TEXT("failed send keeps item Pending"), Pacer.IsQueued(903));
		TestFalse(TEXT("failed send is not reported Sent"), Pacer.FindSent(903, 3.0, SentAt));
		TestTrue(TEXT("failed send sets future wake deadline"),
			FMath::IsNearlyEqual(Pacer.GetNextWakeSeconds(Interval), 3.0 + Interval, 1e-6));
		TestFalse(TEXT("failed send is not retried before backoff"),
			Pacer.BeginSend(3.0 + Interval - 0.05, Interval, &Gen).IsSet());
		const TOptional<FAcNativeAppraisalPacer::FNextRequest> Retried = Pacer.BeginSend(3.0 + Interval, Interval, &Gen);
		TestTrue(TEXT("failed send retries once backoff elapses"), Retried && Retried->ObjectId == 903);
		Pacer.FinishSend(true, 3.0 + Interval, Interval, Gen);
		TestTrue(TEXT("retried send records Sent"),
			Pacer.FindSent(903, 3.0, SentAt) && FMath::IsNearlyEqual(SentAt, 3.0 + Interval, 1e-6));
	}

	return true;
}

#if PLATFORM_WINDOWS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAppraisalPacerWorkerTest,
	"Mattekar.NativeCore.Gameplay.AppraisalPacerWorker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAppraisalPacerWorkerTest::RunTest(const FString&)
{
	using namespace AcNativeAppraisalPacerTestHelpers;
	using Route = FAcNativeRouteTestAccess;
	using Access = FAcNativeAppraisalPacerWorkerAccess;

	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	// 1. ACE / modern GDLE (AppraisalInterval == 0): every request goes out immediately in the same frame and order.
	{
		FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("ACE appraisal peer"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetIp(0x7F000001u);
		Address->SetPort(0);
		if (!TestTrue(TEXT("ACE loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
		{
			return false;
		}
		Peer->GetAddress(*Address);
		const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		TUniquePtr<FAcNativeSessionWorker> Worker = Route::MakeWorker();
		if (!TestTrue(TEXT("ACE worker connects"),
			Route::ConnectDecalAppraisal(*Worker, *Destination, static_cast<uint16>(Address->GetPort()))))
		{
			return false;
		}
		Route::IdentifyPlayer(*Worker);
		Route::NoHouseReply(*Worker);
		TestEqual(TEXT("ACE has zero appraisal spacing"), Worker->GetClientRules().AppraisalInterval, 0.0);

		TestTrue(TEXT("ACE queues background 1"),
			Access::RequestAppraiseAt(*Worker, 0x80000101u, true, false, 10.0) == EAcNativeGameplayResult::Queued);
		TestTrue(TEXT("ACE queues player 2"),
			Access::RequestAppraiseAt(*Worker, 0x80000102u, false, false, 10.0) == EAcNativeGameplayResult::Queued);
		Access::PumpGameplayAt(*Worker, 10.0);
		Access::PumpGameplayAt(*Worker, 10.0);
		TestTrue(TEXT("ACE plugin sends immediately"), Access::SubmitPluginAppraise(*Worker, 0x80000103u, 10.0));

		TArray<uint32> Received;
		uint32 Id = 0;
		while (ReadAppraiseObjectId(*Peer, Id))
		{
			Received.Add(Id);
		}
		const TArray<uint32> Expected = {0x80000101u, 0x80000102u, 0x80000103u};
		TestEqual(TEXT("ACE sends all requests in the same frame and exact order"), Received, Expected);
	}

	// 2. Classic GDL (AppraisalInterval == 0.6): paced across UI, hover, background and plugins, with dispatch state
	//    and clean character reset.
	{
		FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Classic GDL appraisal peer"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetIp(0x7F000001u);
		Address->SetPort(0);
		if (!TestTrue(TEXT("Classic GDL loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
		{
			return false;
		}
		Peer->GetAddress(*Address);
		const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		TUniquePtr<FAcNativeSessionWorker> Worker = Route::MakeWorker();
		if (!TestTrue(TEXT("Classic GDL worker connects"),
			Route::ConnectDecalAppraisal(*Worker, *Destination, static_cast<uint16>(Address->GetPort()))))
		{
			return false;
		}
		Route::IdentifyPlayer(*Worker);
		Route::NoHouseReply(*Worker);
		Access::EnableClassicGdl(*Worker);
		TestTrue(TEXT("Classic GDL has >0.5s appraisal spacing"), Worker->GetClientRules().AppraisalInterval > 0.5);

		// Background sweep goes out at t = 100.0.
		TestTrue(TEXT("sweep queues"),
			Access::RequestAppraiseAt(*Worker, 0x80000201u, true, false, 100.0) == EAcNativeGameplayResult::Queued);
		double SentAt = 0.0;
		TestEqual(TEXT("sweep is Pending before pump"),
			Worker->GetAppraisalDispatch(0x80000201u, 100.0, SentAt), EAcNativeAppraisalDispatch::Pending);
		Access::PumpGameplayAt(*Worker, 100.0);
		uint32 Id = 0;
		TestTrue(TEXT("sweep goes on the wire"), ReadAppraiseObjectId(*Peer, Id) && Id == 0x80000201u);
		TestEqual(TEXT("sweep reports Sent at 100.0"),
			Worker->GetAppraisalDispatch(0x80000201u, 100.0, SentAt), EAcNativeAppraisalDispatch::Sent);
		TestEqual(TEXT("sweep sent timestamp matches wire send"), SentAt, 100.0);

		// Two quick selections + a plugin request during the cooldown: newest selection wins at 100.6, plugin at 101.2.
		TestTrue(TEXT("first selection queues"),
			Access::RequestAppraiseAt(*Worker, 0x80000202u, false, false, 100.1) == EAcNativeGameplayResult::Queued);
		TestTrue(TEXT("second selection replaces first"),
			Access::RequestAppraiseAt(*Worker, 0x80000203u, false, false, 100.2) == EAcNativeGameplayResult::Queued);
		TestTrue(TEXT("plugin queues"), Access::SubmitPluginAppraise(*Worker, 0x80000204u, 100.2));

		Access::PumpGameplayAt(*Worker, 100.5);
		uint32 PendingBytes = 0;
		TestFalse(TEXT("nothing goes out before 0.6s"), Peer->HasPendingData(PendingBytes));
		TestEqual(TEXT("newest selection is still Pending at 100.5"),
			Worker->GetAppraisalDispatch(0x80000203u, 100.2, SentAt), EAcNativeAppraisalDispatch::Pending);

		Access::PumpGameplayAt(*Worker, 100.0 + Interval);
		TestTrue(TEXT("newest selection goes out at 100.6"), ReadAppraiseObjectId(*Peer, Id) && Id == 0x80000203u);
		TestEqual(TEXT("newest selection reports Sent at 100.6"),
			Worker->GetAppraisalDispatch(0x80000203u, 100.2, SentAt), EAcNativeAppraisalDispatch::Sent);
		TestEqual(TEXT("dispatch timestamp is real send time"), SentAt, 100.0 + Interval);

		// Answer 0x80000203 so it does not retry, then plugin goes at 101.2.
		Route::Inbound(*Worker, {0xF7B0, Route::Player, 9, 0x00C9, 0x80000203u, 1, 0});
		Access::PumpGameplayAt(*Worker, 100.0 + 2.0 * Interval);
		TestTrue(TEXT("plugin goes out at 101.2"), ReadAppraiseObjectId(*Peer, Id) && Id == 0x80000204u);

		// #10582: RequestModAppraiseAt uses Plugin priority (behind Player) and leaves player/admin timestamps untouched.
		const double LastPlayerBefore = Worker->GetLastPlayerCommandSeconds();
		const double LastAdminBefore = Worker->GetLastAdminTargetSeconds();
		TestEqual(TEXT("mod appraise queues on Classic GDL"),
			Access::RequestModAppraiseAt(*Worker, 0x80000206u, 101.3), EAcNativeGameplayResult::Queued);
		TestEqual(TEXT("mod appraise leaves player command timestamp untouched"),
			Worker->GetLastPlayerCommandSeconds(), LastPlayerBefore);
		TestEqual(TEXT("mod appraise leaves admin target timestamp untouched"),
			Worker->GetLastAdminTargetSeconds(), LastAdminBefore);
		TestEqual(TEXT("player examine queues ahead of mod appraise"),
			Access::RequestAppraiseAt(*Worker, 0x80000207u, false, false, 101.4), EAcNativeGameplayResult::Queued);
		Access::PumpGameplayAt(*Worker, 100.0 + 3.0 * Interval);
		TestTrue(TEXT("player examine beats mod appraise on Classic GDL"),
			ReadAppraiseObjectId(*Peer, Id) && Id == 0x80000207u);
		Route::Inbound(*Worker, {0xF7B0, Route::Player, 10, 0x00C9, 0x80000207u, 1, 0});
		Access::PumpGameplayAt(*Worker, 100.0 + 4.0 * Interval);
		TestTrue(TEXT("mod appraise goes out on next slot"),
			ReadAppraiseObjectId(*Peer, Id) && Id == 0x80000206u);

		// Queue another item then reset character (logoff / character switch): nothing stale goes out.
		TestTrue(TEXT("item queued before logoff"),
			Access::RequestAppraiseAt(*Worker, 0x80000205u, false, false, 102.0) == EAcNativeGameplayResult::Queued);
		TestEqual(TEXT("queued item is Pending before reset"),
			Worker->GetAppraisalDispatch(0x80000205u, 102.0, SentAt), EAcNativeAppraisalDispatch::Pending);
		Access::ResetCharacter(*Worker);
		TestEqual(TEXT("queued item is cleared by reset"),
			Worker->GetAppraisalDispatch(0x80000205u, 102.0, SentAt), EAcNativeAppraisalDispatch::None);
		Access::PumpAppraisalsAt(*Worker, 105.0);
		TestEqual(TEXT("no GameAction sequence advances after character reset"), Route::LastActionSequence(*Worker), 0u);
		TestFalse(TEXT("no stale appraisal datagram goes out after character reset"), ReadAppraiseObjectId(*Peer, Id));
	}

	// 3. #9834: when SendAppraise fails (no connected socket), PumpAppraisals leaves the request Pending rather than Sent.
	{
		FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Failed send appraisal peer"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetIp(0x7F000001u);
		Address->SetPort(0);
		if (!TestTrue(TEXT("failed-send peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
		{
			return false;
		}
		Peer->GetAddress(*Address);
		const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		TUniquePtr<FAcNativeSessionWorker> Worker = Route::MakeWorker();
		if (!TestTrue(TEXT("failed-send worker connects"),
			Route::ConnectDecalAppraisal(*Worker, *Destination, static_cast<uint16>(Address->GetPort()))))
		{
			return false;
		}
		Route::IdentifyPlayer(*Worker);
		Route::NoHouseReply(*Worker);
		Access::EnableClassicGdl(*Worker);
		Access::DisconnectTransport(*Worker);

		TestTrue(TEXT("plugin request queues before send failure"), Access::SubmitPluginAppraise(*Worker, 0x80000301u, 200.0));
		double SentAt = 0.0;
		TestNotEqual(TEXT("failed send never falsely reports Sent"),
			Worker->GetAppraisalDispatch(0x80000301u, 200.0, SentAt), EAcNativeAppraisalDispatch::Sent);
		TestEqual(TEXT("no GameAction sequence advances on failed send"), Route::LastActionSequence(*Worker), 0u);
		uint32 Id = 0;
		TestFalse(TEXT("no datagram went out on failed send"), ReadAppraiseObjectId(*Peer, Id));
	}

	return true;
}
#endif // PLATFORM_WINDOWS

#endif // WITH_DEV_AUTOMATION_TESTS
