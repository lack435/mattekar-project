#include "AcNativePresentationAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePresentationAccountingTest,
	"Mattekar.NativeCore.Gameplay.PresentationAccounting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePresentationAccountingTest::RunTest(const FString&)
{
	FAcNativePresentationAudit Audit;
	using Kind = EAcNativePresentationKind;
	using Result = EAcNativePresentationResult;
	const uint64 First = Audit.Expect(Kind::Script, 17, 0x33000001, 10.0);
	const uint64 Second = Audit.Expect(Kind::Script, 17, 0x33000001, 10.0);
	Audit.Complete(First, Result::Started, 10.1);
	Audit.Complete(First, Result::Started, 10.2);
	FAcNativePresentationReport Report = Audit.Snapshot(10.2);
	const uint8 Script = static_cast<uint8>(Kind::Script);
	TestEqual(TEXT("identical actor/scripts are separate requests"), Report.Families[Script].Received, uint64{2});
	TestEqual(TEXT("one ticket acknowledges exactly once"), Report.Families[Script].Started, uint64{1});
	TestEqual(TEXT("the other request is still pending"), Report.Families[Script].Pending, 1u);
	Audit.Complete(Second, Result::Started, 10.3);
	TestTrue(TEXT("all actual starts give a clean report"), Audit.Snapshot(10.3).IsClean());

	// The old #6043 path published the script but never delivered it to a particle program.
	Audit.Expect(Kind::ParticleHook, 17, 13, 11.0);
	Audit.Expect(Kind::Effect, 17, 9, 11.0);
	Report = Audit.Snapshot(16.0);
	TestFalse(TEXT("a missing consumer fails the deterministic fixture"), Report.IsClean());
	TestEqual(TEXT("missing casting hook is counted"), Report.Families[static_cast<uint8>(Kind::ParticleHook)].Unmatched, uint64{1});
	TestEqual(TEXT("missing typed effect is counted"), Report.Families[static_cast<uint8>(Kind::Effect)].Unmatched, uint64{1});
	TestEqual(TEXT("re-reading cannot double-count expiry"), Audit.Snapshot(20.0).Failures.Num(), 2);

	Audit.Reset();
	const uint64 Sound = Audit.Expect(Kind::Sound, 17, 5, 20.0);
	Audit.CompleteDelivery(Kind::Sound, 0, Result::Started, 20.0);
	TestEqual(TEXT("unbound delivery cannot acknowledge a request"),
		Audit.Snapshot(20.0).Families[static_cast<uint8>(Kind::Sound)].Pending, 1u);
	Audit.BindDelivery(Sound, (uint64{3} << 32) | 9);
	Audit.CompleteDelivery(Kind::Sound, (uint64{2} << 32) | 9, Result::Started, 20.1);
	TestEqual(TEXT("a prior ring's ordinal cannot acknowledge a new voice"),
		Audit.Snapshot(20.1).Families[static_cast<uint8>(Kind::Sound)].Pending, 1u);
	Audit.CompleteDelivery(Kind::Sound, (uint64{3} << 32) | 9, Result::Skipped, 20.2, TEXT("policy cull"));
	Report = Audit.Snapshot(20.2);
	TestEqual(TEXT("policy rejection is visible separately"), Report.Families[static_cast<uint8>(Kind::Sound)].Skipped, uint64{1});
	TestEqual(TEXT("policy rejection is never a voice start"), Report.Families[static_cast<uint8>(Kind::Sound)].Started, uint64{0});
	const uint64 Portal = Audit.Expect(Kind::Teleport, 17, 0, 21.0, 7);
	TestEqual(TEXT("loading has its longer bounded window"), Audit.Snapshot(30.0).Families[static_cast<uint8>(Kind::Teleport)].Pending, 1u);
	Audit.Complete(Portal, Result::Started, 31.0);
	Audit.Expect(Kind::Logout, 17, 0, 32.0, 2);
	Audit.CompleteDelivery(Kind::Logout, 2, Result::Started, 33.0);
	TestTrue(TEXT("portal and logout consumers acknowledge independently"), Audit.Snapshot(33.0).IsClean());

	Audit.Reset();
	const uint64 Old = Audit.Expect(Kind::Script, 17, 1, 40.0);
	Audit.Reset();
	const uint64 New = Audit.Expect(Kind::Script, 17, 1, 40.0);
	TestTrue(TEXT("reset never reuses a live ticket"), New != Old);
	Audit.Complete(Old, Result::Started, 40.1);
	TestEqual(TEXT("late pre-reset delivery cannot match a new request"), Audit.Snapshot(40.1).Families[Script].Pending, 1u);
	Audit.Complete(New, Result::Started, 46.0);
	TestEqual(TEXT("late start remains a timed-out failure"), Audit.Snapshot(46.0).Families[Script].Unmatched, uint64{1});

	Audit.Reset();
	for (uint32 Index = 0; Index < 530; ++Index)
	{
		Audit.Expect(Kind::Script, 17, Index, 50.0);
	}
	Report = Audit.Snapshot(50.0);
	TestEqual(TEXT("pending storage is bounded"), Report.Families[Script].Pending, 512u);
	TestEqual(TEXT("overflow is a counted failure"), Report.Families[Script].Unmatched, uint64{18});
	TestEqual(TEXT("diagnostic examples are bounded"), Report.Failures.Num(), 8);
	return true;
}
#endif
