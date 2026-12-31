#include "AcNativeCasting.h"
#include "AcNativeCombat.h"
#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeDecalSessionTestAccess.h"
#include "Misc/AutomationTest.h"

#include <initializer_list>

// #10576: the casts the mod API reports (UAcUiPlayer's activity and OnCastEnded), and its combat mode request.

namespace AcNativeCastLogTests
{
	inline FAcNativeCastSnapshot Copy(FAcNativeCastLog& Log, double Now)
	{
		FAcNativeCastSnapshot Out;
		Log.Copy(Now, Out);
		return Out;
	}

	inline const FAcNativeCastResult* Latest(const FAcNativeCastSnapshot& Snapshot)
	{
		return Snapshot.Results.IsEmpty() ? nullptr : &Snapshot.Results.Last();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCastLogTest, "Mattekar.NativeCore.Gameplay.CastLog.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCastLogTest::RunTest(const FString&)
{
	using namespace AcNativeCastLogTests;
	constexpr uint32 TooBusy = 0x001Du;
	constexpr uint32 Fizzled = 0x0402u;
	FAcNativeCastLog Log;
	TestEqual(TEXT("nothing is cast at first"), Copy(Log, 1.0).CastingSpellId, 0u);

	Log.NoteQueued(10, 1.0);
	TestEqual(TEXT("a cast asked for is under way at once"), Copy(Log, 1.0).CastingSpellId, 10u);
	Log.NoteSent(10, 1.1);
	Log.NoteQueued(11, 1.2);
	TestEqual(TEXT("the one sent is the one being cast"), Copy(Log, 1.2).CastingSpellId, 10u);
	Log.NoteDone(0u, false);
	FAcNativeCastSnapshot Now = Copy(Log, 1.3);
	TestTrue(TEXT("the server's done ends it as a success"), Latest(Now) && Latest(Now)->SpellId == 10u &&
		Latest(Now)->End == EAcNativeCastEnd::Succeeded && Latest(Now)->Sequence == 1u && Now.LastSequence == 1u);
	TestEqual(TEXT("and the next one waits"), Now.CastingSpellId, 11u);
	Log.NoteSent(11, 1.4);
	Log.NoteDone(Fizzled, false);
	Now = Copy(Log, 1.5);
	TestTrue(TEXT("a fizzle"), Latest(Now) && Latest(Now)->SpellId == 11u && Latest(Now)->End == EAcNativeCastEnd::Fizzled);
	TestEqual(TEXT("leaves nothing under way"), Now.CastingSpellId, 0u);

	// A plugin's cast is sent without being queued; too busy answers the last one sent, anything else the first.
	Log.NoteServerError(Fizzled);
	Log.NoteSent(12, 2.0);
	Log.NoteSent(13, 2.1);
	Log.NoteServerError(Fizzled);
	Log.NoteDone(TooBusy, false);
	Now = Copy(Log, 2.2);
	TestTrue(TEXT("too busy refuses the newest"), Latest(Now) && Latest(Now)->SpellId == 13u &&
		Latest(Now)->End == EAcNativeCastEnd::Refused && !Latest(Now)->Reason.IsEmpty());
	TestEqual(TEXT("the first is still being cast"), Now.CastingSpellId, 12u);
	Log.NoteDone(0u, false);
	Now = Copy(Log, 2.3);
	TestTrue(TEXT("and its recorded WeenieError fizzle survives the busy refusal"), Latest(Now) &&
		Latest(Now)->SpellId == 12u && Latest(Now)->End == EAcNativeCastEnd::Fizzled);

	Log.NoteSent(14, 3.0);
	Log.NoteDone(0u, /*bIgnored=*/true);
	Now = Copy(Log, 3.1);
	TestTrue(TEXT("a cast the server let go for the stance is refused, saying why"), Latest(Now) &&
		Latest(Now)->End == EAcNativeCastEnd::Refused && Latest(Now)->Reason == AcCastOutsideMagicNotice);

	Log.NoteQueued(15, 4.0);
	Log.NoteRefused(15, TEXT("You don't have enough Mana to cast this spell."));
	Now = Copy(Log, 4.1);
	TestTrue(TEXT("the client's refusal ends a queued cast"), Latest(Now) && Latest(Now)->SpellId == 15u &&
		Latest(Now)->End == EAcNativeCastEnd::Refused && Latest(Now)->Reason.StartsWith(TEXT("You don't have")));
	TestEqual(TEXT("which is no longer under way"), Now.CastingSpellId, 0u);

	const uint32 Before = Now.LastSequence;
	Log.NoteDone(0u, false);
	TestEqual(TEXT("a done with nothing sent (an item's) ends no cast"), Copy(Log, 4.2).LastSequence, Before);

	Log.NoteQueued(16, 5.0);
	Now = Copy(Log, 25.0);
	TestTrue(TEXT("an unsent queued cast does not time out before being sent"),
		Now.CastingSpellId == 16u && Now.LastSequence == Before);
	Log.NoteSent(16, 25.0);
	TestEqual(TEXT("a sent cast the server has not answered is under way"), Copy(Log, 39.9).CastingSpellId, 16u);
	Now = Copy(Log, 40.0);
	TestTrue(TEXT("for 15 seconds, then it ends unanswered"), Latest(Now) && Latest(Now)->SpellId == 16u &&
		Latest(Now)->End == EAcNativeCastEnd::Unanswered && Now.CastingSpellId == 0u);

	for (uint32 Index = 0; Index < 40u; ++Index)
	{
		Log.NoteRefused(100u + Index, TEXT("No."));
	}
	Now = Copy(Log, 30.0);
	TestEqual(TEXT("only the latest results are kept"), Now.Results.Num(), 32);
	TestTrue(TEXT("oldest first, numbered without a gap"), Now.Results[0].Sequence + 31u == Now.LastSequence &&
		Now.Results.Last().SpellId == 139u);

	const uint32 BeforeReset = Now.LastSequence;
	Log.NoteQueued(200, 31.0);
	Log.Reset();
	Now = Copy(Log, 31.0);
	TestTrue(TEXT("leaving the world forgets the casts"), Now.CastingSpellId == 0u && Now.Results.IsEmpty());
	Log.NoteRefused(201, TEXT("No."));
	TestTrue(TEXT("and a later result is still numbered after the old ones"), Copy(Log, 31.0).LastSequence > BeforeReset);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCastLogSessionTest, "Mattekar.NativeCore.Gameplay.CastLog.Session",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCastLogSessionTest::RunTest(const FString&)
{
	using namespace AcNativeCastLogTests;
	using Access = FAcNativeDecalSessionTestAccess;
	Access::FLoopbackSession Session;
	if (!TestTrue(TEXT("native transport and pipe open"), Access::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	constexpr uint32 First = 33;
	constexpr uint32 Second = 34;
	Access::SalvageInbound(Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::SalvageInbound(Worker, {0xF745, Access::Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 4});
	// The player description: components not required (0x44 = 0).
	Access::SalvageInbound(Worker, {0xF7B0, Access::Player, 1, 0x13, 2, 1, 0x00010001, 0x44, 0, 0x100,
		Access::Player, 0x00010001, First, 0x40000000, 0, 0, 0, 0, 0});
	Access::LoadSelfSpell(Worker, First);
	Access::LoadSelfSpell(Worker, Second);
	Access::SetCombatMode(Worker, AcCore::ECombatMode::Magic);
	uint32 Stamp = 2;
	const auto Done = [&Worker, &Stamp](uint32 Error)
	{
		Access::SalvageInbound(Worker, {0xF7B0, Access::Player, Stamp++, 0x01C7, Error});
	};
	FAcNativeCastLog& Log = Worker.GetNextCast().GetLog();
	const auto Ended = [this, &Log](const TCHAR* What, uint32 SpellId, EAcNativeCastEnd End)
	{
		const FAcNativeCastSnapshot Now = Copy(Log, FPlatformTime::Seconds());
		const FAcNativeCastResult* Last = Latest(Now);
		return TestTrue(What, Last && Last->SpellId == SpellId && Last->End == End);
	};

	TestTrue(TEXT("a cast is queued and sent"), Access::QueueSpellCast(Worker, First) && Access::CastAwaitingDone(Worker) == First);
	TestEqual(TEXT("and is under way"), Copy(Log, FPlatformTime::Seconds()).CastingSpellId, First);
	Access::QueueSpellCast(Worker, Second);
	Ended(TEXT("another one meanwhile is refused as too busy"), Second, EAcNativeCastEnd::Refused);
	Done(0u);
	Ended(TEXT("the server's done ends the first as a success"), First, EAcNativeCastEnd::Succeeded);

	Access::QueueSpellCast(Worker, Second);
	Done(0x0402u);
	Ended(TEXT("a fizzle in UseDone"), Second, EAcNativeCastEnd::Fizzled);

	Access::QueueSpellCast(Worker, Second);
	Access::SalvageInbound(Worker, {0xF7B0, Access::Player, Stamp++, 0x028A, 0x0402u});
	Done(0u);
	Ended(TEXT("ACE's WeenieError fizzle before a zero UseDone"), Second, EAcNativeCastEnd::Fizzled);

	Access::QueueSpellCast(Worker, Second);
	Access::SalvageInbound(Worker, {0xF7B0, Access::Player, Stamp++, 0x028A, 0x0401u});
	Done(0u);
	{
		const FAcNativeCastSnapshot Now = Copy(Log, FPlatformTime::Seconds());
		const FAcNativeCastResult* Last = Latest(Now);
		TestTrue(TEXT("a spell WeenieError before a zero UseDone is a refusal with its words"), Last &&
			Last->SpellId == Second && Last->End == EAcNativeCastEnd::Refused &&
			Last->Reason.Contains(TEXT("Mana")));
	}

	Access::SetCombatMode(Worker, AcCore::ECombatMode::NonCombat);
	Access::QueueSpellCast(Worker, First);
	Done(0u);
	Ended(TEXT("cast outside magic mode, the server's silent done is a refusal"), First, EAcNativeCastEnd::Refused);
	TestEqual(TEXT("nothing is left under way"), Copy(Log, FPlatformTime::Seconds()).CastingSpellId, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCombatModeInputTest, "Mattekar.NativeCore.Combat.ModeInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCombatModeInputTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Wand = 0x80004321u;
	constexpr uint32 Sequence = 4u;
	AcCore::FShadowState World;
	FAcNativeCombat Combat;
	AcCore::FCombatMotionState Motion{0x8000003Du, true, false, true, 0, true};
	AcCore::FClientRuleProfile Rules;
	const auto Apply = [&World](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		return World.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message) ==
			AcCore::EInboundDecode::Decoded;
	};
	const auto Ask = [&](ECombatMode Mode, double Now)
	{
		FAcNativeCombatInput Input;
		Input.Kind = EAcNativeCombatInputKind::Mode;
		Input.CombatMode = static_cast<uint32>(Mode);
		return Combat.ApplyInput(Input, World, Motion, 0u, Now);
	};
	const auto Sent = [&](double Now) { return Combat.Advance(World, Motion, 0u, 0, Sequence, Now, Rules).Bytes; };
	if (!TestTrue(TEXT("the player is in the world, at peace"), Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0}) &&
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 8})))
	{
		return false;
	}
	TestNull(TEXT("asking for the mode the player is in is no error"), Ask(ECombatMode::NonCombat, 10.0));
	TestTrue(TEXT("and sends nothing"), Sent(10.0).empty());
	const TCHAR* Refusal = Ask(ECombatMode::Magic, 10.1);
	TestTrue(TEXT("magic without a caster says what is missing"), Refusal && FString(Refusal).Contains(TEXT("wand")));
	TestTrue(TEXT("and sends nothing"), Sent(10.1).empty());

	if (!TestTrue(TEXT("a wand is wielded"), Apply({0xF745, Wand, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x8000, 0}) &&
		Apply({0xF7B0, Player, 2, 0x23, Wand, 1u << 24})))
	{
		return false;
	}
	Motion.bInPortal = true;
	TestNotNull(TEXT("not in portal space"), Ask(ECombatMode::Magic, 10.2));
	Motion.bInPortal = false;
	TestNull(TEXT("with the wand magic is asked for"), Ask(ECombatMode::Magic, 10.3));
	TestTrue(TEXT("by the stance change"), Sent(10.3) == AcCore::EncodeChangeCombatMode(Sequence,
		static_cast<uint32>(ECombatMode::Magic)));
	TestNull(TEXT("asking again while it comes is no error"), Ask(ECombatMode::Magic, 10.4));
	TestTrue(TEXT("and sends nothing more"), Sent(10.4).empty());
	TestNotNull(TEXT("another mode meanwhile waits for it"), Ask(ECombatMode::Melee, 10.5));
	return true;
}

#endif
