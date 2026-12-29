#include "AcCharacterCreateViewIcon.h"

#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

using EViewIcon = EAcCharacterCreateViewIcon;

/** Icon's strokes, in a square from -1 to 1. */
static TArray<TArray<FVector2f>> MakeViewIconStrokes(EViewIcon Icon)
{
	TArray<TArray<FVector2f>> Strokes;
	const auto AddArc = [&Strokes](const FVector2f& Centre, const FVector2f& Radius, float From, float To)
	{
		static constexpr int32 Steps = 24;
		TArray<FVector2f>& Arc = Strokes.AddDefaulted_GetRef();
		for (int32 Step = 0; Step <= Steps; ++Step)
		{
			const float Angle = FMath::DegreesToRadians(FMath::Lerp(From, To, static_cast<float>(Step) / Steps));
			Arc.Add(Centre + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
		}
	};
	if (Icon == EViewIcon::TurnLeft || Icon == EViewIcon::TurnRight)
	{
		// The near side of a turntable, with an arrow at the end it goes to.
		const float Side = Icon == EViewIcon::TurnRight ? 1.0f : -1.0f;
		const FVector2f Radius(0.92f, 0.5f);
		Side > 0.0f ? AddArc(FVector2f(0.0f, -0.05f), Radius, 215.0f, -12.0f)
			: AddArc(FVector2f(0.0f, -0.05f), Radius, -35.0f, 192.0f);
		const FVector2f Tip = Strokes[0].Last();
		Strokes.Add({Tip + FVector2f(-0.52f * Side, 0.02f), Tip, Tip + FVector2f(0.12f * Side, 0.5f)});
	}
	else if (Icon == EViewIcon::Reset)
	{
		// The figure back in its frame.
		static constexpr float Edge = 0.85f;
		static constexpr float Corner = 0.42f;
		for (const FVector2f& Way : {FVector2f(-1.0f, -1.0f), FVector2f(1.0f, -1.0f), FVector2f(1.0f, 1.0f),
			FVector2f(-1.0f, 1.0f)})
		{
			Strokes.Add({Way * FVector2f(Edge - Corner, Edge), Way * Edge, Way * FVector2f(Edge, Edge - Corner)});
		}
		AddArc(FVector2f(0.0f, -0.27f), FVector2f(0.2f, 0.2f), 0.0f, 360.0f);
		AddArc(FVector2f(0.0f, 0.5f), FVector2f(0.38f, 0.38f), 180.0f, 360.0f);
	}
	else if (Icon == EViewIcon::Write)
	{
		// A pencil, its point at the lower left.
		Strokes.Add({FVector2f(-0.85f, 0.85f), FVector2f(-0.7f, 0.3f), FVector2f(0.45f, -0.85f), FVector2f(0.85f, -0.45f),
			FVector2f(-0.3f, 0.7f), FVector2f(-0.85f, 0.85f)});
		Strokes.Add({FVector2f(0.15f, -0.55f), FVector2f(0.55f, -0.15f)});
	}
	else
	{
		// A lens.
		const FVector2f Middle(-0.2f, -0.2f);
		AddArc(Middle, FVector2f(0.65f, 0.65f), 0.0f, 360.0f);
		Strokes.Add({FVector2f(0.29f, 0.29f), FVector2f(0.9f, 0.9f)});
		Strokes.Add({Middle - FVector2f(0.3f, 0.0f), Middle + FVector2f(0.3f, 0.0f)});
		if (Icon == EViewIcon::ZoomIn)
		{
			Strokes.Add({Middle - FVector2f(0.0f, 0.3f), Middle + FVector2f(0.0f, 0.3f)});
		}
	}
	return Strokes;
}

class SAcCharacterCreateViewIcon final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcCharacterCreateViewIcon) {}
		SLATE_ARGUMENT(EViewIcon, Icon)
		SLATE_ARGUMENT(float, Size)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		SetCanTick(false);
		Size = InArgs._Size;
		Strokes = MakeViewIconStrokes(InArgs._Icon);
	}

	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(Size, Size);
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const FVector2f Middle = FVector2f(Geometry.GetLocalSize()) * 0.5f;
		const FLinearColor Color = InWidgetStyle.GetForegroundColor() * InWidgetStyle.GetColorAndOpacityTint();
		const auto Draw = [&](int32 Layer, const FVector2f& Offset, const FLinearColor& Tint, float Thickness)
		{
			for (const TArray<FVector2f>& Stroke : Strokes)
			{
				TArray<FVector2f> Points;
				for (const FVector2f& Point : Stroke)
				{
					Points.Add(Middle + Offset + Point * Size * 0.5f);
				}
				FSlateDrawElement::MakeLines(OutDrawElements, Layer, Geometry.ToPaintGeometry(), MoveTemp(Points),
					ESlateDrawEffect::None, Tint, true, Thickness);
			}
		};
		// It stands straight on the scene: the shade text there has.
		Draw(LayerId, FVector2f(0.0f, 1.0f), FLinearColor(0.0f, 0.0f, 0.0f, 0.65f * Color.A), 3.5f);
		Draw(LayerId + 1, FVector2f::ZeroVector, Color, 1.75f);
		return LayerId + 1;
	}

private:
	float Size = 22.0f;
	TArray<TArray<FVector2f>> Strokes;
};

void UAcCharacterCreateViewIcon::Configure(EAcCharacterCreateViewIcon InIcon, float InSize)
{
	Icon = InIcon;
	Size = InSize;
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);
}

TSharedRef<SWidget> UAcCharacterCreateViewIcon::RebuildWidget()
{
	return SNew(SAcCharacterCreateViewIcon).Icon(Icon).Size(Size);
}
