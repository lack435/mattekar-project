#include "Kit/AcUiScrollIntoView.h"

#include "Layout/ArrangedChildren.h"
#include "Layout/ArrangedWidget.h"
#include "Layout/Geometry.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SWidget.h"

namespace AcUiScrollIntoView
{
	TSharedPtr<SScrollBox> FindScrollBox(const TSharedPtr<SWidget>& Widget, const TSharedPtr<SWidget>& StopAt)
	{
		static const FName ScrollBoxType(TEXT("SScrollBox"));
		for (TSharedPtr<SWidget> Each = Widget; Each.IsValid(); Each = Each->GetParentWidget())
		{
			if (Each->GetType() == ScrollBoxType)
			{
				return StaticCastSharedPtr<SScrollBox>(Each);
			}
			if (StopAt.IsValid() && Each == StopAt)
			{
				break;
			}
		}
		return nullptr;
	}

	bool FindArrangedGeometry(const SWidget& Widget, const FGeometry& Geometry, const SWidget& Target, FGeometry& OutGeometry)
	{
		FArrangedChildren Arranged(EVisibility::Visible);
		Widget.ArrangeChildren(Geometry, Arranged);
		for (int32 Index = 0; Index < Arranged.Num(); ++Index)
		{
			const FArrangedWidget& Child = Arranged[Index];
			if (&Child.Widget.Get() == &Target)
			{
				OutGeometry = Child.Geometry;
				return true;
			}
			if (FindArrangedGeometry(Child.Widget.Get(), Child.Geometry, Target, OutGeometry))
			{
				return true;
			}
		}
		return false;
	}

	/** Box's axis (0 across, 1 down), and Target's span and the box's view along it, in absolute units. */
	static bool MeasureAlongAxis(SScrollBox& Box, const TSharedRef<SWidget>& Target, int32& OutAxis, float& OutScale,
		float& OutTargetStart, float& OutTargetLength, float& OutViewStart, float& OutViewLength)
	{
		const FGeometry& BoxGeometry = Box.GetTickSpaceGeometry();
		FGeometry TargetGeometry;
		if (!FindArrangedGeometry(Box, BoxGeometry, *Target, TargetGeometry))
		{
			return false;
		}
		// Along the box's own axis (#2248: the spell bar scrolls across).
		OutAxis = Box.GetOrientation() == Orient_Horizontal ? 0 : 1;
		OutScale = FMath::Max(BoxGeometry.Scale, UE_KINDA_SMALL_NUMBER);
		OutTargetStart = TargetGeometry.GetAbsolutePosition()[OutAxis];
		OutTargetLength = TargetGeometry.GetAbsoluteSize()[OutAxis];
		OutViewStart = BoxGeometry.GetAbsolutePosition()[OutAxis];
		OutViewLength = BoxGeometry.GetAbsoluteSize()[OutAxis];
		return TargetGeometry.GetLocalSize()[OutAxis] > 0.0f && OutViewLength > 0.0f;
	}

	void CentreTarget(SScrollBox& Box, const TSharedRef<SWidget>& Target)
	{
		int32 Axis = 1;
		float Scale = 1.0f;
		float TargetStart = 0.0f;
		float TargetLength = 0.0f;
		float ViewStart = 0.0f;
		float ViewLength = 0.0f;
		if (!MeasureAlongAxis(Box, Target, Axis, Scale, TargetStart, TargetLength, ViewStart, ViewLength))
		{
			return;
		}
		const float TargetCentre = TargetStart + TargetLength * 0.5f;
		const float BoxCentre = ViewStart + ViewLength * 0.5f;
		Box.SetScrollOffset(FMath::Max(Box.GetScrollOffset() + (TargetCentre - BoxCentre) / Scale, 0.0f));
	}

	bool BringIntoView(SScrollBox& Box, const TSharedRef<SWidget>& Target)
	{
		int32 Axis = 1;
		float Scale = 1.0f;
		float TargetStart = 0.0f;
		float TargetLength = 0.0f;
		float ViewStart = 0.0f;
		float ViewLength = 0.0f;
		if (!MeasureAlongAxis(Box, Target, Axis, Scale, TargetStart, TargetLength, ViewStart, ViewLength))
		{
			return false;
		}
		// Past the view's far edge: scroll until its far edge is in, unless that would push its leading edge
		// out (taller than the view); before the leading edge: scroll back to it.
		float Delta = 0.0f;
		const float TargetEnd = TargetStart + TargetLength;
		const float ViewEnd = ViewStart + ViewLength;
		if (TargetEnd > ViewEnd)
		{
			Delta = FMath::Min(TargetEnd - ViewEnd, TargetStart - ViewStart);
		}
		else if (TargetStart < ViewStart)
		{
			Delta = TargetStart - ViewStart;
		}
		if (!FMath::IsNearlyZero(Delta, 0.01f))
		{
			Box.SetScrollOffset(FMath::Max(Box.GetScrollOffset() + Delta / Scale, 0.0f));
		}
		return true;
	}

	void ClampToEnd(SScrollBox& Box)
	{
		Box.SetScrollOffset(FMath::Min(Box.GetScrollOffset(), Box.GetScrollOffsetOfEnd()));
	}
}
