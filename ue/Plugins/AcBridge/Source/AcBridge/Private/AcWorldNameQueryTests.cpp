#include "AcWorldNameQuery.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #2199 (WT-2): the world tooltip's bridge name query, on plain values and an explicit clock.

namespace AcWorldNameQueryTests
{
	FAcWorldNameAckState Ack(uint32 Epoch, uint32 Seq, uint32 Iid, uint32 Result, const TCHAR* Name = TEXT(""),
		uint32 ItemType = 0u)
	{
		FAcWorldNameAckState State;
		State.BridgeEpoch = Epoch;
		State.RequestSeq = Seq;
		State.Iid = Iid;
		State.Result = Result;
		State.Name = Name;
		State.ItemType = ItemType;
		return State;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldNameQueryRetailClassTest,
	"Mattekar.UI.WorldNameQuery.RetailClassFromExactWorldObject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldNameQueryRetailClassTest::RunTest(const FString&)
{
	constexpr uint32 Arrow = 0x80000110u;
	constexpr uint32 OtherArrow = 0x80000111u;
	constexpr uint32 Absent = 0x80000112u;
	AcObject WorldObjects[2]{};
	WorldObjects[0].object_id = OtherArrow;
	WorldObjects[0].weenie_class_id = 300u;
	WorldObjects[1].object_id = Arrow;
	WorldObjects[1].weenie_class_id = 31717u;

	FAcWorldNameQuery Query;
	Query.SetEpoch(7u);
	Query.NoteRequested(Arrow, 1u, 1.0);
	FAcWorldNameAckState Reply = AcWorldNameQueryTests::Ack(7u, 1u, Arrow, AC_WORLD_NAME_NAMED, TEXT("Arrow"), 0x100u);
	Reply.StackSize = 7u;
	Reply.MaxStackSize = 1000u;
	TestTrue(TEXT("Retail reply is accepted"), Query.ObserveAck(Reply, 1.1, MakeArrayView(WorldObjects)));
	if (const FAcWorldNameEntry* Entry = Query.Find(Arrow))
	{
		TestEqual(TEXT("Class is read from the exact world IID"), Entry->Wcid, 31717u);
		TestEqual(TEXT("Quantity still comes from the name reply"), Entry->StackSize, 7u);
	}
	else
	{
		AddError(TEXT("The exact world object did not enter the name cache"));
	}

	Query.NoteRequested(Absent, 2u, 1.2);
	Reply.Iid = Absent;
	Reply.RequestSeq = 2u;
	TestTrue(TEXT("A name can be retained without a world row"), Query.ObserveAck(Reply, 1.3, MakeArrayView(WorldObjects)));
	if (const FAcWorldNameEntry* Entry = Query.Find(Absent))
	{
		TestEqual(TEXT("A different Arrow is never used to infer the class"), Entry->Wcid, 0u);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldNameQueryRequestTest,
	"Mattekar.UI.WorldNameQuery.Request",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldNameQueryRequestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcWorldNameQueryTests::Ack;
	constexpr uint32 Corpse = 0x800001E6u;
	constexpr uint32 Door = 0x7A9B401Fu;
	FAcWorldNameQuery Query;
	TestFalse(TEXT("no bridge epoch, no request"), Query.ShouldRequest(Corpse, 1.0));
	Query.SetEpoch(7u);
	TestFalse(TEXT("iid 0 is never asked"), Query.ShouldRequest(0u, 1.0));
	TestTrue(TEXT("an unnamed object is asked"), Query.ShouldRequest(Corpse, 1.0));
	Query.NoteRequested(Corpse, 5u, 1.0);
	TestFalse(TEXT("one request in flight: another object waits"), Query.ShouldRequest(Door, 1.1));
	TestFalse(TEXT("and the same one is not asked twice"), Query.ShouldRequest(Corpse, 1.1));

	// Only the ack for the request in flight counts: its sequence, iid and epoch.
	TestFalse(TEXT("an older sequence is ignored"),
		Query.ObserveAck(Ack(7u, 4u, Corpse, AC_WORLD_NAME_NAMED, TEXT("Stale")), 1.1));
	TestFalse(TEXT("another iid is ignored"), Query.ObserveAck(Ack(7u, 5u, Door, AC_WORLD_NAME_NAMED, TEXT("Door")), 1.1));
	TestFalse(TEXT("another bridge's ack is ignored"),
		Query.ObserveAck(Ack(8u, 5u, Corpse, AC_WORLD_NAME_NAMED, TEXT("Other")), 1.1));
	TestEqual(TEXT("still in flight"), Query.GetInFlightSeq(), 5u);
	TestTrue(TEXT("the matching ack is taken"),
		Query.ObserveAck(Ack(7u, 5u, Corpse, AC_WORLD_NAME_NAMED, TEXT("Corpse of Brown Rat"), 0x200u), 1.2));
	const FAcWorldNameEntry* Entry = Query.Find(Corpse);
	if (TestNotNull(TEXT("cached"), Entry))
	{
		TestEqual(TEXT("with the client's name"), Entry->Name, FString(TEXT("Corpse of Brown Rat")));
		TestEqual(TEXT("and its item type"), Entry->ItemType, 0x200u);
	}
	TestFalse(TEXT("a named object is not asked again"), Query.ShouldRequest(Corpse, 30.0));
	TestFalse(TEXT("the answered ack is not taken twice"),
		Query.ObserveAck(Ack(7u, 5u, Corpse, AC_WORLD_NAME_NAMED, TEXT("Again")), 1.3));

	// Unanswered for half a second: given up, counted as unknown, asked again after the retry.
	TestTrue(TEXT("the next object goes out"), Query.ShouldRequest(Door, 2.0));
	Query.NoteRequested(Door, 6u, 2.0);
	Query.Tick(2.49);
	TestEqual(TEXT("in flight until the timeout"), Query.GetInFlightIid(), Door);
	Query.Tick(2.5);
	TestEqual(TEXT("then given up"), Query.GetInFlightIid(), 0u);
	TestTrue(TEXT("as an unknown"), Query.Find(Door) != nullptr && !Query.Find(Door)->IsNamed());
	TestFalse(TEXT("not asked again before the retry"), Query.ShouldRequest(Door, 3.4));
	TestTrue(TEXT("but after it"), Query.ShouldRequest(Door, 3.5));

	// An UNKNOWN answer (no weenie yet) is cached and retried after a second.
	Query.NoteRequested(Door, 7u, 3.5);
	TestTrue(TEXT("unknown taken"), Query.ObserveAck(Ack(7u, 7u, Door, AC_WORLD_NAME_UNKNOWN), 3.6));
	TestFalse(TEXT("unknown waits"), Query.ShouldRequest(Door, 4.5));
	TestTrue(TEXT("then is asked again"), Query.ShouldRequest(Door, 4.65));
	Query.NoteRequested(Door, 8u, 4.65);
	TestTrue(TEXT("the retry names it"), Query.ObserveAck(Ack(7u, 8u, Door, AC_WORLD_NAME_NAMED, TEXT("Door"), 0x80u), 4.7));
	TestEqual(TEXT("named"), Query.Find(Door)->Name, FString(TEXT("Door")));

	// A despawned object is forgotten, and asked again when it returns.
	Query.PruneToFrame([Door](uint32 Iid) { return Iid == Door; }, 4.8);
	TestNull(TEXT("the corpse left the world: forgotten"), Query.Find(Corpse));
	TestNotNull(TEXT("the door is still there"), Query.Find(Door));
	TestTrue(TEXT("the corpse is asked again when it returns"), Query.ShouldRequest(Corpse, 5.0));

	// An absent object's UNKNOWN is kept until its retry, so a prune does not re-ask it sooner.
	constexpr uint32 Gone = 0x80009999u;
	Query.NoteRequested(Gone, 20u, 4.8);
	TestTrue(TEXT("an absent object answers unknown"), Query.ObserveAck(Ack(7u, 20u, Gone, AC_WORLD_NAME_UNKNOWN), 4.85));
	Query.PruneToFrame([](uint32) { return false; }, 5.0);
	TestFalse(TEXT("a prune before the retry keeps it (no early re-ask)"), Query.ShouldRequest(Gone, 5.0));
	Query.PruneToFrame([](uint32) { return false; }, 5.9);
	TestNull(TEXT("a prune after the retry forgets it"), Query.Find(Gone));
	Query.PruneToFrame([Door](uint32 Iid) { return Iid == Door; }, 5.9);

	// The bridge turned its query off: stop asking until another bridge.
	Query.NoteRequested(Corpse, 9u, 5.0);
	TestTrue(TEXT("unavailable taken"), Query.ObserveAck(Ack(7u, 9u, Corpse, AC_WORLD_NAME_FAULTED), 5.1));
	TestTrue(TEXT("the query is off"), Query.IsUnavailable());
	TestFalse(TEXT("nothing is asked"), Query.ShouldRequest(Corpse, 9.0));

	// A new bridge epoch (a reinjected bridge) clears everything.
	Query.SetEpoch(9u);
	TestEqual(TEXT("a new epoch forgets every answer"), Query.Num(), 0);
	TestFalse(TEXT("and turns the query back on"), Query.IsUnavailable());
	TestTrue(TEXT("so it asks again"), Query.ShouldRequest(Door, 9.0));
	Query.NoteRequested(Door, 1u, 9.0);
	Query.Reset();
	TestEqual(TEXT("the bridge lost (a reset) drops the request in flight"), Query.GetInFlightSeq(), 0u);
	TestFalse(TEXT("and asks nothing until an epoch is seen"), Query.ShouldRequest(Door, 9.1));
	return true;
}

// #2214: the player's inventory generation is the stack signal. A change marks every named answer stale
// (still shown, asked again exactly once); an unchanged or missing generation re-asks nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldNameQueryStackSignalTest,
	"Mattekar.UI.WorldNameQuery.StackSignal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldNameQueryStackSignalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcWorldNameQueryTests::Ack;
	constexpr uint32 Stack = 0x800002D1u;
	constexpr uint32 Gone = 0x80009999u;
	FAcWorldNameQuery Query;
	Query.SetEpoch(7u);
	uint32 Seq = 0u;
	double Now = 1.0;
	// One shown object over Frames ticks: ask whenever the query says so, answered with Name at once.
	// Returns how many requests went out.
	const auto Hover = [&Query, &Seq, &Now](uint32 Iid, int32 Frames, const TCHAR* Name)
	{
		int32 Requests = 0;
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Now += 0.1;
			if (Query.ShouldRequest(Iid, Now))
			{
				++Requests;
				Query.NoteRequested(Iid, ++Seq, Now);
				Query.ObserveAck(Ack(7u, Seq, Iid, AC_WORLD_NAME_NAMED, Name, 0x40u), Now);
			}
		}
		return Requests;
	};
	Query.ObserveStackSignal(10u);
	TestEqual(TEXT("a new stack is asked once"), Hover(Stack, 5, TEXT("Pyreals")), 1);
	Query.ObserveStackSignal(10u);
	Query.ObserveStackSignal(0u);
	TestEqual(TEXT("an unchanged (or missing) generation asks nothing more"), Hover(Stack, 30, TEXT("Pyreals")), 0);
	TestFalse(TEXT("and leaves the name fresh"), Query.Find(Stack)->bStale);

	// One is picked up into the pack: the inventory changes, the stack's name is asked again once.
	Query.ObserveStackSignal(11u);
	TestTrue(TEXT("the change marks the name stale"), Query.Find(Stack)->bStale);
	TestEqual(TEXT("which still shows until the answer"), Query.Find(Stack)->Name, FString(TEXT("Pyreals")));
	TestEqual(TEXT("a count change re-asks exactly once"), Hover(Stack, 30, TEXT("Pyreal")), 1);
	TestEqual(TEXT("and the answer renames it"), Query.Find(Stack)->Name, FString(TEXT("Pyreal")));
	TestFalse(TEXT("fresh again"), Query.Find(Stack)->bStale);

	// A stale re-ask that goes unanswered keeps the name it had and is not asked again.
	Query.ObserveStackSignal(12u);
	Query.NoteRequested(Stack, ++Seq, Now);
	Query.Tick(Now + FAcWorldNameQuery::TimeoutSeconds);
	TestEqual(TEXT("a timed-out re-ask keeps the name"), Query.Find(Stack)->Name, FString(TEXT("Pyreal")));
	TestFalse(TEXT("and does not ask again"), Query.ShouldRequest(Stack, Now + 5.0));

	// The inventory changes while a request is in flight: its answer may predate the change, so the name
	// stays stale and is asked once more; that answer, after no further change, is fresh.
	Now += 1.0;
	Query.ObserveStackSignal(14u);
	TestTrue(TEXT("stale before the re-ask"), Query.ShouldRequest(Stack, Now));
	Query.NoteRequested(Stack, ++Seq, Now);
	Query.ObserveStackSignal(15u);
	Query.ObserveAck(Ack(7u, Seq, Stack, AC_WORLD_NAME_NAMED, TEXT("Pyreal"), 0x40u), Now + 0.1);
	TestTrue(TEXT("an answer sent before the latest change stays stale"), Query.Find(Stack)->bStale);
	Now += 0.1;
	TestEqual(TEXT("and is asked exactly once more"), Hover(Stack, 30, TEXT("Pyreals")), 1);
	TestEqual(TEXT("which renames it"), Query.Find(Stack)->Name, FString(TEXT("Pyreals")));
	// The same for a new object first asked before the change.
	constexpr uint32 Fresh = 0x800021EBu;
	Query.NoteRequested(Fresh, ++Seq, Now);
	Query.ObserveStackSignal(16u);
	Query.ObserveAck(Ack(7u, Seq, Fresh, AC_WORLD_NAME_NAMED, TEXT("Pyreals"), 0x40u), Now);
	TestTrue(TEXT("a first answer that predates a change is stale too"), Query.Find(Fresh)->bStale);
	// And a timed-out stale re-ask across another change is asked once more.
	TestTrue(TEXT("the stack goes stale with that change"), Query.Find(Stack)->bStale);
	Query.NoteRequested(Stack, ++Seq, Now);
	Query.ObserveStackSignal(17u);
	Query.Tick(Now + FAcWorldNameQuery::TimeoutSeconds);
	TestTrue(TEXT("a timed-out re-ask across a change stays stale"), Query.Find(Stack)->bStale);
	TestEqual(TEXT("still showing its name"), Query.Find(Stack)->Name, FString(TEXT("Pyreals")));
	Now += 1.0;
	TestEqual(TEXT("asked once more"), Hover(Stack, 30, TEXT("Pyreals")), 1);
	TestEqual(TEXT("the other stale name is asked once"), Hover(Fresh, 30, TEXT("Pyreals")), 1);

	// An UNKNOWN answer is not made stale (it keeps its own retry interval).
	Now += 1.0;
	Query.NoteRequested(Gone, ++Seq, Now);
	Query.ObserveAck(Ack(7u, Seq, Gone, AC_WORLD_NAME_UNKNOWN), Now);
	Query.ObserveStackSignal(18u);
	TestFalse(TEXT("an unknown answer is not stale"), Query.Find(Gone)->bStale);
	TestFalse(TEXT("and waits for its retry"), Query.ShouldRequest(Gone, Now + 0.1));

	// A request sent before any inventory baseline: the first generation is no change, but a later one is.
	Query.SetEpoch(8u);
	Query.NoteRequested(Stack, ++Seq, Now);
	Query.ObserveStackSignal(30u);
	Query.ObserveAck(Ack(8u, Seq, Stack, AC_WORLD_NAME_NAMED, TEXT("Pyreals")), Now);
	TestFalse(TEXT("the first baseline alone leaves the answer fresh"), Query.Find(Stack)->bStale);
	Query.NoteRequested(Fresh, ++Seq, Now);
	Query.ObserveStackSignal(31u);
	Query.ObserveAck(Ack(8u, Seq, Fresh, AC_WORLD_NAME_NAMED, TEXT("Pyreals")), Now);
	TestTrue(TEXT("a change after the baseline makes the answer stale"), Query.Find(Fresh)->bStale);
	Query.SetEpoch(7u);
	Query.NoteRequested(Stack, ++Seq, Now);
	Query.ObserveStackSignal(40u);
	Query.ObserveStackSignal(41u);
	Query.ObserveAck(Ack(7u, Seq, Stack, AC_WORLD_NAME_NAMED, TEXT("Pyreal")), Now);
	TestTrue(TEXT("a request before the baseline, then a change, answers stale"), Query.Find(Stack)->bStale);

	// A new bridge forgets the signal: its first generation is a baseline, not a change.
	Query.SetEpoch(9u);
	Query.ObserveStackSignal(20u);
	Query.NoteRequested(Stack, ++Seq, Now);
	Query.ObserveAck(Ack(9u, Seq, Stack, AC_WORLD_NAME_NAMED, TEXT("Pyreal")), Now);
	Query.ObserveStackSignal(20u);
	TestFalse(TEXT("after a new epoch the same generation re-asks nothing"), Query.ShouldRequest(Stack, Now + 1.0));
	return true;
}

// #2290: the ack's stack count rides with the name, so a ground stack of more than one can be split; an
// answer that names nothing forgets the count, and a renamed answer after a split carries the new one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldNameQueryStackCountTest,
	"Mattekar.UI.WorldNameQuery.StackCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldNameQueryStackCountTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcWorldNameQueryTests::Ack;
	constexpr uint32 Pyreals = 0x8000320Du;
	constexpr uint32 Sword = 0x80000500u;
	FAcWorldNameQuery Query;
	Query.SetEpoch(7u);
	Query.ObserveStackSignal(10u);
	Query.NoteRequested(Pyreals, 1u, 1.0);
	FAcWorldNameAckState Named = Ack(7u, 1u, Pyreals, AC_WORLD_NAME_NAMED, TEXT("Pyreals"));
	Named.StackSize = 25u;
	Named.MaxStackSize = 25000u;
	TestTrue(TEXT("the ack is taken"), Query.ObserveAck(Named, 1.1));
	const FAcWorldNameEntry* Entry = Query.Find(Pyreals);
	if (TestNotNull(TEXT("cached"), Entry))
	{
		TestEqual(TEXT("with its count"), Entry->StackSize, 25u);
		TestTrue(TEXT("a stack of 25 can be split"), Entry->IsSplittableStack());
	}

	Query.NoteRequested(Sword, 2u, 1.2);
	FAcWorldNameAckState Single = Ack(7u, 2u, Sword, AC_WORLD_NAME_NAMED, TEXT("Sword"));
	Single.StackSize = 1u;
	Single.MaxStackSize = 1u;
	Query.ObserveAck(Single, 1.3);
	TestFalse(TEXT("an item that does not stack cannot"), Query.Find(Sword) && Query.Find(Sword)->IsSplittableStack());

	// Part taken: the inventory changed, the stale name is asked again and the answer carries 20.
	Query.ObserveStackSignal(11u);
	TestTrue(TEXT("the stack is asked again"), Query.ShouldRequest(Pyreals, 2.0));
	Query.NoteRequested(Pyreals, 3u, 2.0);
	Named.RequestSeq = 3u;
	Named.StackSize = 20u;
	Query.ObserveAck(Named, 2.1);
	Entry = Query.Find(Pyreals);
	TestTrue(TEXT("the new count replaces the old"), Entry != nullptr && Entry->StackSize == 20u && !Entry->bStale);

	// Gone from the client (picked up by someone else): no name, no count.
	Query.ObserveStackSignal(12u);
	Query.NoteRequested(Pyreals, 4u, 3.0);
	Query.ObserveAck(Ack(7u, 4u, Pyreals, AC_WORLD_NAME_UNKNOWN), 3.1);
	Entry = Query.Find(Pyreals);
	TestTrue(TEXT("an unknown answer forgets the count"), Entry != nullptr && Entry->StackSize == 0u &&
		!Entry->IsSplittableStack());
	return true;
}

// #3490: the answer's icon (v152 art) rides on the entry, named or not, so a drag off the ground shows it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldNameQueryIconTest,
	"Mattekar.UI.WorldNameQuery.KeepsIcon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldNameQueryIconTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcWorldNameQueryTests::Ack;
	constexpr uint32 Sack = 0x80007C52u;
	constexpr uint32 Nameless = 0x80007C53u;
	FAcWorldNameQuery Query;
	Query.SetEpoch(7u);
	Query.NoteRequested(Sack, 5u, 1.0);
	FAcWorldNameAckState Named = Ack(7u, 5u, Sack, AC_WORLD_NAME_NAMED, TEXT("Sack"), 0x200u);
	Named.IconDid = 0x0600102Cu;
	Named.UnderlayIconDid = 0x06001234u;
	TestTrue(TEXT("the named answer is taken"), Query.ObserveAck(Named, 1.1));
	const FAcWorldNameEntry* Entry = Query.Find(Sack);
	TestTrue(TEXT("with its icon and underlay"), Entry != nullptr && Entry->IconDid == 0x0600102Cu &&
		Entry->UnderlayIconDid == 0x06001234u && Entry->OverlayIconDid == 0u);

	Query.NoteRequested(Nameless, 6u, 2.0);
	FAcWorldNameAckState Unknown = Ack(7u, 6u, Nameless, AC_WORLD_NAME_UNKNOWN, TEXT(""), 0x1u);
	Unknown.IconDid = 0x060015CBu;
	Unknown.WeenieBitfield = AC_WEENIE_BITFIELD_STUCK;
	TestTrue(TEXT("a name-less answer is taken"), Query.ObserveAck(Unknown, 2.1));
	Entry = Query.Find(Nameless);
	TestTrue(TEXT("and keeps its type and icon"), Entry != nullptr && Entry->ItemType == 0x1u && Entry->IconDid == 0x060015CBu);
	TestTrue(TEXT("and (#3516) that it is stuck"), Entry != nullptr && Entry->IsStuck());
	TestFalse(TEXT("which the sack is not"), Query.Find(Sack) != nullptr && Query.Find(Sack)->IsStuck());

	// The client loses the weenie for a moment: the answer carries no type and no bitfield, and the entry keeps
	// both, so a stuck object never turns draggable on a refresh.
	Query.NoteRequested(Nameless, 7u, 3.0);
	TestTrue(TEXT("an answer with no weenie is taken"),
		Query.ObserveAck(Ack(7u, 7u, Nameless, AC_WORLD_NAME_UNKNOWN, TEXT(""), 0u), 3.1));
	Entry = Query.Find(Nameless);
	TestTrue(TEXT("and keeps the type and the stuck bit together"), Entry != nullptr && Entry->ItemType == 0x1u &&
		Entry->IsStuck());
	return true;
}

#endif
