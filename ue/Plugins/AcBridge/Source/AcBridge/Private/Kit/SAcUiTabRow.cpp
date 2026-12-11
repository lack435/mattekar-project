#include "Kit/SAcUiTabRow.h"

#include "Layout/ArrangedChildren.h"
#include "Rendering/DrawElements.h"

SAcUiTabRow::SAcUiTabRow()
	: Tabs(this)
{
}

void SAcUiTabRow::Construct(const FArguments& InArgs)
{
	Spacing = InArgs._Spacing;
	CompactSpacing = InArgs._CompactSpacing;
	SpareWidth = InArgs._SpareWidth;
	// The width it was given last frame decides its lines (and so its desired height).
	SetCanTick(true);
}

void SAcUiTabRow::AddTab(const TSharedRef<SWidget>& Tab)
{
	Tabs.AddSlot(MoveTemp(FSlot::FSlotArguments(MakeUnique<FSlot>())[Tab]));
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SAcUiTabRow::ClearTabs()
{
	Tabs.Empty();
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SAcUiTabRow::SetSpacing(float InSpacing, float InCompactSpacing, float InSpareWidth)
{
	Spacing = InSpacing;
	CompactSpacing = InCompactSpacing;
	SpareWidth = InSpareWidth;
	Invalidate(EInvalidateWidgetReason::Layout);
}

void SAcUiTabRow::SetSingleLine(bool bInSingleLine)
{
	if (bSingleLine != bInSingleLine)
	{
		bSingleLine = bInSingleLine;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

EAcUiTabRowFit SAcUiTabRow::GetFit() const
{
	TArray<int32> Shown;
	return PlanFor(AllottedWidth, Shown).Fit;
}

FAcUiTabRowLayout SAcUiTabRow::Plan(TConstArrayView<FVector2D> Desired, float Width, float InSpacing,
	float InCompactSpacing, float InSpareWidth, bool bInSingleLine)
{
	FAcUiTabRowLayout Layout;
	const int32 Count = Desired.Num();
	Layout.Positions.SetNum(Count);
	Layout.Sizes.SetNum(Count);
	if (Count == 0)
	{
		return Layout;
	}
	float CompactWidth = 0.0f;
	float Tallest = 0.0f;
	for (const FVector2D& Size : Desired)
	{
		CompactWidth += static_cast<float>(Size.X);
		Tallest = FMath::Max(Tallest, static_cast<float>(Size.Y));
	}
	const float Gaps = static_cast<float>(Count - 1);
	const float RoomyWidth = CompactWidth + InSpareWidth * static_cast<float>(Count) + InSpacing * Gaps;
	// A hundredth of a unit of slack: a row laid out at exactly its own width stays on one line.
	constexpr float Slack = 0.01f;
	if (Width <= 0.0f || RoomyWidth <= Width + Slack)
	{
		// A single line (one control, its segments on one track) given more room than it needs fills
		// it: the segments share the width equally, so no segment's track runs on past its label (if
		// one needs more than an equal share, each gets an equal part of the spare width instead).
		const bool bFill = bInSingleLine && Width > 0.0f && RoomyWidth < Width - Slack;
		float EqualShare = 0.0f;
		float Extra = 0.0f;
		if (bFill)
		{
			const float Room = Width - InSpacing * Gaps;
			EqualShare = Room / static_cast<float>(Count);
			for (const FVector2D& Size : Desired)
			{
				if (static_cast<float>(Size.X) + InSpareWidth > EqualShare)
				{
					EqualShare = 0.0f;
					break;
				}
			}
			if (EqualShare <= 0.0f)
			{
				Extra = (Width - RoomyWidth) / static_cast<float>(Count);
			}
		}
		float X = 0.0f;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float TabWidth = EqualShare > 0.0f ? EqualShare
				: static_cast<float>(Desired[Index].X) + InSpareWidth + Extra;
			Layout.Positions[Index] = FVector2D(X, 0.0f);
			Layout.Sizes[Index] = FVector2D(TabWidth, Tallest);
			X += TabWidth + InSpacing;
		}
		Layout.Fit = EAcUiTabRowFit::Roomy;
		Layout.Size = FVector2D(bFill ? Width : RoomyWidth, Tallest);
		Layout.Lines = 1;
		return Layout;
	}
	if (bInSingleLine)
	{
		// One control on one line: compressed, and past the width it was given rather than wrapped.
		float X = 0.0f;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Layout.Positions[Index] = FVector2D(X, 0.0f);
			Layout.Sizes[Index] = FVector2D(Desired[Index].X, Tallest);
			X += static_cast<float>(Desired[Index].X) + InCompactSpacing;
		}
		Layout.Fit = EAcUiTabRowFit::Compact;
		Layout.Size = FVector2D(CompactWidth + InCompactSpacing * Gaps, Tallest);
		Layout.Lines = 1;
		return Layout;
	}
	Layout.Fit = CompactWidth + InCompactSpacing * Gaps <= Width + Slack
		? EAcUiTabRowFit::Compact : EAcUiTabRowFit::Wrapped;
	// Whole tabs, in order, onto as many lines as they need (a tab wider than the row has a line
	// of its own). Each tab on a line takes the line's height.
	float X = 0.0f;
	float Y = 0.0f;
	float LineHeight = 0.0f;
	float Widest = 0.0f;
	int32 LineStart = 0;
	const auto EndLine = [&Layout, &LineHeight](int32 First, int32 End)
	{
		for (int32 Index = First; Index < End; ++Index)
		{
			Layout.Sizes[Index].Y = LineHeight;
		}
	};
	Layout.Lines = 1;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float TabWidth = static_cast<float>(Desired[Index].X);
		if (Index > LineStart && X + TabWidth > Width + Slack)
		{
			EndLine(LineStart, Index);
			Y += LineHeight + InCompactSpacing;
			X = 0.0f;
			LineHeight = 0.0f;
			LineStart = Index;
			++Layout.Lines;
		}
		Layout.Positions[Index] = FVector2D(X, Y);
		Layout.Sizes[Index] = Desired[Index];
		LineHeight = FMath::Max(LineHeight, static_cast<float>(Desired[Index].Y));
		Widest = FMath::Max(Widest, X + TabWidth);
		X += TabWidth + InCompactSpacing;
	}
	EndLine(LineStart, Count);
	Layout.Size = FVector2D(Widest, Y + LineHeight);
	return Layout;
}

FAcUiTabRowInsertPoint SAcUiTabRow::InsertPointAt(const FAcUiTabRowLayout& Layout, const FVector2D& Local, float Gap)
{
	FAcUiTabRowInsertPoint Point;
	const int32 Count = Layout.Positions.Num();
	if (Count == 0 || Layout.Sizes.Num() != Count)
	{
		return Point;
	}
	// The lines are runs of tabs sharing a top; the pointer's is the first whose band (and half the
	// gap under it) reaches down to it, else the last.
	int32 LineFirst = 0;
	int32 LineEnd = Count;
	for (int32 First = 0; First < Count;)
	{
		int32 End = First + 1;
		while (End < Count && FMath::IsNearlyEqual(Layout.Positions[End].Y, Layout.Positions[First].Y, 0.01))
		{
			++End;
		}
		LineFirst = First;
		LineEnd = End;
		const double Bottom = Layout.Positions[First].Y + Layout.Sizes[First].Y;
		if (End >= Count || Local.Y <= Bottom + Gap * 0.5f)
		{
			break;
		}
		First = End;
	}
	const auto Right = [&Layout](int32 Index)
	{
		return Layout.Positions[Index].X + Layout.Sizes[Index].X;
	};
	int32 Index = LineEnd;
	for (int32 Candidate = LineFirst; Candidate < LineEnd; ++Candidate)
	{
		if (Local.X < Layout.Positions[Candidate].X + Layout.Sizes[Candidate].X * 0.5)
		{
			Index = Candidate;
			break;
		}
	}
	double CentreX = 0.0;
	if (Index == LineFirst)
	{
		CentreX = Layout.Positions[LineFirst].X - Gap * 0.5f;
	}
	else if (Index == LineEnd)
	{
		CentreX = Right(LineEnd - 1) + Gap * 0.5f;
	}
	else
	{
		CentreX = (Right(Index - 1) + Layout.Positions[Index].X) * 0.5;
	}
	Point.Index = Index;
	Point.MarkerTopLeft = FVector2D(FMath::Max(0.0, CentreX - InsertBarWidth * 0.5), Layout.Positions[LineFirst].Y);
	Point.MarkerHeight = static_cast<float>(Layout.Sizes[LineFirst].Y);
	return Point;
}

float SAcUiTabRow::GapFor(const FAcUiTabRowLayout& Layout) const
{
	return Layout.Fit == EAcUiTabRowFit::Roomy ? Spacing : CompactSpacing;
}

FAcUiTabRowInsertPoint SAcUiTabRow::InsertPointFor(const FVector2D& Local, float Width) const
{
	TArray<int32> Shown;
	const FAcUiTabRowLayout Layout = PlanFor(Width, Shown);
	FAcUiTabRowInsertPoint Point = InsertPointAt(Layout, Local, GapFor(Layout));
	if (Point.Index != INDEX_NONE)
	{
		// A shown tab's gap is before its own index; past the last shown one, after it.
		Point.Index = Shown.IsValidIndex(Point.Index) ? Shown[Point.Index] : Shown.Last() + 1;
	}
	return Point;
}

int32 SAcUiTabRow::FindInsertIndex(const FVector2D& Local) const
{
	const float Width = static_cast<float>(GetCachedGeometry().GetLocalSize().X);
	return InsertPointFor(Local, Width > 0.0f ? Width : AllottedWidth).Index;
}

void SAcUiTabRow::SetInsertMarker(TOptional<FVector2D> Local, const FLinearColor& Color)
{
	InsertMarkerBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	InsertMarkerBrush.TintColor = FSlateColor(Color);
	InsertMarkerBrush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	InsertMarkerBrush.OutlineSettings.CornerRadii = FVector4(1.0f, 1.0f, 1.0f, 1.0f);
	if (InsertMarkerPoint != Local)
	{
		InsertMarkerPoint = MoveTemp(Local);
		Invalidate(EInvalidateWidgetReason::Paint);
	}
}

int32 SAcUiTabRow::GetInsertMarkerIndex() const
{
	return InsertMarkerPoint.IsSet() ? FindInsertIndex(InsertMarkerPoint.GetValue()) : INDEX_NONE;
}

void SAcUiTabRow::SetBaseline(const FSlateBrush* Brush, int32 OpenTab)
{
	BaselineBrush = Brush ? *Brush : FSlateBrush();
	bBaseline = Brush != nullptr;
	BaselineOpenTab = OpenTab;
	Invalidate(EInvalidateWidgetReason::Paint);
}

int32 SAcUiTabRow::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 MaxLayer = SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
		bParentEnabled);
	if (bBaseline)
	{
		// Over the tabs' feet: the closed tabs stand on the page's rule, the open one opens through it.
		const FVector2f Size = FVector2f(AllottedGeometry.GetLocalSize());
		const float Thickness = static_cast<float>(BaselineBrush.ImageSize.Y);
		const float Top = Size.Y - Thickness;
		float GapStart = Size.X;
		float GapEnd = Size.X;
		TArray<int32> Shown;
		const FAcUiTabRowLayout Layout = PlanFor(Size.X, Shown);
		const int32 Open = Shown.IndexOfByKey(BaselineOpenTab);
		if (Open != INDEX_NONE && Layout.Positions[Open].Y + Layout.Sizes[Open].Y >= Size.Y - Thickness)
		{
			GapStart = static_cast<float>(Layout.Positions[Open].X);
			GapEnd = GapStart + static_cast<float>(Layout.Sizes[Open].X);
		}
		++MaxLayer;
		const FLinearColor Tint = BaselineBrush.TintColor.GetSpecifiedColor() * InWidgetStyle.GetColorAndOpacityTint();
		const auto Rule = [&](float From, float To)
		{
			if (To - From > 0.0f && Thickness > 0.0f)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, MaxLayer, AllottedGeometry.ToPaintGeometry(
					FVector2f(To - From, Thickness), FSlateLayoutTransform(FVector2f(From, Top))), &BaselineBrush,
					ESlateDrawEffect::None, Tint);
			}
		};
		Rule(0.0f, GapStart);
		Rule(GapEnd, Size.X);
	}
	if (!InsertMarkerPoint.IsSet())
	{
		return MaxLayer;
	}
	const FAcUiTabRowInsertPoint Point = InsertPointFor(InsertMarkerPoint.GetValue(),
		static_cast<float>(AllottedGeometry.GetLocalSize().X));
	if (Point.Index == INDEX_NONE)
	{
		return MaxLayer;
	}
	// Over the tabs: the bar stands in the gap, one layer above them.
	++MaxLayer;
	FSlateDrawElement::MakeBox(OutDrawElements, MaxLayer,
		AllottedGeometry.ToPaintGeometry(FVector2f(InsertBarWidth, Point.MarkerHeight),
			FSlateLayoutTransform(FVector2f(Point.MarkerTopLeft))),
		&InsertMarkerBrush, ESlateDrawEffect::None,
		InsertMarkerBrush.TintColor.GetSpecifiedColor() * InWidgetStyle.GetColorAndOpacityTint());
	return MaxLayer;
}

FAcUiTabRowLayout SAcUiTabRow::PlanFor(float Width, TArray<int32>& OutShown) const
{
	TArray<FVector2D> Desired;
	for (int32 Index = 0; Index < Tabs.Num(); ++Index)
	{
		const SWidget& Tab = Tabs[Index].GetWidget().Get();
		if (Tab.GetVisibility() != EVisibility::Collapsed)
		{
			OutShown.Add(Index);
			Desired.Add(Tab.GetDesiredSize());
		}
	}
	return Plan(Desired, Width, Spacing, CompactSpacing, SpareWidth, bSingleLine);
}

void SAcUiTabRow::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	const float Width = static_cast<float>(AllottedGeometry.GetLocalSize().X);
	if (!FMath::IsNearlyEqual(Width, AllottedWidth, 0.01f))
	{
		AllottedWidth = Width;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SAcUiTabRow::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	TArray<int32> Shown;
	const FAcUiTabRowLayout Layout = PlanFor(static_cast<float>(AllottedGeometry.GetLocalSize().X), Shown);
	for (int32 Index = 0; Index < Shown.Num(); ++Index)
	{
		const TSharedRef<SWidget>& Tab = Tabs[Shown[Index]].GetWidget();
		if (ArrangedChildren.Accepts(Tab->GetVisibility()))
		{
			ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(Tab, Layout.Positions[Index], Layout.Sizes[Index]));
		}
	}
}

FVector2D SAcUiTabRow::ComputeDesiredSize(float) const
{
	TArray<int32> Shown;
	// A single line asks for its whole width (the unknown width's plan), not the width it had last
	// frame: planned against that, labels that grew since would wrap it and it would stay wrapped.
	return PlanFor(bSingleLine ? 0.0f : AllottedWidth, Shown).Size;
}

FChildren* SAcUiTabRow::GetChildren()
{
	return &Tabs;
}
