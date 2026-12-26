#include "AcRetailCharacterText.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPlayerDescription.h"
#include "AcCore/AcUiStrings.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcCharacterVitae.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/AutomationTest.h"

namespace
{
	class FReportAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem&, EAcOriginalViewItemArtUse) const override
		{
			return {};
		}

		FSlateFontInfo ResolveFont(FName, const FSlateFontInfo& StockFont) const override
		{
			return StockFont;
		}

		FString FindRetailRankTitle(uint32 Rank, uint32 Heritage, uint32 Gender) const override
		{
			return Rank == 1 && Heritage == 1 && Gender == 1 ? TEXT("Yeoman") : FString();
		}

		FString FormatRetailText(uint32, const char* Row, const TMap<uint32, FString>& Values) const override
		{
			const FString Name = ANSI_TO_TCHAR(Row);
			if (Name == TEXT("ID_StatManagement_Footer_SkillCreditsToRaiseLabel"))
			{
				return TEXT("Skill Credits To Train:");
			}
			if (Name == TEXT("ID_StatManagement_Footer_SkillCreditsLabel"))
			{
				return TEXT("Skill Credits Available:");
			}
			if (Name == TEXT("ID_StatManagement_Header_TotalXPValue"))
			{
				return Values.FindRef(AcCore::HashUiStringToken("TOTAL_EXPERIENCE"));
			}
			if (Name == TEXT("ID_StatManagement_Header_XPToLevelMeterValue"))
			{
				return Values.FindRef(AcCore::HashUiStringToken("EXPERIENCE_TO_LEVEL"));
			}
			if (Name == TEXT("ID_StatManagement_Header_XPToLevelMeterInfinity"))
			{
				return TEXT("Infinity!");
			}
			if (!Name.StartsWith(TEXT("ID_CharacterInfo_Luminance_")) &&
				!Name.StartsWith(TEXT("ID_CharacterInfo_Augmentation_")) &&
				Name != TEXT("ID_CharacterInfo_Load_None"))
			{
				return {};
			}
			const FString* Count = Values.Find(AcCore::HashUiStringToken("NUM_AUGMENTATIONS"));
			return Count ? Name + TEXT(":") + *Count + TEXT("\n") : Name + TEXT("\n");
		}
	};

	class FExperienceWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		void SetMeterValue(uint32 ElementId, float Value) override { Meters.Add(ElementId, Value); }
		void SetText(uint32 ElementId, const FString& Text) override { Texts.Add(ElementId, Text); }
		void SetChildText(uint32 Parent, uint32 Child, const FString& Text) override
		{
			ChildTexts.Add({Parent, Child}, Text);
		}
		void SetChildTextColors(uint32 Parent, uint32 Child, const TArray<FAcRetailTextColorRange>& Colors) override
		{
			ChildColors.Add({Parent, Child}, Colors);
		}
		void SetChildVisible(uint32 Parent, uint32 Child, bool bVisible) override
		{
			ChildVisibility.Add({Parent, Child}, bVisible);
		}
		void SetChildGhosted(uint32 Parent, uint32 Child, bool bGhosted) override
		{
			ChildGhosted.Add({Parent, Child}, bGhosted);
		}
		void SetState(uint32 ElementId, uint32 State) override { States.Add(ElementId, State); }
		void SetVisible(uint32 ElementId, bool bVisible) override { Visibility.Add(ElementId, bVisible); }
		const FSlateBrush& GetBrush() override { return Brush; }

		TMap<uint32, float> Meters;
		TMap<uint32, FString> Texts;
		TMap<uint32, bool> Visibility;
		TMap<uint32, uint32> States;
		TMap<TPair<uint32, uint32>, FString> ChildTexts;
		TMap<TPair<uint32, uint32>, TArray<FAcRetailTextColorRange>> ChildColors;
		TMap<TPair<uint32, uint32>, bool> ChildVisibility;
		TMap<TPair<uint32, uint32>, bool> ChildGhosted;

	private:
		FSlateBrush Brush;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailCharacterExperienceTest, "Mattekar.UI.OriginalView.CharacterSheet.Experience",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailCharacterIdentityTest, "Mattekar.UI.OriginalView.CharacterSheet.Identity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailCharacterFooterTest, "Mattekar.UI.OriginalView.CharacterSheet.Footer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailCharacterSkillColorTest,
	"Mattekar.UI.OriginalView.CharacterSheet.SkillValueColor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailCharacterSkillColorTest::RunTest(const FString& Parameters)
{
	using AcRetailCharacter::StatValueColor;
	TestEqual(TEXT("Finesse 67 is green with raw 77 and 20 percent Vitae"),
		StatValueColor(67, 77, 0.8f).Get(0), 0xFF00FF00u);
	TestFalse(TEXT("Vitae alone keeps the layout color"), StatValueColor(62, 77, 0.8f).IsSet());
	TestEqual(TEXT("a value below the penalized raw value is red"),
		StatValueColor(61, 77, 0.8f).Get(0), 0xFFFF0000u);
	TestFalse(TEXT("the raw value is rounded before comparison"), StatValueColor(86, 100, 0.856f).IsSet());
	TestEqual(TEXT("an ordinary penalty below raw remains red"), StatValueColor(50, 55).Get(0), 0xFFFF0000u);
	return true;
}

bool FAcRetailCharacterFooterTest::RunTest(const FString& Parameters)
{
	FExperienceWindow Window;
	const FReportAppearance Appearance;
	constexpr uint32 Raise = 0x10000241;
	const uint32 Train = AcRetailCharacter::SelectAdvancementFooter(Window, true, false);
	TestEqual(TEXT("untrained selects the plain footer, not the XP meter"), Train, 0x10000241u);
	TestEqual(TEXT("untrained selection state"), Window.States.FindRef(0x10000226), 0x10000012u);
	TestEqual(TEXT("trained skills select the progress footer"),
		AcRetailCharacter::SelectAdvancementFooter(Window, true, true), 0x10000247u);
	TestEqual(TEXT("trained skill selection state"), Window.States.FindRef(0x10000226), 0x10000013u);
	TestEqual(TEXT("no selection restores the idle footer"),
		AcRetailCharacter::SelectAdvancementFooter(Window, false, true), 0x10000240u);
	const TPair<uint32, uint32> Title(Raise, 0x1000024E);
	AcRetailCharacter::UpdateRaiseTitle(Window, Raise, TEXT("Strength"), 51, 51, {}, 1.0f);
	TestEqual(TEXT("primary footer includes effective value"), Window.ChildTexts.FindRef(Title), TEXT("Strength: 51"));
	TestTrue(TEXT("unchanged value has no colored suffix"), Window.ChildColors.FindRef(Title).IsEmpty());
	AcRetailCharacter::UpdateRaiseTitle(Window, Raise, TEXT("Health"), 47, 47, 40, 1.0f);
	TestEqual(TEXT("vital uses current and effective maximum"), Window.ChildTexts.FindRef(Title), TEXT("Health: 40/47"));
	AcRetailCharacter::UpdateRaiseTitle(Window, Raise, TEXT("Creature Enchantment"), 82, 77, {}, 1.0f);
	const FString SkillTitle = Window.ChildTexts.FindRef(Title);
	const auto Colors = Window.ChildColors.FindRef(Title);
	TestEqual(TEXT("positive modifier retains its explicit sign"), SkillTitle, TEXT("Creature Enchantment: 82 (+5)"));
	if (TestEqual(TEXT("only the modifier is styled"), Colors.Num(), 1))
	{
		TestEqual(TEXT("prefix keeps its layout color"), SkillTitle.Mid(Colors[0].Start, Colors[0].Count), TEXT(" (+5)"));
		TestEqual(TEXT("positive is green"), Colors[0].Color, 0xFF00FF00u);
	}
	const FAcCharacterVitae Vitae = FAcCharacterVitae::FromBridge(true, 0.8549f, 0, 0);
	TestEqual(TEXT("the footer retains unrounded vitae"), Vitae.Multiplier, 0.8549f);
	AcRetailCharacter::UpdateRaiseTitle(Window, Raise, TEXT("Health"), 80, 100, 70, Vitae.Multiplier);
	TestEqual(TEXT("vitae and other penalties stay separate"), Window.ChildTexts.FindRef(Title), TEXT("Health: 70/80 (-15) (-5)"));
	const auto PenaltyColors = Window.ChildColors.FindRef(Title);
	if (TestEqual(TEXT("two penalty runs"), PenaltyColors.Num(), 2))
	{
		TestEqual(TEXT("vitae uses the layout's cyan color"), PenaltyColors[0].Color, 0xFF7FFFFFu);
		TestEqual(TEXT("other penalty is red"), PenaltyColors[1].Color, 0xFFFF0000u);
	}
	AcRetailCharacter::UpdateRaiseTitle(Window, Raise, TEXT("Health"), 86, 100, 70, 0.856f);
	TestEqual(TEXT("vitae rounds the modified raw value before subtraction"),
		Window.ChildTexts.FindRef(Title), TEXT("Health: 70/86 (-14)"));
	AcRetailCharacter::UpdateRaiseTitle(Window, Raise, TEXT("Strength"), 51, 51, {}, 1.0f);
	TestTrue(TEXT("selecting an unmodified stat clears the previous runs"), Window.ChildColors.FindRef(Title).IsEmpty());
	AcRetailCharacter::UpdateTrainingFooter(Window, Appearance, Train, TEXT("Armor Tinkering"), 4, 5, true);
	TestEqual(TEXT("train cost has its label"), Window.ChildTexts.FindRef({Train, 0x10000242}), TEXT("Skill Credits To Train:"));
	TestEqual(TEXT("train cost"), Window.ChildTexts.FindRef({Train, 0x10000243}), TEXT("4"));
	TestEqual(TEXT("credits replace XP label"), Window.ChildTexts.FindRef({Train, 0x10000244}), TEXT("Skill Credits Available:"));
	TestEqual(TEXT("available credits replace XP"), Window.ChildTexts.FindRef({Train, 0x10000245}), TEXT("5"));
	TestFalse(TEXT("train never shows +10"), Window.ChildVisibility.FindRef({Train, 0x100005EB}));
	TestFalse(TEXT("eligible train arrow is enabled"), Window.ChildGhosted.FindRef({Train, 0x10000246}));
	AcRetailCharacter::UpdateTrainingFooter(Window, Appearance, Train, TEXT("Armor Tinkering"), 4, 3, false);
	TestTrue(TEXT("unaffordable train arrow is ghosted"), Window.ChildGhosted.FindRef({Train, 0x10000246}));
	TestEqual(TEXT("train title stays the skill name"), Window.ChildTexts.FindRef({Train, 0x1000024E}), TEXT("Armor Tinkering"));
	return true;
}

bool FAcRetailCharacterIdentityTest::RunTest(const FString& Parameters)
{
	const FReportAppearance Appearance;
	FExperienceWindow Window;
	AcCore::FPlayerDescriptionQualities Qualities;
	Qualities.Properties.Strings.Entries[1].Text = "+Fixture";
	auto& Integers = Qualities.Properties.Integers.Entries;
	Integers[30] = 1;
	Integers[188] = 1;
	Integers[113] = 1;
	AcRetailCharacter::UpdateIdentityHeader(Window, Appearance, TEXT("Fallback"), &Qualities);
	TestEqual(TEXT("current qualities resolve the rank before the name without a Social snapshot"),
		Window.Texts.FindRef(0x10000231), TEXT("Yeoman +Fixture"));
	Integers[30] = 0;
	AcRetailCharacter::UpdateIdentityHeader(Window, Appearance, TEXT("Fallback"), &Qualities);
	TestEqual(TEXT("an unranked character clears the old prefix"), Window.Texts.FindRef(0x10000231), TEXT("+Fixture"));
	Integers[30] = 1;
	Integers[188] = 999;
	AcRetailCharacter::UpdateIdentityHeader(Window, Appearance, TEXT("Fallback"), &Qualities);
	TestEqual(TEXT("an unresolved title leaves a bare name"), Window.Texts.FindRef(0x10000231), TEXT("+Fixture"));
	AcRetailCharacter::UpdateIdentityHeader(Window, Appearance, TEXT("Fallback"), nullptr);
	TestEqual(TEXT("without character qualities the profile supplies its name"),
		Window.Texts.FindRef(0x10000231), TEXT("Fallback"));
	return true;
}

bool FAcRetailCharacterExperienceTest::RunTest(const FString& Parameters)
{
	const FReportAppearance Appearance;
	FExperienceWindow Window;
	const TArray<int64> Thresholds({0, 100, 500});

	AcRetailCharacter::UpdateExperienceHeader(Window, Appearance, 1, 200, Thresholds, nullptr);
	TestEqual(TEXT("Level"), Window.Texts.FindRef(0x1000023B), FString(TEXT("1")));
	TestEqual(TEXT("Total XP"), Window.Texts.FindRef(0x10000235), FString(TEXT("200")));
	TestEqual(TEXT("XP to next level"), Window.Texts.FindRef(0x10000238), FString(TEXT("300")));
	TestEqual(TEXT("Quarter of the current interval"), Window.Meters.FindRef(0x10000236), 0.25f);

	AcRetailCharacter::UpdateExperienceHeader(Window, Appearance, 2, 500, Thresholds, nullptr);
	TestEqual(TEXT("Cap uses the Infinity row"), Window.Texts.FindRef(0x10000238), FString(TEXT("Infinity!")));
	TestEqual(TEXT("Cap clears the previously filled meter"), Window.Meters.FindRef(0x10000236), 0.0f);

	AcRetailCharacter::UpdateExperienceHeader(Window, Appearance, 2, 510, Thresholds, nullptr);
	TestEqual(TEXT("A nonzero difference still uses the numeric row"), Window.Texts.FindRef(0x10000238),
		FString(TEXT("-10")));

	AcRetailCharacter::UpdateExperienceHeader(Window, Appearance, 2, 500, {}, nullptr);
	TestTrue(TEXT("Missing table clears the remaining XP label"), Window.Texts.FindRef(0x10000238).IsEmpty());

	AcCore::FPlayerDescriptionQualities Qualities;
	Qualities.Properties.LongIntegers.Entries[6] = 42;
	Qualities.Properties.LongIntegers.Entries[7] = 900;
	AcRetailCharacter::UpdateExperienceHeader(Window, Appearance, 199, 500, {}, &Qualities);
	TestFalse(TEXT("Luminance remains hidden below level 200"), Window.Visibility.FindRef(0x100005C5));
	AcRetailCharacter::UpdateExperienceHeader(Window, Appearance, 200, 500, {}, &Qualities);
	TestTrue(TEXT("Luminance label appears at level 200"), Window.Visibility.FindRef(0x100005C5));
	TestTrue(TEXT("Luminance value appears at level 200"), Window.Visibility.FindRef(0x100005C6));
	TestEqual(TEXT("Available luminance and its maximum"), Window.Texts.FindRef(0x100005C6),
		FString(TEXT("42 / 900")));
	Qualities.Properties.LongIntegers.Entries.erase(7);
	AcRetailCharacter::UpdateExperienceHeader(Window, Appearance, 200, 500, {}, &Qualities);
	TestFalse(TEXT("Absent maximum hides the previous label"), Window.Visibility.FindRef(0x100005C5));
	TestFalse(TEXT("Absent maximum hides the previous value"), Window.Visibility.FindRef(0x100005C6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailCharacterReportTest, "Mattekar.UI.OriginalView.CharacterInformation.Report",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailCharacterReportTest::RunTest(const FString& Parameters)
{
	AcCore::FPlayerDescriptionQualities Qualities;
	const FReportAppearance Appearance;
	const auto Report = [&]()
	{
		TArray<FString> Lines = AcRetailCharacter::BuildInformation(Qualities, Appearance, 20, 100);
		Lines.RemoveAll([](const FString& Line) { return Line.IsEmpty(); });
		return FString::Join(Lines, TEXT("\n"));
	};
	TestEqual(TEXT("The report retains its header and load line without ranks"), Report(),
		TEXT("ID_CharacterInfo_Luminance_Header\nID_CharacterInfo_Load_None"));

	auto& Integers = Qualities.Properties.Integers.Entries;
	Integers[218] = 3;
	Integers[229] = 1;
	Integers[326] = 1;
	Integers[333] = 7;
	Integers[334] = -1;
	Integers[339] = 2;
	Integers[344] = 4;
	TestEqual(TEXT("The report preserves order, splits ranks and formats the values that each row takes"), Report(),
		TEXT("ID_CharacterInfo_Luminance_Header\n")
		TEXT("ID_CharacterInfo_Luminance_Base_Damage:5\n")
		TEXT("ID_CharacterInfo_Luminance_Spec_Damage:2\n")
		TEXT("ID_CharacterInfo_Luminance_Base_Mana_Use:10\n")
		TEXT("ID_CharacterInfo_Luminance_Spec_Skilled_Spec:8\n")
		TEXT("ID_CharacterInfo_Augmentation_Attribute_Strength:3\n")
		TEXT("ID_CharacterInfo_Augmentation_ExtraPackSlot\n")
		TEXT("ID_CharacterInfo_Augmentation_JackOfAllTrades\n")
		TEXT("ID_CharacterInfo_Load_None"));
	TArray<FString> Classic = AcRetailCharacter::BuildInformation(Qualities, Appearance, 20, 100, AcCore::ClassicGdlClientRules);
	Classic.RemoveAll([](const FString& Line) { return Line.IsEmpty(); });
	TestEqual(TEXT("A classic GDL server's has no luminance and augmentations"), FString::Join(Classic, TEXT("\n")),
		FString(TEXT("ID_CharacterInfo_Load_None")));
	return true;
}

#endif
