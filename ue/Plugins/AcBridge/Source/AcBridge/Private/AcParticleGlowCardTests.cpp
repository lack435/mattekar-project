#include "AcParticleGlowCard.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleGlowCardTest,
	"Mattekar.Particles.GlowCard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleGlowCardTest::RunTest(const FString& Parameters)
{
	// Retail's room glow (0x020005B8's emitter): one still sprite four metres across.
	FAcEmitterSpec Glow;
	Glow.GfxId = 1;
	Glow.MaxParticles = 1;
	Glow.ParticleType = static_cast<int32>(EAcParticleType::Still);
	Glow.StartScale = Glow.FinalScale = 4.f;
	const auto Full = EAcParticleFacingMode::Full;
	TestTrue(TEXT("A still camera-facing glow"), AcGlowCard::IsGlowEmitter(Glow, Full));
	TestFalse(TEXT("A flat card is no glow card"), AcGlowCard::IsGlowEmitter(Glow, EAcParticleFacingMode::Fixed));
	FAcEmitterSpec Moving = Glow;
	Moving.A = FVector(0, 0, 1);
	TestFalse(TEXT("A rising sprite is an effect"), AcGlowCard::IsGlowEmitter(Moving, Full));
	FAcEmitterSpec Small = Glow;
	Small.StartScale = Small.FinalScale = .3f;
	TestFalse(TEXT("A small sprite is a flame"), AcGlowCard::IsGlowEmitter(Small, Full));
	FAcEmitterSpec Many = Glow;
	Many.MaxParticles = 30;
	TestFalse(TEXT("Many sprites are an effect"), AcGlowCard::IsGlowEmitter(Many, Full));

	// Programs: a glow alone, a glow it re-calls (retail repeats them), a glow beside a flame.
	FAcParticleProgramLibrary Programs;
	Programs.EmitterInfos.Add(10, Glow);
	Programs.EmitterInfos.Add(11, Moving);
	auto Create = [](uint32 Info)
	{
		FAcParticleOperation Operation;
		Operation.Kind = EAcParticleOperation::Create;
		Operation.EmitterInfo = Info;
		return Operation;
	};
	auto Call = [](uint32 Script)
	{
		FAcParticleOperation Operation;
		Operation.Kind = EAcParticleOperation::CallPES;
		Operation.ScriptId = Script;
		return Operation;
	};
	Programs.Scripts.Add(100).Operations = {Create(10), Call(100)};
	Programs.Scripts.Add(101).Operations = {Call(100)};
	Programs.Scripts.Add(102).Operations = {Create(10), Create(11)};
	Programs.Scripts.Add(103).Operations = {Call(103)};
	auto FacingOf = [](uint32) { return EAcParticleFacingMode::Full; };
	TestTrue(TEXT("A program that draws only a glow"), AcGlowCard::DrawsOnlyGlow(Programs, 100, FacingOf));
	TestTrue(TEXT("Through the scripts it calls"), AcGlowCard::DrawsOnlyGlow(Programs, 101, FacingOf));
	TestFalse(TEXT("Not beside an effect of another kind"), AcGlowCard::DrawsOnlyGlow(Programs, 102, FacingOf));
	TestFalse(TEXT("Nor one that draws nothing"), AcGlowCard::DrawsOnlyGlow(Programs, 103, FacingOf));

	// A fixture's halo (#3727): found past its flame, and through the scripts it calls.
	Programs.Scripts.Add(104).Operations = {Create(11), Create(10)};
	Programs.Scripts.Add(105).Operations = {Create(11), Call(100)};
	Programs.Scripts.Add(106).Operations = {Create(11), Call(106)};
	const FAcParticleOperation* Halo = AcGlowCard::FindGlow(Programs, 104, FacingOf);
	TestTrue(TEXT("The halo beside a flame, not the flame"), Halo && Halo->EmitterInfo == 10);
	Halo = AcGlowCard::FindGlow(Programs, 105, FacingOf);
	TestTrue(TEXT("A halo a called script draws"), Halo && Halo->EmitterInfo == 10);
	TestNull(TEXT("No halo, none found"), AcGlowCard::FindGlow(Programs, 106, FacingOf));

	// A server object's glow gives way only on an object settled in place (#4705): a housing lantern's halo, not a
	// spell projectile's core or a creature's aura.
	const uint32 Settled = AC_OBJ_VISIBLE | AC_OBJ_STATIC_PLACEMENT;
	TestTrue(TEXT("A settled fixture's halo"), AcGlowCard::IsServerFixtureGlow(Settled, Glow, Full));
	TestFalse(TEXT("Not its flame"), AcGlowCard::IsServerFixtureGlow(Settled, Small, Full));
	TestFalse(TEXT("Not on an object still moving"), AcGlowCard::IsServerFixtureGlow(AC_OBJ_VISIBLE, Glow, Full));
	TestFalse(TEXT("Not on a creature"), AcGlowCard::IsServerFixtureGlow(Settled | AC_OBJ_IS_CREATURE, Glow, Full));
	TestFalse(TEXT("Not on the player"), AcGlowCard::IsServerFixtureGlow(Settled | AC_OBJ_IS_PLAYER, Glow, Full));

	// Classic shows them; Restored and Remastered only on ac.GlowCards 1.
	IConsoleVariable* Toggle = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.GlowCards"));
	if (!TestNotNull(TEXT("The debug toggle"), Toggle)) { return false; }
	const int32 Was = Toggle->GetInt();
	ON_SCOPE_EXIT { Toggle->Set(Was, ECVF_SetByConsole); };
	Toggle->Set(0, ECVF_SetByConsole);
	TestTrue(TEXT("Classic shows them"), AcGlowCard::AreShown(0));
	TestFalse(TEXT("Restored hides them"), AcGlowCard::AreShown(1));
	TestFalse(TEXT("Remastered hides them"), AcGlowCard::AreShown(2));
	Toggle->Set(1, ECVF_SetByConsole);
	TestTrue(TEXT("The toggle shows them in Remastered"), AcGlowCard::AreShown(2));

	// The command F6 runs flips them.
	Toggle->Set(0, ECVF_SetByConsole);
	GEngine->Exec(nullptr, TEXT("ac.GlowCards.Toggle"));
	TestTrue(TEXT("The toggle flips them on"), AcGlowCard::AreShown(2));
	GEngine->Exec(nullptr, TEXT("ac.GlowCards.Toggle"));
	TestFalse(TEXT("And off again"), AcGlowCard::AreShown(2));
	return !HasAnyErrors();
}
#endif
