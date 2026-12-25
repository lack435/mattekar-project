#include "AcCharacterCreateRail.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiTabStrip.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Button.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

class SAcCharacterCreateRail final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcCharacterCreateRail) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UAcUiTabStrip>, Steps)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		SetCanTick(false);
		// The dots follow the tabs, which move without this widget changing.
		ForceVolatile(true);
		Steps = InArgs._Steps;
	}

	void SetSeen(uint32 InSeen)
	{
		Seen = InSeen;
	}

	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(0.0, 16.0);
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const UAcUiTabStrip* Strip = Steps.Get();
		if (!Strip)
		{
			return LayerId;
		}
		static constexpr float LineThickness = 1.5f;
		static constexpr float IdleRadius = 3.5f;
		static constexpr float CurrentRadius = 6.0f;
		const FVector2f Size(Geometry.GetLocalSize());
		const float Middle = Size.Y * 0.5f;
		const float Opacity = InWidgetStyle.GetColorAndOpacityTint().A;
		const FLinearColor Gold = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, Opacity);
		TArray<float> Centres;
		for (int32 Index = 0; Index < Strip->GetTabCount(); ++Index)
		{
			if (const UButton* Tab = Strip->GetTabButton(Index))
			{
				const FGeometry& TabGeometry = Tab->GetPaintSpaceGeometry();
				Centres.Add(static_cast<float>(Geometry.AbsoluteToLocal(
					TabGeometry.LocalToAbsolute(TabGeometry.GetLocalSize() * 0.5)).X));
			}
		}
		// The line fades out past the first and last step.
		const float Fade = FMath::Min(90.0f, Size.X * 0.2f);
		const float Edge = FMath::Max(Size.X, 1.0f);
		FLinearColor Clear = Gold;
		Clear.A = 0.0f;
		FLinearColor Line = Gold;
		Line.A *= AcUiPresentation::IsHighContrast() ? 1.0f : 0.6f;
		TArray<FSlateGradientStop> Stops;
		Stops.Emplace(FVector2f(0.0f, 0.0f), Clear);
		Stops.Emplace(FVector2f(Fade, 0.0f), Line);
		Stops.Emplace(FVector2f(Edge - Fade, 0.0f), Line);
		Stops.Emplace(FVector2f(Edge, 0.0f), Clear);
		FSlateDrawElement::MakeGradient(OutDrawElements, LayerId,
			Geometry.ToPaintGeometry(FVector2f(Size.X, LineThickness),
				FSlateLayoutTransform(FVector2f(0.0f, Middle - LineThickness * 0.5f))),
			MoveTemp(Stops), Orient_Vertical, ESlateDrawEffect::None);
		const int32 Current = Strip->GetSelectedIndex();
		for (int32 Index = 0; Index < Centres.Num(); ++Index)
		{
			const bool bCurrent = Index == Current;
			const bool bDone = !bCurrent && (Seen & (1u << Index)) != 0u;
			const float Radius = bCurrent ? CurrentRadius : IdleRadius;
			// A step still to come is a small ring on the dark; one done is filled, and the current one is large.
			const FLinearColor Fill = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Panel, Opacity);
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1,
				Geometry.ToPaintGeometry(FVector2f(Radius * 2.0f, Radius * 2.0f),
					FSlateLayoutTransform(FVector2f(Centres[Index] - Radius, Middle - Radius))),
				&Dot, ESlateDrawEffect::None, Gold);
			if (!bCurrent && !bDone)
			{
				const float Inner = Radius - 1.5f;
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2,
					Geometry.ToPaintGeometry(FVector2f(Inner * 2.0f, Inner * 2.0f),
						FSlateLayoutTransform(FVector2f(Centres[Index] - Inner, Middle - Inner))),
					&Dot, ESlateDrawEffect::None, Fill);
			}
		}
		return LayerId + 2;
	}

private:
	TWeakObjectPtr<UAcUiTabStrip> Steps;
	uint32 Seen = 0;
	/** White, half as round as it is high: a dot in the colour it is drawn with. */
	FSlateRoundedBoxBrush Dot{FLinearColor::White, FVector2f(12.0f, 12.0f)};
};

void UAcCharacterCreateRail::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Rail.Reset();
}

void UAcCharacterCreateRail::Follow(UAcUiTabStrip& InSteps)
{
	Steps = &InSteps;
}

void UAcCharacterCreateRail::SetSeen(uint32 InSeen)
{
	Seen = InSeen;
	if (Rail)
	{
		Rail->SetSeen(Seen);
	}
}

TSharedRef<SWidget> UAcCharacterCreateRail::RebuildWidget()
{
	SAssignNew(Rail, SAcCharacterCreateRail).Steps(Steps);
	Rail->SetSeen(Seen);
	return Rail.ToSharedRef();
}
