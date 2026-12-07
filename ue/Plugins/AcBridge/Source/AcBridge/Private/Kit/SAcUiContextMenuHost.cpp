#include "Kit/SAcUiContextMenuHost.h"

#include "Layout/ArrangedChildren.h"

SAcUiContextMenuHost::SAcUiContextMenuHost()
	: Children(this)
{
}

void SAcUiContextMenuHost::Construct(const FArguments& InArgs)
{
	Children.AttachWidget(InArgs._Content.Widget);
	// The host fills the viewport; only the menu under it takes a press.
	SetVisibility(EVisibility::SelfHitTestInvisible);
}

void SAcUiContextMenuHost::SetAnchor(const FSlateRect& InAbsoluteAnchor, bool bInAlignRight)
{
	AbsoluteAnchor = InAbsoluteAnchor;
	bAlignRight = bInAlignRight;
	bHasLocalAnchor = false;
	bPlacedAtAnchor = false;
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SAcUiContextMenuHost::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SPanel::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	// Pointer events and a widget's cached geometry are in tick space (the desktop); the geometry a paint
	// arranges with may be the window's. Local units are the same in both, so the anchor is mapped here.
	const FSlateRect Local(FVector2D(AllottedGeometry.AbsoluteToLocal(FVector2D(AbsoluteAnchor.Left, AbsoluteAnchor.Top))),
		FVector2D(AllottedGeometry.AbsoluteToLocal(FVector2D(AbsoluteAnchor.Right, AbsoluteAnchor.Bottom))));
	if (!bHasLocalAnchor || Local != LocalAnchor)
	{
		LocalAnchor = Local;
		bHasLocalAnchor = true;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

FVector2D SAcUiContextMenuHost::PlaceMenu(const FVector2D& HostSize, const FVector2D& MenuSize, const FSlateRect& Anchor,
	bool bAlignRight)
{
	double X = bAlignRight ? Anchor.Right - MenuSize.X : Anchor.Left;
	if (!bAlignRight && X + MenuSize.X > HostSize.X)
	{
		// No room on the right: it opens leftward from the anchor.
		X = Anchor.Right - MenuSize.X;
	}
	double Y = Anchor.Bottom;
	if (Y + MenuSize.Y > HostSize.Y && Anchor.Top - MenuSize.Y >= 0.0)
	{
		// No room below: above the anchor.
		Y = Anchor.Top - MenuSize.Y;
	}
	X = FMath::Clamp(X, 0.0, FMath::Max(0.0, HostSize.X - MenuSize.X));
	Y = FMath::Clamp(Y, 0.0, FMath::Max(0.0, HostSize.Y - MenuSize.Y));
	return FVector2D(X, Y);
}

void SAcUiContextMenuHost::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	const TSharedRef<SWidget> Menu = Children.GetWidget();
	if (!bHasLocalAnchor || !ArrangedChildren.Accepts(Menu->GetVisibility()))
	{
		return;
	}
	const FVector2D HostSize = FVector2D(AllottedGeometry.GetLocalSize());
	FVector2D MenuSize = FVector2D(Menu->GetDesiredSize());
	// Rows ask for their scaled labels' full width. When that exceeds the viewport,
	// give them its width so the kit button's label-fit rule can fit the text inside.
	MenuSize.X = FMath::Min(MenuSize.X, HostSize.X);
	const FVector2D Position = PlaceMenu(HostSize, MenuSize, LocalAnchor, bAlignRight);
	ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(Menu, Position, MenuSize));
	bPlacedAtAnchor = true;
}

FVector2D SAcUiContextMenuHost::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	(void)LayoutScaleMultiplier;
	// It takes the whole overlay it is given and asks for nothing.
	return FVector2D::ZeroVector;
}

FChildren* SAcUiContextMenuHost::GetChildren()
{
	return &Children;
}
