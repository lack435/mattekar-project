#include "AcPadRow.h"

#include "AcShellGamepad.h"
#include "AcUiPresentation.h"
#include "Components/PanelSlot.h"
#include "Kit/AcUiKitStyle.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"

class SAcPadRow final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcPadRow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) {}

	void SetContent(const TSharedRef<SWidget>& Content)
	{
		ChildSlot[Content];
	}

	bool SupportsKeyboardFocus() const override { return AcShellGamepad::IsLeading(); }
	const FSlateBrush* GetFocusBrush() const override { return nullptr; }

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const auto PaintControls = [&](int32 Layer)
		{
			return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, Layer, InWidgetStyle,
				bParentEnabled);
		};
		if (!AcShellGamepad::IsLeading() || !AcShellGamepad::ShowsFocus(*this))
		{
			return PaintControls(LayerId);
		}
		const bool bHighContrast = AcUiPresentation::IsHighContrast();
		Plate = AcUiKitStyle::MakeShellFocusPlate(bHighContrast);
		Outline = AcUiKitStyle::MakeShellFocusOutline(bHighContrast);
		const FSlateRect Lit = AllottedGeometry.GetLayoutBoundingRect();
		const float Scale = AllottedGeometry.Scale;
		// The light stands around the row, which keeps its place: out into the panel's own margin, past the list's edge.
		FSlateRect View = MyCullingRect.IntersectionWith(Lit.ExtendBy(FMargin(0.0f, Above * Scale)));
		View = View.ExtendBy(FMargin(Beside * Scale, 0.0f));
		FSlateClippingZone Zone(View);
		Zone.SetShouldIntersectParent(false);
		const FPaintGeometry Around = AllottedGeometry.ToPaintGeometry(
			AllottedGeometry.GetLocalSize() + FVector2f(2.0f * Beside, 2.0f * Above),
			FSlateLayoutTransform(FVector2f(-Beside, -Above)));
		const auto Draw = [&](const FSlateBrush& Brush, int32 Layer)
		{
			OutDrawElements.PushClip(Zone);
			FSlateDrawElement::MakeBox(OutDrawElements, Layer, Around, &Brush, ESlateDrawEffect::None,
				Brush.GetTint(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint());
			OutDrawElements.PopClip();
		};
		Draw(Plate, LayerId);
		const int32 Layer = PaintControls(LayerId + 1) + 1;
		Draw(Outline, Layer);
		return Layer;
	}

private:
	static constexpr float Beside = 9.0f;
	static constexpr float Above = 2.0f;

	/** Kept for the frame's draw elements. */
	mutable FSlateBrush Plate;
	mutable FSlateBrush Outline;
};

UAcPadRow::UAcPadRow(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	SetVisibilityInternal(ESlateVisibility::SelfHitTestInvisible);
}

TSharedRef<SWidget> UAcPadRow::RebuildWidget()
{
	Row = SNew(SAcPadRow);
	if (UWidget* const Content = GetContent())
	{
		Row->SetContent(Content->TakeWidget());
	}
	return Row.ToSharedRef();
}

void UAcPadRow::OnSlotAdded(UPanelSlot* InSlot)
{
	if (Row && InSlot->Content)
	{
		Row->SetContent(InSlot->Content->TakeWidget());
	}
}

void UAcPadRow::OnSlotRemoved(UPanelSlot*)
{
	if (Row)
	{
		Row->SetContent(SNullWidget::NullWidget);
	}
}

void UAcPadRow::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Row.Reset();
}
