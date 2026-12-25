#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldNativeCreation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCharacterCreation.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldScreenTestFixture.h"
#include "Misc/AutomationTest.h"

// #6456: the hosted creator's slider balancing and per-page Random (re/wire/original-view-character-creation.md
// "Help, Random and attribute locks").

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCreationDragAttributeTest,
	"Mattekar.UI.PreWorld.CreationDragAttribute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCreationDragAttributeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The sequence measured on the stock client from a Sho's first profession (330 credits).
	AcPreWorldCreationProposal Draft{};
	const uint32 Start[6] = {40, 30, 100, 100, 50, 10};
	FMemory::Memcpy(Draft.attributes, Start, sizeof(Start));
	int32 Next = 0;
	uint8 Locked = 0;
	const auto Expect = [&](const TCHAR* What, std::initializer_list<uint32> Values, int32 ExpectedNext)
	{
		int32 Index = 0;
		for (uint32 Value : Values)
		{
			TestEqual(FString::Printf(TEXT("%s: attribute %d"), What, Index), Draft.attributes[Index], Value);
			++Index;
		}
		if (ExpectedNext >= 0)
		{
			TestEqual(FString::Printf(TEXT("%s: balancing resumes"), What), Next, ExpectedNext);
		}
	};
	TestTrue(TEXT("a fall is taken as asked"), AcPreWorldCreationCredits::DragAttribute(Draft, 330, 0, 10, Locked, Next));
	Expect(TEXT("Strength to 10"), {10, 30, 100, 100, 50, 10}, 0);
	AcPreWorldCreationCredits::DragAttribute(Draft, 330, 4, 200, Locked, Next);
	Expect(TEXT("Focus to 200"), {10, 10, 50, 50, 200, 10}, 4);
	Locked |= 1u << 1;
	AcPreWorldCreationCredits::DragAttribute(Draft, 330, 5, 200, Locked, Next);
	Expect(TEXT("Endurance locked, Self to 200"), {10, 10, 10, 10, 90, 200}, 5);
	AcPreWorldCreationCredits::DragAttribute(Draft, 330, 5, 250, Locked, Next);
	Expect(TEXT("Self to 250"), {10, 10, 10, 10, 40, 250}, -1);
	TestTrue(TEXT("a locked attribute still drags"), AcPreWorldCreationCredits::DragAttribute(Draft, 330, 1, 50, Locked, Next));
	Expect(TEXT("locked Endurance to 50"), {10, 50, 10, 10, 20, 230}, -1);
	AcPreWorldCreationCredits::DragAttribute(Draft, 330, 0, 300, Locked, Next);
	Expect(TEXT("Strength to 300 stops at the ceiling"), {240, 50, 10, 10, 10, 10}, 0);
	TestEqual(TEXT("the ceiling is the value once every unlocked other is at 10"),
		AcPreWorldCreationCredits::AttributeCeiling(Draft, 330, 0, Locked), 240);
	TestEqual(TEXT("another's ceiling takes the others down to 10 and keeps the locked one"),
		AcPreWorldCreationCredits::AttributeCeiling(Draft, 330, 2, Locked), 240);
	AcPreWorldCreationCredits::DragAttribute(Draft, 330, 2, 60, Locked, Next);
	Expect(TEXT("Coordination's rise comes off the one unlocked attribute above 10"), {190, 50, 60, 10, 10, 10}, 1);
	Locked |= (1u << 0) | (1u << 2);
	TestFalse(TEXT("a rise with every other attribute locked or at 10 changes nothing"),
		AcPreWorldCreationCredits::DragAttribute(Draft, 330, 3, 60, Locked, Next));
	TestFalse(TEXT("no attribute falls below 10"), AcPreWorldCreationCredits::DragAttribute(Draft, 330, 3, 0, Locked, Next));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCreationLockLifetimeTest,
	"Mattekar.UI.PreWorld.CreationLockLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCreationLockLifetimeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	OpenCreation(*Domain->GetModel());
	const FAcPreWorldCreationCatalogState Catalog = Domain->GetModel()->GetCreationCatalog();
	FAcPreWorldCreationStateState State = Domain->GetModel()->GetCreationState();
	const uint32 Heritage = State.Echo.heritage_key;
	const auto Present = [&](uint32 HeritageKey, int32 Template)
	{
		State.Echo.heritage_key = HeritageKey;
		State.Echo.template_index = Template;
		++State.StateGeneration;
		FAcUiModelTestAccess::SetPreWorldCreation(*Domain->GetModel(), Catalog, State);
		Domain->ForgetStaleCreationAttributeLocks();
	};
	Present(Heritage, 1);
	Domain->ToggleCreationAttributeLock(2);
	Domain->CreationBalanceNext = 4;
	TestTrue(TEXT("the lock holds"), Domain->IsCreationAttributeLocked(2));
	Present(Heritage, 1);
	TestTrue(TEXT("an unchanged heritage and profession keep the lock"), Domain->IsCreationAttributeLocked(2));
	// Any view's heritage or profession change, then a return to the old pair: the locks stay gone.
	Present(Heritage + 1u, 1);
	Present(Heritage, 1);
	TestFalse(TEXT("a heritage change and return does not bring the lock back"), Domain->IsCreationAttributeLocked(2));
	TestEqual(TEXT("balancing starts over"), Domain->CreationBalanceNext, 0);
	Domain->ToggleCreationAttributeLock(2);
	Present(Heritage, 2);
	Present(Heritage, 1);
	TestFalse(TEXT("a profession change and return does not bring the lock back"), Domain->IsCreationAttributeLocked(2));
	// With nothing locked, a drag's balancing position still belongs to its heritage and profession.
	Domain->ClearCreationAttributeLocks();
	Domain->CreationBalanceNext = 3;
	Present(Heritage, 2);
	TestEqual(TEXT("an unlocked profession change restarts balancing"), Domain->CreationBalanceNext, 0);

	Domain->NativeCreation = MakeShared<FAcPreWorldNativeCreation>();
	Domain->ToggleCreationAttributeLock(2);
	Domain->CreationBalanceNext = 3;
	Present(Heritage, 0);
	TestTrue(TEXT("a native fitted profession preserves the lock"), Domain->IsCreationAttributeLocked(2));
	TestEqual(TEXT("a native fit preserves the balancing position"), Domain->CreationBalanceNext, 3);
	return true;
}

// The kit creator shows no attribute locks, so a lock set in Original View holds nothing there: the kit's drag balances
// from every other attribute, and its ceiling counts them all. Original View's drag still keeps a locked one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldKitIgnoresLocksTest,
	"Mattekar.UI.PreWorld.KitCreatorIgnoresAttributeLocks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldKitIgnoresLocksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	// OpenCreation's attributes run 10, 30, ... 110; Self (5) is locked, then Strength (0) is raised by 50.
	const auto DragWithSelfLocked = [this](bool bHonorLocks, int32& OutCeiling, int32& OutUnlockedCeiling)
	{
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		OpenCreation(*Domain->GetModel());
		FAcUiModelTestAccess::SetPreWorldOperationSender(*Domain, [](uint32) { return true; });
		Domain->ToggleCreationAttributeLock(5);
		TestTrue(TEXT("Self is locked"), Domain->IsCreationAttributeLocked(5));
		OutCeiling = Domain->GetCreationAttributeCeiling(0);
		OutUnlockedCeiling = AcPreWorldCreationCredits::AttributeCeiling(Domain->GetPresentedCreation(),
			Domain->GetPresentedTotalAttributeCredits(), 0, 0u);
		const uint32 SelfBefore = Domain->GetPresentedCreation().attributes[5];
		TestTrue(TEXT("the drag applies"), Domain->DragCreationAttribute(0, 60, bHonorLocks));
		TestEqual(TEXT("Strength rises"), Domain->GetPresentedCreation().attributes[0], 60u);
		return Domain->GetPresentedCreation().attributes[5] != SelfBefore;
	};
	int32 Ceiling = 0;
	int32 Unlocked = 0;
	TestFalse(TEXT("Original View's drag keeps its locked Self"), DragWithSelfLocked(true, Ceiling, Unlocked));
	TestTrue(TEXT("the kit's drag balances from Self too"), DragWithSelfLocked(false, Ceiling, Unlocked));
	TestEqual(TEXT("the kit's ceiling counts the locked attribute as free"), Ceiling, Unlocked);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldNativeRandomScopeTest,
	"Mattekar.UI.PreWorld.NativeRandomScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldNativeRandomScopeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcPreWorldNativeCreation Creator;
	AcCore::FCreationGender Gender{};
	Gender.Eyes.resize(3);
	Gender.Noses.resize(3);
	Gender.Mouths.resize(3);
	Gender.HairPaletteSetIds.resize(3);
	Gender.EyePaletteIds.resize(3);
	Gender.HairStyles.resize(3);
	Gender.ClothingColors = {7, 8};
	Gender.Headgear = Gender.Shirts = Gender.Trousers = Gender.Footwear =
		{{"Plain", 0x10000001, 1}, {"Fancy", 0x10000001, 2}};
	AcCore::FCreationHeritage Heritage{};
	Heritage.AttributeCredits = 330;
	Heritage.SkillCredits = 20;
	Heritage.PrimaryStartingAreas = {0, 1};
	Heritage.Genders = {{1, Gender}, {2, Gender}};
	Heritage.Templates.resize(7);
	for (int32 Index = 0; Index < 7; ++Index)
	{
		Heritage.Templates[Index].Attributes = {55 + Index, 55, 55, 55, 55, 55 - Index};
	}
	for (uint32 HeritageId = 1; HeritageId <= 3; ++HeritageId)
	{
		Creator.Tables.CharacterGeneration.Heritages.emplace(HeritageId, Heritage);
	}
	Creator.Tables.CharacterGeneration.StartingAreas = {{"Holtburg", {}}, {"Yaraq", {}}, {"Shoushi", {}}};
	Creator.Tables.ClothingPaletteTemplates[0x10000001] = {7, 8};
	Creator.Tables.Skills[1].Costs = {4, 8};
	Creator.Tables.Skills[2].Costs = {4, 8};
	Creator.Tables.Skills[3].Costs = {6, 12};
	Creator.Choice.Heritage = 2;
	Creator.Choice.Gender = 2;
	Creator.Choice.Template = 1;
	if (!TestTrue(TEXT("the fixture fits"), Creator.Refit(Creator.Choice, true, true)))
	{
		return false;
	}
	for (int32 Round = 0; Round < 8; ++Round)
	{
		TestTrue(TEXT("the first character rolls"), Creator.RandomizeFirst(3));
		TestEqual(TEXT("and is of the heritage whose place stands"), Creator.Choice.Heritage, 3u);
		TestEqual(TEXT("with nothing on its head"), Creator.Choice.Headgear.Style, -1);
	}
	TestTrue(TEXT("a heritage the draw never gives rolls any"), Creator.RandomizeFirst(11));
	TestNotEqual(TEXT("but not that one"), Creator.Choice.Heritage, 11u);
	const auto SameFace = [](const AcCore::FCharacterCreation& A, const AcCore::FCharacterCreation& B)
	{
		return A.Eyes == B.Eyes && A.Nose == B.Nose && A.Mouth == B.Mouth && A.HairColor == B.HairColor &&
			A.EyeColor == B.EyeColor && A.HairStyle == B.HairStyle && A.SkinShade == B.SkinShade &&
			A.HairShade == B.HairShade;
	};
	const auto SameClothing = [](const AcCore::FCharacterCreation& A, const AcCore::FCharacterCreation& B)
	{
		const auto Same = [](const AcCore::FCreationClothing& X, const AcCore::FCreationClothing& Y)
		{
			return X.Style == Y.Style && X.PaletteTemplateId == Y.PaletteTemplateId && X.Shade == Y.Shade;
		};
		return Same(A.Headgear, B.Headgear) && Same(A.Shirt, B.Shirt) && Same(A.Trousers, B.Trousers) &&
			Same(A.Footwear, B.Footwear);
	};
	const auto SameBuild = [](const AcCore::FCharacterCreation& A, const AcCore::FCharacterCreation& B)
	{
		return A.Template == B.Template && A.Attributes == B.Attributes && A.Skills == B.Skills;
	};
	for (int32 Round = 0; Round < 8; ++Round)
	{
		AcCore::FCharacterCreation Before = Creator.Choice;
		TestTrue(TEXT("Face rolls"), Creator.Randomize(EAcPreWorldCreationRandomScope::Face));
		const AcCore::FCharacterCreation& Face = Creator.Choice;
		TestTrue(TEXT("Face picks other features"), Face.Eyes != Before.Eyes && Face.Nose != Before.Nose &&
			Face.Mouth != Before.Mouth && Face.HairColor != Before.HairColor && Face.EyeColor != Before.EyeColor &&
			Face.HairStyle != Before.HairStyle);
		TestTrue(TEXT("Face keeps the clothes and build"), SameClothing(Face, Before) && SameBuild(Face, Before) &&
			Face.StartingArea == Before.StartingArea && Face.Heritage == Before.Heritage);

		Before = Creator.Choice;
		TestTrue(TEXT("Clothing rolls"), Creator.Randomize(EAcPreWorldCreationRandomScope::Clothing));
		const AcCore::FCharacterCreation& Clothes = Creator.Choice;
		TestTrue(TEXT("Clothing picks other styles and colours"), Clothes.Headgear.Style != Before.Headgear.Style &&
			Clothes.Shirt.Style != Before.Shirt.Style && Clothes.Shirt.PaletteTemplateId != Before.Shirt.PaletteTemplateId &&
			Clothes.Footwear.Style != Before.Footwear.Style);
		TestTrue(TEXT("Clothing keeps the face and build"), SameFace(Clothes, Before) && SameBuild(Clothes, Before));

		Before = Creator.Choice;
		TestTrue(TEXT("Appearance rolls"), Creator.Randomize(EAcPreWorldCreationRandomScope::Appearance));
		TestTrue(TEXT("Appearance picks another face and other clothes"),
			!SameFace(Creator.Choice, Before) && !SameClothing(Creator.Choice, Before));
		TestTrue(TEXT("Appearance keeps the build"), SameBuild(Creator.Choice, Before));

		Before = Creator.Choice;
		TestTrue(TEXT("Profession rolls"), Creator.Randomize(EAcPreWorldCreationRandomScope::Profession));
		const AcCore::FCharacterCreation& Profession = Creator.Choice;
		TestTrue(TEXT("Profession picks another profession, never custom"),
			Profession.Template != Before.Template && Profession.Template >= 1 && Profession.Template <= 6);
		TestTrue(TEXT("Profession applies its attributes"),
			Profession.Attributes == Heritage.Templates[Profession.Template].Attributes);
		TestTrue(TEXT("Profession keeps the look"), SameFace(Profession, Before) && SameClothing(Profession, Before));

		Before = Creator.Choice;
		TestTrue(TEXT("Skills roll"), Creator.Randomize(EAcPreWorldCreationRandomScope::Skills));
		TestTrue(TEXT("Skills stay within the credits"),
			AcCore::GetSpentCreationSkillCredits(Creator.Tables, Creator.Choice) <= Heritage.SkillCredits);
		TestTrue(TEXT("Skills spend what they can"),
			AcCore::GetSpentCreationSkillCredits(Creator.Tables, Creator.Choice) + 6 > Heritage.SkillCredits);
		TestTrue(TEXT("Skills keep attributes and profession"), Creator.Choice.Attributes == Before.Attributes &&
			Creator.Choice.Template == Before.Template && SameFace(Creator.Choice, Before));

		Before = Creator.Choice;
		Creator.Randomize(EAcPreWorldCreationRandomScope::Town);
		TestTrue(TEXT("Town changes only the town"), SameFace(Creator.Choice, Before) &&
			SameClothing(Creator.Choice, Before) && SameBuild(Creator.Choice, Before));

		Before = Creator.Choice;
		TestTrue(TEXT("Heritage rolls"), Creator.Randomize(EAcPreWorldCreationRandomScope::Heritage));
		TestEqual(TEXT("Heritage keeps the gender"), Creator.Choice.Gender, Before.Gender);
		TestEqual(TEXT("Heritage applies the same profession"), Creator.Choice.Template, Before.Template);
		TestTrue(TEXT("Heritage picks one of its primary towns"), Creator.Choice.StartingArea <= 1u);

		TestTrue(TEXT("Character rolls"), Creator.Randomize(EAcPreWorldCreationRandomScope::Character));
		TestTrue(TEXT("Character picks an offered heritage"),
			Creator.Choice.Heritage >= 1u && Creator.Choice.Heritage <= 3u);
	}

	Creator.ClientRules = AcCore::FindClientRuleProfile("darkdestiny.xyz", 9000);
	Creator.Rules.bAllowHeritageFourAndSanamar = true;
	Creator.Tables.CharacterGeneration.Heritages.emplace(4, Heritage);
	Creator.Tables.CharacterGeneration.Heritages[5].Name = "No appearance choices";
	Creator.Tables.CharacterGeneration.StartingAreas.push_back({"Sanamar", {}});
	Creator.BuildCatalog();
	TestEqual(TEXT("Manual selection still offers the fourth heritage and skips empty DAT entries"),
		Creator.Catalog.HeritageCount, 4u);
	const FAcPreWorldCreationOptionState* StartingArea = Creator.Catalog.Options.FindByPredicate(
		[](const FAcPreWorldCreationOptionState& Option)
		{
			return Option.Kind == AC_PREWORLD_CREATION_OPTION_START_AREA && Option.NativeIndex == 3;
		});
	if (TestNotNull(TEXT("The renamed starting town is selectable"), StartingArea))
	{
		TestEqual(TEXT("Character creation displays the profile's town name"), StartingArea->Label, FString(TEXT("Random")));
	}
	return true;
}

#endif
