#include "AcFrameRateDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcHudVisibility.h"
#include "AcLegacyViewDomain.h"
#include "AcUiZBands.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Internationalization/Text.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

void UAcFrameRateDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	OriginalView = Owner.GetDomain<UAcLegacyViewDomain>();
}

void UAcFrameRateDomain::Deinitialize()
{
	OnBridgeLost();
	OriginalView = nullptr;
}

void UAcFrameRateDomain::OnBridgeLost()
{
	Meter.Reset();
	RemoveOverlay();
}

void UAcFrameRateDomain::Toggle()
{
	Meter.Toggle();
	if (!Meter.IsEnabled())
	{
		RemoveOverlay();
	}
}

void UAcFrameRateDomain::TickDomain(const FAcFrameContextV2& Context, float DeltaSeconds)
{
	if (!Context.bInWorld)
	{
		OnBridgeLost();
		return;
	}
	const bool bRemastered = !OriginalView || OriginalView->GetHudPresentationMode() == EAcLegacyViewMode::Remastered;
	UGameViewportClient* Viewport = Context.World ? Context.World->GetGameViewport() : nullptr;
	if (!Meter.IsEnabled() || !bRemastered || !Viewport || AcHudVisibility::IsCleanFeedActive(Context.World))
	{
		RemoveOverlay();
		return;
	}
	EnsureOverlay(*Viewport);
	if (const TOptional<double> Rate = Meter.Sample(DeltaSeconds))
	{
		FNumberFormattingOptions Format;
		Format.MinimumFractionalDigits = 1;
		Format.MaximumFractionalDigits = 1;
		Readout->SetText(FText::Format(NSLOCTEXT("AcFrameRate", "Readout", "{0} FPS"), FText::AsNumber(*Rate, &Format)));
	}
}

void UAcFrameRateDomain::EnsureOverlay(UGameViewportClient& Viewport)
{
	if (Overlay && OverlayViewport.Get() == &Viewport)
	{
		return;
	}
	RemoveOverlay();
	Overlay = SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Top)
		.Padding(FMargin(0.0f, 8.0f, 0.0f, 0.0f))
		.Visibility_Lambda([ViewDomain = TWeakObjectPtr<UAcLegacyViewDomain>(OriginalView.Get())]()
		{
			// A view switch may happen after our tick and before Slate paints this frame.
			return !ViewDomain.IsValid() || ViewDomain->GetHudPresentationMode() == EAcLegacyViewMode::Remastered
				? EVisibility::HitTestInvisible : EVisibility::Collapsed;
		})
		[
			SAssignNew(Readout, STextBlock)
			.Text(NSLOCTEXT("AcFrameRate", "Waiting", "FPS"))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
			.ColorAndOpacity(FLinearColor::White)
			.ShadowOffset(FVector2D(1.0, 1.0))
			.ShadowColorAndOpacity(FLinearColor::Black)
		];
	Viewport.AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::FrameRate);
	OverlayViewport = &Viewport;
}

void UAcFrameRateDomain::RemoveOverlay()
{
	if (Overlay)
	{
		if (UGameViewportClient* Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	Readout.Reset();
	OverlayViewport.Reset();
}
