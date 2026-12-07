#include "AcMapSurfaceLabels.h"

#include "AcTextStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"

FSlateFontInfo AcMapSurfaceLabels::RegionLabelFont(int32 TileLevel)
{
	static constexpr int32 SizeByLevel[] = {15, 13, 11};
	FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Heading,
		AcTextStyle::EAcTextSurface::Hud, SizeByLevel[FMath::Clamp(TileLevel, 5, 7) - 5]);
	Font.LetterSpacing = 150;
	Font.OutlineSettings.OutlineSize = 1;
	return Font;
}

FVector2D AcMapSurfaceLabels::MeasureRegionLabel(const FString& Name, int32 TileLevel)
{
	return FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Name, RegionLabelFont(TileLevel));
}

FSlateFontInfo AcMapSurfaceLabels::PlaceLabelFont(const FString& Category, float Alpha)
{
	FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud,
		Category == TEXT("city") ? 12 : 10);
	Font.OutlineSettings.OutlineSize = 1;
	Font.OutlineSettings.OutlineColor = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentGround, Alpha * 0.9f);
	return Font;
}

void AcMapSurfaceLabels::DrawRegionLabel(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
	const FVector2D& Center, const FString& Name, int32 TileLevel, bool bEmphasized)
{
	static constexpr float AlphaByLevel[] = {0.6f, 0.8f, 0.9f};
	FSlateFontInfo Font = RegionLabelFont(TileLevel);
	const float Alpha = bEmphasized ? 1.0f : AlphaByLevel[FMath::Clamp(TileLevel, 5, 7) - 5];
	// A rim of the page keeps the muted ink readable over the darker washes (woods, rock, sea).
	Font.OutlineSettings.OutlineColor = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentGround, Alpha * 0.85f);
	const FVector2D TextSize = MeasureRegionLabel(Name, TileLevel);
	const FVector2D Position = Center - TextSize * 0.5;
	const AcTextStyle::EAcPaletteRole Role =
		bEmphasized ? AcTextStyle::EAcPaletteRole::DocumentInk : AcTextStyle::EAcPaletteRole::DocumentInkMuted;
	FSlateDrawElement::MakeText(Elements, Layer, Geometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(Position)),
		Name, Font, ESlateDrawEffect::None, AcTextStyle::Color(Role, Alpha));
}
