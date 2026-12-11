// The Character sheet's header and footer as retail's Attributes and Skills pages have them: who the character is, its experience
// and its level over the list, and under it what to do or what the selection costs. The rows, sections and the other
// tabs' footer are in AcCharacterSheetContent.cpp.

#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcCharacterDomain.h"
#include "AcExperienceProgress.h"
#include "AcRetailCharacterText.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiNumberFormat.h"
#include "Kit/AcUiLevelFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

/** A label on the left and its value on the right, under Parent; returns the value. */
static UTextBlock* AddCharacterHeaderLine(UWidgetTree& Tree, UVerticalBox& Parent, const TCHAR* Name, const FText& Label,
	UTextBlock** OutLabel = nullptr)
{
	UHorizontalBox* Line = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		FName(*FString::Printf(TEXT("CharacterSheetHeader%sLine"), Name)));
	UTextBlock* LabelText = AcCharacterSheetPrivate::MakeCharacterText(&Tree,
		FName(*FString::Printf(TEXT("CharacterSheetHeader%sLabel"), Name)), Label, 11, AcTextStyle::TextMuted());
	UTextBlock* ValueText = AcCharacterSheetPrivate::MakeCharacterText(&Tree,
		FName(*FString::Printf(TEXT("CharacterSheetHeader%s"), Name)), FText::GetEmpty(), 11);
	Line->AddChildToHorizontalBox(LabelText)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	Line->AddChildToHorizontalBox(ValueText);
	Parent.AddChildToVerticalBox(Line)->SetPadding(FMargin(0.0f, 1.0f));
	if (OutLabel)
	{
		*OutLabel = LabelText;
	}
	return ValueText;
}

void UAcCharacterSheetWidget::BuildHeader(UVerticalBox* Root)
{
	using AcCharacterSheetPrivate::MakeCharacterText;
	Header = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("CharacterSheetHeader"));
	AcTextStyle::RegisterBrushColor(Header, AcTextStyle::EAcPaletteRole::PanelInset, 1.0f);
	Header->SetPadding(FMargin(10.0f, 8.0f));
	Header->SetVisibility(ESlateVisibility::Collapsed);
	Root->AddChildToVerticalBox(Header)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	UHorizontalBox* Columns = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("CharacterSheetHeaderColumns"));
	Header->SetContent(Columns);

	// Who the character is, centred as retail's: the name, "Male Undead Adventurer", then the PK status.
	UVerticalBox* Identity = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		TEXT("CharacterSheetHeaderIdentity"));
	if (UHorizontalBoxSlot* IdentitySlot = Columns->AddChildToHorizontalBox(Identity))
	{
		IdentitySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		IdentitySlot->SetVerticalAlignment(VAlign_Center);
	}
	HeaderName = MakeCharacterText(WidgetTree, TEXT("CharacterSheetHeaderName"), FText::GetEmpty(), 15);
	HeaderDescription = MakeCharacterText(WidgetTree, TEXT("CharacterSheetHeaderDescription"), FText::GetEmpty(), 11,
		AcTextStyle::TextMuted());
	HeaderPlayerKiller = MakeCharacterText(WidgetTree, TEXT("CharacterSheetHeaderPlayerKiller"), FText::GetEmpty(), 11,
		AcTextStyle::TextMuted());
	for (UTextBlock* Line : {HeaderName.Get(), HeaderDescription.Get(), HeaderPlayerKiller.Get()})
	{
		Line->SetJustification(ETextJustify::Center);
		Identity->AddChildToVerticalBox(Line);
	}

	// The experience under it: the total, and what the next level needs with how far along this level is.
	UVerticalBox* Experience = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		TEXT("CharacterSheetHeaderExperience"));
	Identity->AddChildToVerticalBox(Experience)->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
	HeaderTotalXp = AddCharacterHeaderLine(*WidgetTree, *Experience, TEXT("TotalXp"),
		NSLOCTEXT("MattekarCharacter", "HeaderTotalXp", "Total experience"));
	UAcTooltipWidget::Apply(HeaderTotalXp->GetParent(), NSLOCTEXT("MattekarCharacter", "HeaderTotalXpTooltip",
		"All the experience you have earned, spent or not."));
	UTextBlock* NextLevelLabel = nullptr;
	HeaderNextLevelXp = AddCharacterHeaderLine(*WidgetTree, *Experience, TEXT("NextLevelXp"),
		NSLOCTEXT("MattekarCharacter", "HeaderNextLevelXp", "XP for next level"), &NextLevelLabel);
	HeaderNextLevelLabel = NextLevelLabel;
	HeaderLevelProgress = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(),
		TEXT("CharacterSheetHeaderLevelProgress"));
	// The engine's light track would outshine the fill: the bar runs over a raised panel strip instead.
	FProgressBarStyle ProgressStyle = HeaderLevelProgress->GetWidgetStyle();
	ProgressStyle.BackgroundImage.TintColor = FSlateColor(FLinearColor::Transparent);
	HeaderLevelProgress->SetWidgetStyle(ProgressStyle);
	AcTextStyle::RegisterFill(HeaderLevelProgress, AcTextStyle::EAcPaletteRole::Info);
	UBorder* ProgressTrack = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(),
		TEXT("CharacterSheetHeaderLevelProgressTrack"));
	AcTextStyle::RegisterBrushColor(ProgressTrack, AcTextStyle::EAcPaletteRole::PanelRaised, 1.0f);
	ProgressTrack->SetPadding(FMargin(0.0f));
	ProgressTrack->SetContent(HeaderLevelProgress);
	USizeBox* ProgressHeight = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
		TEXT("CharacterSheetHeaderLevelProgressSize"));
	ProgressHeight->SetHeightOverride(5.0f);
	ProgressHeight->SetContent(ProgressTrack);
	Experience->AddChildToVerticalBox(ProgressHeight)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));

	// The level in its own box at the right, large, as retail's: the kit's level frame, as the tooltips and the target
	// frame show a level, the full height of the header.
	HeaderLevel = WidgetTree->ConstructWidget<UAcUiLevelFrame>(UAcUiLevelFrame::StaticClass(), TEXT("CharacterSheetHeaderLevel"));
	HeaderLevel->SetFrameSize(EAcUiLevelFrameSize::Large);
	HeaderLevel->SetCaption(NSLOCTEXT("MattekarCharacter", "HeaderLevel", "Character level"));
	if (UHorizontalBoxSlot* LevelSlot = Columns->AddChildToHorizontalBox(HeaderLevel))
	{
		LevelSlot->SetPadding(FMargin(10.0f, 0.0f, 0.0f, 0.0f));
		LevelSlot->SetVerticalAlignment(VAlign_Fill);
	}
}

FAcCharacterSheetIdentity UAcCharacterSheetWidget::GetIdentity() const
{
	if (TestIdentity.IsSet())
	{
		return TestIdentity.GetValue();
	}
	return Domain != nullptr ? Domain->GetSheetIdentity() : FAcCharacterSheetIdentity();
}

void UAcCharacterSheetWidget::RefreshHeader()
{
	if (Header == nullptr || HeaderName == nullptr)
	{
		return;
	}
	const auto SetText = [](UTextBlock& Block, const FText& Text, const FLinearColor& Color)
	{
		if (!Block.GetText().EqualTo(Text))
		{
			Block.SetText(Text);
		}
		Block.SetColorAndOpacity(FSlateColor(Color));
	};
	const FAcCharacterSheetIdentity Identity = GetIdentity();
	SetText(*HeaderName, FText::FromString(Identity.Name), AcTextStyle::Text());
	SetText(*HeaderDescription, Identity.Description, AcTextStyle::TextMuted());
	SetText(*HeaderPlayerKiller, Identity.PlayerKillerStatus, AcTextStyle::TextMuted());
	// An unknown part takes no room, so the lines stay together.
	HeaderName->SetVisibility(Identity.Name.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
	HeaderDescription->SetVisibility(Identity.Description.IsEmpty()
		? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
	HeaderPlayerKiller->SetVisibility(Identity.PlayerKillerStatus.IsEmpty()
		? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);

	// Over the Attributes and Skills pages, as retail's, once there is a character to show (the loading state stands
	// alone before).
	const bool bReady = Model != nullptr && Model->IsValid() && Model->IsComplete();
	const bool bStatTab = ActiveTab == EAcCharacterSheetTab::Attributes || ActiveTab == EAcCharacterSheetTab::Skills;
	const ESlateVisibility HeaderVisibility = bReady && bStatTab
		? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
	if (Header->GetVisibility() != HeaderVisibility)
	{
		Header->SetVisibility(HeaderVisibility);
	}
	SetText(*HeaderTotalXp, bReady ? FText::FromString(AcUiNumberFormat::Exact(Model->GetTotalXp())) : FText::GetEmpty(),
		AcTextStyle::Text());
	HeaderLevel->SetLevel(bReady ? Model->GetLevel() : 0);
	// The HUD's experience bar reads the same progress (#2624), so the two always agree.
	const FAcExperienceProgress Progress = bReady ? AcExperienceProgress::Compute(Model->GetLevel(), Model->GetTotalXp(),
		Model->GetAvailableXp(), Model->GetLevelThresholds()) : FAcExperienceProgress();
	FText NextLevel;
	FText Tooltip;
	if (bReady && Progress.State == EAcExperienceState::Progress)
	{
		NextLevel = FText::FromString(AcUiNumberFormat::Exact(Progress.Remaining));
		Tooltip = FText::Format(NSLOCTEXT("MattekarCharacter", "LevelProgressTooltip",
			"XP to level {0}: {1}\nEarned this level: {2} of {3}"),
			FText::AsNumber(Progress.Level + 1), FText::FromString(AcUiNumberFormat::Exact(Progress.Remaining)),
			FText::FromString(AcUiNumberFormat::Exact(Progress.EarnedThisLevel)),
			FText::FromString(AcUiNumberFormat::Exact(Progress.RequiredThisLevel)));
	}
	else if (bReady && Progress.State == EAcExperienceState::HighestLevel)
	{
		NextLevel = NSLOCTEXT("MattekarCharacter", "HighestLevelShort", "Highest level");
		Tooltip = NSLOCTEXT("MattekarCharacter", "HighestLevel", "Highest level reached");
	}
	else if (bReady)
	{
		NextLevel = NSLOCTEXT("MattekarCharacter", "LevelProgressUnknownShort", "Unknown");
		Tooltip = NSLOCTEXT("MattekarCharacter", "LevelProgressUnknown", "XP to the next level isn't known.");
	}
	SetText(*HeaderNextLevelXp, NextLevel, AcTextStyle::Text());
	HeaderLevelProgress->SetPercent(bReady ? static_cast<float>(Progress.Fraction) : 0.0f);
	for (UWidget* Widget : {static_cast<UWidget*>(HeaderNextLevelXp->GetParent()), static_cast<UWidget*>(HeaderLevelProgress)})
	{
		UAcTooltipWidget::Apply(Widget, Tooltip);
	}
}

void UAcCharacterSheetWidget::SetFooterLines(const FText& Heading, const FText& FirstLabel, const FText& FirstValue,
	const FText& SecondLabel, const FText& SecondValue)
{
	if (FooterHeading == nullptr || FooterLabels.Num() < 2 || FooterValues.Num() < 2)
	{
		return;
	}
	const auto SetText = [](UTextBlock* Block, const FText& Text)
	{
		if (Block != nullptr && !Block->GetText().EqualTo(Text))
		{
			Block->SetText(Text);
		}
	};
	SetText(FooterHeading, Heading);
	// A heading without a value's parts (what to do) clears them; SetFooterHeadingModifiers sets them after.
	for (UTextBlock* Run : {FooterHeadingVitae.Get(), FooterHeadingModifier.Get()})
	{
		if (Run != nullptr)
		{
			SetText(Run, FText::GetEmpty());
			Run->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	SetText(FooterLabels[0], FirstLabel);
	SetText(FooterValues[0], FirstValue);
	SetText(FooterLabels[1], SecondLabel);
	SetText(FooterValues[1], SecondValue);
}

void UAcCharacterSheetWidget::SetFooterHeadingModifiers(int32 Effective, int32 Raw, float VitaeMultiplier)
{
	if (FooterHeadingVitae == nullptr || FooterHeadingModifier == nullptr)
	{
		return;
	}
	const auto Show = [](UTextBlock& Run, int64 Delta, const FLinearColor& Color)
	{
		FNumberFormattingOptions Signed;
		Signed.SetAlwaysSign(true);
		Run.SetText(FText::Format(NSLOCTEXT("MattekarCharacter", "FooterHeadingDelta", " ({0})"),
			FText::AsNumber(Delta, &Signed)));
		Run.SetColorAndOpacity(FSlateColor(Color));
		Run.SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	};
	// The same parts and colours as the retail window's (AcRetailCharacter::UpdateRaiseTitle): vitae first, in the
	// info colour, then the enchantments in the positive or negative tone.
	const int64 Vitae = static_cast<int64>(AcRetailCharacter::ApplyVitaeToRawValue(Raw, VitaeMultiplier)) - Raw;
	if (Vitae < 0)
	{
		Show(*FooterHeadingVitae, Vitae, AcTextStyle::Info());
	}
	const int64 Modifier = static_cast<int64>(Effective) - Vitae - Raw;
	if (Modifier != 0)
	{
		Show(*FooterHeadingModifier, Modifier, Modifier > 0 ? AcTextStyle::Positive() : AcTextStyle::Negative());
	}
}

void UAcCharacterSheetWidget::RefreshStatFooter()
{
	if (Model == nullptr || !Model->IsValid() || !Model->IsComplete())
	{
		SetFooterLines(FText::GetEmpty(), FText::GetEmpty(), FText::GetEmpty(), FText::GetEmpty(), FText::GetEmpty());
		return;
	}
	const FText CreditsLabel = NSLOCTEXT("MattekarCharacter", "FooterCreditsAvailable", "Skill credits available");
	const FText Credits = FText::AsNumber(Model->GetAvailableSkillCredits());
	const FText UnassignedLabel = NSLOCTEXT("MattekarCharacter", "FooterUnassignedXp", "Unassigned experience");
	const FText Unassigned = FText::FromString(AcUiNumberFormat::Exact(Model->GetAvailableXp()));
	const FText RaiseLabel = NSLOCTEXT("MattekarCharacter", "FooterXpToRaise", "Experience to raise");
	const auto RaiseCost = [](int64 Cost1)
	{
		return Cost1 > 0 ? FText::FromString(AcUiNumberFormat::Exact(Cost1))
			: NSLOCTEXT("MattekarCharacter", "FooterAtMaximumShort", "At its maximum");
	};
	const auto Heading = [](const FString& Name, int32 Value)
	{
		return FText::Format(NSLOCTEXT("MattekarCharacter", "FooterSelected", "{0}: {1}"), FText::FromString(Name),
			FText::AsNumber(Value));
	};
	const float VitaeMultiplier = Model->GetVitae().Multiplier;
	FAcCharacterStatValue Stat;
	FAcCharacterSkillValue Skill;
	if ((SelectedKind == EAcCharacterSheetRowKind::Primary && Model->FindPrimary(SelectedId, Stat)) ||
		(SelectedKind == EAcCharacterSheetRowKind::Vital && Model->FindVital(SelectedId, Stat)))
	{
		const bool bVital = SelectedKind == EAcCharacterSheetRowKind::Vital;
		// A vital reads what it has of its maximum, as retail's ("Health: 6/24").
		SetFooterLines(bVital ? FText::Format(NSLOCTEXT("MattekarCharacter", "FooterSelectedVital", "{0}: {1}/{2}"),
				FText::FromString(Stat.Name), FText::AsNumber(Stat.CurrentValue), FText::AsNumber(Stat.EffectiveValue))
			: Heading(Stat.Name, Stat.EffectiveValue), RaiseLabel, RaiseCost(Stat.CostToRaise1), UnassignedLabel, Unassigned);
		// Retail takes vitae from a vital and a skill, never an attribute.
		SetFooterHeadingModifiers(Stat.EffectiveValue, Stat.BaseValue, bVital ? VitaeMultiplier : 1.0f);
		return;
	}
	if (SelectedKind == EAcCharacterSheetRowKind::Skill && Model->FindSkill(SelectedId, Skill))
	{
		if (Skill.AdvancementClass == EAcCharacterAdvancementClass::Trained ||
			Skill.AdvancementClass == EAcCharacterAdvancementClass::Specialized)
		{
			SetFooterLines(Heading(Skill.Name, Skill.EffectiveValue), RaiseLabel, RaiseCost(Skill.CostToRaise1),
				UnassignedLabel, Unassigned);
		}
		else if (Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained && Skill.TrainCreditCost >= 0)
		{
			SetFooterLines(Heading(Skill.Name, Skill.EffectiveValue),
				NSLOCTEXT("MattekarCharacter", "FooterCreditsToTrain", "Skill credits to train"),
				FText::AsNumber(Skill.TrainCreditCost), CreditsLabel, Credits);
		}
		else
		{
			SetFooterLines(Heading(Skill.Name, Skill.EffectiveValue), CreditsLabel, Credits, UnassignedLabel, Unassigned);
		}
		SetFooterHeadingModifiers(Skill.EffectiveValue, Skill.BaseValue, VitaeMultiplier);
		return;
	}
	SetFooterLines(ActiveTab == EAcCharacterSheetTab::Skills
		? NSLOCTEXT("MattekarCharacter", "FooterSelectSkill", "Select a skill to improve")
		: NSLOCTEXT("MattekarCharacter", "FooterSelectAttribute", "Select an attribute to improve"),
		CreditsLabel, Credits, UnassignedLabel, Unassigned);
}
