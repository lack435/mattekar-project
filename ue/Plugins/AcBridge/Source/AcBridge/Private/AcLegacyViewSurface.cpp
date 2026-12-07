#include "AcLegacyViewSurface.h"
#include "AcUiZBands.h"

#include "AcLegacyViewDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeInput.h"
#include "AcBridgeReaderTypes.h"       // FAcLegacyFrame
#include "AcTeleportGate.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/DrawElements.h"
#include "RenderingThread.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Text/STextBlock.h"

#include "ac_legacy_frame_policy.h"

namespace
{
	// The status-hint binding label. Named distinctly from the domain's OriginalViewToggleAction so a
	// unity batch that merges these two TUs never sees a duplicate file-scope symbol.
	const FName LegacyViewSurfaceToggleAction(TEXT("original_view.toggle"));

	// The client frame as an opaque image. X8R8G8B8's fourth byte is not presentation alpha, so the
	// frame draws with IgnoreTextureAlpha instead of a per-pixel alpha rewrite on the game thread
	// before every upload (#4248: that loop cost ~4.6 ms a frame in the DebugGame editor).
	class SAcLegacyViewFrameImage final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAcLegacyViewFrameImage) {}
			SLATE_ARGUMENT(const FSlateBrush*, Image)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Image = InArgs._Image;
		}

		int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
			const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
			int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			if (Image && Image->DrawAs != ESlateBrushDrawType::NoDrawType)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(),
					Image, ESlateDrawEffect::IgnoreTextureAlpha,
					Image->GetTint(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint());
			}
			return LayerId;
		}

	protected:
		FVector2D ComputeDesiredSize(float) const override
		{
			return Image ? FVector2D(Image->ImageSize) : FVector2D::ZeroVector;
		}

	private:
		const FSlateBrush* Image = nullptr;
	};
}

static TAutoConsoleVariable<int32> CVarLegacyViewRenderCoveredWorld(
	TEXT("ac.LegacyView.RenderCoveredWorld"), 0,
	TEXT("DEV comparison: 1 keeps rendering the Remastered world behind the opaque Original View ")
	TEXT("surface; 0 skips it (#4248)."));

void UAcLegacyViewSurface::Initialize(UAcLegacyViewDomain& InOwner)
{
	Owner = &InOwner;
}

bool UAcLegacyViewSurface::EnsureWidget()
{
	if (RootWidget.IsValid()) return true;
	if (!GEngine || !GEngine->GameViewport) return false;
	FrameBrush = MakeShared<FSlateBrush>();
	FrameBrush->SetResourceObject(FrameTexture);
	FrameBrush->ImageSize = FVector2D(Owner->GetSourceWidth(), Owner->GetSourceHeight());
	FrameBrush->DrawAs = ESlateBrushDrawType::Image;
	RootWidget = SNew(SOverlay)
		.Visibility(EVisibility::HitTestInvisible)
		+ SOverlay::Slot()
		[
			SAssignNew(FrameBackdrop, SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.BorderBackgroundColor(FLinearColor::Black)
			.Padding(0)
			[
				SNew(SScaleBox)
				.Stretch(EStretch::ScaleToFit)
				[
					SAssignNew(FrameImage, SAcLegacyViewFrameImage).Image(FrameBrush.Get())
				]
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(24.0f)
		[
			SAssignNew(StatusText, STextBlock)
			.Visibility(EVisibility::Collapsed)
			.Text(FText::GetEmpty())
			.ColorAndOpacity(FLinearColor::White)
			.ShadowOffset(FVector2D(1.0, 1.0))
		];
	// Original View stays above the ADR 0012 portal composite (AcUiZBands) so the player
	// sees the client's own portal-space frame; removing this widget on return
	// immediately reveals the continuously running Mattekar transition underneath.
	GEngine->GameViewport->AddViewportWidgetContent(RootWidget.ToSharedRef(), AcUiZBands::OriginalView);
	CoveredViewport = GEngine->GameViewport;
	UpdateWorldRenderingCover();
	return RootWidget.IsValid();
}

void UAcLegacyViewSurface::UpdateWorldRenderingCover()
{
	// The black border fills the viewport and the frame is opaque, so nothing of the world shows
	// through while the surface is up.
	const bool bCover = RootWidget.IsValid() &&
		CVarLegacyViewRenderCoveredWorld.GetValueOnGameThread() == 0;
	CoveredWorldRendering.SetViewport(bCover ? CoveredViewport.Get() : nullptr);
}

void UAcLegacyViewSurface::RemoveWidget()
{
	// Resume the world render before the surface stops covering it, so the return frame draws it.
	CoveredWorldRendering.SetViewport(nullptr);
	if (FrameTexture != nullptr)
	{
		// Drain any queued UpdateTextureRegions copy before dropping the rooted
		// texture that owns its render resource.
		FlushRenderingCommands();
	}
	// Remove the widget from the viewport it was added to, even if the engine has since switched
	// game viewports: it references FrameBrush, which is released below.
	if (RootWidget.IsValid())
	{
		if (UGameViewportClient* Viewport = CoveredViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(RootWidget.ToSharedRef());
		}
	}
	CoveredViewport.Reset();
	RootWidget.Reset();
	FrameBackdrop.Reset();
	FrameImage.Reset();
	StatusText.Reset();
	FrameBrush.Reset();
	FrameTexture = nullptr;
}

bool UAcLegacyViewSurface::IsWidgetValid() const
{
	return RootWidget.IsValid();
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcLegacyViewSurface::OwnsFrameBackdrop(const SWidget& Widget) const
{
	return FrameBackdrop.Get() == &Widget && FrameTexture && FrameBrush &&
		FrameBrush->GetResourceObject() == FrameTexture.Get();
}
#endif

FGeometry UAcLegacyViewSurface::GetFrameImageGeometry() const
{
	return FrameImage.IsValid() ? FrameImage->GetTickSpaceGeometry() : FGeometry();
}

void UAcLegacyViewSurface::SetRootHitTestInvisible()
{
	if (RootWidget.IsValid())
	{
		RootWidget->SetVisibility(EVisibility::HitTestInvisible);
	}
}

bool UAcLegacyViewSurface::UpdateTexture(const FAcLegacyFrame& Frame)
{
	const uint32 W = Frame.Width;
	const uint32 H = Frame.Height;
	if (FrameTexture == nullptr || static_cast<uint32>(FrameTexture->GetSizeX()) != W ||
		static_cast<uint32>(FrameTexture->GetSizeY()) != H)
	{
		if (FrameTexture != nullptr) FlushRenderingCommands();
		FrameTexture = UTexture2D::CreateTransient(static_cast<int32>(W),
			static_cast<int32>(H), PF_B8G8R8A8);
		if (FrameTexture == nullptr) return false;
		FrameTexture->SRGB = true;
		FrameTexture->Filter = TF_Bilinear;
		FrameTexture->AddressX = TA_Clamp;
		FrameTexture->AddressY = TA_Clamp;
		FrameTexture->UpdateResource();
		if (FrameBrush.IsValid())
		{
			FrameBrush->SetResourceObject(FrameTexture);
			FrameBrush->ImageSize = FVector2D(W, H);
		}
	}
	if (FrameTexture->GetResource() == nullptr) return false;
	const uint32 Need = W * H * 4u;
	// The render thread reads the upload later, after the domain has reused Frame's buffer, so it
	// gets its own copy. Its fourth byte stays the client's; SAcLegacyViewFrameImage ignores it.
	uint8* Upload = static_cast<uint8*>(FMemory::Malloc(Need));
	if (!Upload) return false;
	FMemory::Memcpy(Upload, Frame.Pixels.GetData(), Need);
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, W, H);
	FrameTexture->UpdateTextureRegions(0, 1, Region, W * 4u, 4u, Upload,
		[](uint8* Data, const FUpdateTextureRegion2D* Regions)
		{
			FMemory::Free(Data);
			delete Regions;
		});
	return true;
}

void UAcLegacyViewSurface::UpdateStatusSurface(double NowSeconds)
{
	if (!StatusText.IsValid()) return;
	if (Owner->bCertificationFrozen)
	{
		StatusText->SetVisibility(EVisibility::Collapsed);
		return;
	}
	// #3775: the cinematic clean feed keeps every status line off the take, the same signal that
	// asks the client for its frame without its own UI. A hint hidden here has not been seen, so
	// it stays pending and the next entry without the clean feed still shows it.
	if (Owner->ShouldHideClientUi())
	{
		StatusText->SetVisibility(EVisibility::Collapsed);
		return;
	}
	const double Age = NowSeconds - Owner->LastAcceptedSeconds;
	const UAcTeleportGate* Teleport = Owner->Subsystem != nullptr
		? Owner->Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
	if (AcLegacy_ClassifyFrameAge(static_cast<uint32>(Age * 1000.0)) !=
		AC_LEGACY_FRESH)
	{
		StatusText->SetText(FText::FromString(TEXT("Original View recovering")));
		StatusText->SetVisibility(EVisibility::HitTestInvisible);
	}
	else if (Teleport != nullptr && Teleport->IsHolding() &&
		!Teleport->IsDestinationReady())
	{
		StatusText->SetText(FText::FromString(TEXT("Preparing remastered world")));
		StatusText->SetVisibility(EVisibility::HitTestInvisible);
	}
	else if (!bHintHasShown && NowSeconds < HintUntilSeconds)
	{
		StatusText->SetText(FText::FromString(MakeEntryHintText()));
		StatusText->SetVisibility(EVisibility::HitTestInvisible);
		bHintDisplayed = true;
	}
	else
	{
		// Only a hint that reached the screen counts as shown; one the clean feed or another
		// status line covered for its whole window shows again on the next entry.
		if (bHintDisplayed)
		{
			bHintHasShown = true;
		}
		StatusText->SetVisibility(EVisibility::Collapsed);
	}
}

void UAcLegacyViewSurface::NotifyCertificationFrozen()
{
	if (StatusText.IsValid())
	{
		bHintHasShown = true;
		StatusText->SetVisibility(EVisibility::Collapsed);
	}
}

FString UAcLegacyViewSurface::MakeEntryHintText() const
{
	const UAcBridgeInput* Input = Owner && Owner->Subsystem ? Owner->Subsystem->GetInputSource() : nullptr;
	const FString Binding = Input ? Input->GetCommittedActionDisplayString(LegacyViewSurfaceToggleAction) : FString();
	return Binding.IsEmpty()
		? FString(TEXT("Original View - set a key for Toggle Original View in Settings to return"))
		: FString::Printf(TEXT("Original View - press %s to return"), *Binding);
}

// #7437: how long the emulated Original View's entry hint stays, the last second a fade.
static constexpr double GAcEmulationHintSeconds = 4.0;
static constexpr double GAcEmulationHintFadeSeconds = 1.0;

void UAcLegacyViewSurface::ArmEmulationHint(double CutSeconds)
{
	RemoveEmulationHint();
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport.Get() : nullptr;
	if (!Viewport)
	{
		return;
	}
	EmulationHintRoot = SNew(SOverlay)
		.Visibility(EVisibility::HitTestInvisible)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(24.0f)
		[
			SAssignNew(EmulationHintText, STextBlock)
			.Visibility(EVisibility::Collapsed)
			.ColorAndOpacity(FLinearColor::White)
			.ShadowOffset(FVector2D(1.0, 1.0))
		];
	Viewport->AddViewportWidgetContent(EmulationHintRoot.ToSharedRef(), AcUiZBands::OriginalViewHint);
	EmulationHintViewport = Viewport;
	EmulationHintUntilSeconds = CutSeconds + GAcEmulationHintSeconds;
	UpdateEmulationHint(CutSeconds);
}

void UAcLegacyViewSurface::UpdateEmulationHint(double NowSeconds)
{
	if (!EmulationHintText.IsValid())
	{
		return;
	}
	const double Remaining = EmulationHintUntilSeconds - NowSeconds;
	if (Remaining <= 0.0)
	{
		RemoveEmulationHint();
		return;
	}
	// #3775: the clean feed keeps the hint off a take, as it does the client frame's status line.
	if (Owner && (Owner->bCertificationFrozen || Owner->ShouldHideClientUi()))
	{
		EmulationHintText->SetVisibility(EVisibility::Collapsed);
		return;
	}
	// Read the binding each tick, so a key the player rebinds while it shows is the one it names.
	EmulationHintText->SetText(FText::FromString(MakeEntryHintText()));
	EmulationHintText->SetRenderOpacity(static_cast<float>(FMath::Clamp(Remaining / GAcEmulationHintFadeSeconds, 0.0, 1.0)));
	EmulationHintText->SetVisibility(EVisibility::HitTestInvisible);
}

void UAcLegacyViewSurface::RemoveEmulationHint()
{
	if (EmulationHintRoot.IsValid())
	{
		if (UGameViewportClient* Viewport = EmulationHintViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(EmulationHintRoot.ToSharedRef());
		}
	}
	EmulationHintRoot.Reset();
	EmulationHintText.Reset();
	EmulationHintViewport.Reset();
	EmulationHintUntilSeconds = 0.0;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcLegacyViewSurface::IsEmulationHintShown() const
{
	return EmulationHintText.IsValid() && EmulationHintText->GetVisibility() != EVisibility::Collapsed;
}

FString UAcLegacyViewSurface::GetEmulationHintText() const
{
	return EmulationHintText.IsValid() ? EmulationHintText->GetText().ToString() : FString();
}

float UAcLegacyViewSurface::GetEmulationHintOpacity() const
{
	return EmulationHintText.IsValid() ? EmulationHintText->GetRenderOpacity() : 0.0f;
}
#endif

void UAcLegacyViewSurface::ArmEntryHint(double CutSeconds)
{
	if (!bHintHasShown)
	{
		HintUntilSeconds = CutSeconds + 4.0;
		bHintDisplayed = false;
	}
}
