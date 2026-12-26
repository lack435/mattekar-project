#include "AcHoverCardBuilder.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterModel.h"
#include "AcHudLayoutTestViewport.h"
#include "AcItemExamineLines.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidget.h"
#include "AcPaperDollPortrait.h"
#include "AcSpellIconArt.h"
#include "AcTooltipWidget.h"
#include "AcUiInventoryModel.h"
#include "AcUiModelTestAccess.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiHoverCard.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiRichTooltip.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHoverCardThemeFlagTest,
	"Mattekar.UI.HoverCard.ThemeFlagSelectsLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHoverCardThemeFlagTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	ON_SCOPE_EXIT { AcUiTheme::Apply(SavedTheme); };

	const TSharedRef<const FAcUiResolvedTheme> Mattekar = AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar);
	const TSharedRef<const FAcUiResolvedTheme> Classic = AcUiTheme::LoadFromDisk(EAcUiStyle::Classic);
	const TSharedRef<const FAcUiResolvedTheme> Acui = AcUiTheme::LoadFromDisk(EAcUiStyle::Acui);

	AcUiTheme::Apply(Mattekar);
	TestFalse(TEXT("Mattekar keeps hover card disabled"), AcUiTheme::UsesHoverCardLayout());

	AcUiTheme::Apply(Classic);
	TestFalse(TEXT("Classic keeps hover card disabled"), AcUiTheme::UsesHoverCardLayout());

	AcUiTheme::Apply(Acui);
	TestTrue(TEXT("ACUI enables hover card layout"), AcUiTheme::UsesHoverCardLayout());
	TestEqual(TEXT("ACUI hover card width is 351"), AcUiTheme::Get().Refs.HoverCardLayout.Width, 351.0f, 0.001f);
	TestEqual(TEXT("ACUI hover card side margin is 14"), AcUiTheme::Get().Refs.HoverCardLayout.SideMargin, 14.0f, 0.001f);
	TestEqual(TEXT("ACUI hover card row height is 23"), AcUiTheme::Get().Refs.HoverCardLayout.RowHeight, 23.0f, 0.001f);

	// Turning hoverCardLayout.enabled on in any non-ACUI theme activates the layout using that theme's tokens.
	const TSharedRef<const FAcUiResolvedTheme> Custom = AcUiTheme::Resolve(
		TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":16,\"hoverCardLayout\":{\"enabled\":true,\"width\":380,"
			"\"verticalPadding\":16,\"headGap\":12,\"ruleGap\":8,\"ruleFadeWidth\":0,\"manaBarHeight\":6}}"),
		FString(), TEXT("custom-hovercard.json"));
	AcUiTheme::Apply(Custom);
	TestTrue(TEXT("custom theme without ACUI skin enables hover card"), AcUiTheme::UsesHoverCardLayout());
	TestEqual(TEXT("custom theme hover card width applies"), AcUiTheme::Get().Refs.HoverCardLayout.Width, 380.0f, 0.001f);
	TestEqual(TEXT("custom verticalPadding applies"), AcUiTheme::Get().Refs.HoverCardLayout.VerticalPadding, 16.0f, 0.001f);
	TestEqual(TEXT("custom headGap applies"), AcUiTheme::Get().Refs.HoverCardLayout.HeadGap, 12.0f, 0.001f);
	TestEqual(TEXT("custom ruleFadeWidth 0 applies"), AcUiTheme::Get().Refs.HoverCardLayout.RuleFadeWidth, 0.0f, 0.001f);
	TestEqual(TEXT("custom manaBarHeight applies"), AcUiTheme::Get().Refs.HoverCardLayout.ManaBarHeight, 6.0f, 0.001f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHoverCardItemSectionsTest,
	"Mattekar.UI.HoverCard.ItemSectionsAndRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHoverCardItemSectionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<float> SavedScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(SavedScale);
		AcUiTheme::Apply(SavedTheme);
	};
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));
	AcUiPresentation::SetTextScaleOverride(1.0f);

	// 1. Rich armour piece with protections, ratings, properties, tags, spells, mana, requirements, enchantments, text.
	FAcUiInventoryItem Item;
	Item.Iid = 0x80001001;
	Item.Name = TEXT("Twilight Coat");
	Item.ItemType = 0x00000002;
	Item.MetadataFlags = AC_INVENTORY_META_BURDEN_VALUE;
	Item.BaseValue = 50000;
	Item.BaseBurden = 810;

	FAcUiInventoryDetail Detail;
	Detail.Iid = Item.Iid;
	Detail.AppraisalState = EAcUiInventoryDetailState::Known;
	Detail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.AppraisalPresentMask = AcAppraisalField::Value | AcAppraisalField::Encumbrance |
		AcAppraisalField::ArmorLevel | AcAppraisalField::ArmorMods;
	Detail.Value = 50000;
	Detail.Encumbrance = 810;
	Detail.ArmorLevel = 500;
	Detail.ArmorMods = {1.4f, 0.6f, 1.0f, 1.6f, 0.3f, 1.0f, 1.0f, 2.0f};
	Detail.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
	Detail.ValuePresentMask = (1 << AC_ITEM_DETAIL_VALUE_TINKER_COUNT) |
		(1 << AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET) |
		(1 << AC_ITEM_DETAIL_VALUE_CURRENT_MANA) |
		(1 << AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA) |
		(1 << AC_ITEM_DETAIL_VALUE_SPELLCRAFT) |
		(1 << AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS) |
		(1 << AC_ITEM_DETAIL_VALUE_ARCANE_LORE);
	Detail.Values[AC_ITEM_DETAIL_VALUE_TINKER_COUNT] = 10;
	Detail.Values[AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET] = 4;
	Detail.Values[AC_ITEM_DETAIL_VALUE_CURRENT_MANA] = 2400;
	Detail.Values[AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA] = 3200;
	Detail.Values[AC_ITEM_DETAIL_VALUE_SPELLCRAFT] = 350;
	Detail.Values[AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS] = 30;
	Detail.Values[AC_ITEM_DETAIL_VALUE_ARCANE_LORE] = 150;
	Detail.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_RETAINED;
	Detail.Extras.Attuned = 1;
	Detail.Extras.Bonded = 1;
	Detail.Extras.RatingMask = (1u << AC_ITEM_DETAIL_RATING_DAMAGE) | (1u << AC_ITEM_DETAIL_RATING_CRIT) |
		(1u << AC_ITEM_DETAIL_RATING_VITALITY);
	Detail.Extras.Ratings[AC_ITEM_DETAIL_RATING_DAMAGE] = 3;
	Detail.Extras.Ratings[AC_ITEM_DETAIL_RATING_CRIT] = 2;
	Detail.Extras.Ratings[AC_ITEM_DETAIL_RATING_VITALITY] = 5;
	Detail.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_ATTUNED | AC_ITEM_DETAIL_EXTRA_BONDED |
		AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS | AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL;
	Detail.Extras.ImbuedEffects = 1;
	Detail.Extras.ItemLevel = 2;
	Detail.Extras.ItemMaxLevel = 5;
	Detail.Extras.Examine.Present = AC_ITEM_EXAMINE_DESCRIPTION;
	Detail.Extras.Examine.Description = TEXT("Finest silks embroidered with gold thread.");
	Detail.Text = TEXT("Twilight Coat"); // Repeats item name: must be omitted!

	// Set up character with Arcane Lore 200 (meets 150 -> green) and Level 10 (fails Level 50 -> red).
	UAcCharacterModel* Character = NewObject<UAcCharacterModel>(GetTransientPackage());
	FAcCharacterSkillValue LoreSkill;
	LoreSkill.Id = 14;
	LoreSkill.Name = TEXT("Arcane Lore");
	LoreSkill.BaseValue = 200;
	LoreSkill.EffectiveValue = 200;
	LoreSkill.AdvancementClass = EAcCharacterAdvancementClass::Trained;
	FAcUiModelTestAccess::SetCharacter(*Character, 10, 0, 0, 0, {}, {}, {LoreSkill}, {}, {});
	Detail.Extras.Use.Present = AC_ITEM_USE_LEVEL;
	Detail.Extras.Use.UseLevel = 50;

	const auto NoIcon = [](int64, bool) -> UTexture2D* { return nullptr; };
	AcItemExamineLines::FContext Ctx{Item, &Detail, nullptr, nullptr, Character, nullptr, false};
	const FAcUiRichTooltipContent Rich = AcHoverCardBuilder::BuildItemCard(
		Ctx, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	TestTrue(TEXT("item card populated"), Rich.HoverCard.IsValid());
	if (!Rich.HoverCard.IsValid())
	{
		return false;
	}
	const FAcUiHoverCardData& Card = *Rich.HoverCard;
	TestEqual(TEXT("title matches item"), Card.Title.ToString(), TEXT("Twilight Coat"));
	TestEqual(TEXT("eight protections"), Card.Protections.Num(), 8);
	TestEqual(TEXT("Above Average is green"), Card.Protections[0].WordTone, EAcUiTone::Positive);
	TestEqual(TEXT("Below Average is red"), Card.Protections[1].WordTone, EAcUiTone::Negative);
	TestEqual(TEXT("Average is normal"), Card.Protections[2].WordTone, EAcUiTone::Normal);
	TestEqual(TEXT("Poor is red"), Card.Protections[4].WordTone, EAcUiTone::Negative);
	TestEqual(TEXT("Unparalleled is green"), Card.Protections[7].WordTone, EAcUiTone::Positive);
	TestEqual(TEXT("three ratings"), Card.Ratings.Num(), 3);
	TestEqual(TEXT("first rating label is Dmg"), Card.Ratings[0].Label.ToString(), TEXT("Dmg"));
	TestEqual(TEXT("vitality rating label"), Card.Ratings[2].Label.ToString(), TEXT("Vitality"));
	TestTrue(TEXT("tags populated"), Card.Tags.Num() >= 4);
	TestTrue(TEXT("mana bar enabled"), Card.bHasMana);
	TestEqual(TEXT("Spellcraft header text"), Card.SpellcraftText.ToString(), TEXT("Spellcraft 350"));
	TestEqual(TEXT("two requirements"), Card.Requires.Num(), 2);
	TestEqual(TEXT("unmet level requirement is red"), Card.Requires[0].Tone, EAcUiTone::Negative);
	TestEqual(TEXT("met Arcane Lore requirement is green"), Card.Requires[1].Tone, EAcUiTone::Positive);
	TestEqual(TEXT("text line cap is 3 when protections present"), Card.MaxBodyLines, 3);
	TestEqual(TEXT("inscription repeating title is omitted"), Card.BodyNotes.Num(), 1);
	TestTrue(TEXT("foot shown on item card"), Card.bShowFoot);
	TestEqual(TEXT("foot value"), Card.ValueText.ToString(), TEXT("50,000"));
	TestEqual(TEXT("foot burden"), Card.BurdenText.ToString(), TEXT("810"));

	// #9637: the server changed the value after the appraisal: the card shows what the item is worth now.
	Item.BaseValue = 64000;
	const FAcUiRichTooltipContent Changed = AcHoverCardBuilder::BuildItemCard(
		Ctx, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	TestEqual(TEXT("a value changed since the appraisal"), Changed.HoverCard->ValueText.ToString(), TEXT("64,000"));
	FAcUiRichTooltipContent Lines;
	AcItemExamineLines::AppendBasics(Ctx, Lines);
	TestTrue(TEXT("and in the tooltip's lines"), Lines.ToText().ToString().Contains(TEXT("64,000")));
	FAcUiRichTooltipContent Examined;
	Ctx.bRetailExamination = true;
	AcItemExamineLines::AppendBasics(Ctx, Examined);
	Ctx.bRetailExamination = false;
	TestTrue(TEXT("retail's examine panel keeps its appraisal's"), Examined.ToText().ToString().Contains(TEXT("50,000")));
	Item.BaseValue = 0;
	const FAcUiRichTooltipContent Worthless = AcHoverCardBuilder::BuildItemCard(
		Ctx, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	TestEqual(TEXT("a value that fell to nothing"), Worthless.HoverCard->ValueText.ToString(), TEXT("0"));
	Item.BaseValue = 50000;

	// #9655: a stack used up in part since its appraisal weighs what is left of it.
	Item.MaxStackSize = 100;
	Item.BaseBurden = 270;
	const FAcUiRichTooltipContent Used = AcHoverCardBuilder::BuildItemCard(
		Ctx, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	TestEqual(TEXT("a stack's burden follows its size"), Used.HoverCard->BurdenText.ToString(), TEXT("270"));
	Item.MaxStackSize = 0;
	Item.BaseBurden = 810;

	const FVector2D Measured = UAcUiRichTooltip::MeasureContentSize(Rich);
	if (Measured.X > 0.0)
	{
		TestEqual(TEXT("measured hover card width is 351"), static_cast<float>(Measured.X), 351.0f, 0.5f);
	}

	// 2. Plain item: empty sections omitted, MaxBodyLines is 6.
	FAcUiInventoryItem Apple;
	Apple.Iid = 0x80001002;
	Apple.Name = TEXT("Apple");
	Apple.ItemType = 0x00000020;
	Apple.MetadataFlags = AC_INVENTORY_META_BURDEN_VALUE;
	Apple.BaseValue = 7;
	Apple.BaseBurden = 50;
	AcItemExamineLines::FContext PlainCtx{Apple, nullptr, nullptr, nullptr, nullptr, nullptr, false};
	const FAcUiRichTooltipContent PlainRich = AcHoverCardBuilder::BuildItemCard(
		PlainCtx, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	TestTrue(TEXT("plain item card valid"), PlainRich.HoverCard.IsValid());
	TestTrue(TEXT("plain item omits protections"), PlainRich.HoverCard->Protections.IsEmpty());
	TestTrue(TEXT("plain item omits ratings"), PlainRich.HoverCard->Ratings.IsEmpty());
	TestTrue(TEXT("plain item omits spells"), PlainRich.HoverCard->Spells.IsEmpty());
	TestTrue(TEXT("plain item omits requires"), PlainRich.HoverCard->Requires.IsEmpty());
	TestEqual(TEXT("plain item text cap is 6"), PlainRich.HoverCard->MaxBodyLines, 6);
	TestTrue(TEXT("plain item shows foot"), PlainRich.HoverCard->bShowFoot);
	TestEqual(TEXT("plain item foot value"), PlainRich.HoverCard->ValueText.ToString(), TEXT("7"));
	TestEqual(TEXT("plain item foot burden"), PlainRich.HoverCard->BurdenText.ToString(), TEXT("50"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHoverCardSpellCardTest,
	"Mattekar.UI.HoverCard.SpellCard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHoverCardSpellCardTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<float> SavedScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(SavedScale);
		AcUiTheme::Apply(SavedTheme);
	};
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));
	AcUiPresentation::SetTextScaleOverride(1.0f);

	// Ranged war spell (Acid Arc I).
	FAcMagicSpellValue Arc;
	Arc.SpellId = 2711;
	Arc.Name = TEXT("Acid Arc I");
	Arc.School = 1;
	Arc.Power = 1;
	Arc.BaseMana = 10;
	Arc.BaseRange = 30.0f;
	Arc.RangePerSkill = 0.7f;
	Arc.Description = TEXT("Shoots a stream of acid at the target.");
	const FAcUiRichTooltipContent ArcContent = AcHoverCardBuilder::BuildSpellCard(Arc, FAcUiItemArt());
	TestTrue(TEXT("ranged spell card built"), ArcContent.HoverCard.IsValid());
	const FAcUiHoverCardData& ArcCard = *ArcContent.HoverCard;
	TestEqual(TEXT("spell school subtitle"), ArcCard.Subtitle.ToString(), TEXT("War Magic"));
	TestFalse(TEXT("spell card has no foot"), ArcCard.bShowFoot);
	TestEqual(TEXT("ranged spell has 3 main figures"), ArcCard.MainFigures.Num(), 3);
	TestEqual(TEXT("Difficulty row"), ArcCard.MainFigures[0].Label.ToString(), TEXT("Difficulty"));
	TestEqual(TEXT("Base Mana row"), ArcCard.MainFigures[1].Label.ToString(), TEXT("Base Mana"));
	TestEqual(TEXT("Range row"), ArcCard.MainFigures[2].Label.ToString(), TEXT("Range"));
	TestEqual(TEXT("Range format"), ArcCard.MainFigures[2].Value.ToString(), TEXT("30.0 m + 0.700 m per skill point"));

	// Self-targeted buff with Base Duration.
	FAcMagicSpellValue Buff;
	Buff.SpellId = 4500;
	Buff.Name = TEXT("Incantation of Deception Mastery Self");
	Buff.School = 4;
	Buff.Power = 400;
	Buff.BaseMana = 80;
	Buff.Bitfield = static_cast<int32>(AcSpellIconArt::SelfTargetedBit);
	Buff.DurationSeconds = 5400.0f;
	Buff.Description = TEXT("Increases the caster's Deception skill by 45 points.");
	const FAcUiRichTooltipContent BuffContent = AcHoverCardBuilder::BuildSpellCard(Buff, FAcUiItemArt());
	TestTrue(TEXT("self buff card built"), BuffContent.HoverCard.IsValid());
	const FAcUiHoverCardData& BuffCard = *BuffContent.HoverCard;
	TestEqual(TEXT("Creature Enchantment school"), BuffCard.Subtitle.ToString(), TEXT("Creature Enchantment"));
	TestEqual(TEXT("self buff has 4 main figures"), BuffCard.MainFigures.Num(), 4);
	TestEqual(TEXT("Target row"), BuffCard.MainFigures[2].Label.ToString(), TEXT("Target"));
	TestEqual(TEXT("Target Self"), BuffCard.MainFigures[2].Value.ToString(), TEXT("Self"));
	TestEqual(TEXT("Base Duration row"), BuffCard.MainFigures[3].Label.ToString(), TEXT("Base Duration"));
	TestEqual(TEXT("Base Duration 90 minutes"), BuffCard.MainFigures[3].Value.ToString(), TEXT("90 minutes"));
	TestFalse(TEXT("self buff has no foot"), BuffCard.bShowFoot);

	const FVector2D Measured = UAcUiRichTooltip::MeasureContentSize(BuffContent);
	if (Measured.X > 0.0)
	{
		TestEqual(TEXT("spell hover card width is 351"), static_cast<float>(Measured.X), 351.0f, 0.5f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHoverCardMagicLiveSwitchTest,
	"Mattekar.UI.HoverCard.MagicRowLiveThemeSwitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHoverCardMagicLiveSwitchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	ON_SCOPE_EXIT { AcUiTheme::Apply(SavedTheme); };

	const TSharedRef<const FAcUiResolvedTheme> Mattekar = AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar);
	const TSharedRef<const FAcUiResolvedTheme> Acui = AcUiTheme::LoadFromDisk(EAcUiStyle::Acui);
	AcUiTheme::Apply(Mattekar);

	FHudLayoutTestViewport Viewport;
	if (!TestNotNull(TEXT("test viewport ready"), Viewport.World))
	{
		return false;
	}
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcMagicSpellValue Spell;
	Spell.SpellId = 2711;
	Spell.Name = TEXT("Acid Arc I");
	Spell.School = 1;
	Spell.Level = 1;
	Spell.Power = 1;
	Spell.BaseMana = 5;
	Spell.BaseRange = 30.0f;
	Spell.RangePerSkill = 0.7f;
	Spell.bLearned = true;
	Spell.Description = TEXT("Shoots a stream of acid at the target.");
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), {Spell});

	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("magic widget created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicDomain(Domain);
	Magic->SetMagicOpen(true);

	const UAcUiListRow* Row = Magic->WidgetTree != nullptr
		? Cast<UAcUiListRow>(Magic->WidgetTree->FindWidget(TEXT("MagicSpellRow0"))) : nullptr;
	if (!TestNotNull(TEXT("spell row 0 exists"), Row))
	{
		return false;
	}
	TestFalse(TEXT("Mattekar spell row uses plain tooltip"), UAcTooltipWidget::GetRichContent(Row).HoverCard.IsValid());

	// Switching live to ACUI must rebind the open Magic window's row tooltip to a hover card.
	AcUiTheme::Apply(Acui);
	const FAcUiRichTooltipContent AcuiContent = UAcTooltipWidget::GetRichContent(Row);
	TestTrue(TEXT("live switch to ACUI upgrades spell row to hover card"), AcuiContent.HoverCard.IsValid());
	if (AcuiContent.HoverCard.IsValid())
	{
		TestEqual(TEXT("hover card spell title"), AcuiContent.HoverCard->Title.ToString(), TEXT("Acid Arc I"));
		TestEqual(TEXT("hover card spell school"), AcuiContent.HoverCard->Subtitle.ToString(), TEXT("War Magic"));
		TestTrue(TEXT("Magic spell row card carries viewport room"),
			AcuiContent.HoverCard->AvailableRoom.X > 0.0 && AcuiContent.HoverCard->AvailableRoom.Y > 0.0);
	}

	// Switching live back to Mattekar must restore the plain tooltip.
	AcUiTheme::Apply(Mattekar);
	TestFalse(TEXT("live switch back to Mattekar restores plain tooltip"),
		UAcTooltipWidget::GetRichContent(Row).HoverCard.IsValid());
	TestTrue(TEXT("Mattekar plain tooltip text preserved"),
		UAcTooltipWidget::GetText(Row).ToString().Contains(TEXT("Acid Arc I")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHoverCardEdgeCasesTest,
	"Mattekar.UI.HoverCard.EdgeCasesTruncationAndRoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHoverCardEdgeCasesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	ON_SCOPE_EXIT { AcUiTheme::Apply(SavedTheme); };
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));

	// 1. Long unbroken word must still truncate to fit MaxLines/MaxWidth when a renderer is available.
	const FString Unbroken = FString::ChrN(160, TEXT('W'));
	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Regular", 11);
	const FText Shortened = AcUiHoverCard::ShortenToLines(FText::FromString(Unbroken), 2, 180.0f, Font);
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer() != nullptr)
	{
		TestTrue(TEXT("unbroken string is truncated with ellipsis"), Shortened.ToString().EndsWith(TEXT("...")));
		TestTrue(TEXT("unbroken string is shortened"), Shortened.ToString().Len() < Unbroken.Len());
	}

	// 2. Truncated spell list containing enchantments emits a generic incomplete-list note (not "+ active").
	FAcUiInventoryItem Item;
	Item.Iid = 0x80002001;
	Item.Name = TEXT("Enchanted Ring");
	Item.ItemType = 0x00000008;
	FAcUiInventoryDetail Detail;
	Detail.Iid = Item.Iid;
	Detail.AppraisalState = EAcUiInventoryDetailState::Known;
	Detail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	Detail.Flags = AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED;
	Detail.Spells.Add(static_cast<int64>(0x80000001u)); // Enchantment spell id 1
	AcItemExamineLines::FContext Ctx{Item, &Detail, nullptr, nullptr, nullptr, nullptr, false};
	const auto NoIcon = [](int64, bool) -> UTexture2D* { return nullptr; };
	const FAcUiRichTooltipContent Rich = AcHoverCardBuilder::BuildItemCard(
		Ctx, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	if (TestTrue(TEXT("enchanted ring hover card valid"), Rich.HoverCard.IsValid()))
	{
		TestEqual(TEXT("active enchantment count stays exact"), Rich.HoverCard->ActiveEnchantmentCount, 1);
		TestTrue(TEXT("generic incomplete-list note shown under enchantments"),
			Rich.HoverCard->EnchantmentsNote.ToString().Contains(TEXT("not listed")));
		TestTrue(TEXT("plain-text ToText includes enchantment truncation note"),
			Rich.ToText().ToString().Contains(TEXT("not listed")));
		TestFalse(TEXT("enchantment summary does not claim extra enchantments"),
			Rich.HoverCard->EnchantmentsSummary.ToString().Contains(TEXT("and more")));
	}
	// When own spells AND enchantments are both present and truncated, generic note appears on Spells without "+ active".
	Detail.Spells.Insert(static_cast<int64>(1), 0); // Own spell id 1
	const FAcUiRichTooltipContent MixedRich = AcHoverCardBuilder::BuildItemCard(
		Ctx, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	if (TestTrue(TEXT("mixed spell+enchantment hover card valid"), MixedRich.HoverCard.IsValid()))
	{
		TestTrue(TEXT("generic incomplete-list note shown on spells"),
			MixedRich.HoverCard->SpellsMoreNote.ToString().Contains(TEXT("not listed")));
		TestTrue(TEXT("enchantment note stays empty when spells note covers truncation"),
			MixedRich.HoverCard->EnchantmentsNote.IsEmpty());
	}

	// 3. Spell card forwards AvailableRoom for multi-column overflow.
	FAcMagicSpellValue Spell;
	Spell.SpellId = 1;
	Spell.Name = TEXT("Test Spell");
	const FAcUiRichTooltipContent SpellCard = AcHoverCardBuilder::BuildSpellCard(
		Spell, FAcUiItemArt(), FText::GetEmpty(), FVector2D(800.0, 600.0));
	if (TestTrue(TEXT("spell card valid"), SpellCard.HoverCard.IsValid()))
	{
		TestEqual(TEXT("spell card room X"), SpellCard.HoverCard->AvailableRoom.X, 800.0, 0.01);
		TestEqual(TEXT("spell card room Y"), SpellCard.HoverCard->AvailableRoom.Y, 600.0, 0.01);
	}
	return true;
}

/** Every text block under Widget, depth first. */
static void CollectTextBlocks(SWidget& Widget, TArray<TSharedRef<STextBlock>>& Out)
{
	if (Widget.GetType() == FName(TEXT("STextBlock")))
	{
		Out.Add(StaticCastSharedRef<STextBlock>(Widget.AsShared()));
	}
	FChildren* Children = Widget.GetChildren();
	for (int32 Index = 0; Children != nullptr && Index < Children->Num(); ++Index)
	{
		CollectTextBlocks(*Children->GetChildAt(Index), Out);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHoverCardMultiDamageWeaponTest,
	"Mattekar.UI.HoverCard.MultiDamageWeaponLosesNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHoverCardMultiDamageWeaponTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<float> SavedScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(SavedScale);
		AcUiTheme::Apply(SavedTheme);
	};
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));

	// #8827: a rapier with three damage types, a gem material and a long workmanship word.
	FAcUiInventoryItem Item;
	Item.Iid = 0x80001101;
	Item.Name = TEXT("Sapphire Rapier");
	Item.ItemType = 0x00000001;
	Item.MetadataFlags = AC_INVENTORY_META_BURDEN_VALUE;
	Item.BaseValue = 9000;
	Item.BaseBurden = 180;
	FAcUiInventoryDetail Detail;
	Detail.Iid = Item.Iid;
	Detail.AppraisalState = EAcUiInventoryDetailState::Known;
	Detail.AppraisalPresentMask = AcAppraisalField::Value | AcAppraisalField::Encumbrance |
		AcAppraisalField::Workmanship | AcAppraisalField::Weapon;
	Detail.Value = 9000;
	Detail.Encumbrance = 180;
	Detail.Workmanship = 6;
	Detail.WeaponDamage = 38;
	Detail.DamageVariance = 0.45f;
	Detail.DamageType = 0x13;
	Detail.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
	Detail.ValuePresentMask = 1 << AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE;
	Detail.Values[AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE] = 39;

	const auto NoIcon = [](int64, bool) -> UTexture2D* { return nullptr; };
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		AcItemExamineLines::FContext Context{Item, &Detail, nullptr, nullptr, nullptr, nullptr, false};
		const FAcUiRichTooltipContent Rich = AcHoverCardBuilder::BuildItemCard(
			Context, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
		if (!TestTrue(TEXT("the weapon card is built"), Rich.HoverCard.IsValid()))
		{
			return false;
		}
		const FAcUiHoverCardData& Card = *Rich.HoverCard;
		const FAcUiHoverCardRow* DamageRow = Card.MainFigures.FindByPredicate(
			[](const FAcUiHoverCardRow& Row) { return Row.Label.ToString() == TEXT("Damage"); });
		if (TestNotNull(TEXT("a Damage row"), DamageRow))
		{
			TestEqual(TEXT("the Damage figure is the range alone"), DamageRow->Value.ToString(), TEXT("20.9 - 38"));
			TestEqual(TEXT("the damage types are the line under it"), DamageRow->SubValue.ToString(),
				TEXT("Slashing/Piercing/Fire"));
		}
		const FString Plain = AcUiHoverCard::ToText(Card).ToString();
		TestTrue(TEXT("the card's text names the damage types with the range"),
			Plain.Contains(TEXT("Damage: 20.9 - 38, Slashing/Piercing/Fire")));
		TestTrue(TEXT("the card's text reads plain spaces"), Plain.Contains(TEXT("Nearly flawless (6)")));
		TestEqual(TEXT("kind, material and workmanship, dot-separated"), Card.Subtitle.ToString(),
			FString(TEXT("Weapon  \u00B7  Sapphire  \u00B7  Nearly\u00A0flawless\u00A0(6)")));

		// Nothing on the card is wider than the card: a long text wraps instead of being cut with "...".
		TArray<TSharedPtr<FSlateBrush>> Brushes;
		const TSharedRef<SWidget> Widget = AcUiHoverCard::BuildWidget(Card, Brushes);
		Widget->SlatePrepass(1.0f);
		const float InnerWidth = (AcUiTheme::Get().Refs.HoverCardLayout.Width -
			2.0f * AcUiTheme::Get().Refs.HoverCardLayout.SideMargin) * AcUiPresentation::GetTextScale();
		TArray<TSharedRef<STextBlock>> Blocks;
		CollectTextBlocks(*Widget, Blocks);
		bool bSawSubtitle = false;
		bool bSawTypes = false;
		for (const TSharedRef<STextBlock>& Block : Blocks)
		{
			const FString Text = Block->GetText().ToString();
			bSawSubtitle |= Text.Replace(TEXT("\n"), TEXT("  \u00B7  ")) == Card.Subtitle.ToString();
			bSawTypes |= Text == TEXT("Slashing/Piercing/Fire");
			TestTrue(FString::Printf(TEXT("at %.1f, '%s' (%.0f wide) fits in %.0f"), Scale, *Text,
				Block->GetDesiredSize().X, InnerWidth), Block->GetDesiredSize().X <= InnerWidth + 0.5f);
		}
		TestTrue(TEXT("the subtitle is shown whole"), bSawSubtitle);
		TestTrue(TEXT("the damage types are drawn under the figure"), bSawTypes);

		// However narrow the card, the subtitle breaks between pieces and drops the dot there.
		const FSlateFontInfo SubtitleFont = FCoreStyle::GetDefaultFontStyle("Regular", FMath::RoundToInt32(14 * Scale));
		for (const float Width : {60.0f, 120.0f, 180.0f, 240.0f, 400.0f})
		{
			const FString Broken = AcUiHoverCard::BreakAtSeparators(Card.Subtitle, Width * Scale, SubtitleFont).ToString();
			TArray<FString> Lines;
			Broken.ParseIntoArray(Lines, TEXT("\n"), false);
			for (const FString& Line : Lines)
			{
				const FString Trimmed = Line.TrimStartAndEnd();
				TestFalse(FString::Printf(TEXT("at %.0f, '%s' starts or ends with a dot"), Width, *Line),
					Trimmed.StartsWith(TEXT("\u00B7")) || Trimmed.EndsWith(TEXT("\u00B7")));
			}
			TestEqual(FString::Printf(TEXT("at %.0f, every piece is kept"), Width),
				FString::Join(Lines, TEXT("  \u00B7  ")), Card.Subtitle.ToString());
			if (Width <= 60.0f)
			{
				TestTrue(TEXT("a narrow card breaks the line"), Lines.Num() > 1);
			}
			if (Width >= 400.0f)
			{
				TestEqual(TEXT("a wide card keeps one line"), Lines.Num(), 1);
			}
		}
	}

	// Armor says only what it covers; salvage gives its kind and average workmanship.
	FAcUiInventoryItem Coat;
	Coat.Iid = 0x80001102;
	Coat.Name = TEXT("Sapphire Coat");
	Coat.ItemType = 0x00000002;
	FAcUiInventoryDetail CoatDetail = Detail;
	CoatDetail.AppraisalPresentMask = AcAppraisalField::Workmanship;
	CoatDetail.Extras.Lines.ValidLocations = AcPaperDollPortrait::ChestRegion | AcPaperDollPortrait::UpperArmsRegion;
	CoatDetail.Extras.Lines.ClothingPriority = 0x0408u | 0x1020u;
	AcItemExamineLines::FContext CoatContext{Coat, &CoatDetail, nullptr, nullptr, nullptr, nullptr, false};
	const FAcUiRichTooltipContent CoatRich = AcHoverCardBuilder::BuildItemCard(
		CoatContext, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	if (TestTrue(TEXT("the coat card is built"), CoatRich.HoverCard.IsValid()))
	{
		TestEqual(TEXT("armor's line is its coverage alone"), CoatRich.HoverCard->Subtitle.ToString(),
			FString(TEXT("Covers Chest, Upper\u00A0Arms")));
	}

	FAcUiInventoryItem Bag;
	Bag.Iid = 0x80001103;
	Bag.Name = TEXT("Salvage (85)");
	FAcUiInventoryDetail BagDetail = Detail;
	BagDetail.AppraisalPresentMask = AcAppraisalField::Workmanship;
	BagDetail.Workmanship = 21;
	BagDetail.Extras.Lines.Present = AC_ITEM_LINES_SALVAGED;
	BagDetail.Extras.Lines.SalvagedCount = 4;
	AcItemExamineLines::FContext BagContext{Bag, &BagDetail, nullptr, nullptr, nullptr, nullptr, false};
	const FAcUiRichTooltipContent BagRich = AcHoverCardBuilder::BuildItemCard(
		BagContext, FAcUiItemArt(), FAcUiRichTooltipContent(), AcHoverCardBuilder::FItemStatus(), NoIcon);
	if (TestTrue(TEXT("the salvage card is built"), BagRich.HoverCard.IsValid()))
	{
		TestEqual(TEXT("salvage's line is its kind and average workmanship"), BagRich.HoverCard->Subtitle.ToString(),
			FString(TEXT("Salvage  \u00B7  Magnificent\u00A0(5.25)")));
	}
	return true;
}

#endif
