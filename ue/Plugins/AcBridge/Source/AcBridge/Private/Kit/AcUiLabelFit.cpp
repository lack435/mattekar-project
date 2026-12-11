#include "Kit/AcUiLabelFit.h"

#include "Components/PanelSlot.h"
#include "Layout/ArrangedChildren.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"

/**
 * Asks for its child's desired size; arranges the child at that size, scaled down uniformly (never up)
 * to fit the room it is given, and centred in it. The scale comes from this arrange's own geometry.
 */
class SAcUiLabelFit final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcUiLabelFit) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ChildSlot[InArgs._Content.Widget];
	}

	void SetContent(const TSharedRef<SWidget>& InContent)
	{
		ChildSlot[InContent];
	}

	void SetFitsWidthOnly(bool bInFitsWidthOnly)
	{
		if (bFitsWidthOnly != bInFitsWidthOnly)
		{
			bFitsWidthOnly = bInFitsWidthOnly;
			Invalidate(EInvalidateWidgetReason::Layout);
		}
	}

protected:
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		(void)LayoutScaleMultiplier;
		const EVisibility ChildVisibility = ChildSlot.GetWidget()->GetVisibility();
		return ChildVisibility == EVisibility::Collapsed ? FVector2D::ZeroVector : ChildSlot.GetWidget()->GetDesiredSize();
	}

	virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override
	{
		const TSharedRef<SWidget>& Child = ChildSlot.GetWidget();
		const EVisibility ChildVisibility = Child->GetVisibility();
		if (!ArrangedChildren.Accepts(ChildVisibility))
		{
			return;
		}
		const FVector2D Area = AllottedGeometry.GetLocalSize();
		const FVector2D Desired = Child->GetDesiredSize();
		float Scale = 1.0f;
		if (Desired.X > 0.0 && Desired.Y > 0.0)
		{
			Scale = FMath::Min(1.0f, static_cast<float>(Area.X / Desired.X));
			if (!bFitsWidthOnly)
			{
				Scale = FMath::Min(Scale, static_cast<float>(Area.Y / Desired.Y));
			}
		}
		if (Scale <= UE_KINDA_SMALL_NUMBER)
		{
			// No room at all: nothing to show.
			return;
		}
		// The offset is in the child's scaled space (as SScaleBox places it): centred in the room.
		const FVector2D Offset = (Area - Desired * Scale) * 0.5 / Scale;
		ArrangedChildren.AddWidget(ChildVisibility, AllottedGeometry.MakeChild(Child, Offset, Desired, Scale));
	}

private:
	/** Scale only to fit the width: the label's line box may reach past a short room, centred on it (its ink is smaller). */
	bool bFitsWidthOnly = false;
};

void UAcUiLabelFit::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MyFit.Reset();
}

void UAcUiLabelFit::SetFitsWidthOnly(bool bInFitsWidthOnly)
{
	bFitsWidthOnly = bInFitsWidthOnly;
	if (MyFit.IsValid())
	{
		MyFit->SetFitsWidthOnly(bFitsWidthOnly);
	}
}

TSharedRef<SWidget> UAcUiLabelFit::RebuildWidget()
{
	MyFit = SNew(SAcUiLabelFit);
	MyFit->SetFitsWidthOnly(bFitsWidthOnly);
	if (const UPanelSlot* ContentSlot = GetContentSlot(); ContentSlot != nullptr && ContentSlot->Content != nullptr)
	{
		MyFit->SetContent(ContentSlot->Content->TakeWidget());
	}
	return MyFit.ToSharedRef();
}

void UAcUiLabelFit::OnSlotAdded(UPanelSlot* InSlot)
{
	if (MyFit.IsValid() && InSlot != nullptr && InSlot->Content != nullptr)
	{
		MyFit->SetContent(InSlot->Content->TakeWidget());
	}
}

void UAcUiLabelFit::OnSlotRemoved(UPanelSlot* InSlot)
{
	(void)InSlot;
	if (MyFit.IsValid())
	{
		MyFit->SetContent(SNullWidget::NullWidget);
	}
}
