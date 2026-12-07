#include "AcSpellProjectileRules.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

// The rules UAcSpellEffectDomain::TickDomain asks each frame (#4890), driven here in its order: a sighting, the
// flight drawn or not, the impacts played, the body hidden as asked; or, out of the census, kept or dropped.

static constexpr uint32 AcTestOwnerSerial = 7;
static constexpr uint32 AcTestImpactSerial = 41;

// One frame in the census, every action managing what it is asked: the flight draws when it should, each impact the
// census names plays once. Returns whether the body ends the frame hidden.
static bool AcSightFrame(FAcSpellProjectileRules& Rules, bool bClaimed, bool bFlightRunning, bool bImpact,
	uint32 OwnerSerial = AcTestOwnerSerial)
{
	const bool bDrawFlight = Rules.Sight(OwnerSerial, bClaimed, bFlightRunning);
	Rules.Flew(bDrawFlight);
	if (bImpact && Rules.WantsImpact(AcTestImpactSerial))
	{
		Rules.Struck(AcTestImpactSerial);
	}
	Rules.SetBodyHidden(Rules.WantsBodyHidden());
	return Rules.IsBodyHidden();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellProjectileStrikeTest, "Mattekar.SpellEffects.Projectile.Strike",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellProjectileStrikeTest::RunTest(const FString&)
{
	FAcSpellProjectileRules Rules;
	TestTrue(TEXT("a bolt whose look flies hides its body"), AcSightFrame(Rules, true, true, false));
	TestTrue(TEXT("and darkens its own light"), Rules.ReplacesLights());
	TestTrue(TEXT("it strikes: still hidden"), AcSightFrame(Rules, true, true, true));
	TestFalse(TEXT("its impact plays once"), Rules.WantsImpact(AcTestImpactSerial));
	TestFalse(TEXT("its flight ends with the strike, though the emitter still runs"),
		Rules.Sight(AcTestOwnerSerial, true, true));
	TestTrue(TEXT("the spent bolt lingers hidden, its emitters gone"), AcSightFrame(Rules, false, false, false));
	TestTrue(TEXT("with its light still dark"), Rules.ReplacesLights());
	Rules.LeftCensus();
	TestTrue(TEXT("out of the census, kept while its body is the mirror's"),
		Rules.KeepsAfterCensus(/*bSpellEffectsOn=*/true, /*bHiddenBodyStillMirrored=*/true));
	TestFalse(TEXT("dropped once the mirror retires it"),
		Rules.KeepsAfterCensus(/*bSpellEffectsOn=*/true, /*bHiddenBodyStillMirrored=*/false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellProjectileExpiryTest, "Mattekar.SpellEffects.Projectile.ExpiresInTheAir",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellProjectileExpiryTest::RunTest(const FString&)
{
	// #4879: a bolt that expired in the air had its retail star shown again where it stopped, for 27 s.
	FAcSpellProjectileRules Rules;
	AcSightFrame(Rules, true, true, false);
	TestTrue(TEXT("its flight emitter stops: the body stays hidden"), AcSightFrame(Rules, true, false, false));
	Rules.LeftCensus();
	TestTrue(TEXT("its emitters gone and the object still in the client: kept, hidden"),
		Rules.KeepsAfterCensus(true, true) && Rules.IsBodyHidden());
	TestTrue(TEXT("with its light dark"), Rules.ReplacesLights());
	TestFalse(TEXT("until the mirror retires its actor"), Rules.KeepsAfterCensus(true, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellProjectileRetailImpactTest, "Mattekar.SpellEffects.Projectile.RetailImpact",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellProjectileRetailImpactTest::RunTest(const FString&)
{
	FAcSpellProjectileRules Rules;
	TestTrue(TEXT("the authored flight draws before contact"), Rules.Sight(AcTestOwnerSerial, true, true));
	TestFalse(TEXT("retail contact retires the nose on the contact frame"),
		Rules.Sight(AcTestOwnerSerial, true, true, /*bRetailImpact=*/true));
	TestFalse(TEXT("the lingering Launch emitter cannot bring the flight back"),
		Rules.Sight(AcTestOwnerSerial, true, true));
	TestTrue(TEXT("the spent projectile stays hidden"), Rules.WantsBodyHidden());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellProjectileReuseTest, "Mattekar.SpellEffects.Projectile.ObjectIdReused",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellProjectileReuseTest::RunTest(const FString&)
{
	FAcSpellProjectileRules Rules;
	AcSightFrame(Rules, true, true, true);
	TestFalse(TEXT("the same incarnation is the same projectile"), Rules.IsNewIncarnation(AcTestOwnerSerial));
	TestTrue(TEXT("a new serial under the same id is a new one"), Rules.IsNewIncarnation(AcTestOwnerSerial + 1));
	// The domain shows the old body and starts a fresh entry.
	FAcSpellProjectileRules Fresh;
	TestFalse(TEXT("which starts shown, before its flight draws"), AcSightFrame(Fresh, true, false, false,
		AcTestOwnerSerial + 1));
	TestTrue(TEXT("and plays an impact serial the old one played"), Fresh.WantsImpact(AcTestImpactSerial));
	TestTrue(TEXT("and flies"), Fresh.Sight(AcTestOwnerSerial + 1, true, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellProjectileSwitchedOffTest, "Mattekar.SpellEffects.Projectile.SwitchedOff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellProjectileSwitchedOffTest::RunTest(const FString&)
{
	// Switched off, the domain claims nothing: every projectile leaves the census, and is shown again rather than kept.
	FAcSpellProjectileRules Rules;
	AcSightFrame(Rules, true, true, false);
	Rules.LeftCensus();
	TestFalse(TEXT("spell effects off mid-flight: dropped, its body retail's again"),
		Rules.KeepsAfterCensus(/*bSpellEffectsOn=*/false, /*bHiddenBodyStillMirrored=*/true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellProjectileNoFlightTest, "Mattekar.SpellEffects.Projectile.NoFlightSystem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellProjectileNoFlightTest::RunTest(const FString&)
{
	// A look with no flight system claims none of the flight's emitters: the retail flight and body stay.
	FAcSpellProjectileRules Rules;
	TestFalse(TEXT("its body is never hidden while no flight draws"), AcSightFrame(Rules, true, false, false));
	TestFalse(TEXT("nor after it expires"), AcSightFrame(Rules, false, false, false));
	Rules.LeftCensus();
	TestFalse(TEXT("and it is dropped once out of the census"), Rules.KeepsAfterCensus(true, true));
	TestFalse(TEXT("its own light stays lit once nothing claims it"), Rules.ReplacesLights());

	// A flight that could not be placed this frame (no actor and no pose) does not hide the body either.
	FAcSpellProjectileRules Unplaced;
	const bool bDrawFlight = Unplaced.Sight(AcTestOwnerSerial, true, true);
	TestTrue(TEXT("its flight should draw"), bDrawFlight);
	Unplaced.Flew(false);
	TestFalse(TEXT("but nothing drew, so the body stays"), Unplaced.WantsBodyHidden());
	return true;
}

#endif
