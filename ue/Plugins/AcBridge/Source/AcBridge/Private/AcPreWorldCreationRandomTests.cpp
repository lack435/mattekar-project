#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldNativeCreation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCharacterCreation.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldMatchedLook.h"
#include "AcPreWorldScreenTestFixture.h"
#include "Algo/AnyOf.h"
#include "Containers/Set.h"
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
	Gender.HairStyles[0].bIsBald = true;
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
		TestEqual(TEXT("with no hat"), Creator.Choice.Headgear.Style, -1);
		TestNotEqual(TEXT("and with hair"), Creator.Choice.HairStyle, 0);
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

	// The new screens' own roll: another look every time, and the build kept, as retail's.
	const AcCore::FCharacterCreation BeforeMatched = Creator.Choice;
	TestTrue(TEXT("a matched look rolls"), Creator.Randomize(EAcPreWorldCreationRandomScope::Appearance, true));
	TestTrue(TEXT("and is another, with the build kept"), !SameFace(Creator.Choice, BeforeMatched) &&
		SameBuild(Creator.Choice, BeforeMatched));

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

	Creator.Tables.CharacterGeneration.Heritages[5] = Heritage;
	// A server whose own DATs withhold a heritage neither lists it nor draws it.
	Creator.Rules.WithheldHeritages = {2, 4};
	Creator.BuildCatalog();
	TestFalse(TEXT("A withheld heritage is not listed"), Creator.Catalog.Options.ContainsByPredicate(
		[](const FAcPreWorldCreationOptionState& Option)
		{
			return Option.Kind == AC_PREWORLD_CREATION_OPTION_HERITAGE && (Option.NativeIndex == 2 || Option.NativeIndex == 4);
		}));
	TestEqual(TEXT("and the others are"), Creator.Catalog.HeritageCount, 3u);
	for (int32 Round = 0; Round < 12; ++Round)
	{
		TestTrue(TEXT("a random heritage is always an offered one"),
			Creator.Randomize(EAcPreWorldCreationRandomScope::Heritage) &&
			(Creator.Choice.Heritage == 1u || Creator.Choice.Heritage == 3u));
	}
	TestTrue(TEXT("and so is the first character, asked for a withheld one"), Creator.RandomizeFirst(2) &&
		(Creator.Choice.Heritage == 1u || Creator.Choice.Heritage == 3u));
	const uint32 Kept = Creator.Choice.Heritage;
	Creator.Rules.WithheldHeritages = {1, 2, 3, 4};
	TestFalse(TEXT("With none the client draws from, nothing is drawn"),
		Creator.Randomize(EAcPreWorldCreationRandomScope::Heritage));
	TestEqual(TEXT("and the choice stays"), static_cast<uint32>(Creator.Choice.Heritage), Kept);

	Creator.ClientRules = AcCore::ClassicGdlClientRules;
	Creator.Rules = Creator.ClientRules.GetCreationRules(true);
	Creator.BuildCatalog();
	TestEqual(TEXT("Classic GDL lists three heritages"), Creator.Catalog.HeritageCount, 3u);
	TestFalse(TEXT("and no Sanamar"), Creator.Catalog.Options.ContainsByPredicate(
		[](const FAcPreWorldCreationOptionState& Option)
		{
			return Option.Kind == AC_PREWORLD_CREATION_OPTION_START_AREA && Option.NativeIndex == 3;
		}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldMatchedLookTest,
	"Mattekar.UI.PreWorld.MatchedLook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldMatchedLookTest::RunTest(const FString&)
{
	constexpr uint32 Blond = 0x0F000B50u;
	constexpr uint32 Brown = 0x0F000B51u;
	constexpr uint32 Red = 0x0F000B57u;
	constexpr uint32 Russet = 6;
	constexpr uint32 Red14 = 14;
	constexpr uint32 Plum = 13;
	AcCore::FCharacterGenerationTables Tables;
	AcCore::FCreationGender Gender{};
	Gender.HairPaletteSetIds = {Blond, Brown, Red};
	Gender.ClothingColors = {2, 4, Plum, Russet, 7, 9, Red14};
	Gender.Headgear = Gender.Shirts = Gender.Trousers = Gender.Footwear = {{"Plain", 0x10000001, 1}};
	Tables.ClothingPaletteTemplates[0x10000001] = {2, 4, Plum, Russet, 7, 9, Red14};
	Tables.CharacterGeneration.Heritages[1].Genders = {{1, Gender}};
	// A custom server's DAT: hair, and dyes, that no table here knows.
	Gender.HairPaletteSetIds = {0x0F00FFFFu};
	Gender.ClothingColors = {Red14};
	Tables.CharacterGeneration.Heritages[2].Genders = {{1, Gender}};
	AcCore::FCharacterCreation Rolled;
	Rolled.Gender = 1;
	Rolled.HairColor = 0;
	Rolled.HairShade = 1.0;
	for (AcCore::FCreationClothing* Clothing : {&Rolled.Headgear, &Rolled.Shirt, &Rolled.Trousers, &Rolled.Footwear})
	{
		*Clothing = {0, Red14, 1.0};
	}
	bool bBareheaded = false;
	for (int32 Round = 0; Round < 32; ++Round)
	{
		AcCore::FCharacterCreation Known = Rolled;
		Known.Heritage = 1;
		Known.HairColor = Round % 3;
		AcPreWorldMatchedLook::Match(Tables, Known);
		TestTrue(TEXT("the hair is brown or red, never the blond that glares"), Known.HairColor == 1 || Known.HairColor == 2);
		TestTrue(TEXT("a red is no lighter than hair"), Known.HairColor != 2 || Known.HairShade <= 0.45);
		TestTrue(TEXT("the clothes leave the odd dye"), Known.Shirt.PaletteTemplateId != Red14 &&
			Known.Trousers.PaletteTemplateId != Red14 && Known.Footwear.PaletteTemplateId != Red14);
		TestTrue(TEXT("a cap is of the shirt's cloth"), Known.Headgear.Style < 0 ? Known.Headgear.PaletteTemplateId == 0u
			: Known.Headgear.PaletteTemplateId == Known.Shirt.PaletteTemplateId);
		bBareheaded |= Known.Headgear.Style < 0;

		AcCore::FCharacterCreation Custom = Rolled;
		Custom.Heritage = 2;
		AcPreWorldMatchedLook::Match(Tables, Custom);
		TestTrue(TEXT("what it does not know stays as rolled"), Custom.HairShade == 1.0 &&
			Custom.Shirt.PaletteTemplateId == Red14 && Custom.Shirt.Shade == 1.0);
	}
	TestTrue(TEXT("most go bareheaded"), bBareheaded);

	AcCore::FCreationGender& Haired = Tables.CharacterGeneration.Heritages[1].Genders.at(1);
	Haired.HairStyles.resize(3);
	Haired.HairStyles[0].bIsBald = Haired.HairStyles[2].bIsBald = true;
	AcCore::FCharacterCreation Head = Rolled;
	Head.Heritage = 1;
	Head.HairStyle = 2;
	AcPreWorldMatchedLook::GiveHair(Tables, Head);
	TestEqual(TEXT("a bald roll is given the one style with hair"), Head.HairStyle, 1);
	Haired.HairStyles[1].bIsBald = true;
	Head.HairStyle = 2;
	AcPreWorldMatchedLook::GiveHair(Tables, Head);
	TestEqual(TEXT("a people without any keeps its own head"), Head.HairStyle, 2);

	constexpr int32 UndeadSkins = 25;
	Gender.SkinPaletteSetId = 0x0F000B41u;
	Tables.CharacterGeneration.Heritages[11].Genders = {{1, Gender}};
	TSet<int32> Skins;
	for (int32 Round = 0; Round < 200; ++Round)
	{
		AcCore::FCharacterCreation Undead = Rolled;
		Undead.Heritage = 11;
		AcPreWorldMatchedLook::Match(Tables, Undead);
		Skins.Add(FMath::FloorToInt32(Undead.SkinShade * UndeadSkins));
	}
	const auto HasAny = [&Skins](std::initializer_list<int32> Colors)
	{
		return Algo::AnyOf(Colors, [&Skins](int32 Color) { return Skins.Contains(Color); });
	};
	TestFalse(TEXT("no Undead is rolled red, nor too dark for a face"), HasAny({0, 1, 10, 15, 20, 22, 24}));
	TestTrue(TEXT("but bone, teal and moss all are"), HasAny({5, 6, 7, 8, 9}) && HasAny({12, 13, 14}) && HasAny({17, 18, 19}));

	// The screen sends every edit back with the shades as floats: a roll that comes back so is still the roll.
	AcCore::FCharacterCreation Sent = Rolled;
	Sent.SkinShade = 13.5 / UndeadSkins;
	Sent.Shirt.Shade = 0.3;
	AcCore::FCharacterCreation Back = Sent;
	Back.SkinShade = static_cast<float>(Sent.SkinShade);
	Back.Shirt.Shade = static_cast<float>(Sent.Shirt.Shade);
	Back.Attributes[0] = Sent.Attributes[0] + 10;
	TestTrue(TEXT("an edit elsewhere leaves the look as rolled"), AcPreWorldMatchedLook::IsSame(Back, Sent));
	Back.Shirt.Shade = 0.31;
	TestFalse(TEXT("another shade is the player's"), AcPreWorldMatchedLook::IsSame(Back, Sent));
	return true;
}

#endif
