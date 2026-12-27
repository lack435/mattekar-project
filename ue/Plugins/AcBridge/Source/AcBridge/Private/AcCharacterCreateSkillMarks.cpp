#include "AcCharacterCreateSkillMarks.h"

#include "AcTextStyle.h"

#include "Brushes/SlateColorBrush.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderTransform.h"
#include "Widgets/SLeafWidget.h"

/** A diamond's side before it is turned on its point, and the distance from one to the other. */
static constexpr float SkillMarkSide = 10.0f;
static constexpr float SkillMarkStride = 22.0f;
static constexpr float SkillMarkHeight = 16.0f;

class SAcCharacterCreateSkillMarks final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcCharacterCreateSkillMarks) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&)
	{
		SetCanTick(false);
	}

	void SetLevel(uint32 InLevel)
	{
		if (Level != InLevel)
		{
			Level = InLevel;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(SkillMarkStride + SkillMarkHeight, SkillMarkHeight);
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const float Opacity = InWidgetStyle.GetColorAndOpacityTint().A;
		const float Middle = static_cast<float>(Geometry.GetLocalSize().Y) * 0.5f;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const FVector2f Centre(SkillMarkHeight * 0.5f + SkillMarkStride * Index, Middle);
			if (Level >= 2u + Index)
			{
				const FVector2f Side(SkillMarkSide, SkillMarkSide);
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
					Geometry.ToPaintGeometry(Side, FSlateLayoutTransform(Centre - Side * 0.5f),
						FSlateRenderTransform(FQuat2D(UE_PI * 0.25f)), FVector2f(0.5f, 0.5f)),
					&White, ESlateDrawEffect::None, AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, Opacity));
				continue;
			}
			const float Reach = SkillMarkSide * UE_INV_SQRT_2;
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(),
				TArray<FVector2f>{Centre - FVector2f(0.0f, Reach), Centre + FVector2f(Reach, 0.0f),
					Centre + FVector2f(0.0f, Reach), Centre - FVector2f(Reach, 0.0f), Centre - FVector2f(0.0f, Reach)},
				ESlateDrawEffect::None, AcTextStyle::Color(AcTextStyle::EAcPaletteRole::TextMuted, 0.7f * Opacity), true, 1.0f);
		}
		return LayerId;
	}

private:
	uint32 Level = 1u;
	FSlateColorBrush White{FLinearColor::White};
};

void UAcCharacterCreateSkillMarks::SetLevel(uint32 InLevel)
{
	Level = InLevel;
	if (Marks)
	{
		Marks->SetLevel(Level);
	}
}

void UAcCharacterCreateSkillMarks::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Marks.Reset();
}

TSharedRef<SWidget> UAcCharacterCreateSkillMarks::RebuildWidget()
{
	SAssignNew(Marks, SAcCharacterCreateSkillMarks);
	Marks->SetLevel(Level);
	return Marks.ToSharedRef();
}
