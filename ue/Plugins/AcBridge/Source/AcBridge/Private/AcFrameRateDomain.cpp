#include "AcFrameRateDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcHudVisibility.h"
#include "AcLegacyViewDomain.h"
#include "AcUiZBands.h"
#include "AcUpscalerPolicy.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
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
	// Only DLSS says how many frames reached the display. FSR and XeSS frame generation show the rendered rate.
	float PresentedRate = 0.0f;
	int32 PresentedFrames = 1;
	if (!AcUpscalerPolicy::QueryDlssFrameTiming(PresentedRate, PresentedFrames))
	{
		PresentedFrames = 1;
	}
	if (const TOptional<FAcFrameRateReading> Reading = Meter.Sample(DeltaSeconds, PresentedFrames))
	{
		Readout->SetText(ReadoutText(*Reading));
		LogGeneratedFramesChange(*Reading, PresentedRate, PresentedFrames);
	}
}

void UAcFrameRateDomain::LogGeneratedFramesChange(const FAcFrameRateReading& Reading, float ReportedRate,
	int32 ReportedFrames)
{
	if (Reading.HasGeneratedFrames() == bShowsGeneratedFrames)
	{
		return;
	}
	bShowsGeneratedFrames = !bShowsGeneratedFrames;
	const IConsoleManager& Console = IConsoleManager::Get();
	const IConsoleVariable* Enable = Console.FindConsoleVariable(TEXT("r.Streamline.DLSSG.Enable"));
	const IConsoleVariable* Generate = Console.FindConsoleVariable(TEXT("r.Streamline.DLSSG.FramesToGenerate"));
	UE_LOG(LogAcBridge, Display, TEXT("FPS readout: generated frames %s: presented %.1f, rendered %.1f; DLSS-G ")
		TEXT("enabled %d, frames to generate %d, last report %d presented at %.1f Hz"),
		bShowsGeneratedFrames ? TEXT("started") : TEXT("stopped"), Reading.Presented, Reading.Rendered,
		Enable ? Enable->GetInt() : 0, Generate ? Generate->GetInt() : 0, ReportedFrames, ReportedRate);
}

FText UAcFrameRateDomain::ReadoutText(const FAcFrameRateReading& Reading)
{
	FNumberFormattingOptions Format;
	if (Reading.HasGeneratedFrames())
	{
		Format.MaximumFractionalDigits = 0;
		return FText::Format(NSLOCTEXT("AcFrameRate", "ReadoutGenerated", "{0} FPS ({1} rendered)"),
			FText::AsNumber(Reading.Presented, &Format), FText::AsNumber(Reading.Rendered, &Format));
	}
	Format.MinimumFractionalDigits = 1;
	Format.MaximumFractionalDigits = 1;
	return FText::Format(NSLOCTEXT("AcFrameRate", "Readout", "{0} FPS"), FText::AsNumber(Reading.Rendered, &Format));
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
	bShowsGeneratedFrames = false;
}
