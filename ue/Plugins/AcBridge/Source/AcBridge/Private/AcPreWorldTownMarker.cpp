#include "AcPreWorldTownMarker.h"

#include "AcMapAtlas.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Components/Button.h"
#include "Engine/Texture2D.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

/** The painted town's size, as shares of the button's own. */
static constexpr float RestingTown = 1.1f;
static constexpr float HoveredTown = 1.35f;
static constexpr float ChosenTown = 1.2f;
/** The painted town's middle from its picture's, as a share of the picture (map_symbol_city_128.png). */
static const FVector2D TownInArt(0.094, 0.141);
/** The chosen town's medal, across. */
static constexpr float Medal = 1.7f;

static void DrawDisc(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, float Across,
	const FLinearColor& Fill)
{
	FSlateBrush Brush;
	Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Brush.TintColor = FSlateColor(FLinearColor::White);
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;
	Brush.OutlineSettings.Width = 0.0f;
	const FVector2f Size(Across, Across);
	const FVector2f At = (FVector2f(Geometry.GetLocalSize()) - Size) * 0.5f;
	FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(At)), &Brush,
		ESlateDrawEffect::None, Fill);
}

class SAcPreWorldTownMarker final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcPreWorldTownMarker) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, const UAcPreWorldTownMarker& InOwner)
	{
		SetCanTick(false);
		Owner = &InOwner;
	}

	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Elements,
		int32 Layer, const FWidgetStyle& Style, bool) const override
	{
		using namespace AcTextStyle;
		const UAcPreWorldTownMarker* const Marker = Owner.Get();
		if (!Marker)
		{
			return Layer;
		}
		const FAcPreWorldTownMarkerLook Look = Marker->GetLook();
		const float Opacity = Style.GetColorAndOpacityTint().A;
		const float Room = FMath::Min(Geometry.GetLocalSize().X, Geometry.GetLocalSize().Y);
		const FLinearColor Dark = Color(EAcPaletteRole::DocumentInk, Opacity);
		const FLinearColor Page = Color(EAcPaletteRole::DocumentGround, Opacity);
		const float Size = Room * (Look.bChosen ? ChosenTown : Look.bHovered ? HoveredTown : RestingTown);
		const float Across = Look.bChosen ? Room * Medal : Size;
		if (Look.bChosen)
		{
			// A medal on the chart: gold between two inked lines, round bare vellum.
			DrawDisc(Elements, Layer, Geometry, Across, Dark);
			DrawDisc(Elements, Layer + 1, Geometry, Across - 3.0f,
				Color(Look.bHovered ? EAcPaletteRole::AccentStrong : EAcPaletteRole::Accent, Opacity));
			DrawDisc(Elements, Layer + 2, Geometry, Across - 9.0f, Dark);
			DrawDisc(Elements, Layer + 3, Geometry, Across - 11.0f, Page);
		}
		else
		{
			// The paper rubbed pale around it, so that it stands off dark land; more so under the pointer.
			static constexpr int32 Steps = 10;
			for (int32 Step = 0; Step < Steps; ++Step)
			{
				DrawDisc(Elements, Layer + 3, Geometry, Size * FMath::Lerp(1.3f, 0.5f, static_cast<float>(Step) / Steps),
					Page.CopyWithNewOpacity((Look.bHovered ? 0.16f : 0.06f) * Opacity));
			}
		}
		if (!AcMapAtlas::DrawSymbolArt(Elements, Layer + 4, Geometry, Marker->Art, TEXT("city"),
			FVector2D(Geometry.GetLocalSize()) * 0.5 - TownInArt * Size, Size, FLinearColor(1.0f, 1.0f, 1.0f, Opacity)))
		{
			DrawDisc(Elements, Layer + 4, Geometry, Room * 0.5f, Dark);
		}
		if (Look.bFocused)
		{
			// The shell's focus edge, just outside the marker, on a dark line of its own over pale land.
			const float Ring = Across + 6.0f;
			const FLinearColor Edge = AcUiKitStyle::ShellFocusEdge(AcUiPresentation::IsHighContrast());
			DrawRing(Elements, Layer + 5, Geometry, Ring, Dark, AcUiKitMetrics::ShellFocusEdgeWidth + 2.0f);
			DrawRing(Elements, Layer + 6, Geometry, Ring, Edge.CopyWithNewOpacity(Opacity),
				AcUiKitMetrics::ShellFocusEdgeWidth);
		}
		return Layer + 6;
	}

private:
	static void DrawRing(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry, float Across,
		const FLinearColor& Color, float Width)
	{
		static constexpr int32 Steps = 40;
		const FVector2f Middle = FVector2f(Geometry.GetLocalSize()) * 0.5f;
		TArray<FVector2f> Points;
		Points.Reserve(Steps + 1);
		for (int32 Step = 0; Step <= Steps; ++Step)
		{
			const float Angle = 2.0f * UE_PI * static_cast<float>(Step) / Steps;
			Points.Add(Middle + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Across * 0.5f);
		}
		FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None,
			Color, true, Width);
	}

	TWeakObjectPtr<const UAcPreWorldTownMarker> Owner;
};

TSharedRef<SWidget> UAcPreWorldTownMarker::RebuildWidget()
{
	AcMapAtlas::LoadArt(Art);
	return SNew(SAcPreWorldTownMarker, *this);
}

FAcPreWorldTownMarkerLook UAcPreWorldTownMarker::GetLook() const
{
	const UWidget* const Button = GetParent();
	return {bIsChosen, Button && Button->IsHovered(), Button && !bPointerLeads && Button->HasKeyboardFocus()};
}
