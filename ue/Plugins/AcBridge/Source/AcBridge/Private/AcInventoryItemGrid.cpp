#include "AcInventoryItemGrid.h"

#include "Components/UniformGridSlot.h"
#include "Layout/ArrangedChildren.h"
#include "Types/PaintArgs.h"
#include "Widgets/Layout/SUniformGridPanel.h"

namespace
{
/** SUniformGridPanel, painting every arranged child however far outside its culling rect (UAcInventoryItemGrid). */
class SAcInventoryItemGrid final : public SUniformGridPanel
{
public:
	SLATE_BEGIN_ARGS(SAcInventoryItemGrid) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		(void)InArgs;
		SUniformGridPanel::Construct(SUniformGridPanel::FArguments());
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		FArrangedChildren Arranged(EVisibility::Visible);
		ArrangeChildren(AllottedGeometry, Arranged);
		const FPaintArgs ChildArgs = Args.WithNewParent(this);
		const bool bChildrenEnabled = ShouldBeEnabled(bParentEnabled);
		int32 MaxLayerId = LayerId;
		for (int32 Index = 0; Index < Arranged.Num(); ++Index)
		{
			const FArrangedWidget& Child = Arranged[Index];
			MaxLayerId = FMath::Max(MaxLayerId, Child.Widget->Paint(ChildArgs, Child.Geometry, MyCullingRect, OutDrawElements,
				LayerId, InWidgetStyle, bChildrenEnabled));
		}
		return MaxLayerId;
	}
};
}

TSharedRef<SWidget> UAcInventoryItemGrid::RebuildWidget()
{
	// UUniformGridPanel::RebuildWidget's own steps, with the panel above.
	MyUniformGridPanel = SNew(SAcInventoryItemGrid);
	for (UPanelSlot* PanelSlot : Slots)
	{
		if (UUniformGridSlot* GridSlot = Cast<UUniformGridSlot>(PanelSlot))
		{
			GridSlot->Parent = this;
			GridSlot->BuildSlot(MyUniformGridPanel.ToSharedRef());
		}
	}
	return MyUniformGridPanel.ToSharedRef();
}
