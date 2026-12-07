// #7443: retail's combat bar (gmCombatUI) carries three ticks under its power slider, the same in melee and missile:
// Repeat Attacks, Auto Target and Keep in View (player options 0, 13 and 7; re/wire/ui-combat-panel.md). The
// Remastered combat pane shows the first two at its header's right, one click away mid-fight. Keep in View is left off:
// only Original View's retail camera reads it, so on this bar it would do nothing; it comes back when the Remastered
// camera honours it (it stays on Original View's combat page and the options screen). Each tick reads and writes the
// player option the options screen does, so the screen, the server and the bar agree. Ours alone: Repeat Attacks pulses
// while a repeat is running, and stops when it pauses (a move or a stance change, #7431).

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitTypes.h"
#include "ac_bridge_protocol.h"

#define LOCTEXT_NAMESPACE "AcActionBarCombatOptions"

struct FAcCombatTick
{
	uint32 Option = 0u;
	const TCHAR* Name = nullptr;
	FText Label;
	FText Tooltip;
};

static TConstArrayView<FAcCombatTick> AcCombatTicks()
{
	// Retail's labels, in retail's order.
	static const FAcCombatTick Ticks[] = {
		{AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK, TEXT("CombatRepeatAttacks"), LOCTEXT("Repeat", "Repeat Attacks"),
			LOCTEXT("RepeatTip", "Keep attacking your target after each attack.\nMoving or changing stance pauses it until "
				"your next attack.")},
		{AC_PLAYER_OPTION_AUTO_TARGET, TEXT("CombatAutoTarget"), LOCTEXT("AutoTarget", "Auto Target"),
			LOCTEXT("AutoTargetTip", "Attacking with no target picks the nearest enemy.")},
	};
	return Ticks;
}

// The asked value shows until the option reports it, or for this long when the request goes unanswered.
static constexpr double GAcCombatOptionPendingSeconds = 5.0;
// The Repeat Attacks pulse: one breath a second, between this opacity and full.
static constexpr double GAcRepeatPulseSeconds = 1.0;
static constexpr float GAcRepeatPulseLowOpacity = 0.45f;

void UAcActionBarWidget::BuildCombatOptions(UHorizontalBox& Header)
{
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("CombatOptions"));
	if (UHorizontalBoxSlot* RowSlot = Header.AddChildToHorizontalBox(Row))
	{
		RowSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		RowSlot->SetHorizontalAlignment(HAlign_Right);
		RowSlot->SetVerticalAlignment(VAlign_Center);
	}
	CombatOptionChecks.Reset();
	CombatOptionPending.Reset();
	for (const FAcCombatTick& Tick : AcCombatTicks())
	{
		UAcUiCheckBox* Check = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), Tick.Name);
		Check->SetLabel(Tick.Label);
		Check->SetToolTipText(Tick.Tooltip);
		Check->SetIsEnabled(false);
		Check->OnPayloadCheckChanged().AddUObject(this, &UAcActionBarWidget::HandleCombatOptionChanged);
		if (UHorizontalBoxSlot* CheckSlot = Row->AddChildToHorizontalBox(Check))
		{
			CheckSlot->SetPadding(FMargin(14.0f, 0.0f, 0.0f, 0.0f));
			CheckSlot->SetVerticalAlignment(VAlign_Center);
		}
		CombatOptionChecks.Add(Check);
		CombatOptionPending.AddDefaulted();
	}
}

void UAcActionBarWidget::RefreshCombatOptions(double NowSeconds)
{
	const TConstArrayView<FAcCombatTick> Ticks = AcCombatTicks();
	for (int32 Index = 0; Index < CombatOptionChecks.Num() && Index < Ticks.Num(); ++Index)
	{
		UAcUiCheckBox* Check = CombatOptionChecks[Index];
		if (!Check)
		{
			continue;
		}
		bool bEnabled = false;
		bool bKnown = ActionBarDomain && ActionBarDomain->ReadCombatOption(Ticks[Index].Option, bEnabled);
		FCombatOptionPending& Pending = CombatOptionPending[Index];
		if (Pending.bPending)
		{
			if ((bKnown && bEnabled == Pending.bRequested) || NowSeconds >= Pending.UntilSeconds)
			{
				Pending.bPending = false;
			}
			else
			{
				bEnabled = Pending.bRequested;
				bKnown = true;
			}
		}
		if (Check->GetIsEnabled() != bKnown)
		{
			Check->SetIsEnabled(bKnown);
		}
		if (bKnown && Check->IsChecked() != bEnabled)
		{
			Check->SetIsChecked(bEnabled);
		}
		if (Ticks[Index].Option == AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK)
		{
			// A cosine from full down to the low opacity and back, once a pulse; full when no repeat runs.
			const double Phase = FMath::Fmod(NowSeconds, GAcRepeatPulseSeconds) / GAcRepeatPulseSeconds;
			const float Breath = 0.5f + 0.5f * static_cast<float>(FMath::Cos(Phase * UE_DOUBLE_TWO_PI));
			const float Opacity = bCombatRepeating && bEnabled
				? FMath::Lerp(GAcRepeatPulseLowOpacity, 1.0f, Breath) : 1.0f;
			if (!FMath::IsNearlyEqual(Check->GetRenderOpacity(), Opacity))
			{
				Check->SetRenderOpacity(Opacity);
			}
		}
	}
}

void UAcActionBarWidget::HandleCombatOptionChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)Payload;
	const int32 Index = CombatOptionChecks.IndexOfByKey(&CheckBox);
	const TConstArrayView<FAcCombatTick> Ticks = AcCombatTicks();
	if (!CombatOptionPending.IsValidIndex(Index) || !Ticks.IsValidIndex(Index))
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (ActionBarDomain && ActionBarDomain->RequestCombatOption(Ticks[Index].Option, bChecked))
	{
		CombatOptionPending[Index] = {true, bChecked, Now + GAcCombatOptionPendingSeconds};
	}
	// A request that did not go shows the option's own value again.
	RefreshCombatOptions(Now);
}

#undef LOCTEXT_NAMESPACE
