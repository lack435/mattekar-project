#include "AcLowHealthWarningDomain.h"
#include "AcRuntimeTexture.h"

#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcLowHealthWarningModel.h"
#include "AcSettingsModel.h"
#include "AcTeleportGate.h"
#include "AcTextStyle.h"
#include "AcUiModel.h"
#include "AcUiZBands.h"
#include "MattekarPlayerSettings.h"

#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "TextureResource.h"
#include "Widgets/SLeafWidget.h"

// The falloff texture's side: it is stretched over the viewport, and a soft gradient needs few texels.
static constexpr int32 GVignetteSize = 128;
// The falloff, as an elliptical distance from the centre (1 at an edge's midpoint): clear inside the first,
// full at the second (past the corners' 1.41, so even a corner is not solid).
static constexpr float GVignetteClearRadius = 0.5f;
static constexpr float GVignetteFullRadius = 1.5f;
// The strongest the tint gets at a corner: the world must stay readable at 1 health.
static constexpr float GVignetteMaxAlpha = 0.8f;
// At low intensity the falloff is drawn larger than the screen, so only a thin band of it shows at the
// edges; at full intensity it fits the screen and reaches further in.
static constexpr float GVignetteSubtleScale = 1.2f;

class SAcLowHealthWarning final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcLowHealthWarning) {}
		SLATE_ARGUMENT(TWeakObjectPtr<const UAcLowHealthWarningDomain>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Owner = Args._Owner;
		SetVisibility(EVisibility::HitTestInvisible);
		ForceVolatile(true); // the strength eases and pulses every frame
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const UAcLowHealthWarningDomain* Domain = Owner.Get();
		if (!Domain || !FSlateApplication::IsInitialized())
		{
			return LayerId;
		}
		return Domain->PaintVignette(AllottedGeometry, OutDrawElements, LayerId,
			InWidgetStyle.GetColorAndOpacityTint().A);
	}

private:
	TWeakObjectPtr<const UAcLowHealthWarningDomain> Owner;
};

UAcLowHealthWarningDomain::UAcLowHealthWarningDomain() = default;
UAcLowHealthWarningDomain::~UAcLowHealthWarningDomain() = default;

void UAcLowHealthWarningDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	UiModel = Owner.GetUiModel();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
}

void UAcLowHealthWarningDomain::Deinitialize()
{
	HideNow();
	VignetteBrush = FSlateBrush();
	VignetteTexture = nullptr;
	TeleportGate = nullptr;
	LegacyView = nullptr;
	UiModel = nullptr;
	Subsystem = nullptr;
}

void UAcLowHealthWarningDomain::OnBridgeLost()
{
	HideNow();
}

bool UAcLowHealthWarningDomain::IsPresentationSuppressed() const
{
	// Original View owns the HUD even in its UI-only preview. The portal tunnel also suppresses the warning.
	if (LegacyView && LegacyView->GetHudPresentationMode() != EAcLegacyViewMode::Remastered)
	{
		return true;
	}
	return TeleportGate && TeleportGate->IsHolding();
}

void UAcLowHealthWarningDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	using namespace AcLowHealthWarning;
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	FInputs Inputs;
	Inputs.bInWorld = Ctx.bInWorld && UiModel;
	Inputs.bPresentationSuppressed = IsPresentationSuppressed();
	Inputs.bEnabled = !Settings || Settings->GetLowHealthWarning();
	Inputs.ThresholdFraction = (Settings ? Settings->GetLowHealthWarningThreshold()
		: FMattekarLocalSettingsValues::DefaultLowHealthWarningThreshold) / 100.0f;
	if (UiModel)
	{
		const FAcUiVitals& Vitals = UiModel->GetVitals();
		Inputs.bVitalsValid = Vitals.bValid;
		Inputs.HealthCurrent = Vitals.HealthCurrent;
		Inputs.HealthMax = Vitals.HealthMax;
	}
	const EMode Mode = Resolve(Inputs);
	if (Mode == EMode::Hidden)
	{
		HideNow();
		return;
	}
	const float Health = HealthFraction(Inputs.HealthCurrent, Inputs.HealthMax);
	FState State;
	State.Presence = Presence;
	State.Intensity = ShownIntensity;
	const bool bWasVisible = State.IsVisible();
	Advance(State, Mode == EMode::Active, Intensity(Health, Inputs.ThresholdFraction), Dt);
	Presence = State.Presence;
	ShownIntensity = State.Intensity;
	if (!State.IsVisible())
	{
		HideNow();
		return;
	}
	// The pulse starts from its crest each time the warning appears.
	ClockSeconds = bWasVisible ? ClockSeconds + FMath::Max(Dt, 0.0f) : 0.0;
	const bool bReducedMotion = Settings && Settings->GetReduceEnvironmentalMotion();
	Opacity = AcLowHealthWarning::Opacity(State, Health, ClockSeconds, bReducedMotion);
	PaintIntensity = State.Intensity;
	EnsureOverlay();
}

void UAcLowHealthWarningDomain::HideNow()
{
	TeardownOverlay();
	Presence = 0.0f;
	ShownIntensity = 0.0f;
	Opacity = 0.0f;
	PaintIntensity = 0.0f;
	ClockSeconds = 0.0;
}

int32 UAcLowHealthWarningDomain::PaintVignette(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, float InheritedOpacity) const
{
	if (Opacity <= 0.0f || !VignetteTexture)
	{
		return LayerId;
	}
	const FVector2f LocalSize = UE::Slate::CastToVector2f(Geometry.GetLocalSize());
	if (LocalSize.X <= 0.0f || LocalSize.Y <= 0.0f)
	{
		return LayerId;
	}
	const float Scale = FMath::Lerp(GVignetteSubtleScale, 1.0f, FMath::Clamp(PaintIntensity, 0.0f, 1.0f));
	const FVector2f DrawSize = LocalSize * Scale;
	const FVector2f TopLeft = (LocalSize - DrawSize) * 0.5f;
	FLinearColor Tint = AcTextStyle::Negative();
	Tint.A = GVignetteMaxAlpha * Opacity * InheritedOpacity;
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
		Geometry.ToPaintGeometry(DrawSize, FSlateLayoutTransform(TopLeft)), &VignetteBrush,
		ESlateDrawEffect::None, Tint);
	return LayerId + 1;
}

bool UAcLowHealthWarningDomain::EnsureTexture()
{
	if (VignetteTexture)
	{
		return true;
	}
	UTexture2D* Texture = UTexture2D::CreateTransient(GVignetteSize, GVignetteSize, PF_B8G8R8A8,
		TEXT("LowHealthWarningVignette"));
	if (!Texture || !Texture->GetPlatformData() || Texture->GetPlatformData()->Mips.IsEmpty())
	{
		return false;
	}
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(GVignetteSize * GVignetteSize);
	for (int32 Y = 0; Y < GVignetteSize; ++Y)
	{
		for (int32 X = 0; X < GVignetteSize; ++X)
		{
			// Texel centres in [-1, 1]: the viewport's stretch makes the circle an ellipse fitting the screen.
			const float U = (static_cast<float>(X) + 0.5f) / GVignetteSize * 2.0f - 1.0f;
			const float V = (static_cast<float>(Y) + 0.5f) / GVignetteSize * 2.0f - 1.0f;
			const float Distance = FMath::Sqrt(U * U + V * V);
			const float Falloff = FMath::SmoothStep(GVignetteClearRadius, GVignetteFullRadius, Distance);
			Pixels[Y * GVignetteSize + X] = FColor(255, 255, 255, static_cast<uint8>(FMath::RoundToInt(Falloff * 255.0f)));
		}
	}
	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
	Mip.BulkData.Unlock();
	Texture->SRGB = false;
	Texture->Filter = TF_Bilinear;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;
	FAcRuntimeTexture::FreeMipsOnUpload(*Texture->GetPlatformData());
	Texture->UpdateResource();
	VignetteTexture = Texture;
	VignetteBrush = FSlateBrush();
	VignetteBrush.SetResourceObject(Texture);
	VignetteBrush.ImageSize = FVector2D(GVignetteSize, GVignetteSize);
	VignetteBrush.DrawAs = ESlateBrushDrawType::Image;
	return true;
}

void UAcLowHealthWarningDomain::EnsureOverlay()
{
	if (Overlay.IsValid())
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Viewport || !EnsureTexture())
	{
		return; // no viewport yet (early load): try again next tick
	}
	Overlay = SNew(SAcLowHealthWarning).Owner(this);
	Viewport->AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::LowHealthWarning);
	OverlayViewport = Viewport;
}

void UAcLowHealthWarningDomain::TeardownOverlay()
{
	if (Overlay.IsValid())
	{
		if (UGameViewportClient* Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	OverlayViewport.Reset();
}
