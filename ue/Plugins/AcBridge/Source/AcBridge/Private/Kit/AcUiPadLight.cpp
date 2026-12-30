#include "Kit/AcUiPadLight.h"

#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSoftLight.h"

#include "Rendering/DrawElements.h"
#include "Styling/WidgetStyle.h"
#include "Widgets/SWidget.h"

bool FAcUiPadLight::IsOn(const SWidget& Control)
{
	return AcShellGamepad::IsLeading() && Control.HasAnyUserFocus().IsSet();
}

bool FAcUiPadLight::IsElsewhere(const SWidget& Row)
{
	return AcShellGamepad::IsLeading() && !Row.HasAnyUserFocus().IsSet();
}

static FLinearColor AcLitGold(float Share, float Light, float Alpha)
{
	using ERole = AcTextStyle::EAcPaletteRole;
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FLinearColor Mixed = FMath::Lerp(AcTextStyle::PaletteColor(ERole::PanelInset, bHighContrast),
		AcTextStyle::PaletteColor(ERole::Accent, bHighContrast), Share);
	return FLinearColor(Mixed.R * Light, Mixed.G * Light, Mixed.B * Light, Alpha);
}

int32 FAcUiPadLight::PaintPlate(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FWidgetStyle& Style, bool bPressed) const
{
	const float Light = bPressed ? 0.7f : 1.0f;
	const FLinearColor Tint = Style.GetColorAndOpacityTint();
	const FVector2f Size(Geometry.GetLocalSize());
	if (const AcUiSkin::FPiece* const Row = AcUiSkin::Find(TEXT("row"), TEXT("selected")))
	{
		AcUiSkin::Draw(*Row, OutDrawElements, LayerId, Geometry, FVector2f::ZeroVector, Size, ESlateDrawEffect::None,
			Tint * FLinearColor(Light, Light, Light, 1.0f));
		return LayerId;
	}
	TArray<FSlateGradientStop> Stops;
	Stops.Emplace(FVector2f::ZeroVector, AcLitGold(0.08f, Light, Tint.A));
	Stops.Emplace(FVector2f(0.0f, Size.Y * 0.5f), AcLitGold(0.17f, Light, Tint.A));
	Stops.Emplace(FVector2f(0.0f, Size.Y), AcLitGold(0.08f, Light, Tint.A));
	const float Radius = AcUiKitMetrics::ButtonRadius;
	FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), MoveTemp(Stops), Orient_Horizontal,
		ESlateDrawEffect::None, FVector4f(Radius, Radius, Radius, Radius));
	return LayerId;
}

int32 FAcUiPadLight::PaintGlow(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FWidgetStyle& Style) const
{
	FLinearColor Glow = AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::AccentStrong, AcUiPresentation::IsHighContrast());
	Glow.A = 0.6f * Style.GetColorAndOpacityTint().A;
	return AcUiSoftLight::Paint(OutDrawElements, LayerId, Geometry, Glow, 24.0f, 0.0f);
}

int32 FAcUiPadLight::PaintEdge(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FWidgetStyle& Style, float Out) const
{
	Edge = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
	const FVector2f Size = FVector2f(Geometry.GetLocalSize()) + FVector2f(2.0f * Out);
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
		Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(FVector2f(-Out))), &Edge, ESlateDrawEffect::None,
		Edge.GetTint(Style) * Style.GetColorAndOpacityTint());
	return LayerId;
}

int32 FAcUiPadLight::PaintChoice(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
	const FWidgetStyle& Style) const
{
	const FLinearColor Tint = Style.GetColorAndOpacityTint();
	const FVector2f Size(Geometry.GetLocalSize());
	if (const AcUiSkin::FPiece* const Row = AcUiSkin::Find(TEXT("row"), TEXT("ready")))
	{
		AcUiSkin::Draw(*Row, OutDrawElements, LayerId, Geometry, FVector2f::ZeroVector, Size, ESlateDrawEffect::None, Tint);
		if (const AcUiSkin::FPiece* const Lit = AcUiSkin::Find(TEXT("row"), TEXT("selected")))
		{
			AcUiSkin::Draw(*Lit, OutDrawElements, LayerId + 1, Geometry, FVector2f::ZeroVector, Size, ESlateDrawEffect::None,
				Tint * FLinearColor(1.0f, 1.0f, 1.0f, 0.4f));
		}
	}
	else
	{
		Plate = AcUiKitStyle::MakeQuietChoice(AcUiPresentation::IsHighContrast());
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), &Plate, ESlateDrawEffect::None,
			Plate.GetTint(Style) * Tint);
	}
	return LayerId + 1;
}
