#include "AcJumpBar.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcFrameContext.h"
#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace
{
	TAutoConsoleVariable<int32> CVarJumpBar(
		TEXT("ac.JumpBar"), 1,
		TEXT("Show the client-authored retail jump-charge bar. 0 disables it."),
		ECVF_Default);
}

bool AcJumpBar::IsClientJumpPowerBar(uint32 PowerBarMode)
{
	return PowerBarMode == AC_POWER_BAR_JUMP;
}

float AcJumpBar::ClientChargePercent(float ChargePower)
{
	return FMath::Clamp(ChargePower, 0.0f, 1.0f);
}

UAcJumpBarWidget::UAcJumpBarWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("JumpBar");
}

void UAcJumpBarWidget::SetChargeState(bool bHeld, float InChargePercent)
{
	DisplayedChargePercent = bHeld ? FMath::Clamp(InChargePercent, 0.0f, 1.0f) : 0.0f;
	if (ChargeBar != nullptr)
	{
		ChargeBar->SetPercent(DisplayedChargePercent);
	}
	// Unlocked, the injected grip carries the drag; the viewport-sized root passes clicks
	// through (ADR 0046 P2; ac_ui layout_check root_hit_testable).
	SetVisibility(IsHudLayoutUnlocked()
		? ESlateVisibility::SelfHitTestInvisible
		: (bHeld ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed));
}

TSharedRef<SWidget> UAcJumpBarWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("JumpBarFrame"));
		// The combat cluster's top row (ADR 0046 P4): as wide as the action bar under it, at its zone.
		FAcUiHudZoneSlot Zone;
		AcUiHudZones::FindSlot(GetHudPanelId(), AcUiHudZones::GReferenceViewport, Zone);
		Frame->SetWidthOverride(static_cast<float>(Zone.Reserved.X));
		Frame->SetHeightOverride(static_cast<float>(Zone.Reserved.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);

		UBorder* Outer = AcTextStyle::MakePanel(
			WidgetTree, TEXT("JumpBarBorder"), AcTextStyle::PanelInset(), FMargin(3.0f));
		Outer->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(Outer);

		UOverlay* Overlay = WidgetTree->ConstructWidget<UOverlay>(
			UOverlay::StaticClass(), TEXT("JumpBarOverlay"));
		Overlay->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Outer->SetContent(Overlay);

		ChargeBar = WidgetTree->ConstructWidget<UProgressBar>(
			UProgressBar::StaticClass(), TEXT("ChargeBar"));
		ChargeBar->SetVisibility(ESlateVisibility::HitTestInvisible);
		ChargeBar->SetPercent(0.0f);
		FProgressBarStyle ChargeStyle = ChargeBar->GetWidgetStyle();
		ChargeStyle.BackgroundImage.TintColor = FSlateColor(FLinearColor::Transparent);
		ChargeBar->SetWidgetStyle(ChargeStyle);
		AcTextStyle::RegisterFill(ChargeBar, AcTextStyle::EAcPaletteRole::VitalStamina);
		if (UOverlaySlot* ChargeSlot = Overlay->AddChildToOverlay(ChargeBar))
		{
			ChargeSlot->SetHorizontalAlignment(HAlign_Fill);
			ChargeSlot->SetVerticalAlignment(VAlign_Fill);
		}

		UTextBlock* Label = AcTextStyle::MakeText(
			WidgetTree, TEXT("HeightLabel"), FText::FromString(TEXT("Height")),
			AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud, 11);
		Label->SetVisibility(ESlateVisibility::HitTestInvisible);
		Label->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
		if (UOverlaySlot* LabelSlot = Overlay->AddChildToOverlay(Label))
		{
			LabelSlot->SetHorizontalAlignment(HAlign_Right);
			LabelSlot->SetVerticalAlignment(VAlign_Center);
			LabelSlot->SetPadding(FMargin(0.0f, 0.0f, 4.0f, 0.0f));
		}
	}
	return Super::RebuildWidget();
}

void UAcJumpBarDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	ResetClientState();
}

void UAcJumpBarDomain::Deinitialize()
{
	TeardownWidget();
	Subsystem = nullptr;
}

void UAcJumpBarDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	if (CVarJumpBar.GetValueOnGameThread() == 0 || !Ctx.bInWorld)
	{
		TeardownWidget();
		return;
	}

	EnsureWidget();
	if (Widget == nullptr)
	{
		return;
	}

	if (Ctx.Reader == nullptr)
	{
		ResetClientState();
		Widget->SetChargeState(false, 0.0f);
		return;
	}

	FAcActionBarState ActionBar;
	if (Ctx.Reader->ReadActionBar(LastActionBarSeq, ActionBar))
	{
		bClientJumpPowerBar = ActionBar.bValid && ActionBar.bCombatValid &&
			AcJumpBar::IsClientJumpPowerBar(ActionBar.Combat.PowerBarMode);
		ClientChargePower = bClientJumpPowerBar
			? AcJumpBar::ClientChargePercent(ActionBar.Combat.ChargePower)
			: 0.0f;
	}
	Widget->SetChargeState(bClientJumpPowerBar, ClientChargePower);
}

void UAcJumpBarDomain::OnBridgeLost()
{
	TeardownWidget();
}

bool UAcJumpBarDomain::IsBarVisible() const
{
	return Widget != nullptr && Widget->GetVisibility() != ESlateVisibility::Collapsed;
}

float UAcJumpBarDomain::GetChargePercentForDiagnostics() const
{
	return Widget != nullptr ? Widget->GetChargePercentForDiagnostics() : 0.0f;
}

void UAcJumpBarDomain::EnsureWidget()
{
	if (Widget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	Widget = CreateWidget<UAcJumpBarWidget>(World, UAcJumpBarWidget::StaticClass());
	if (Widget != nullptr)
	{
		Widget->SetChargeState(false, 0.0f);
		UAcUiWindowManager::PresentIn(Subsystem, Widget);
	}
}

void UAcJumpBarDomain::TeardownWidget()
{
	if (Widget != nullptr)
	{
		Widget->RemoveFromParent();
		Widget = nullptr;
	}
	ResetClientState();
}

void UAcJumpBarDomain::ResetClientState()
{
	LastActionBarSeq = 0u;
	ClientChargePower = 0.0f;
	bClientJumpPowerBar = false;
}
