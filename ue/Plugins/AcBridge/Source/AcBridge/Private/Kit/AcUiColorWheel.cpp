#include "Kit/AcUiColorWheel.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/SAcUiColorWheel.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiColorWheel::UAcUiColorWheel(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Hsv = HsvFromColor(Color);
}

void UAcUiColorWheel::SetColor(FColor InColor)
{
	InColor.A = 255;
	if (ColorFromHsv(Hsv) != InColor)
	{
		FLinearColor Next = HsvFromColor(InColor);
		// A grey has no hue, and a black no saturation either: keep what the wheel showed.
		if (Next.G <= KINDA_SMALL_NUMBER || Next.B <= KINDA_SMALL_NUMBER)
		{
			Next.R = Hsv.R;
		}
		if (Next.B <= KINDA_SMALL_NUMBER)
		{
			Next.G = Hsv.G;
		}
		Hsv = Next;
	}
	Color = InColor;
	if (MyWheel.IsValid())
	{
		MyWheel->SetHsv(Hsv);
	}
}

FLinearColor UAcUiColorWheel::HsvFromColor(const FColor& InColor)
{
	// sRGB channels as they are (no linear conversion): the wheel is picked and shown in sRGB.
	const FLinearColor Channels(InColor.R / 255.0f, InColor.G / 255.0f, InColor.B / 255.0f, 1.0f);
	FLinearColor Result = Channels.LinearRGBToHSV();
	Result.A = 1.0f;
	return Result;
}

FColor UAcUiColorWheel::ColorFromHsv(const FLinearColor& InHsv)
{
	FLinearColor Clamped = InHsv;
	Clamped.R = FMath::Fmod(FMath::Fmod(Clamped.R, 360.0f) + 360.0f, 360.0f);
	Clamped.G = FMath::Clamp(Clamped.G, 0.0f, 1.0f);
	Clamped.B = FMath::Clamp(Clamped.B, 0.0f, 1.0f);
	const FLinearColor Channels = Clamped.HSVToLinearRGB();
	const auto Channel = [](float Value)
	{
		return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Value * 255.0f), 0, 255));
	};
	return FColor(Channel(Channels.R), Channel(Channels.G), Channel(Channels.B), 255);
}

FVector2D UAcUiColorWheel::DiscOffsetFromHsv(const FLinearColor& InHsv)
{
	const double Angle = FMath::DegreesToRadians(static_cast<double>(InHsv.R));
	const double Radius = FMath::Clamp(static_cast<double>(InHsv.G), 0.0, 1.0);
	return FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
}

FLinearColor UAcUiColorWheel::HsvFromDiscOffset(const FVector2D& Offset, float Value)
{
	// The engine's disc: hue by angle (red to the right, turning with y down), saturation by radius.
	double Angle = FMath::RadiansToDegrees(FMath::Atan2(Offset.Y, Offset.X));
	if (Angle < 0.0)
	{
		Angle += 360.0;
	}
	const double Radius = FMath::Min(Offset.Size(), 1.0);
	return FLinearColor(static_cast<float>(Angle), static_cast<float>(Radius), FMath::Clamp(Value, 0.0f, 1.0f), 1.0f);
}

void UAcUiColorWheel::HandleWheelChanged(const FLinearColor& InHsv, bool bCommitted)
{
	Hsv = InHsv;
	Color = ColorFromHsv(Hsv);
	ColorChanged.Broadcast(*this, Color, bCommitted);
}

void UAcUiColorWheel::ApplyTheme()
{
	if (!MyWheel.IsValid())
	{
		return;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	FAcUiColorWheelPaint Paint;
	Paint.Edge = Theme->Get(TEXT("control.fieldEdge"), bHighContrast);
	Paint.SelectorRing = Theme->Get(TEXT("color.text"), bHighContrast);
	Paint.SelectorKeyline = Theme->Get(TEXT("slot.keyline"), bHighContrast);
	MyWheel->SetPaint(Paint);
	MyWheel->Invalidate(EInvalidateWidgetReason::Paint);
}

TSharedRef<SWidget> UAcUiColorWheel::RebuildWidget()
{
	MyWheel = SNew(SAcUiColorWheel)
		.OnHsvChanged(FAcUiOnWheelHsvChanged::CreateUObject(this, &UAcUiColorWheel::HandleWheelChanged));
	MyWheel->SetHsv(Hsv);
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// High Contrast and a theme reload repaint the chrome (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return MyWheel.ToSharedRef();
}

void UAcUiColorWheel::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the colour reaches a built wheel here.
	SetColor(Color);
	ApplyTheme();
}

void UAcUiColorWheel::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MyWheel.Reset();
}

#if WITH_EDITOR
const FText UAcUiColorWheel::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
