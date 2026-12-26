#include "AcCharacterScreenScrim.h"

#include "Kit/AcUiSoftLight.h"

#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Widgets/SLeafWidget.h"

class SAcCharacterScreenScrim final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcCharacterScreenScrim) {}
		SLATE_ARGUMENT(EAcCharacterScreenEdge, Edge)
		SLATE_ARGUMENT(float, Strength)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		SetCanTick(false);
		Edge = InArgs._Edge;
		Strength = InArgs._Strength;
	}

	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D::ZeroVector;
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		// An eased fall-off: a straight ramp shows where it ends.
		static constexpr int32 StopCount = 9;
		const FVector2f Size(Geometry.GetLocalSize());
		const float Opacity = Strength * InWidgetStyle.GetColorAndOpacityTint().A;
		if (Edge == EAcCharacterScreenEdge::Around)
		{
			return AcUiSoftLight::Paint(OutDrawElements, LayerId, Geometry, FLinearColor(0.0f, 0.0f, 0.0f, Opacity),
				56.0f, 16.0f);
		}
		if (Edge == EAcCharacterScreenEdge::Pool)
		{
			return AcUiSoftLight::PaintPool(OutDrawElements, LayerId, Geometry, FLinearColor(0.0f, 0.0f, 0.0f, Opacity),
				120.0f, 70.0f);
		}
		if (Edge == EAcCharacterScreenEdge::Stage)
		{
			return PaintStage(OutDrawElements, LayerId, Geometry, Opacity);
		}
		TArray<FSlateGradientStop> Stops;
		for (int32 Index = 0; Index < StopCount; ++Index)
		{
			const float Along = static_cast<float>(Index) / (StopCount - 1);
			const float FromEdge = Edge == EAcCharacterScreenEdge::Top ? Along : 1.0f - Along;
			const float Light = FMath::SmoothStep(0.0f, 1.0f, FromEdge);
			Stops.Emplace(FVector2f(0.0f, Along * Size.Y), FLinearColor(0.0f, 0.0f, 0.0f, Opacity * (1.0f - Light)));
		}
		FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), MoveTemp(Stops),
			Orient_Horizontal, ESlateDrawEffect::None);
		return LayerId;
	}

private:
	/** As the scene's own veil looks before a place comes up (AcCharacterSceneVeil.h): the one gives way to the other. */
	static int32 PaintStage(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry, float Opacity)
	{
		const FVector2f Size(Geometry.GetLocalSize());
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, Geometry.ToPaintGeometry(),
			FAppStyle::GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, FLinearColor(0.0065f, 0.0045f, 0.003f, Opacity));
		const auto Glow = [&](const FVector2f& From, const FVector2f& To, float Strength, float Soft)
		{
			const FVector2f Part = (To - From) * Size;
			AcUiSoftLight::Paint(OutDrawElements, LayerId + 1, Geometry.MakeChild(Part, FSlateLayoutTransform(From * Size)),
				FLinearColor(0.075f, 0.042f, 0.018f, Strength * Opacity), Part.Y * Soft, Part.Y * 0.5f);
		};
		// Faint in the air, brighter in a wide pool on the floor.
		Glow(FVector2f(0.2f, 0.12f), FVector2f(0.58f, 0.62f), 0.2f, 0.5f);
		Glow(FVector2f(0.04f, 0.68f), FVector2f(0.74f, 0.78f), 0.6f, 0.9f);
		return LayerId + 1;
	}

	EAcCharacterScreenEdge Edge = EAcCharacterScreenEdge::Bottom;
	float Strength = 0.0f;
};

void UAcCharacterScreenScrim::Configure(EAcCharacterScreenEdge InEdge, float InStrength)
{
	Edge = InEdge;
	Strength = InStrength;
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);
}

void UAcCharacterScreenScrim::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Scrim.Reset();
}

TSharedRef<SWidget> UAcCharacterScreenScrim::RebuildWidget()
{
	return SAssignNew(Scrim, SAcCharacterScreenScrim).Edge(Edge).Strength(Strength);
}
