// Per-tab content builders for UAcCharacterSheetWidget: the Summary (retail's header lines and the
// level progress), Attributes, Skills, Augmentations and Titles tabs. The Property tab's builder
// lives with the housing actions (AcCharacterSheetHousing.cpp); the shared row, section, state and
// footer helpers are in AcCharacterSheetContent.cpp. Shared helpers live in AcCharacterSheetInternal.h.

#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcExperienceProgress.h"
#include "AcTooltipWidget.h"
#include "AcTextStyle.h"
#include "AcUiNumberFormat.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static FName AcquiredAugmentationSection(const FString& Category)
{
	return FName(*FString::Printf(
		TEXT("Augmentations.Acquired.%s"),
		Category.IsEmpty() ? TEXT("Other") : *Category));
}

static bool CharacterNameLess(const FString& Left, int32 LeftId,
	const FString& Right, int32 RightId)
{
	const int32 Compared = Left.Compare(Right, ESearchCase::IgnoreCase);
	return Compared == 0 ? LeftId < RightId : Compared < 0;
}

void UAcCharacterSheetWidget::BuildSummary()
{
	using AcCharacterSheetPrivate::AddLabelValue;
	// Retail's header, as label and value lines (the tabs navigate; nothing here is a row). A line's
	// tooltip says what the value means, or the detail behind it; never the line again.
	const TArray<int64> Thresholds = Model->GetLevelThresholds();
	const int32 Level = Model->GetLevel();
	// As the level meter: the highest level only when this level is known and none follows it.
	const bool bHasCurrentLevel = Level >= 0 && Thresholds.IsValidIndex(Level);
	const bool bHasNextLevel = bHasCurrentLevel && Thresholds.IsValidIndex(Level + 1);
	UAcTooltipWidget::Apply(AddLabelValue(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummaryLevel", "Level"), FText::AsNumber(Level)), bHasNextLevel
		? FText::Format(NSLOCTEXT("MattekarCharacter", "SummaryLevelTooltip", "Level {0} begins at {1} total XP."),
			FText::AsNumber(Level + 1), FText::FromString(AcUiNumberFormat::Exact(Thresholds[Level + 1])))
		: bHasCurrentLevel
			? NSLOCTEXT("MattekarCharacter", "SummaryLevelTooltipMax", "The highest level there is.")
			: NSLOCTEXT("MattekarCharacter", "LevelProgressUnknown", "XP to the next level isn't known."));
	UAcTooltipWidget::Apply(AddLabelValue(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummaryTotalXp", "Total XP"),
		FText::FromString(AcUiNumberFormat::Exact(Model->GetTotalXp()))),
		NSLOCTEXT("MattekarCharacter", "SummaryTotalXpTooltip", "All the experience you have earned, spent or not."));
	UAcTooltipWidget::Apply(AddLabelValue(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummaryUnassignedXp", "Unassigned XP"),
		FText::FromString(AcUiNumberFormat::Exact(Model->GetAvailableXp()))),
		NSLOCTEXT("MattekarCharacter", "SummaryUnassignedXpTooltip",
			"Experience you haven't spent. Spend it to raise attributes, vitals and trained skills."));
	UAcTooltipWidget::Apply(AddLabelValue(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummarySkillCredits", "Skill credits"),
		FText::AsNumber(Model->GetAvailableSkillCredits())),
		NSLOCTEXT("MattekarCharacter", "SummarySkillCreditsTooltip",
			"Spend skill credits to train skills. You earn more as you gain levels."));
	BuildLevelProgress();

	// Vitals and attributes carry the same rich tooltip as their rows on the Attributes tab.
	const auto AddStatLine = [this](const FAcCharacterStatValue& Value, EAcCharacterSheetRowKind Kind,
		const FText& Shown, const FLinearColor& Color)
	{
		UHorizontalBox* Line = AcCharacterSheetPrivate::AddLabelValue(*WidgetTree, *Content,
			FText::FromString(Value.Name), Shown, Color);
		const int32 Id = Value.Id;
		UAcTooltipWidget::ApplyRich(Line, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this, Kind, Id]()
		{
			return BuildRowTooltip(Kind, Id);
		}));
	};
	AcCharacterSheetPrivate::AddHeading(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummaryVitalsHeading", "Vitals"), 8.0f);
	for (const FAcCharacterStatValue& Value : Model->GetVitals())
	{
		AddStatLine(Value, EAcCharacterSheetRowKind::Vital,
			FText::Format(NSLOCTEXT("MattekarCharacter", "SummaryVital", "{0} / {1}"),
				FText::AsNumber(Value.CurrentValue), FText::AsNumber(Value.EffectiveValue)), AcTextStyle::Text());
	}
	AcCharacterSheetPrivate::AddHeading(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummaryAttributesHeading", "Attributes"));
	for (const FAcCharacterStatValue& Value : Model->GetPrimaries())
	{
		AddStatLine(Value, EAcCharacterSheetRowKind::Primary, FText::AsNumber(Value.EffectiveValue),
			Value.EffectiveValue > Value.BaseValue ? AcTextStyle::Positive()
				: Value.EffectiveValue < Value.BaseValue ? AcTextStyle::Negative() : AcTextStyle::Text());
	}

	int32 Specialized = 0;
	int32 Trained = 0;
	int32 Untrained = 0;
	int32 Trainable = 0;
	for (const FAcCharacterSkillValue& Skill : Model->GetSkills())
	{
		Specialized += Skill.AdvancementClass == EAcCharacterAdvancementClass::Specialized ? 1 : 0;
		Trained += Skill.AdvancementClass == EAcCharacterAdvancementClass::Trained ? 1 : 0;
		Untrained += Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained ? 1 : 0;
		// The same gate as the Train action's (CanRequestTrain), less the connection.
		Trainable += Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained &&
			(Skill.Flags & AC_CHARACTER_RECORD_TRAINABLE) != 0 && (Skill.Flags & AC_CHARACTER_RECORD_UNAVAILABLE) == 0 &&
			Skill.TrainCreditCost >= 0 && Skill.TrainCreditCost <= Model->GetAvailableSkillCredits() ? 1 : 0;
	}
	int32 Acquired = 0;
	for (const FAcCharacterAugmentationValue& Value : Model->GetAugmentations())
	{
		Acquired += Value.bAcquired ? 1 : 0;
	}
	AcCharacterSheetPrivate::AddHeading(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummaryAdvancementHeading", "Advancement"));
	UAcTooltipWidget::Apply(AddLabelValue(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummarySkills", "Skills"),
		FText::Format(NSLOCTEXT("MattekarCharacter", "SummarySkillCounts",
			"{0} specialized, {1} trained, {2} untrained"),
			FText::AsNumber(Specialized), FText::AsNumber(Trained), FText::AsNumber(Untrained))),
		FText::Format(NSLOCTEXT("MattekarCharacter", "SummarySkillsTooltip",
			"You can train {0} {0}|plural(one=untrained skill,other=untrained skills) with your skill credits now."),
			FText::AsNumber(Trainable)));
	UAcTooltipWidget::Apply(AddLabelValue(*WidgetTree, *Content,
		NSLOCTEXT("MattekarCharacter", "SummaryAugmentations", "Augmentations"),
		FText::Format(NSLOCTEXT("MattekarCharacter", "SummaryAugmentationCount", "{0} acquired"),
			FText::AsNumber(Acquired))),
		FText::Format(NSLOCTEXT("MattekarCharacter", "SummaryAugmentationsTooltip", "{0} of {1} known augmentations."),
			FText::AsNumber(Acquired), FText::AsNumber(Model->GetAugmentations().Num())));
}

void UAcCharacterSheetWidget::BuildLevelProgress()
{
	// The HUD's experience bar reads the same progress (#2624), so the two always agree.
	const FAcExperienceProgress Progress = AcExperienceProgress::Compute(Model->GetLevel(), Model->GetTotalXp(),
		Model->GetAvailableXp(), Model->GetLevelThresholds());

	FText ProgressText;
	FText Tooltip;
	const float ProgressFraction = static_cast<float>(Progress.Fraction);
	FLinearColor ProgressColor = AcTextStyle::Info();
	if (Progress.State == EAcExperienceState::Progress)
	{
		ProgressText = FText::Format(NSLOCTEXT("MattekarCharacter", "XpToNextLevel", "{0} XP to level {1}"),
			FText::FromString(AcUiNumberFormat::Dense(Progress.Remaining)), FText::AsNumber(Progress.Level + 1));
		Tooltip = FText::Format(NSLOCTEXT("MattekarCharacter", "LevelProgressTooltip",
			"XP to level {0}: {1}\nEarned this level: {2} of {3}"),
			FText::AsNumber(Progress.Level + 1), FText::FromString(AcUiNumberFormat::Exact(Progress.Remaining)),
			FText::FromString(AcUiNumberFormat::Exact(Progress.EarnedThisLevel)),
			FText::FromString(AcUiNumberFormat::Exact(Progress.RequiredThisLevel)));
	}
	else if (Progress.State == EAcExperienceState::HighestLevel)
	{
		ProgressColor = AcTextStyle::Positive();
		ProgressText = NSLOCTEXT("MattekarCharacter", "HighestLevel", "Highest level reached");
		Tooltip = ProgressText;
	}
	else
	{
		ProgressColor = AcTextStyle::Warning();
		ProgressText = NSLOCTEXT("MattekarCharacter", "LevelProgressUnknown", "XP to the next level isn't known.");
		Tooltip = ProgressText;
	}

	UTextBlock* ProgressLabel = AcCharacterSheetPrivate::MakeCharacterText(
		WidgetTree, NAME_None, ProgressText, 12, AcTextStyle::Text());
	ProgressLabel->SetAutoWrapText(true);
	UAcTooltipWidget::Apply(ProgressLabel, Tooltip);
	if (UVerticalBoxSlot* LabelSlot =
		Content->AddChildToVerticalBox(ProgressLabel))
	{
		LabelSlot->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 2.0f));
	}

	UProgressBar* ProgressBar = WidgetTree->ConstructWidget<UProgressBar>(
		UProgressBar::StaticClass());
	ProgressBar->SetPercent(ProgressFraction);
	ProgressBar->SetFillColorAndOpacity(ProgressColor);
	UAcTooltipWidget::Apply(ProgressBar, Tooltip);
	if (UVerticalBoxSlot* ProgressSlot =
		Content->AddChildToVerticalBox(ProgressBar))
	{
		ProgressSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	}
}

void UAcCharacterSheetWidget::BuildAttributes()
{
	// A collapsed section returns no rows box: it holds no rows.
	const TArray<FAcCharacterStatValue> Primaries = Model->GetPrimaries();
	if (UVerticalBox* Rows = AddSection(Content, AcCharacterSheetPrivate::SectionPrimaries,
		NSLOCTEXT("MattekarCharacter", "SectionPrimaries", "Primary attributes"), Primaries.Num()))
	{
		for (const FAcCharacterStatValue& Value : Primaries)
		{
			AddStatRow(Rows, Value);
		}
	}

	const TArray<FAcCharacterStatValue> Vitals = Model->GetVitals();
	if (UVerticalBox* Rows = AddSection(Content, AcCharacterSheetPrivate::SectionVitals,
		NSLOCTEXT("MattekarCharacter", "SectionVitals", "Vitals"), Vitals.Num()))
	{
		for (const FAcCharacterStatValue& Value : Vitals)
		{
			AddStatRow(Rows, Value);
		}
	}
}

void UAcCharacterSheetWidget::BuildSkills()
{
	TArray<FAcCharacterSkillValue> Skills = Model->GetSkills();
	// A skill the client's skill table no longer has (the retired weapon skills, Awareness, Arms and Armor Repair, ...)
	// is not listed, as retail's own page leaves it out (AcRetailCharacterPages.cpp).
	Skills.RemoveAll([](const FAcCharacterSkillValue& Skill)
	{
		return (Skill.Flags & AC_CHARACTER_RECORD_UNAVAILABLE) != 0;
	});
	bool bExplicitOrder = Skills.Num() > 0;
	TSet<int32> Orders;
	for (const FAcCharacterSkillValue& Skill : Skills)
	{
		if (Skill.DisplayOrder <= 0 || Orders.Contains(Skill.DisplayOrder))
		{
			bExplicitOrder = false;
			break;
		}
		Orders.Add(Skill.DisplayOrder);
	}
	Skills.Sort([bExplicitOrder](
		const FAcCharacterSkillValue& Left,
		const FAcCharacterSkillValue& Right)
	{
		if (bExplicitOrder && Left.DisplayOrder != Right.DisplayOrder)
		{
			return Left.DisplayOrder < Right.DisplayOrder;
		}
		return CharacterNameLess(
			Left.Name, Left.Id, Right.Name, Right.Id);
	});

	int32 TotalMatches = 0;
	auto BuildGroup = [&](FName Section, const FText& Label,
		EAcCharacterAdvancementClass Class)
	{
		// #2418: every skill of the class keeps its row and place; the search hides those it leaves out.
		TArray<TPair<const FAcCharacterSkillValue*, bool>> Group;
		int32 Matches = 0;
		for (const FAcCharacterSkillValue& Skill : Skills)
		{
			if (Skill.AdvancementClass == Class)
			{
				const bool bMatch = SkillMatchesSearch(Skill);
				Group.Emplace(&Skill, bMatch);
				Matches += bMatch ? 1 : 0;
			}
		}
		TotalMatches += Matches;
		const bool bForcedOpen = !SkillSearchText.IsEmpty() && Matches > 0;
		if (UVerticalBox* Rows = AddSection(
			Content, Section, Label, Matches, bForcedOpen))
		{
			for (const TPair<const FAcCharacterSkillValue*, bool>& Skill : Group)
			{
				AddSkillRow(Rows, *Skill.Key, Skill.Value);
			}
		}
	};
	BuildGroup(AcCharacterSheetPrivate::SectionSpecialized,
		NSLOCTEXT("MattekarCharacter", "SectionSpecialized", "Specialized"),
		EAcCharacterAdvancementClass::Specialized);
	BuildGroup(AcCharacterSheetPrivate::SectionTrained,
		NSLOCTEXT("MattekarCharacter", "SectionTrained", "Trained"),
		EAcCharacterAdvancementClass::Trained);
	BuildGroup(AcCharacterSheetPrivate::SectionUntrained,
		NSLOCTEXT("MattekarCharacter", "SectionUntrained", "Untrained"),
		EAcCharacterAdvancementClass::Untrained);
	BuildGroup(AcCharacterSheetPrivate::SectionUnavailable,
		NSLOCTEXT("MattekarCharacter", "SectionUnavailable", "Unavailable"),
		EAcCharacterAdvancementClass::Unavailable);
	if (!SkillSearchText.IsEmpty() && TotalMatches == 0)
	{
		// The empty sections stay (their counts read 0); the state says so and offers the way out.
		ShowState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarCharacter", "NoSkillsMatch", "No skills match"),
			FText::GetEmpty(), NSLOCTEXT("MattekarCharacter", "ClearSearch", "Clear search"));
	}
}

void UAcCharacterSheetWidget::BuildAugmentations()
{
	TArray<FAcCharacterAugmentationValue> Values = Model->GetAugmentations();
	Values.Sort([](
		const FAcCharacterAugmentationValue& Left,
		const FAcCharacterAugmentationValue& Right)
	{
		if (Left.bAcquired != Right.bAcquired)
		{
			return Left.bAcquired;
		}
		const int32 CategoryCompared =
			Left.Category.Compare(Right.Category, ESearchCase::IgnoreCase);
		if (CategoryCompared != 0)
		{
			return CategoryCompared < 0;
		}
		return CharacterNameLess(
			Left.Name, Left.CatalogId, Right.Name, Right.CatalogId);
	});

	TMap<FString, TArray<const FAcCharacterAugmentationValue*>> Acquired;
	TArray<const FAcCharacterAugmentationValue*> NotAcquired;
	for (const FAcCharacterAugmentationValue& Value : Values)
	{
		if (Value.bAcquired)
		{
			Acquired.FindOrAdd(
				Value.Category.IsEmpty() ? TEXT("Other") : Value.Category).Add(&Value);
		}
		else
		{
			NotAcquired.Add(&Value);
		}
	}
	TArray<FString> Categories;
	Acquired.GetKeys(Categories);
	Categories.Sort([](const FString& Left, const FString& Right)
	{
		return Left.Compare(Right, ESearchCase::IgnoreCase) < 0;
	});
	for (const FString& Category : Categories)
	{
		const FName Section = AcquiredAugmentationSection(Category);
		const TArray<const FAcCharacterAugmentationValue*>& Group =
			Acquired.FindChecked(Category);
		// The category as the catalogue names it (a runtime name: never recased).
		if (UVerticalBox* Rows = AddSection(Content, Section, FText::FromString(Category), Group.Num()))
		{
			for (const FAcCharacterAugmentationValue* Value : Group)
			{
				AddAugmentationRow(Rows, *Value);
			}
		}
	}
	if (UVerticalBox* Rows = AddSection(
		Content, AcCharacterSheetPrivate::SectionAugNotAcquired,
		NSLOCTEXT("MattekarCharacter", "SectionNotAcquired", "Not acquired"), NotAcquired.Num()))
	{
		for (const FAcCharacterAugmentationValue* Value : NotAcquired)
		{
			AddAugmentationRow(Rows, *Value);
		}
	}
}

void UAcCharacterSheetWidget::BuildTitles()
{
	if (TitleModel == nullptr)
	{
		return;
	}
	// #2418: the page's text blocks and rows are kept and placed again; the search hides the rows it leaves out.
	if (!TitleModel->HasStaticCatalog())
	{
		PlaceTitlesText(TEXT("CharacterTitlesNamesMissing"), NSLOCTEXT("MattekarCharacter", "TitleNamesMissing",
			"Title names couldn't be loaded, so titles show by number."), 11, AcTextStyle::Warning(),
			FMargin(0.0f, 0.0f, 0.0f, 8.0f))->SetAutoWrapText(true);
	}
	TArray<FAcTitleValue> Values = TitleModel->GetTitles();
	if (Values.IsEmpty())
	{
		ShowState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarCharacter", "NoTitles", "No titles yet"),
			NSLOCTEXT("MattekarCharacter", "NoTitlesDetail", "Titles you earn appear here."));
		return;
	}
	// The headings as AcCharacterSheetPrivate::AddHeading makes them.
	PlaceTitlesText(TEXT("CharacterTitlesCurrentHeading"),
		NSLOCTEXT("MattekarCharacter", "CurrentTitleHeading", "Current title"), 12, AcTextStyle::Accent(),
		FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	const FString CurrentName = TitleModel->GetCurrentTitleName();
	PlaceTitlesText(TEXT("CharacterTitlesCurrent"),
		CurrentName.IsEmpty() ? NSLOCTEXT("MattekarCharacter", "NoTitle", "No title") : FText::FromString(CurrentName),
		16, AcTextStyle::Info(), FMargin(0.0f, 3.0f, 0.0f, 4.0f));
	int32 MatchCount = 0;
	for (const FAcTitleValue& Value : Values)
	{
		MatchCount += TitleMatchesSearch(Value) ? 1 : 0;
	}
	PlaceTitlesText(TEXT("CharacterTitlesEarnedHeading"),
		FText::Format(NSLOCTEXT("MattekarCharacter", "EarnedTitlesHeading", "Earned titles ({0})"),
			FText::AsNumber(MatchCount)), 12, AcTextStyle::Accent(), FMargin(0.0f, 14.0f, 0.0f, 4.0f));
	for (const FAcTitleValue& Value : Values)
	{
		AddRow(Content, EAcCharacterSheetRowKind::Title, Value.Id,
			FText::FromString(Value.Name),
			FText::GetEmpty(),
			Value.bCurrent ? NSLOCTEXT("MattekarCharacter", "TitleCurrent", "Current") : FText::GetEmpty(),
			Value.bCurrent ? EAcUiTone::Positive : EAcUiTone::Normal, false, TitleMatchesSearch(Value));
	}
	if (MatchCount == 0)
	{
		// After the hidden rows, so clearing the search takes only the state out.
		ShowState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarCharacter", "NoTitlesMatch", "No titles match"),
			FText::GetEmpty(), NSLOCTEXT("MattekarCharacter", "ClearSearch", "Clear search"));
	}
}
