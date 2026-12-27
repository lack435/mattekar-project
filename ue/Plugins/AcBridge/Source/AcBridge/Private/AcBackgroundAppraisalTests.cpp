// ADR 0046 P3-14b: the Inventory's background appraisal queue -- what it takes first, what it waits
// for, how it follows the bridge's ack and the answer, and when a hovered wielded item's mana is
// appraised again.

#include "AcBackgroundAppraisal.h"
#include "AcInventoryTestAccess.h"
#include "AcUiInventoryModel.h"
#include "ac_bridge_protocol.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace AcBackgroundAppraisalTest
{
	constexpr int64 Player = 0x50000001;
	constexpr int64 Sword = 0x80000001;      // wielded, melee slot
	constexpr int64 Wand = 0x80000002;       // wielded, holds mana
	constexpr int64 Axe = 0x80000003;        // main pack; would replace the sword
	constexpr int64 Sack = 0x80000004;       // a side pack
	constexpr int64 Bread = 0x80000005;      // main pack
	constexpr int64 Gem = 0x80000006;        // inside the sack
	constexpr int64 MeleeSlot = 0x100000;
	constexpr int64 CasterSlot = 0x1000000;

	FAcUiInventoryItem MakeItem(int64 Iid, int64 Parent, int32 Ordinal, bool bWielded = false,
		int64 Valid = 0, int64 Current = 0)
	{
		FAcUiInventoryItem Item;
		Item.Iid = Iid;
		Item.ParentIid = Parent;
		Item.Ordinal = Ordinal;
		Item.bWielded = bWielded;
		Item.ValidWieldLocations = Valid;
		Item.CurrentWieldLocation = Current;
		return Item;
	}

	UAcUiInventoryModel* MakeModel()
	{
		UAcUiInventoryModel* Model = NewObject<UAcUiInventoryModel>();
		TArray<FAcUiInventoryItem> Items;
		Items.Add(MakeItem(Sword, Player, 0, true, MeleeSlot, MeleeSlot));
		Items.Add(MakeItem(Wand, Player, 1, true, CasterSlot, CasterSlot));
		Items.Add(MakeItem(Axe, Player, 2, false, MeleeSlot, 0));
		Items.Add(MakeItem(Sack, Player, 0));
		Items.Add(MakeItem(Bread, Player, 3));
		Items.Add(MakeItem(Gem, Sack, 0));
		Model->ReplaceSnapshot(true, true, 0, 1, 1, static_cast<uint32>(Player), 1,
			0, 1000, 0, 100, 6, 102, 7, 6, 2, 6, MoveTemp(Items));
		return Model;
	}

	/** An appraisal answered at Seconds (the domain stamps LastRefreshedSeconds from world time). */
	void MarkAppraised(UAcUiInventoryModel& Model, int64 Iid, float Seconds, int32 MaxMana = 0)
	{
		FAcUiInventoryDetail Detail;
		Detail.Iid = Iid;
		Detail.PlayerEpoch = 1;
		Detail.AppraisalState = EAcUiInventoryDetailState::Known;
		Detail.State = EAcUiInventoryDetailState::Known;
		Detail.LastRefreshedSeconds = Seconds;
		if (MaxMana > 0)
		{
			Detail.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
			Detail.Values[AC_ITEM_DETAIL_VALUE_CURRENT_MANA] = MaxMana / 2;
			Detail.Values[AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA] = MaxMana;
			Detail.ValuePresentMask = (1 << AC_ITEM_DETAIL_VALUE_CURRENT_MANA) |
				(1 << AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA);
		}
		Model.SetItemDetail(Detail);
	}

	FAcBackgroundAppraisalGate OpenGate()
	{
		FAcBackgroundAppraisalGate Gate;
		Gate.bSnapshotComplete = true;
		return Gate;
	}

	/** A window that shows owned items is up (the Inventory): the queue may sweep them (#4783). */
	FAcBackgroundAppraisalFocus ShownFocus()
	{
		FAcBackgroundAppraisalFocus Focus;
		Focus.bItemWindowShown = true;
		return Focus;
	}

	/** Pick, send, ack and answer one appraisal at Now; returns the item it was for. */
	int64 Cycle(FAcBackgroundAppraisalQueue& Queue, UAcUiInventoryModel& Model,
		const FAcBackgroundAppraisalFocus& Focus, double Now, uint32 Seq)
	{
		int64 Iid = 0;
		if (Queue.Next(Model, OpenGate(), Focus, Now, Iid) != EAcBackgroundAppraisalHold::None || Iid == 0)
		{
			return 0;
		}
		Queue.NoteSent(Iid, Seq, Now);
		Queue.NoteAck(Seq, AC_APPRAISAL_ACK_SENT, Now);
		MarkAppraised(Model, Iid, static_cast<float>(Now));
		Queue.NoteAppraisal(Iid, Now);
		return Iid;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalOrderTest,
	"Mattekar.Inventory.BackgroundAppraisal.Order",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus = ShownFocus();
	Focus.SelectedIid = Axe;
	Focus.OpenPackIid = Sack;

	// The hovered item goes first, once the hover delay has passed; before that the selected item
	// does. Leaving before it goes cancels it.
	Queue.SetHovered(Bread, 10.0);
	int64 Iid = 0;
	Queue.Next(*Model, OpenGate(), Focus, 10.1, Iid);
	TestEqual(TEXT("before the hover delay the selected item goes"), Iid, Axe);
	Queue.ClearHovered(Bread);
	Queue.SetHovered(Bread, 10.0);
	Queue.Next(*Model, OpenGate(), Focus, 10.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("the hovered item goes first after the delay"), Iid, Bread);
	Queue.ClearHovered(Bread);

	// Then: the selected item, the equipped item it would replace, the open pack, the rest in
	// snapshot order. Each waits out the spacing after the one before.
	double Now = 20.0;
	TArray<int64> Order;
	for (uint32 Seq = 1u; Seq <= 8u; ++Seq)
	{
		const int64 Next = Cycle(Queue, *Model, Focus, Now, Seq);
		if (Next == 0)
		{
			break;
		}
		Order.Add(Next);
		int64 Early = 0;
		TestEqual(TEXT("the next waits out the spacing"),
			Queue.Next(*Model, OpenGate(), Focus, Now + 0.1, Early), EAcBackgroundAppraisalHold::Pacing);
		Now += FAcBackgroundAppraisalQueue::SpacingSeconds;
	}
	const TArray<int64> Expected = {Axe, Sword, Gem, Wand, Sack, Bread};
	TestEqual(TEXT("selected, what it would replace, the open pack, then the rest"), Order, Expected);

	// A Known item is not asked again; with nothing left, the queue looks again after the spacing.
	Now += FAcBackgroundAppraisalQueue::SpacingSeconds;
	TestEqual(TEXT("the queue is free"), Queue.Next(*Model, OpenGate(), Focus, Now, Iid),
		EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("nothing left to appraise"), Iid, static_cast<int64>(0));
	TestEqual(TEXT("an idle queue does not rescan every frame"),
		Queue.Next(*Model, OpenGate(), Focus, Now + 0.1, Iid), EAcBackgroundAppraisalHold::Pacing);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalYieldTest,
	"Mattekar.Inventory.BackgroundAppraisal.Yields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalYieldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	FAcBackgroundAppraisalQueue Queue;
	const FAcBackgroundAppraisalFocus Focus = ShownFocus();
	int64 Iid = 0;

	FAcBackgroundAppraisalGate Gate = OpenGate();
	Gate.bSnapshotComplete = false;
	TestEqual(TEXT("an incomplete snapshot holds it"), Queue.Next(*Model, Gate, Focus, 1.0, Iid),
		EAcBackgroundAppraisalHold::IncompleteSnapshot);
	Gate = OpenGate();
	Gate.bInputDisabled = true;
	TestEqual(TEXT("disabled input holds it"), Queue.Next(*Model, Gate, Focus, 1.0, Iid),
		EAcBackgroundAppraisalHold::InputDisabled);
	Gate = OpenGate();
	Gate.bOperationPending = true;
	TestEqual(TEXT("a pending operation holds it"), Queue.Next(*Model, Gate, Focus, 1.0, Iid),
		EAcBackgroundAppraisalHold::OperationPending);
	Gate = OpenGate();
	Gate.SecondsSincePlayerCommand = FAcBackgroundAppraisalQueue::PlayerCommandYieldSeconds - 0.1;
	TestEqual(TEXT("a command moments ago holds it"), Queue.Next(*Model, Gate, Focus, 1.0, Iid),
		EAcBackgroundAppraisalHold::PlayerCommand);
	TestEqual(TEXT("nothing is picked while held"), Iid, static_cast<int64>(0));
	// The hovered item waits for the gate too.
	Queue.SetHovered(Bread, 0.0);
	TestEqual(TEXT("the hovered item waits for the player"), Queue.Next(*Model, Gate, Focus, 1.0, Iid),
		EAcBackgroundAppraisalHold::PlayerCommand);

	Gate.SecondsSincePlayerCommand = FAcBackgroundAppraisalQueue::PlayerCommandYieldSeconds;
	Gate.SecondsSinceAdminTargetUse = FAcBackgroundAppraisalQueue::AdminTargetHoldSeconds - 0.1;
	Queue.ClearHovered(Bread);
	TestEqual(TEXT("an admin command's target holds the sweep"), Queue.Next(*Model, Gate, Focus, 1.0, Iid),
		EAcBackgroundAppraisalHold::AdminTarget);
	TestEqual(TEXT("nothing is swept while the target is held"), Iid, static_cast<int64>(0));
	// #7349: a hovered item with no appraisal goes anyway (the loot an @ciloot just made).
	Queue.SetHovered(Bread, 0.0);
	TestEqual(TEXT("hover start time is recorded"), Queue.GetHoverSinceSeconds(), 0.0);
	TestEqual(TEXT("a hovered unappraised item goes through the admin hold"),
		Queue.Next(*Model, Gate, Focus, 1.0, Iid), EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("the hovered item"), Iid, Bread);
	// Its refreshes and the equipped items it would replace wait for the hold.
	MarkAppraised(*Model, Wand, 0.0f, 100);
	Queue.SetHovered(Wand, 5.0);
	TestEqual(TEXT("a new hover updates the hover start time"), Queue.GetHoverSinceSeconds(), 5.0);
	TestEqual(TEXT("a hovered wielded item's mana refresh waits for the admin hold"),
		Queue.Next(*Model, Gate, Focus, 10.0, Iid), EAcBackgroundAppraisalHold::AdminTarget);
	MarkAppraised(*Model, Axe, 0.0f);
	Queue.SetHovered(Axe, 0.0);
	TestEqual(TEXT("the equipped item a hovered item would replace waits for the admin hold"),
		Queue.Next(*Model, Gate, Focus, 10.0, Iid), EAcBackgroundAppraisalHold::AdminTarget);
	Gate.SecondsSinceAdminTargetUse = FAcBackgroundAppraisalQueue::AdminTargetHoldSeconds;
	TestEqual(TEXT("then it goes"), Queue.Next(*Model, Gate, Focus, 10.0, Iid), EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("the item the hovered one would replace"), Iid, Sword);
	Queue.NoteSent(Iid, 5u, 10.0);
	TestTrue(TEXT("in flight"), Queue.IsInFlight(Sword));
	TestEqual(TEXT("one at a time"), Queue.Next(*Model, OpenGate(), Focus, 10.1, Iid),
		EAcBackgroundAppraisalHold::InFlight);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalAckTest,
	"Mattekar.Inventory.BackgroundAppraisal.AckAndAnswer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalAckTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus = ShownFocus();
	Focus.SelectedIid = Bread;
	int64 Iid = 0;

	// Sent and acknowledged: it waits for the answer, which completes it.
	Queue.Next(*Model, OpenGate(), Focus, 0.0, Iid);
	Queue.NoteSent(Bread, 7u, 0.0);
	TestEqual(TEXT("the ack is awaited"), Queue.GetAwaitedAckSeq(), 7u);
	Queue.NoteAck(6u, AC_APPRAISAL_ACK_SENT, 0.1);
	TestEqual(TEXT("an ack for another request is ignored"), Queue.GetAwaitedAckSeq(), 7u);
	Queue.NoteAck(7u, AC_APPRAISAL_ACK_SENT, 0.1);
	TestEqual(TEXT("acknowledged, the answer is awaited"), Queue.GetAwaitedAckSeq(), 0u);
	TestTrue(TEXT("still in flight until it is answered"), Queue.IsInFlight(Bread));
	Queue.Tick(0.1 + FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds - 0.01);
	TestTrue(TEXT("the answer has time to arrive"), Queue.IsInFlight(Bread));
	MarkAppraised(*Model, Bread, 0.5f);
	Queue.NoteAppraisal(Bread, 0.5);
	TestFalse(TEXT("the answer completes it"), Queue.IsInFlight(Bread));

	// An ack that never comes, and an answer that never comes, each count against the item; after
	// MaxAttempts it is given up for a while (#7488), or until an explicit Inspect of it.
	Focus.SelectedIid = Axe;
	double Now = 10.0;
	for (int32 Attempt = 0; Attempt < FAcBackgroundAppraisalQueue::MaxAttempts; ++Attempt)
	{
		Queue.Next(*Model, OpenGate(), Focus, Now, Iid);
		TestEqual(TEXT("the selected item is tried"), Iid, Axe);
		Queue.NoteSent(Iid, 20u + Attempt, Now);
		if (Attempt == 0)
		{
			Queue.Tick(Now + FAcBackgroundAppraisalQueue::AckTimeoutSeconds);
		}
		else
		{
			Queue.NoteAck(20u + Attempt, AC_APPRAISAL_ACK_SENT, Now);
			Queue.Tick(Now + FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds);
		}
		TestFalse(TEXT("an overdue request is given up"), Queue.IsInFlight(Axe));
		Now += 10.0;
	}
	Queue.Next(*Model, OpenGate(), Focus, Now, Iid);
	TestNotEqual(TEXT("an item that never answers is left alone"), Iid, Axe);
	// #7488: an Inspect of another item retries only that one.
	Queue.ForgetUnanswered(Bread);
	TestTrue(TEXT("an Inspect of another item leaves it given up"), Queue.IsGivenUp(Axe, Now));
	Queue.ForgetUnanswered(Axe);
	Queue.Next(*Model, OpenGate(), Focus, Now + 10.0, Iid);
	TestEqual(TEXT("an explicit Inspect lets it be tried again"), Iid, Axe);

	// Nothing sent because the player was not in world, or an MCP appraise and its command hold
	// the server's last-appraised target: not the item's fault, tried again after a pause.
	Now += 10.0;
	Queue.NoteSent(Axe, 40u, Now);
	Queue.NoteAck(40u, AC_APPRAISAL_ACK_DEFERRED, Now);
	TestEqual(TEXT("a deferral pauses the queue"), Queue.Next(*Model, OpenGate(), Focus,
		Now + FAcBackgroundAppraisalQueue::RefusedRetrySeconds - 0.1, Iid), EAcBackgroundAppraisalHold::Pacing);
	for (int32 Attempt = 0; Attempt < FAcBackgroundAppraisalQueue::MaxAttempts + 1; ++Attempt)
	{
		Now += 20.0;
		Queue.Next(*Model, OpenGate(), Focus, Now, Iid);
		TestEqual(TEXT("a refusal does not use up the item's attempts"), Iid, Axe);
		Queue.NoteSent(Axe, 50u + Attempt, Now);
		Queue.NoteAck(50u + Attempt, Attempt % 2 == 0 ? AC_APPRAISAL_ACK_NOT_IN_WORLD : AC_APPRAISAL_ACK_DEFERRED, Now);
	}
	return true;
}

// #7488: a lagging server is no verdict on an item. A hovered owned item given up on is asked again after a wait that
// grows with each miss, or at once when the player points at it afresh.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalGiveUpRetryTest,
	"Mattekar.Inventory.BackgroundAppraisal.GiveUpRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalGiveUpRetryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	for (const int64 Known : {Sword, Wand, Axe, Sack, Gem})
	{
		MarkAppraised(*Model, Known, 1.0f);
	}
	FAcBackgroundAppraisalQueue Queue;
	const FAcBackgroundAppraisalFocus Focus = ShownFocus();
	int64 Iid = 0;
	double Now = 10.0;
	const auto Miss = [&Queue, &Now]()
	{
		Queue.NoteQueued(Bread, Now);
		Now += FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds;
		Queue.Tick(Now);
	};

	Queue.SetHovered(Bread, Now);
	Now += FAcBackgroundAppraisalQueue::HoverDelaySeconds;
	for (int32 Attempt = 0; Attempt < FAcBackgroundAppraisalQueue::MaxAttempts; ++Attempt)
	{
		Now += FAcBackgroundAppraisalQueue::SpacingSeconds;
		Queue.Next(*Model, OpenGate(), Focus, Now, Iid);
		TestEqual(TEXT("the hovered item is asked for"), Iid, Bread);
		Miss();
	}
	const double GivenUpAt = Now;
	TestTrue(TEXT("unanswered twice, it is given up"), Queue.IsGivenUp(Bread, Now));
	Queue.Next(*Model, OpenGate(), Focus, Now + 1.0, Iid);
	TestEqual(TEXT("so a still hover does not ask again at once"), Iid, static_cast<int64>(0));
	Now = GivenUpAt + FAcBackgroundAppraisalQueue::GiveUpRetrySeconds;
	TestFalse(TEXT("but only for a while"), Queue.IsGivenUp(Bread, Now));
	Queue.Next(*Model, OpenGate(), Focus, Now, Iid);
	TestEqual(TEXT("after the wait it is asked for again"), Iid, Bread);
	Miss();
	TestTrue(TEXT("a further miss waits longer"),
		Queue.IsGivenUp(Bread, Now + FAcBackgroundAppraisalQueue::GiveUpRetrySeconds));
	TestFalse(TEXT("doubled"), Queue.IsGivenUp(Bread, Now + 2.0 * FAcBackgroundAppraisalQueue::GiveUpRetrySeconds));
	for (int32 Attempt = 0; Attempt < 9; ++Attempt)
	{
		Queue.NoteQueued(Bread, Now);
		Queue.Tick(Now + FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds);
	}
	Now += FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds;
	TestFalse(TEXT("the wait is capped"), Queue.IsGivenUp(Bread, Now + FAcBackgroundAppraisalQueue::GiveUpRetryMaxSeconds));

	// A fresh hover of the owned item (it has an Inspect, but the player reads its tooltip) asks again at once.
	TestTrue(TEXT("given up"), Queue.IsGivenUp(Bread, Now));
	Queue.ClearHovered(Bread);
	Queue.SetHovered(Bread, Now);
	TestFalse(TEXT("a fresh hover forgets the misses"), Queue.IsGivenUp(Bread, Now));
	Queue.Next(*Model, OpenGate(), Focus, Now + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("and asks"), Iid, Bread);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalNativeQueueTest,
	"Mattekar.Inventory.BackgroundAppraisal.NativeQueue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalNativeQueueTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	constexpr int64 Creature = 0x80000007;
	constexpr int64 Portal = 0x80000008;
	UAcUiInventoryModel* Model = MakeModel();
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus;
	int64 Iid = 0;

	Queue.SetHovered(Bread, 0.0);
	Queue.Next(*Model, OpenGate(), Focus, 0.1, Iid);
	TestEqual(TEXT("brief native hover sends nothing"), Iid, int64{0});
	Queue.Next(*Model, OpenGate(), Focus, 0.4, Iid);
	TestEqual(TEXT("dwelling hover makes the item eligible"), Iid, Bread);
	Queue.DeferSubmission(0.4);
	TestEqual(TEXT("a busy transport backs off even for a dwelling hover"),
		Queue.Next(*Model, OpenGate(), Focus, 0.5, Iid), EAcBackgroundAppraisalHold::Pacing);

	Focus.WorldIid = Creature;
	const double Retry = 0.4 + FAcBackgroundAppraisalQueue::RefusedRetrySeconds;
	Queue.Next(*Model, OpenGate(), Focus, Retry, Iid);
	TestEqual(TEXT("the deferred hover is retried before the world focus"), Iid, Bread);
	Queue.NoteQueued(Iid, Retry);
	TestEqual(TEXT("native submission does not need an ack"), Queue.GetAwaitedAckSeq(), 0u);
	Queue.NoteAppraisal(Creature, Retry + 0.1);
	TestEqual(TEXT("an unrelated reply cannot release the pending hover"),
		Queue.Next(*Model, OpenGate(), Focus, Retry + 0.2, Iid), EAcBackgroundAppraisalHold::InFlight);
	const double ItemReply = Retry + 0.3;
	MarkAppraised(*Model, Bread, static_cast<float>(ItemReply));
	Queue.NoteAppraisal(Bread, ItemReply);
	TestEqual(TEXT("a cached hover yields to the paced world focus"),
		Queue.Next(*Model, OpenGate(), Focus, ItemReply + 0.1, Iid), EAcBackgroundAppraisalHold::Pacing);

	const double CreatureSent = ItemReply + FAcBackgroundAppraisalQueue::SpacingSeconds;
	Queue.Next(*Model, OpenGate(), Focus, CreatureSent, Iid);
	TestEqual(TEXT("creature can be appraised through the native queue"), Iid, Creature);
	Queue.NoteQueued(Iid, CreatureSent);
	const double CreatureReply = CreatureSent + 0.1;
	Queue.NoteAppraisal(Creature, CreatureReply);
	TestFalse(TEXT("creature reply completes the world request"), Queue.IsInFlight(Creature));

	Focus.WorldIid = Portal;
	const double PortalSent = CreatureReply + FAcBackgroundAppraisalQueue::SpacingSeconds;
	Queue.Next(*Model, OpenGate(), Focus, PortalSent, Iid);
	TestEqual(TEXT("portal can be appraised through the native queue"), Iid, Portal);
	Queue.NoteQueued(Iid, PortalSent);
	Queue.Tick(PortalSent + FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds);
	TestFalse(TEXT("native queue is released after an unanswered portal request"), Queue.IsInFlight(Portal));
	TestFalse(TEXT("one unanswered portal request leaves a retry"),
		Queue.IsGivenUp(Portal, PortalSent + FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalManaTest,
	"Mattekar.Inventory.BackgroundAppraisal.ManaRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalManaTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	for (const int64 Iid : {Sword, Axe, Sack, Bread, Gem})
	{
		MarkAppraised(*Model, Iid, 0.0f);
	}
	MarkAppraised(*Model, Wand, 100.0f, 600);
	// A mana stone in the pack holds mana too, but only what is wielded drains.
	MarkAppraised(*Model, Bread, 0.0f, 50);
	FAcBackgroundAppraisalQueue Queue;
	const FAcBackgroundAppraisalFocus Focus = ShownFocus();
	int64 Iid = 0;

	// Mana is never pushed: a hovered wielded item holding mana is appraised again once its value
	// is ManaRefreshSeconds old, and not before.
	Queue.SetHovered(Wand, 100.0);
	Queue.Next(*Model, OpenGate(), Focus, 100.0 + FAcBackgroundAppraisalQueue::ManaRefreshSeconds - 0.5, Iid);
	TestEqual(TEXT("a fresh value is not refreshed"), Iid, static_cast<int64>(0));
	Queue.SetHovered(0, 200.0);
	Queue.SetHovered(Wand, 200.0);
	Queue.Next(*Model, OpenGate(), Focus, 200.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("an old value is refreshed while hovered"), Iid, Wand);

	// Not hovered, or not wielded, or holding no mana: no refresh.
	FAcBackgroundAppraisalQueue Idle;
	Idle.Next(*Model, OpenGate(), Focus, 500.0, Iid);
	TestEqual(TEXT("nothing is refreshed unless hovered"), Iid, static_cast<int64>(0));
	FAcBackgroundAppraisalQueue Pack;
	Pack.SetHovered(Bread, 500.0);
	Pack.Next(*Model, OpenGate(), Focus, 501.0, Iid);
	TestEqual(TEXT("an unwielded item's mana does not drain"), Iid, static_cast<int64>(0));
	FAcBackgroundAppraisalQueue Plain;
	Plain.SetHovered(Sword, 500.0);
	Plain.Next(*Model, OpenGate(), Focus, 501.0, Iid);
	TestEqual(TEXT("a wielded item without mana is not refreshed"), Iid, static_cast<int64>(0));
	return true;
}

// ADR 0046 P3-14c: an enchantment on an item wears off without a word from the server, so a hovered
// item that lists one (a spell with the active flag) is appraised again once its detail is
// EnchantmentRefreshSeconds old -- wielded or not -- and an item listing only its own spells is not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalEnchantmentTest,
	"Mattekar.Inventory.BackgroundAppraisal.EnchantmentRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalEnchantmentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	for (const int64 Iid : {Sword, Wand, Sack, Bread, Gem})
	{
		MarkAppraised(*Model, Iid, 100.0f);
	}
	auto AppraisedWithSpells = [Model](int64 Iid, TArray<int64> Spells)
	{
		FAcUiInventoryDetail Detail;
		Detail.Iid = Iid;
		Detail.PlayerEpoch = 1;
		Detail.AppraisalState = EAcUiInventoryDetailState::Known;
		Detail.State = EAcUiInventoryDetailState::Known;
		Detail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
		Detail.LastRefreshedSeconds = 100.0f;
		Detail.Spells = MoveTemp(Spells);
		Model->SetItemDetail(Detail);
	};
	// The axe in the pack carries a bane cast on it; the sword only its own spell.
	AppraisedWithSpells(Axe, {0x800005CE, 0x841});
	AppraisedWithSpells(Sword, {0x841});
	const FAcBackgroundAppraisalFocus Focus = ShownFocus();
	const double Soon = 100.0 + FAcBackgroundAppraisalQueue::EnchantmentRefreshSeconds - 1.0;
	const double Later = 100.0 + FAcBackgroundAppraisalQueue::EnchantmentRefreshSeconds + 1.0;
	int64 Iid = 0;

	FAcBackgroundAppraisalQueue Fresh;
	Fresh.SetHovered(Axe, Soon - 1.0);
	Fresh.Next(*Model, OpenGate(), Focus, Soon, Iid);
	TestEqual(TEXT("a recent enchantment list is not refreshed"), Iid, static_cast<int64>(0));

	FAcBackgroundAppraisalQueue Hovered;
	Hovered.SetHovered(Axe, Later - 1.0);
	Hovered.Next(*Model, OpenGate(), Focus, Later, Iid);
	TestEqual(TEXT("an old one is refreshed while hovered, wielded or not"), Iid, Axe);

	FAcBackgroundAppraisalQueue Idle;
	Idle.Next(*Model, OpenGate(), Focus, Later, Iid);
	TestEqual(TEXT("not unless hovered"), Iid, static_cast<int64>(0));

	FAcBackgroundAppraisalQueue OwnSpells;
	OwnSpells.SetHovered(Sword, Later - 1.0);
	OwnSpells.Next(*Model, OpenGate(), Focus, Later, Iid);
	TestEqual(TEXT("an item listing only its own spells is not"), Iid, static_cast<int64>(0));
	return true;
}

// #2321: a hovered row of the open vendor's goods is appraised once the hover delay has passed, and
// only while hovered: the queue never sweeps the vendor's stock, asks nothing once it is known, and
// nothing after the session ends.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalVendorGoodsTest,
	"Mattekar.Inventory.BackgroundAppraisal.VendorGoods",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalVendorGoodsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	constexpr int64 Goods = 0x80001309;
	UAcUiInventoryModel* Model = MakeModel();
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.VendorIid = 0x7A9B4026;
	Vendor.SessionGeneration = 1;
	FAcUiVendorItem Dagger;
	Dagger.Iid = Goods;
	Dagger.Flags = AC_VENDOR_ITEM_STOCK | AC_VENDOR_ITEM_UNLIMITED;
	Dagger.Name = TEXT("Dagger");
	Model->ReplaceVendorSnapshot(Vendor, {Dagger});
	// Every owned item known: only the vendor's goods could be asked for.
	for (const int64 Owned : {Sword, Wand, Axe, Sack, Bread, Gem})
	{
		MarkAppraised(*Model, Owned, 1.0f);
	}
	FAcBackgroundAppraisalQueue Queue;
	const FAcBackgroundAppraisalFocus Focus = ShownFocus();
	int64 Iid = 0;
	Queue.Next(*Model, OpenGate(), Focus, 5.0, Iid);
	TestEqual(TEXT("the vendor's stock is never swept"), Iid, static_cast<int64>(0));

	Queue.SetHovered(Goods, 10.0);
	Queue.Next(*Model, OpenGate(), Focus, 10.1, Iid);
	TestEqual(TEXT("not before the hover delay"), Iid, static_cast<int64>(0));
	// #7349: an admin command's target hold lets only a hovered owned item through, never the vendor's goods.
	FAcBackgroundAppraisalGate AdminGate = OpenGate();
	AdminGate.SecondsSinceAdminTargetUse = FAcBackgroundAppraisalQueue::AdminTargetHoldSeconds - 0.1;
	TestEqual(TEXT("hovered goods wait for the admin hold"),
		Queue.Next(*Model, AdminGate, Focus, 10.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid),
		EAcBackgroundAppraisalHold::AdminTarget);
	TestEqual(TEXT("nothing is picked for them"), Iid, static_cast<int64>(0));
	Queue.Next(*Model, OpenGate(), Focus, 10.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("the hovered goods go after it"), Iid, Goods);

	// Unanswered twice, it is given up (the tooltip says so); a fresh hover forgets that and asks again.
	double Now = 11.0;
	for (uint32 Seq = 1u; Seq <= static_cast<uint32>(FAcBackgroundAppraisalQueue::MaxAttempts); ++Seq)
	{
		Queue.Next(*Model, OpenGate(), Focus, Now, Iid);
		Queue.NoteSent(Goods, Seq, Now);
		Queue.NoteAck(Seq, AC_APPRAISAL_ACK_SENT, Now);
		Now += FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds + 0.1;
		Queue.Tick(Now);
	}
	TestTrue(TEXT("unanswered goods are given up"), Queue.IsGivenUp(Goods, Now));
	Queue.Next(*Model, OpenGate(), Focus, Now + 1.0, Iid);
	TestEqual(TEXT("and not asked again"), Iid, static_cast<int64>(0));
	Queue.ClearHovered(Goods);
	Queue.SetHovered(Goods, Now + 2.0);
	Queue.Next(*Model, OpenGate(), Focus, Now + 2.0 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("until a fresh hover forgets it"), Iid, Goods);

	MarkAppraised(*Model, Goods, 11.0f);
	FAcUiInventoryDetail Detail;
	TestTrue(TEXT("the model keeps the vendor's goods' appraisal"), Model->GetItemDetail(Goods, Detail));
	Queue.Next(*Model, OpenGate(), Focus, 20.0, Iid);
	TestEqual(TEXT("known goods are not asked again"), Iid, static_cast<int64>(0));

	// Bought back mid-session, the item keeps its iid: its appraisal waits for the inventory snapshot
	// that shows it owned (the vendor's comes first), then stays as the player's.
	Model->ReplaceVendorSnapshot(Vendor, {});
	TestTrue(TEXT("goods that left the list mid-session keep their appraisal"), Model->GetItemDetail(Goods, Detail));
	TArray<FAcUiInventoryItem> Owned = Model->GetItems();
	Owned.Add(MakeItem(Goods, Player, 4));
	Model->ReplaceSnapshot(true, true, 0, 1, 1, static_cast<uint32>(Player), 1,
		0, 1000, 0, 100, 6, 102, 7, 7, 2, 7, MoveTemp(Owned));
	TestTrue(TEXT("and keep it once they are the player's"), Model->GetItemDetail(Goods, Detail));

	// When the session ends, goods still on the list and goods that left it unbought lose theirs at once.
	constexpr int64 Shield = 0x8000130A;
	constexpr int64 Mace = 0x8000130B;
	FAcUiVendorItem Kite = Dagger;
	Kite.Iid = Shield;
	FAcUiVendorItem Club = Dagger;
	Club.Iid = Mace;
	Model->ReplaceVendorSnapshot(Vendor, {Kite, Club});
	MarkAppraised(*Model, Shield, 25.0f);
	MarkAppraised(*Model, Mace, 25.0f);
	Model->ReplaceVendorSnapshot(Vendor, {Kite});
	TestTrue(TEXT("a good that left the list waits for the inventory"), Model->GetItemDetail(Mace, Detail));
	Vendor.bActive = false;
	Model->ReplaceVendorSnapshot(Vendor, {});
	TestFalse(TEXT("the session's end drops a good still listed"), Model->GetItemDetail(Shield, Detail));
	TestFalse(TEXT("and one that left the list unbought"), Model->GetItemDetail(Mace, Detail));
	Queue.Next(*Model, OpenGate(), Focus, 30.0, Iid);
	TestEqual(TEXT("and nothing is asked for an item no longer on a vendor's list"), Iid, static_cast<int64>(0));
	return true;
}

// #2552: while a vendor is open, the items it would buy are appraised before the open pack (only an
// appraisal shows the server won't take one); one it already refuses waits its usual turn.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalSellCandidatesTest,
	"Mattekar.Inventory.BackgroundAppraisal.SellCandidates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalSellCandidatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.VendorIid = 0x7A9B4021;
	Vendor.SessionGeneration = 1;
	FAcUiVendorItem Accepted;
	Accepted.Iid = Bread;
	Accepted.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_ACCEPTED;
	FAcUiVendorItem Refused;
	Refused.Iid = Axe;
	Refused.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_REJECTED_TYPE;
	Model->ReplaceVendorSnapshot(Vendor, {Refused, Accepted});
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus = ShownFocus();
	Focus.OpenPackIid = Sack;
	TestEqual(TEXT("what the vendor would buy goes before the open pack"), Cycle(Queue, *Model, Focus, 10.0, 1u), Bread);
	TestEqual(TEXT("then the open pack, not the item it refuses"),
		Cycle(Queue, *Model, Focus, 10.0 + FAcBackgroundAppraisalQueue::SpacingSeconds, 2u), Gem);
	return true;
}

// #2325: a hovered slot of the open container (a chest, a corpse) is appraised once the hover delay has
// passed, and only while hovered: the queue never sweeps a container, and asks nothing once the
// container's session has ended.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalContainerItemTest,
	"Mattekar.Inventory.BackgroundAppraisal.ContainerItem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalContainerItemTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	constexpr int64 Chest = 0x7A9B4002;
	constexpr int64 Loot = 0x80001401;
	UAcUiInventoryModel* Model = MakeModel();
	FAcUiExternalContainer Container;
	Container.bValid = true;
	Container.bComplete = true;
	Container.bActive = true;
	Container.RootIid = Chest;
	Container.SessionGeneration = 1;
	Model->ReplaceExternalSnapshot(Container, {MakeItem(Loot, Chest, 0)});
	for (const int64 Owned : {Sword, Wand, Axe, Sack, Bread, Gem})
	{
		MarkAppraised(*Model, Owned, 1.0f);
	}
	FAcBackgroundAppraisalQueue Queue;
	const FAcBackgroundAppraisalFocus Focus = ShownFocus();
	int64 Iid = 0;
	Queue.Next(*Model, OpenGate(), Focus, 5.0, Iid);
	TestEqual(TEXT("the container is never swept"), Iid, static_cast<int64>(0));
	Queue.SetHovered(Chest, 6.0);
	Queue.Next(*Model, OpenGate(), Focus, 7.0 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("nor the container itself"), Iid, static_cast<int64>(0));
	Queue.SetHovered(Loot, 10.0);
	Queue.Next(*Model, OpenGate(), Focus, 10.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("the hovered item goes after the hover delay"), Iid, Loot);
	MarkAppraised(*Model, Loot, 11.0f);
	Queue.Next(*Model, OpenGate(), Focus, 20.0, Iid);
	TestEqual(TEXT("a known item is not asked again"), Iid, static_cast<int64>(0));

	// v163: a portal on the ground: its appraisal is kept through a prune (the world tooltip asks about it once).
	constexpr int64 Portal = 0x7808F00D;
	FAcUiInventoryDetail PortalDetail;
	PortalDetail.Iid = Portal;
	PortalDetail.PlayerEpoch = 1;
	PortalDetail.AppraisalState = EAcUiInventoryDetailState::Known;
	PortalDetail.State = EAcUiInventoryDetailState::Known;
	PortalDetail.Extras.Use.Present = AC_ITEM_USE_READ | AC_ITEM_USE_PORTAL;
	Model->SetItemDetail(PortalDetail);

	Container.bActive = false;
	Model->ReplaceExternalSnapshot(Container, {});
	FAcUiInventoryDetail Detail;
	TestFalse(TEXT("the session's end drops its appraisal"), Model->GetItemDetail(Loot, Detail));
	TestTrue(TEXT("a portal's appraisal is kept"), Model->GetItemDetail(Portal, Detail));
	Queue.Next(*Model, OpenGate(), Focus, 30.0, Iid);
	TestEqual(TEXT("and nothing is asked for an item no longer in an open container"), Iid, static_cast<int64>(0));
	return true;
}

// #8221: with Color Items by Cantrip on and the loot window up, the open container's magical items are swept (so each
// shows its tier without a hover), one at a time and only once; a plain item or a pack in it never is, nor is any while
// the option is off.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalContainerSweepTest,
	"Mattekar.Inventory.BackgroundAppraisal.ContainerMagicSweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalContainerSweepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	constexpr int64 Corpse = 0x7A9B4003;
	constexpr int64 Ring = 0x80001501;
	constexpr int64 Coins = 0x80001502;
	constexpr int64 Pouch = 0x80001503;
	constexpr int64 Amulet = 0x80001504;
	UAcUiInventoryModel* Model = MakeModel();
	for (const int64 Owned : {Sword, Wand, Axe, Sack, Bread, Gem})
	{
		MarkAppraised(*Model, Owned, 1.0f);
	}
	FAcUiExternalContainer Container;
	Container.bValid = true;
	Container.bComplete = true;
	Container.bActive = true;
	Container.RootIid = Corpse;
	Container.SessionGeneration = 1;
	FAcUiInventoryItem RingItem = MakeItem(Ring, Corpse, 0);
	RingItem.UiEffects = 0x1;
	FAcUiInventoryItem PouchItem = MakeItem(Pouch, Corpse, 2);
	PouchItem.UiEffects = 0x1;
	PouchItem.ItemCapacity = 24;
	FAcUiInventoryItem AmuletItem = MakeItem(Amulet, Pouch, 0);
	AmuletItem.UiEffects = 0x1;
	Model->ReplaceExternalSnapshot(Container, {RingItem, MakeItem(Coins, Corpse, 1), PouchItem, AmuletItem});

	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus = ShownFocus();
	int64 Iid = 0;
	Queue.Next(*Model, OpenGate(), Focus, 5.0, Iid);
	TestEqual(TEXT("with the option off the container is not swept"), Iid, static_cast<int64>(0));

	Focus.bSweepOpenContainer = true;
	double Now = 10.0;
	TArray<int64> Asked;
	for (uint32 Seq = 1; Seq <= 4; ++Seq)
	{
		const int64 Taken = Cycle(Queue, *Model, Focus, Now, Seq);
		if (Taken != 0)
		{
			Asked.Add(Taken);
		}
		Now += FAcBackgroundAppraisalQueue::SpacingSeconds + 0.1;
	}
	TestEqual(TEXT("its magical items are appraised, the one in its pack too, each once"), Asked,
		TArray<int64>({Ring, Amulet}));
	return true;
}

// A creature the player looks at in the world goes after a hovered item and before the selected one, waiting out
// the spacing; unanswered, it is given up (an answer goes into the level cache, which keeps it from being asked).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalWorldCreatureTest,
	"Mattekar.Inventory.BackgroundAppraisal.WorldCreature",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalWorldCreatureTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	constexpr int64 Drudge = 0x80001234;
	constexpr int64 Banderling = 0x80001235;
	UAcUiInventoryModel* Model = MakeModel();
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus = ShownFocus();
	Focus.SelectedIid = Axe;
	Focus.WorldIid = Drudge;

	Queue.SetHovered(Bread, 10.0);
	int64 Iid = 0;
	Queue.Next(*Model, OpenGate(), Focus, 10.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("a hovered item still goes first"), Iid, Bread);
	Queue.ClearHovered(Bread);
	TestEqual(TEXT("then the world creature, before the selected item"), Cycle(Queue, *Model, Focus, 20.0, 1u), Drudge);
	const double Next = 20.0 + FAcBackgroundAppraisalQueue::SpacingSeconds;
	// Answered, the level cache knows it and the domain stops offering it.
	Focus.WorldIid = 0;
	TestEqual(TEXT("then the selected item"), Cycle(Queue, *Model, Focus, Next, 2u), Axe);

	// Unanswered twice, the creature is left alone (the selection or tooltip may hold it for long).
	Focus.WorldIid = Banderling;
	double Now = Next + FAcBackgroundAppraisalQueue::SpacingSeconds;
	for (uint32 Seq = 3u; Seq <= 4u; ++Seq)
	{
		TestEqual(TEXT("an unanswered creature is asked again"), Queue.Next(*Model, OpenGate(), Focus, Now, Iid),
			EAcBackgroundAppraisalHold::None);
		TestEqual(TEXT("the banderling"), Iid, Banderling);
		Queue.NoteSent(Iid, Seq, Now);
		Queue.NoteAck(Seq, AC_APPRAISAL_ACK_SENT, Now);
		Now += FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds + 0.1;
		Queue.Tick(Now);
		Now += FAcBackgroundAppraisalQueue::SpacingSeconds;
	}
	TestFalse(TEXT("given up after its attempts"), Queue.IsWorldWanted(Banderling, Now));
	TestFalse(TEXT("no object is wanted"), Queue.IsWorldWanted(0, Now));
	TestTrue(TEXT("#7488: and asked again after the wait"),
		Queue.IsWorldWanted(Banderling, Now + FAcBackgroundAppraisalQueue::GiveUpRetrySeconds));
	return true;
}

// #8646: the creature the target's open Details show is appraised again every LiveRefreshSeconds during a fight (retail's
// gmExaminationUI::UseTime), ahead of a hovered item, whatever else the player is doing, so its Health follows the bar.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalLiveCreatureTest,
	"Mattekar.Inventory.BackgroundAppraisal.LiveCreature",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalLiveCreatureTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	constexpr int64 Turkey = 0x80001236;
	UAcUiInventoryModel* Model = MakeModel();
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus;
	Focus.LiveIid = Turkey;
	Queue.SetHovered(Bread, 10.0);

	// The player is attacking: every swing is a player command, which holds the rest of the queue.
	FAcBackgroundAppraisalGate Fighting = OpenGate();
	Fighting.SecondsSincePlayerCommand = 0.1;
	double Now = 11.0;
	int64 Iid = 0;
	TestEqual(TEXT("an attack does not hold it"), Queue.Next(*Model, Fighting, Focus, Now, Iid), EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("the examined creature goes first"), Iid, Turkey);
	Queue.NoteQueued(Iid, Now);
	TestEqual(TEXT("one at a time"), Queue.Next(*Model, Fighting, Focus, Now + 0.1, Iid), EAcBackgroundAppraisalHold::InFlight);
	Queue.NoteAppraisal(Turkey, Now + 0.1);

	// Answered: not again before retail's interval, and the attacks still hold everything else.
	TestEqual(TEXT("the rest stays held by the attacks"), Queue.Next(*Model, Fighting, Focus, Now + 0.2, Iid),
		EAcBackgroundAppraisalHold::PlayerCommand);
	TestEqual(TEXT("between refreshes the hovered item goes"), Cycle(Queue, *Model, Focus, Now + 0.3, 1u), Bread);
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	TestEqual(TEXT("then the creature again"), Cycle(Queue, *Model, Focus, Now, 2u), Turkey);

	// A deferring bridge (an MCP hold) is not asked again at the live cadence, only after the refusal backoff.
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	TestEqual(TEXT("the creature again"), Queue.Next(*Model, Fighting, Focus, Now, Iid), EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("the turkey"), Iid, Turkey);
	Queue.NoteSent(Iid, 3u, Now);
	Queue.NoteAck(3u, AC_APPRAISAL_ACK_DEFERRED, Now);
	Queue.Next(*Model, Fighting, Focus, Now + FAcBackgroundAppraisalQueue::LiveRefreshSeconds + 0.1, Iid);
	TestNotEqual(TEXT("a deferred request waits out the refusal backoff"), Iid, Turkey);
	Now += FAcBackgroundAppraisalQueue::RefusedRetrySeconds;
	TestEqual(TEXT("then asks again"), Cycle(Queue, *Model, Focus, Now, 4u), Turkey);

	// An admin command's target holds it: the appraisal would replace it as the server's last-appraised object. The
	// admin command is a player command too, and input may be disabled or an operation pending at the same time.
	FAcBackgroundAppraisalGate Admin = OpenGate();
	Admin.SecondsSinceAdminTargetUse = 1.0;
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	Queue.Next(*Model, Admin, Focus, Now, Iid);
	TestNotEqual(TEXT("an admin target holds it"), Iid, Turkey);
	Admin.SecondsSincePlayerCommand = 1.0;
	Admin.bInputDisabled = true;
	Admin.bOperationPending = true;
	Queue.Next(*Model, Admin, Focus, Now, Iid);
	TestNotEqual(TEXT("an admin target holds it behind the other reasons too"), Iid, Turkey);

	// Retail asks whatever else the player is doing: chat entry or the window in the background (disabled input) and
	// a pending inventory operation do not hold it. Only a world not yet complete does.
	FAcBackgroundAppraisalGate Busy = OpenGate();
	Busy.bInputDisabled = true;
	Busy.bOperationPending = true;
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	TestEqual(TEXT("nothing the player does holds it"), Queue.Next(*Model, Busy, Focus, Now, Iid),
		EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("the creature again"), Iid, Turkey);
	Queue.NoteQueued(Iid, Now);
	Queue.NoteAppraisal(Turkey, Now);
	FAcBackgroundAppraisalGate Loading;
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	TestEqual(TEXT("an incomplete world holds it"), Queue.Next(*Model, Loading, Focus, Now, Iid),
		EAcBackgroundAppraisalHold::IncompleteSnapshot);

	// Out of the fight (or the Details folded), the domain offers no live creature and nothing asks for it.
	Focus.LiveIid = 0;
	Queue.ClearHovered(Bread);
	Queue.Next(*Model, OpenGate(), Focus, Now + 10.0, Iid);
	TestNotEqual(TEXT("no refresh without a live creature"), Iid, Turkey);

	// #8650: Original View's examination window keeps its creature current the same way; when the Details show another
	// creature the two take turns, so neither page goes stale.
	constexpr int64 Drudge = 0x80001237;
	FAcBackgroundAppraisalQueue Shared;
	FAcBackgroundAppraisalFocus Both;
	Both.ExaminedLiveIid = Drudge;
	Now = 100.0;
	TestEqual(TEXT("the examined creature alone is kept current"), Cycle(Shared, *Model, Both, Now, 10u), Drudge);
	Both.LiveIid = Turkey;
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	TestEqual(TEXT("with the Details on another, that one next"), Cycle(Shared, *Model, Both, Now, 11u), Turkey);
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	TestEqual(TEXT("then the examined one again"), Cycle(Shared, *Model, Both, Now, 12u), Drudge);
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	TestEqual(TEXT("and back"), Cycle(Shared, *Model, Both, Now, 13u), Turkey);
	Both.ExaminedLiveIid = Turkey;
	Now += FAcBackgroundAppraisalQueue::LiveRefreshSeconds;
	TestEqual(TEXT("one creature in both is asked about at the usual cadence"), Cycle(Shared, *Model, Both, Now, 14u),
		Turkey);
	return true;
}

// #4783: with no window that shows owned items up, the queue sweeps none of them -- not the selected item, not a
// vendor's sell candidates, not the open pack, not the rest -- yet the hovered item and the world creature still go.
// Each sweep appraisal is a server round trip and becomes the server's last-appraised object.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalClosedWindowTest,
	"Mattekar.Inventory.BackgroundAppraisal.ClosedWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalClosedWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	constexpr int64 Drudge = 0x80001234;
	UAcUiInventoryModel* Model = MakeModel();
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.VendorIid = 0x7A9B4021;
	Vendor.SessionGeneration = 1;
	FAcUiVendorItem Candidate;
	Candidate.Iid = Bread;
	Candidate.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_ACCEPTED;
	Model->ReplaceVendorSnapshot(Vendor, {Candidate});
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus;
	Focus.SelectedIid = Axe;
	Focus.OpenPackIid = Sack;
	int64 Iid = 0;

	// Every owned item is unappraised, yet with every window closed nothing is asked.
	for (double Now = 10.0; Now < 20.0; Now += FAcBackgroundAppraisalQueue::SpacingSeconds)
	{
		TestEqual(TEXT("the queue is free"), Queue.Next(*Model, OpenGate(), Focus, Now, Iid),
			EAcBackgroundAppraisalHold::None);
		TestEqual(TEXT("no owned item is swept with every window closed"), Iid, static_cast<int64>(0));
	}

	// The world creature and the hovered item are not the sweep.
	Focus.WorldIid = Drudge;
	TestEqual(TEXT("the world creature still goes"), Cycle(Queue, *Model, Focus, 30.0, 1u), Drudge);
	Focus.WorldIid = 0;
	Queue.SetHovered(Gem, 40.0);
	Queue.Next(*Model, OpenGate(), Focus, 40.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid);
	TestEqual(TEXT("and so does the hovered item"), Iid, Gem);
	Queue.ClearHovered(Gem);

	// Shown, the sweep resumes in its usual order: the selected item, then what the vendor would buy.
	Focus.bItemWindowShown = true;
	TestEqual(TEXT("the selected item goes once a window shows"), Cycle(Queue, *Model, Focus, 50.0, 2u), Axe);
	TestEqual(TEXT("then the item it would replace"),
		Cycle(Queue, *Model, Focus, 50.0 + FAcBackgroundAppraisalQueue::SpacingSeconds, 3u), Sword);
	TestEqual(TEXT("then the vendor's sell candidate"),
		Cycle(Queue, *Model, Focus, 50.0 + 2.0 * FAcBackgroundAppraisalQueue::SpacingSeconds, 4u), Bread);
	return true;
}

// #7488: an inventory request whose result never comes stops holding background appraisal after a deadline; one that
// is still making progress (a new request each step) keeps holding it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryWorkOverrunTest,
	"Mattekar.Inventory.BackgroundAppraisal.WorkOverrun",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryWorkOverrunTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcInventoryDomain* Domain = NewObject<UAcInventoryDomain>();
	UAcUiInventoryModel& Model = FAcInventoryDomainTestAccess::EnsureModel(*Domain);
	constexpr double Limit = FAcBackgroundAppraisalQueue::OperationPendingHoldLimitSeconds;
	Model.MarkOperationSubmitted(7u, AC_INVENTORY_ACTION_USE, 30u, {});
	TestFalse(TEXT("a fresh request holds"), FAcInventoryDomainTestAccess::HasInventoryWorkOverrun(*Domain, 100.0));
	TestFalse(TEXT("still within the limit"),
		FAcInventoryDomainTestAccess::HasInventoryWorkOverrun(*Domain, 100.0 + Limit - 1.0));
	Model.MarkOperationSubmitted(8u, AC_INVENTORY_ACTION_USE, 31u, {});
	TestFalse(TEXT("a new request restarts the clock"),
		FAcInventoryDomainTestAccess::HasInventoryWorkOverrun(*Domain, 100.0 + Limit + 1.0));
	TestFalse(TEXT("which runs from the new request"),
		FAcInventoryDomainTestAccess::HasInventoryWorkOverrun(*Domain, 100.0 + 2.0 * Limit));
	AddExpectedMessagePlain(TEXT("background appraisal no longer waits"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	TestTrue(TEXT("a request with no result past the limit no longer holds"),
		FAcInventoryDomainTestAccess::HasInventoryWorkOverrun(*Domain, 100.0 + 2.0 * Limit + 2.0));
	return true;
}

// #8746: while the Character window's Cantrips page is open (bSweepEquipped), unappraised wielded items are
// appraised once in the background even when no item window is open; pack items stay untouched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalEquippedSweepTest,
	"Mattekar.Inventory.BackgroundAppraisal.EquippedSweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalEquippedSweepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus;
	Focus.bItemWindowShown = false;
	Focus.bSweepEquipped = true;

	TestEqual(TEXT("first wielded item is appraised"), Cycle(Queue, *Model, Focus, 10.0, 1u), Sword);
	TestEqual(TEXT("second wielded item is appraised"),
		Cycle(Queue, *Model, Focus, 10.0 + FAcBackgroundAppraisalQueue::SpacingSeconds, 2u), Wand);

	int64 Iid = 0;
	TestEqual(TEXT("queue is open after equipped sweep"),
		Queue.Next(*Model, OpenGate(), Focus, 10.0 + 2.0 * FAcBackgroundAppraisalQueue::SpacingSeconds, Iid),
		EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("pack items are not swept by Cantrips"), Iid, static_cast<int64>(0));
	return true;
}

// #9827: on a paced server, a queued background appraisal does not start its answer timer until it really goes out on
// the wire, and a dwelling hover can preempt an unsent sweep item instead of waiting behind it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBackgroundAppraisalAwaitingSendTest,
	"Mattekar.Inventory.BackgroundAppraisal.AwaitingSendAndHoverPreempt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBackgroundAppraisalAwaitingSendTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBackgroundAppraisalTest;
	UAcUiInventoryModel* Model = MakeModel();
	FAcBackgroundAppraisalQueue Queue;
	FAcBackgroundAppraisalFocus Focus = ShownFocus();
	Focus.SelectedIid = Axe;

	int64 Iid = 0;
	bool bHover = true;
	TestEqual(TEXT("sweep picks selected item"), Queue.Next(*Model, OpenGate(), Focus, 10.0, Iid, &bHover),
		EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("sweep item is Axe"), Iid, Axe);
	TestFalse(TEXT("sweep item is not marked as hover"), bHover);

	Queue.NoteAwaitingSend(Axe, false);
	TestTrue(TEXT("awaiting send state is active"), Queue.IsAwaitingSend());
	// Even well past AnswerTimeoutSeconds, an unsent request never times out or penalizes the item.
	Queue.Tick(10.0 + FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds + 5.0);
	TestTrue(TEXT("unsent request does not time out before wire dispatch"), Queue.IsAwaitingSend());
	TestFalse(TEXT("item is not penalized while awaiting send"), Queue.IsGivenUp(Axe, 30.0));

	// Hovering the same item that is awaiting send at background priority promotes it to hover priority.
	Queue.SetHovered(Axe, 12.0);
	TestEqual(TEXT("after hover delay, hovering the same awaiting-send background item promotes it"),
		Queue.Next(*Model, OpenGate(), Focus, 12.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid, &bHover),
		EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("promoted item is Axe"), Iid, Axe);
	TestTrue(TEXT("promoted item is marked as hover"), bHover);
	Queue.NoteAwaitingSend(Axe, true);
	TestEqual(TEXT("once promoted to hover, staying on Axe does not re-queue it"),
		Queue.Next(*Model, OpenGate(), Focus, 13.0, Iid, &bHover), EAcBackgroundAppraisalHold::InFlight);

	// Player moves hover to Bread while Axe is still waiting to go out: newer hover preempts it.
	Queue.SetHovered(Bread, 15.0);
	TestEqual(TEXT("before hover delay, awaiting-send request stays in flight"),
		Queue.Next(*Model, OpenGate(), Focus, 15.1, Iid, &bHover), EAcBackgroundAppraisalHold::InFlight);
	TestEqual(TEXT("after hover delay, dwelling hover preempts unsent request"),
		Queue.Next(*Model, OpenGate(), Focus, 15.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid, &bHover),
		EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("hovered Bread is picked"), Iid, Bread);
	TestTrue(TEXT("picked hover is marked as hover"), bHover);

	Queue.NoteAwaitingSend(Bread, true);
	// Same hovered item stays in flight while waiting to go out.
	TestEqual(TEXT("same dwelling hover does not re-queue itself"),
		Queue.Next(*Model, OpenGate(), Focus, 16.0, Iid, &bHover), EAcBackgroundAppraisalHold::InFlight);
	// Moving the pointer to another item while the first hover is still unsent lets the newer hover preempt it.
	Queue.SetHovered(Gem, 16.0);
	TestEqual(TEXT("before hover delay, earlier awaiting-send hover stays in flight"),
		Queue.Next(*Model, OpenGate(), Focus, 16.1, Iid, &bHover), EAcBackgroundAppraisalHold::InFlight);
	TestEqual(TEXT("after hover delay, newer dwelling hover preempts unsent hover"),
		Queue.Next(*Model, OpenGate(), Focus, 16.01 + FAcBackgroundAppraisalQueue::HoverDelaySeconds, Iid, &bHover),
		EAcBackgroundAppraisalHold::None);
	TestEqual(TEXT("newer hovered Gem is picked"), Iid, Gem);
	TestTrue(TEXT("newer hover is marked as hover"), bHover);

	Queue.NoteAwaitingSend(Gem, true);
	// Dispatch happens later at t = 20.0: the 5 s answer timeout counts from 20.0, not 16.36.
	Queue.NoteDispatched(Gem, 20.0);
	TestFalse(TEXT("dispatched moves out of AwaitingSend"), Queue.IsAwaitingSend());
	TestTrue(TEXT("still in flight awaiting answer"), Queue.IsInFlight(Gem));
	Queue.Tick(20.0 + FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds - 0.1);
	TestTrue(TEXT("not timed out before 5 s from real dispatch"), Queue.IsInFlight(Gem));
	Queue.Tick(20.0 + FAcBackgroundAppraisalQueue::AnswerTimeoutSeconds);
	TestFalse(TEXT("times out at 5 s from real dispatch"), Queue.IsInFlight(Gem));

	// CancelAwaitingSend returns to Idle without penalizing the item.
	Queue.NoteAwaitingSend(Sack, false);
	Queue.CancelAwaitingSend();
	TestFalse(TEXT("cancelled awaiting-send returns to idle"), Queue.IsInFlight(Sack));
	TestFalse(TEXT("cancelled awaiting-send does not mark item given up"), Queue.IsGivenUp(Sack, 30.0));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
