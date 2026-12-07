#include "AcPreWorldCreationSkills.h"

#include "AcCharacterDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #2155: the skills page's score and sections, pure over a definition and the draft (retail's
// CharGenState_GetSkillScore and gmCGSkillsPage's four sections).

static FAcCharacterCatalogEntry MakeSkillDefinition(uint32 X, uint32 Attribute1, uint32 Y, uint32 Attribute2,
	uint32 Divisor, uint32 MinimumLevel)
{
	FAcCharacterCatalogEntry Definition;
	Definition.FormulaX = X;
	Definition.Attribute1 = Attribute1;
	Definition.FormulaY = Y;
	Definition.Attribute2 = Attribute2;
	Definition.FormulaDivisor = Divisor;
	Definition.MinimumLevel = MinimumLevel;
	return Definition;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCreationSkillsTest,
	"Mattekar.UI.PreWorld.CreationSkills",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCreationSkillsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldCreationSkills;
	AcPreWorldCreationProposal Draft{};
	// Strength, Endurance, Coordination, Quickness, Focus, Self: the proposal's order.
	const uint32 Attributes[6] = {10u, 20u, 100u, 10u, 40u, 60u};
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Draft.attributes[Index] = Attributes[Index];
	}
	Draft.skill_count = 4u;
	Draft.skill_levels[0] = 2u;
	Draft.skill_levels[1] = 1u;
	Draft.skill_levels[2] = 3u;
	Draft.skill_levels[3] = 1u;

	// Melee Defense, (Quickness + Coordination) / 3, trained: (10 + 100) / 3 rounds to 37, +5.
	const FAcCharacterCatalogEntry MeleeDefense = MakeSkillDefinition(1u, 3u, 1u, 4u, 3u, 1u);
	TestEqual(TEXT("Melee Defense trained at Coordination 100, Quickness 10"), SkillScore(&MeleeDefense, Draft, 0u), 42);
	// The formula's 3 is Quickness and 4 Coordination, which the proposal holds the other way round.
	const FAcCharacterCatalogEntry Coordination = MakeSkillDefinition(1u, 4u, 0u, 0u, 2u, 1u);
	TestEqual(TEXT("selector 4 reads Coordination (100 / 2, untrained)"), SkillScore(&Coordination, Draft, 1u), 50);
	const FAcCharacterCatalogEntry Quickness = MakeSkillDefinition(2u, 3u, 0u, 0u, 3u, 1u);
	TestEqual(TEXT("selector 3 reads Quickness (2 x 10 / 3 rounds to 7, +10 specialized)"),
		SkillScore(&Quickness, Draft, 2u), 17);
	const FAcCharacterCatalogEntry Half = MakeSkillDefinition(1u, 2u, 1u, 5u, 8u, 0u);
	TestEqual(TEXT("a half rounds up ((Endurance + Focus) / 8 = 7.5, untrained)"), SkillScore(&Half, Draft, 1u), 8);
	const FAcCharacterCatalogEntry LifeMagic = MakeSkillDefinition(1u, 5u, 1u, 6u, 4u, 2u);
	TestEqual(TEXT("an untrained skill below its minimum level scores nothing"), SkillScore(&LifeMagic, Draft, 3u), 0);
	TestEqual(TEXT("and scores once trained ((Focus + Self) / 4 + 5)"), SkillScore(&LifeMagic, Draft, 0u), 30);
	TestEqual(TEXT("no definition, no score"), SkillScore(nullptr, Draft, 0u), 0);
	const FAcCharacterCatalogEntry NoDivisor = MakeSkillDefinition(1u, 1u, 0u, 0u, 0u, 0u);
	TestEqual(TEXT("a zero divisor scores nothing"), SkillScore(&NoDivisor, Draft, 0u), 0);
	FAcCharacterCatalogEntry Offset = MakeSkillDefinition(1u, 5u, 0u, 0u, 3u, 0u);
	Offset.FormulaW = 5u;
	TestEqual(TEXT("w adds to the numerator ((40 + 5) / 3 = 15, untrained)"), SkillScore(&Offset, Draft, 1u), 15);

	// The sections, in retail's order.
	TestTrue(TEXT("specialized and trained"), SkillSection(3u, 2u) == ESection::Specialized &&
		SkillSection(2u, 2u) == ESection::Trained);
	TestTrue(TEXT("untrained is usable below minimum class 2"), SkillSection(1u, 1u) == ESection::UseableUntrained &&
		SkillSection(1u, 0u) == ESection::UseableUntrained);
	TestTrue(TEXT("and unusable at 2"), SkillSection(1u, 2u) == ESection::UnuseableUntrained);
	TestTrue(TEXT("an unavailable skill is not shown"), SkillSection(0u, 1u) == ESection::Hidden);
	TestEqual(TEXT("training's bonus"), LevelBonus(2u), TrainedBonus);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
