#include "Kit/AcUiChevron.h"

#include "AcTextStyle.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

/** A marked chevron's strength while its button is off. */
static constexpr float UnusableOpacity = 0.16f;

namespace
{
	class SAcUiChevron final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAcUiChevron) {}
			SLATE_ARGUMENT(bool, PointsRight)
			SLATE_ARGUMENT(float, Height)
			SLATE_ARGUMENT(bool, MarksUsable)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			SetCanTick(false);
			bPointsRight = InArgs._PointsRight;
			Height = InArgs._Height;
			bMarksUsable = InArgs._MarksUsable;
		}

		FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(Height * 0.7, Height);
		}

		int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
			bool bParentEnabled) const override
		{
			const FVector2f Middle = FVector2f(Geometry.GetLocalSize()) * 0.5f;
			const float Rise = Height * 0.40f;
			const float Reach = (bPointsRight ? 1.0f : -1.0f) * Rise * 0.52f;
			const auto Draw = [&](int32 Layer, const FVector2f& Offset, const FLinearColor& Color, float Thickness)
			{
				TArray<FVector2f> Points;
				Points.Add(Middle + Offset + FVector2f(-Reach * 0.5f, -Rise));
				Points.Add(Middle + Offset + FVector2f(Reach * 0.5f, 0.0f));
				Points.Add(Middle + Offset + FVector2f(-Reach * 0.5f, Rise));
				FSlateDrawElement::MakeLines(OutDrawElements, Layer, Geometry.ToPaintGeometry(), MoveTemp(Points),
					ESlateDrawEffect::None, Color, true, Thickness);
			};
			FLinearColor Color = InWidgetStyle.GetForegroundColor();
			if (bMarksUsable)
			{
				Color = ShouldBeEnabled(bParentEnabled) ? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent)
					: AcTextStyle::Color(AcTextStyle::EAcPaletteRole::TextMuted, UnusableOpacity);
			}
			Color *= InWidgetStyle.GetColorAndOpacityTint();
			// It may stand straight on a scene: the shade text there has.
			Draw(LayerId, FVector2f(0.0f, 1.5f), FLinearColor(0.0f, 0.0f, 0.0f, 0.6f * Color.A), 4.0f);
			Draw(LayerId + 1, FVector2f::ZeroVector, Color, 2.5f);
			return LayerId + 1;
		}

	private:
		bool bPointsRight = false;
		float Height = 24.0f;
		bool bMarksUsable = false;
	};
}

void UAcUiChevron::Configure(bool bInPointsRight, float InHeight)
{
	bPointsRight = bInPointsRight;
	Height = InHeight;
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);
}

TSharedRef<SWidget> UAcUiChevron::RebuildWidget()
{
	return SNew(SAcUiChevron).PointsRight(bPointsRight).Height(Height).MarksUsable(bMarksUsable);
}
