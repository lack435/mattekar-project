#include "AcSettingsWidget.h"

#include "AcBridgeSubsystem.h"
#include "AcSeasonDomain.h"
#include "AcSeasonSchedule.h"
#include "AcSeasonSettingsText.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcTextStyle.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiTabStrip.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;
using AcSettingsWidgetPrivate::MakeRowLabel;
using AcSettingsWidgetPrivate::SetSettingsAccessibleText;

// ADR 0062 section 11: Presentation's Season rows. The mode is a segmented Automatic / Choose / Off; under it, indented,
// Automatic's pace (a choice row) or Choose's season (a segmented strip; Summer uses the standard world look), and a status
// line saying what the draft would put on the world and when it next turns. Offered on the test and beta channels and
// in the editor while seasons are in beta: every part is collapsed (no space, no keyboard stop) while
// ac.Seasons.Available is off, and RefreshSeasonRows keeps them current.

/** How far in a mode's own row (Automatic's pace, Choose's season) sits under the Season row, at Text Scale 1.0. */
static constexpr float SeasonSubRowIndent = 28.0f;

static FText SeasonRowLabel()
{
	return NSLOCTEXT("MattekarSettings", "Season", "Season");
}

static FText SeasonRowDescription()
{
	return NSLOCTEXT("MattekarSettings", "SeasonRowDescription", "Dresses the world for a season. Cosmetic only.");
}

static FText SeasonPaceLabel()
{
	return NSLOCTEXT("MattekarSettings", "SeasonPaceLabel", "Changes");
}

static FText SeasonPaceDescription()
{
	return NSLOCTEXT("MattekarSettings", "SeasonPaceDescription", "How often the season turns.");
}

static FText SeasonWearLabel()
{
	return NSLOCTEXT("MattekarSettings", "SeasonWearLabel", "Wear");
}

static FText SeasonWearDescription()
{
	return NSLOCTEXT("MattekarSettings", "SeasonWearDescription", "Pick the season the world wears.");
}

/**
 * What the schedule asks for under Setting at Now: through this world's season domain (its Dereth clock), else, out
 * of a world, the schedule with no Dereth clock.
 */
static AcSeasonSchedule::FResult PreviewSeasonSchedule(const UWorld* World, const FAcSeasonSetting& Setting,
	const FDateTime& Now)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (const UAcSeasonDomain* Season = Bridge ? Bridge->GetDomain<UAcSeasonDomain>() : nullptr)
	{
		return Season->PreviewSchedule(Setting, Now);
	}
	return AcSeasonSchedule::Resolve(Setting, Now, TOptional<AcSeasonSchedule::FDerethClock>());
}

/** A segmented strip for a Season row, shell-focusable at the Settings density as every Settings row control is. */
static UAcUiTabStrip* MakeSeasonStrip(UWidgetTree& Tree, FName Name, const TArray<FText>& Labels)
{
	UAcUiTabStrip* Strip = Tree.ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), Name);
	Strip->SetStyle(EAcUiTabStripStyle::Segmented);
	Strip->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
	Strip->SetLabels(Labels);
	return Strip;
}

UHorizontalBox* UAcSettingsWidget::MakeSeasonStripRow(FName Name, const FText& Label, const FText& Description,
	UAcUiTabStrip& Strip, float ColumnWidthUnits)
{
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), Name);
	UVerticalBox* Copy = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	AddVertical(Copy, MakeRowLabel(WidgetTree, *FString::Printf(TEXT("%sLabel"), *Name.ToString()), Label));
	AddVertical(Copy, MakeBody(WidgetTree, *FString::Printf(TEXT("%sDescription"), *Name.ToString()), Description,
		true), FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	AddCopyColumn(Row, Copy, Name, true);
	// In the choice rows' control column (wider for the four seasons), which it fills as a stepper does (its segments
	// share the width); its right edge is the other rows'.
	AddControlColumn(Row, &Strip, *FString::Printf(TEXT("%sStripWidth"), *Name.ToString()),
		SettingsControlColumnPadding, ColumnWidthUnits);
	// Its tabs now, for the page's focus lists as a choice row's arrows are: the strip makes them with its Slate.
	Strip.TakeWidget();
	Strip.ForEachTabButton([this](UButton& Tab)
	{
		FocusButtons.Add(&Tab);
	});
	return Row;
}

void UAcSettingsWidget::AddSeasonRows()
{
	const bool bAvailable = AcSeason::IsAvailable();
	const auto Shown = [](bool bShown)
	{
		return bShown ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	};
	// The segments follow EAcSeasonMode's order.
	SeasonModeStrip = MakeSeasonStrip(*WidgetTree, TEXT("SeasonMode"), {
		AcSeasonSettingsText::ModeName(EAcSeasonMode::Automatic),
		AcSeasonSettingsText::ModeName(EAcSeasonMode::Choose),
		AcSeasonSettingsText::ModeName(EAcSeasonMode::Off)});
	SeasonModeStrip->OnTabSelected.AddUniqueDynamic(this, &UAcSettingsWidget::HandleSeasonModeSelected);
	SeasonRow = MakeSeasonStripRow(TEXT("Season"), SeasonRowLabel(), SeasonRowDescription(), *SeasonModeStrip);
	SeasonRow->SetVisibility(Shown(bAvailable));
	const int32 FirstRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, SeasonRow, FMargin(0.0f, 6.0f, 0.0f, 2.0f));

	// A mode's own row, in under the Season row; only the mode's shows (RefreshSeasonRows).
	const FMargin SubRow(ScaledUnits(SeasonSubRowIndent), 2.0f, 0.0f, 2.0f);
	SeasonPaceRow = MakeChoiceRow(TEXT("SeasonPace"), TEXT("SeasonPace"), SeasonPaceLabel(), SeasonPaceDescription());
	SeasonPaceRow->SetVisibility(ESlateVisibility::Collapsed);
	AddVertical(SettingsRows, SeasonPaceRow, SubRow);

	// The segments follow EAcCalendarSeason's order; an unchoosable season is off, saying so, and a season using the
	// standard world look (Summer) is choosable with a tooltip explaining that.
	SeasonChosenStrip = MakeSeasonStrip(*WidgetTree, TEXT("SeasonChosen"), {
		AcSeasonSettingsText::SeasonName(EAcCalendarSeason::Winter),
		AcSeasonSettingsText::SeasonName(EAcCalendarSeason::Spring),
		AcSeasonSettingsText::SeasonName(EAcCalendarSeason::Summer),
		AcSeasonSettingsText::SeasonName(EAcCalendarSeason::Autumn)});
	for (int32 Index = 0; Index < SeasonChosenStrip->GetTabCount(); ++Index)
	{
		const EAcCalendarSeason Season = static_cast<EAcCalendarSeason>(Index);
		const bool bChoosable = AcSeasonSchedule::IsChoosable(Season);
		SeasonChosenStrip->SetTabEnabled(Index, bChoosable,
			NSLOCTEXT("MattekarSettings", "SeasonNotBuilt", "Not built yet."));
		if (AcSeasonSchedule::UsesDefaultLook(Season))
		{
			SeasonChosenStrip->SetTabTooltip(Index, NSLOCTEXT("MattekarSettings", "SeasonStandardLookTooltip",
				"The standard world look, the same as Off."));
		}
	}
	SeasonChosenStrip->OnTabSelected.AddUniqueDynamic(this, &UAcSettingsWidget::HandleSeasonChosenSelected);
	SeasonChosenRow = MakeSeasonStripRow(TEXT("SeasonWear"), SeasonWearLabel(), SeasonWearDescription(),
		*SeasonChosenStrip, SettingsSeasonWearColumnWidth);
	SeasonChosenRow->SetVisibility(ESlateVisibility::Collapsed);
	AddVertical(SettingsRows, SeasonChosenRow, SubRow);

	// What the draft would put on the world, in the muted note style.
	SeasonStatus = MakeBody(WidgetTree, TEXT("SeasonStatus"), FText::GetEmpty(), true);
	SeasonStatus->SetAutoWrapText(true);
	SeasonStatus->SetVisibility(Shown(bAvailable));
	AddVertical(SettingsRows, SeasonStatus, FMargin(0.0f, 4.0f, 0.0f, 6.0f));
	JoinSearchRows(FirstRow, SeasonRowLabel(), NSLOCTEXT("MattekarSettings", "SeasonSearchWords", "snow winter fall holiday weather"));
}

void UAcSettingsWidget::ClearSeasonRowWidgets()
{
	SeasonRow = nullptr;
	SeasonModeStrip = nullptr;
	SeasonPaceRow = nullptr;
	SeasonChosenRow = nullptr;
	SeasonChosenStrip = nullptr;
	SeasonStatus = nullptr;
}

void UAcSettingsWidget::RefreshSeasonRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	if (!SeasonRow || !SeasonModeStrip || !SeasonPaceRow || !SeasonChosenRow || !SeasonChosenStrip || !SeasonStatus)
	{
		return;
	}
	const bool bAvailable = AcSeason::IsAvailable();
	bSeasonRowsAvailable = bAvailable;
	const FAcSeasonSetting& Season = Draft.Season;
	const auto Show = [](UWidget& Widget, bool bShown)
	{
		Widget.SetVisibility(bShown ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	};
	Show(*SeasonRow, bAvailable);
	Show(*SeasonPaceRow, bAvailable && Season.Mode == EAcSeasonMode::Automatic);
	Show(*SeasonChosenRow, bAvailable && Season.Mode == EAcSeasonMode::Choose);
	Show(*SeasonStatus, bAvailable);
	if (!bAvailable)
	{
		return;
	}
	SeasonModeStrip->SetSelectedIndex(static_cast<int32>(Season.Mode));
	// A season not choosable in this build (a saved choice from a newer build) is not one the strip offers: none shows selected.
	if (AcSeasonSchedule::IsChoosable(Season.Chosen))
	{
		SeasonChosenStrip->SetSelectedIndex(static_cast<int32>(Season.Chosen));
	}
	else
	{
		SeasonChosenStrip->ClearSelection();
	}

	SetChoiceRow(TEXT("SeasonPace"), SeasonPaceLabel(), AcSeasonSettingsText::PaceName(Season.Pace),
		AcSeasonSettingsText::PaceName(EAcSeasonPace::Real), FText::Format(NSLOCTEXT("MattekarSettings",
			"SeasonPaceAccessibleDescription", "{0} With the real seasons, with Dereth's calendar, every month, "
			"every day, or every 6 hours."), SeasonPaceDescription()),
		Season.Pace != Committed.Season.Pace);

	// A segment's spoken state names the row, as a choice row's arrows do.
	const FAcSeasonSetting Defaults;
	const FText ModeState = FText::Format(NSLOCTEXT("MattekarSettings", "SeasonModeAccessibleState",
		"{0}, current {1}{2}, default {3}. {4}"), SeasonRowLabel(), AcSeasonSettingsText::ModeName(Season.Mode),
		AcSettingsWidgetPrivate::ChangedText(Season.Mode != Committed.Season.Mode,
			Presentation.bChangedMarkersSuppressed), AcSeasonSettingsText::ModeName(Defaults.Mode),
		SeasonRowDescription());
	for (int32 Index = 0; Index < SeasonModeStrip->GetTabCount(); ++Index)
	{
		SetSettingsAccessibleText(SeasonModeStrip->GetTabButton(Index), FText::Format(NSLOCTEXT("MattekarSettings",
			"SeasonSegmentAccessible", "{0}. {1}"), AcSeasonSettingsText::ModeName(static_cast<EAcSeasonMode>(Index)),
			ModeState));
	}
	const FText WearState = FText::Format(NSLOCTEXT("MattekarSettings", "SeasonWearAccessibleState",
		"{0}, current {1}{2}, default {3}. {4}"), SeasonWearLabel(), AcSeasonSettingsText::SeasonName(Season.Chosen),
		AcSettingsWidgetPrivate::ChangedText(Season.Chosen != Committed.Season.Chosen,
			Presentation.bChangedMarkersSuppressed), AcSeasonSettingsText::SeasonName(Defaults.Chosen),
		SeasonWearDescription());
	for (int32 Index = 0; Index < SeasonChosenStrip->GetTabCount(); ++Index)
	{
		const EAcCalendarSeason Segment = static_cast<EAcCalendarSeason>(Index);
		FText Name = AcSeasonSettingsText::SeasonName(Segment);
		if (!AcSeasonSchedule::IsChoosable(Segment))
		{
			Name = FText::Format(NSLOCTEXT("MattekarSettings", "SeasonSegmentNotBuilt", "{0}, not built yet"), Name);
		}
		else if (AcSeasonSchedule::UsesDefaultLook(Segment))
		{
			Name = FText::Format(NSLOCTEXT("MattekarSettings", "SeasonSegmentStandardLook",
				"{0}, the standard world look"), Name);
		}
		SetSettingsAccessibleText(SeasonChosenStrip->GetTabButton(Index), FText::Format(NSLOCTEXT("MattekarSettings",
			"SeasonSegmentAccessible", "{0}. {1}"), Name, WearState));
	}

	const FDateTime Now = AcSeason::ScheduleNow();
	const FText Status = AcSeasonSettingsText::Status(Season, PreviewSeasonSchedule(GetWorld(), Season, Now), Now);
	if (!SeasonStatus->GetText().EqualTo(Status))
	{
		SeasonStatus->SetText(Status);
	}
}

void UAcSettingsWidget::HandleSeasonModeSelected(int32 TabIndex)
{
	UAcSettingsModel* Model = GetSettingsModel();
	if (Shell.bRefreshing || !SettingsSubsystem || !Model || !AcSeason::IsAvailable() || TabIndex < 0 ||
		TabIndex > static_cast<int32>(EAcSeasonMode::Off))
	{
		return;
	}
	const FAcSeasonSetting Current = Model->GetDraft().Season;
	FAcSeasonSetting Next = Current;
	Next.Mode = static_cast<EAcSeasonMode>(TabIndex);
	if (Next.Mode == EAcSeasonMode::Choose && Current.Mode != EAcSeasonMode::Choose)
	{
		// Choose starts on the season the world wears now, so picking it changes nothing until a season is picked
		// (Winter when that season is not choosable, or nothing is worn).
		const AcSeasonSchedule::FResult Worn = PreviewSeasonSchedule(GetWorld(), Current, AcSeason::ScheduleNow());
		Next.Chosen = Worn.Calendar.IsSet() && AcSeasonSchedule::IsChoosable(*Worn.Calendar) ? *Worn.Calendar
			: EAcCalendarSeason::Winter;
	}
	if (Next != Current)
	{
		SettingsSubsystem->SetDraftSeason(Next);
	}
}

void UAcSettingsWidget::HandleSeasonChosenSelected(int32 TabIndex)
{
	UAcSettingsModel* Model = GetSettingsModel();
	if (Shell.bRefreshing || !SettingsSubsystem || !Model || !AcSeason::IsAvailable() || TabIndex < 0 ||
		TabIndex > static_cast<int32>(EAcCalendarSeason::Autumn))
	{
		return;
	}
	const EAcCalendarSeason Season = static_cast<EAcCalendarSeason>(TabIndex);
	if (!AcSeasonSchedule::IsChoosable(Season))
	{
		return;
	}
	const FAcSeasonSetting Current = Model->GetDraft().Season;
	FAcSeasonSetting Next = Current;
	Next.Mode = EAcSeasonMode::Choose;
	Next.Chosen = Season;
	if (Next != Current)
	{
		SettingsSubsystem->SetDraftSeason(Next);
	}
}

void UAcSettingsWidget::FollowSeasonAvailability()
{
	// The Season rows follow ac.Seasons.Available while the page is open (a no-op until it changes).
	if (SeasonRow && AcSeason::IsAvailable() != bSeasonRowsAvailable)
	{
		if (const UAcSettingsModel* Model = GetSettingsModel())
		{
			RefreshPageRows(*Model);
		}
	}
}
