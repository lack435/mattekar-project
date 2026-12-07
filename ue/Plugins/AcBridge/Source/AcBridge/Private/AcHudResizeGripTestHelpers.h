#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudPanel.h"
#include "AcUiPointerTestWindow.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/UserInterfaceSettings.h"
#include "Misc/AutomationTest.h"

// #2584 (review 29): the HUD resize grip's checks, shared by the bars' and Chat's tests: where it is painted, that it
// is big enough on screen, that the pointer finds it, and what it must stay clear of.

namespace AcHudResizeGripTests
{
	/** The least on-screen size, in pixels, the grip keeps at any resolution and UI Scale (review 29: ~16-20 px). */
	constexpr double MinPixels = 20.0;

	/** The DPI scale the HUD paints at on a Pixels screen at UiScale: the DPI curve's own scale times the UI Scale. */
	inline float PaintScaleFor(const FIntPoint& Pixels, float UiScale)
	{
		const UUserInterfaceSettings* Settings = GetDefault<UUserInterfaceSettings>();
		const float ApplicationScale = Settings->ApplicationScale > 0.0f ? Settings->ApplicationScale : 1.0f;
		return Settings->GetDPIScaleBasedOnSize(Pixels) / ApplicationScale * UiScale;
	}

	/** Widget's painted rect in absolute (the test window's pixel) space; false when it is not laid out. */
	inline bool FindPaintedRect(const UWidget* Widget, FBox2D& OutRect)
	{
		OutRect = FBox2D(ForceInit);
		if (!Widget || !Widget->IsVisible())
		{
			return false;
		}
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		const FVector2D Size(Geometry.GetLocalSize());
		if (Size.X <= 0.0 || Size.Y <= 0.0)
		{
			return false;
		}
		OutRect = FBox2D(FVector2D(Geometry.LocalToAbsolute(FVector2D::ZeroVector)), FVector2D(Geometry.LocalToAbsolute(Size)));
		return true;
	}

	/** True when A and B share area (touching edges do not count). */
	inline bool Overlaps(const FBox2D& A, const FBox2D& B)
	{
		return A.Min.X < B.Max.X - 0.01 && B.Min.X < A.Max.X - 0.01 && A.Min.Y < B.Max.Y - 0.01 && B.Min.Y < A.Max.Y - 0.01;
	}

	/**
	 * Panel's grip is shown, at least MinPixels square on screen, under the window's hit test at its centre (nothing
	 * covers it), and clear of each of the panel's widgets named in ClearOf that is shown (the slot area, the slots,
	 * the name bar). OutGrip is its painted rect.
	 */
	inline bool ExpectGripClear(FAutomationTestBase& Test, const FString& At, UAcHudPanel& Panel,
		const AcUiPointerTests::FUiPointerTestWindow& Window, const TArray<FString>& ClearOf, FBox2D& OutGrip)
	{
		const UWidget* Grip = Panel.WidgetTree ? Panel.WidgetTree->FindWidget(TEXT("HudResizeHandle")) : nullptr;
		if (!Test.TestTrue(At + TEXT(": the grip is shown"), FindPaintedRect(Grip, OutGrip)))
		{
			return false;
		}
		const FVector2D Size = OutGrip.GetSize();
		Test.TestTrue(FString::Printf(TEXT("%s: the grip is at least %.0f px on screen (%s)"), *At, MinPixels, *Size.ToString()),
			Size.X >= MinPixels - 0.5 && Size.Y >= MinPixels - 0.5);
		const TSharedPtr<SWidget> GripWidget = Grip->GetCachedWidget();
		Test.TestTrue(At + TEXT(": the pointer finds the grip at its centre"),
			GripWidget.IsValid() && Window.PathAt(OutGrip.GetCenter()).ContainsWidget(GripWidget.Get()));
		Test.TestTrue(At + TEXT(": the press there is the resize grip's"), Panel.IsLayoutResizeHandleHit(OutGrip.GetCenter()));
		for (const FString& Name : ClearOf)
		{
			FBox2D Other(ForceInit);
			if (FindPaintedRect(Panel.WidgetTree->FindWidget(*Name), Other))
			{
				Test.TestFalse(FString::Printf(TEXT("%s: the grip (%s) is clear of %s (%s)"), *At, *OutGrip.ToString(), *Name,
					*Other.ToString()), Overlaps(OutGrip, Other));
			}
		}
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
