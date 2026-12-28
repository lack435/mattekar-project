#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeDecalSessionTestAccess.h"
#include "Misc/AutomationTest.h"

// #10116: a gamepad's cast pressed while the one before is still being cast.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeNextCastTest, "Mattekar.NativeCore.Gameplay.NextCast.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeNextCastTest::RunTest(const FString&)
{
	static constexpr uint32 Enemy = 0x80001001;
	constexpr uint32 Other = 0x80001002;
	FAcNativeNextCast Next;
	Next.SetOptions(/*bInKeeps=*/true, /*bInAutoTargets=*/false);
	const auto Take = [&Next](double Now, uint32 Selection = Enemy, bool bMagic = true)
	{
		const TOptional<FAcNativeCastCommand> Cast = Next.Take(Selection, bMagic, Now);
		return Cast ? Cast->SpellId : 0u;
	};
	const auto Press = [&Next](uint32 SpellId, double Now, bool bOnSelection = true)
	{
		Next.NoteSent(Now);
		Next.Keep({SpellId}, Enemy, bOnSelection, Now);
	};
	Press(1, 10.0);
	Next.Keep({2}, Enemy, true, 10.5);
	TestEqual(TEXT("it waits for the one being cast"), Take(11.0), 0u);
	Next.NoteDone(0);
	TestEqual(TEXT("then the latest goes"), Take(11.5), 2u);
	TestEqual(TEXT("once"), Take(11.6), 0u);

	Press(3, 20.0);
	Next.NoteDone(0x0402);
	TestEqual(TEXT("a fizzle is a cast done"), Take(21.0), 3u);
	Press(4, 30.0);
	Next.NoteDone(0x001D);
	TestEqual(TEXT("a refusal drops it"), Take(31.0), 0u);

	Press(5, 40.0);
	Take(41.0, Other);
	Next.NoteDone(0);
	TestEqual(TEXT("another target drops it, the first back or not"), Take(41.5), 0u);
	Press(6, 50.0, /*bOnSelection=*/false);
	Take(51.0, 0);
	Next.NoteDone(0);
	TestEqual(TEXT("a spell on the player does not mind"), Take(51.5, Other), 6u);
	Press(7, 60.0);
	Next.NoteDone(0);
	TestEqual(TEXT("another stance drops it"), Take(60.5, Enemy, false), 0u);
	Press(8, 70.0);
	Take(74.5);
	Next.NoteDone(0);
	TestEqual(TEXT("so does time"), Take(74.6), 0u);
	Press(9, 80.0);
	Next.SetOptions(false, false);
	Next.NoteDone(0);
	TestEqual(TEXT("and a window that takes the pad"), Take(80.5), 0u);

	Next.NoteSent(100.0);
	TestTrue(TEXT("a cast without an answer is on its way"), Next.IsCasting(110.0));
	TestFalse(TEXT("but not for ever"), Next.IsCasting(116.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeNextCastSessionTest, "Mattekar.NativeCore.Gameplay.NextCast.Session",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeNextCastSessionTest::RunTest(const FString&)
{
	using Access = FAcNativeDecalSessionTestAccess;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	constexpr uint32 First = 33;
	constexpr uint32 Second = 34;
	constexpr uint32 Third = 35;
	Access::SalvageInbound(Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::SalvageInbound(Worker, {0xF745, Access::Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 4});
	// The player description: components not required (0x44 = 0).
	Access::SalvageInbound(Worker, {0xF7B0, Access::Player, 1, 0x13, 2, 1, 0x00010001, 0x44, 0, 0x100,
		Access::Player, 0x00010001, First, 0x40000000, 0, 0, 0, 0, 0});
	for (const uint32 SpellId : {First, Second, Third})
	{
		Access::LoadSelfSpell(Worker, SpellId);
	}
	Access::SetCombatMode(Worker, AcCore::ECombatMode::Magic);
	uint32 Stamp = 2;
	const auto Done = [&Worker, &Stamp]()
	{
		Access::SalvageInbound(Worker, {0xF7B0, Access::Player, Stamp++, 0x01C7, 0});
	};

	TestTrue(TEXT("the first cast is queued"), Access::QueueSpellCast(Worker, First));
	TestEqual(TEXT("and sent"), Access::CastAwaitingDone(Worker), First);
	Access::QueueSpellCast(Worker, Second);
	TestEqual(TEXT("with a keyboard the next is refused"), Access::LastNotice(Worker), FString(TEXT("You're too busy!")));
	Done();
	Access::PumpGameplay(Worker);
	TestEqual(TEXT("and nothing follows"), Access::CastAwaitingDone(Worker), 0u);

	Worker.GetNextCast().SetOptions(/*bInKeeps=*/true, /*bInAutoTargets=*/false);
	Access::QueueSpellCast(Worker, First);
	Access::QueueSpellCast(Worker, Second);
	Access::QueueSpellCast(Worker, Third);
	TestEqual(TEXT("with a gamepad nothing goes before the first is done"), Access::CastAwaitingDone(Worker), First);
	Done();
	Access::PumpGameplay(Worker);
	TestEqual(TEXT("then the latest does"), Access::CastAwaitingDone(Worker), Third);
	Done();
	Access::PumpGameplay(Worker);
	TestEqual(TEXT("and no other"), Access::CastAwaitingDone(Worker), 0u);

	Access::QueueSpellCast(Worker, First);
	Access::QueueSpellCast(Worker, Second);
	Worker.RequestCombat({EAcNativeCombatInputKind::Cancel});
	Access::PumpGameplay(Worker);
	Done();
	Access::PumpGameplay(Worker);
	TestEqual(TEXT("B calls it off"), Access::CastAwaitingDone(Worker), 0u);

	Access::QueueSpellCast(Worker, First);
	Access::QueueSpellCast(Worker, Second);
	Done();
	Worker.RequestCombat({EAcNativeCombatInputKind::Cancel});
	Access::PumpGameplay(Worker);
	Access::PumpGameplay(Worker);
	TestEqual(TEXT("also pressed as the first is done"), Access::CastAwaitingDone(Worker), 0u);
	return true;
}

#endif
