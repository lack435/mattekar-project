#include "AcRadarSurface.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcRadarRetailLayout.h"
#include "AcRadarRetailSurface.h"
#include "AcRadar.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcUiModel.h"
#include "AcUiPresentation.h"

#include "Components/Border.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/WidgetStyle.h"
#include "Types/PaintArgs.h"
#include "Widgets/SVirtualWindow.h"

namespace
{
	class FAcRadarButtonTestWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		FAcRadarButtonTestWindow() { Brush.ImageSize = FVector2D(120.0, 138.0); }
		void SetMeterValue(uint32, float) override {}
		void SetText(uint32, const FString&) override {}
		void SetState(uint32, uint32) override {}
		void SetVisible(uint32, bool) override {}
		const FSlateBrush& GetBrush() override { return Brush; }
		bool FindElementRect(uint32 ElementId, FIntRect& OutRect) const override
		{
			if (ElementId != AcRadarRetail::LockButton)
			{
				return false;
			}
			OutRect = FIntRect(6, 6, 33, 33);
			return true;
		}
	private:
		FSlateBrush Brush;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRadarRetailRepeatPressTest,
	"Mattekar.UI.Radar.OriginalView.FixedPositionRepeatPress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRadarRetailRepeatPressTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcRadarWidget* Owner = NewObject<UAcRadarWidget>(World);
	UAcRadarRetailSurface* Surface = NewObject<UAcRadarRetailSurface>(World);
	Surface->Initialize();
	const TSharedRef<SWidget> Slate = Surface->TakeWidget();
	Surface->Bind(*Owner, MakeShared<FAcRadarButtonTestWindow>());
	Surface->Present(FAcUiRadarState{});
	Surface->SyncHostedLockButton(true);
	ON_SCOPE_EXIT { Surface->SyncHostedLockButton(false); };
	const FVector2D Size(120.0, 138.0);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(Size);
	Window->SetContent(Slate);
	Window->SlatePrepass(1.0f);
	FHittestGrid Grid;
	Grid.SetHittestArea(FVector2D::ZeroVector, Size);
	FSlateWindowElementList Elements(Window);
	const FPaintArgs Paint(nullptr, Grid, FVector2D::ZeroVector, FApp::GetCurrentTime(), FApp::GetDeltaTime());
	Window->Paint(Paint, FGeometry::MakeRoot(Size, FSlateLayoutTransform()), FSlateRect(FVector2D::ZeroVector, Size),
		Elements, 0, FWidgetStyle(), true);
	const FGeometry Geometry = Surface->GetCachedGeometry();
	if (!TestTrue(TEXT("The lock has a real laid-out hit area"),
		Surface->LockHandle->GetCachedGeometry().GetLocalSize().Equals(FVector2D(27.0, 27.0))))
	{
		return false;
	}
	const FVector2D Point = Surface->LockHandle->GetCachedGeometry().LocalToAbsolute(FVector2D(10.0, 10.0));
	const FPointerEvent Down(0, Point, Point, {EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	const FPointerEvent Up(0, Point, Point, {}, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	TestTrue(TEXT("The ordinary press captures the lock button"),
		Slate->OnMouseButtonDown(Geometry, Down).GetMouseCaptor() == Slate && Surface->bLockPressed);
	TestTrue(TEXT("The ordinary release ends capture"), Slate->OnMouseButtonUp(Geometry, Up).ShouldReleaseMouse());
	TestFalse(TEXT("The first release clears the pending lock press"), Surface->bLockPressed);
	TestTrue(TEXT("The second stationary press arms the same lock and captures"),
		Slate->OnMouseButtonDoubleClick(Geometry, Down).GetMouseCaptor() == Slate && Surface->bLockPressed);
	TestTrue(TEXT("The second release ends capture"), Slate->OnMouseButtonUp(Geometry, Up).ShouldReleaseMouse());
	TestFalse(TEXT("The second release clears the pending lock press"), Surface->bLockPressed);
	Slate->OnMouseButtonDoubleClick(Geometry, Down);
	Slate->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
	TestFalse(TEXT("Losing capture cancels a repeated press"), Surface->bLockPressed);
	TestFalse(TEXT("A later release cannot complete the canceled press"),
		Slate->OnMouseButtonUp(Geometry, Up).IsEventHandled());
	Slate->OnMouseButtonDown(Geometry, Down);
	const FVector2D Outside = Point + FVector2D(80.0, 80.0);
	const FPointerEvent OutsideUp(0, Outside, Outside, {}, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	TestTrue(TEXT("Releasing outside still ends capture"),
		Slate->OnMouseButtonUp(Geometry, OutsideUp).ShouldReleaseMouse());
	TestFalse(TEXT("Releasing outside leaves no pending press"), Surface->bLockPressed);
	return true;
}

// #2565: the radar's hover label holds the hovered contact's name inside its plate, with the padding on
// every side, at every Text Scale and UI Scale, long names included, and the plate stays on the radar.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRadarHoverLabelContainsNameTest,
	"Mattekar.UI.Radar.HoverLabelContainsName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRadarHoverLabelContainsNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("Measuring the label requires a Slate renderer."));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FVector2f Surface(280.0f, 280.0f);
	const TCHAR* Names[] = {
		TEXT("Drudge"),
		TEXT("Nu Sha the Weaponsmith"),
		TEXT("Aun Tarahohn the Exalted Archmage of the Northern Wastes"),
	};
	for (const float TextScale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(TextScale);
		for (const float LayoutScale : {1.0f, 1.25f})
		{
			for (const TCHAR* Name : Names)
			{
				const FAcRadarHoverLabel Label = UAcRadarSurface::LayoutHoverLabel(Name, Surface, LayoutScale);
				// The text as Slate draws it at this layout scale, back in local units.
				const FVector2f Text = FVector2f(Measure->Measure(Label.Text, Label.Font, LayoutScale)) / LayoutScale;
				const FVector2f PlateMin = Label.PlatePosition;
				const FVector2f PlateMax = Label.PlatePosition + Label.PlateSize;
				const FVector2f TextMin = Label.TextPosition;
				const FVector2f TextMax = Label.TextPosition + Text;
				const FString Case = FString::Printf(TEXT("'%s' at Text Scale %.2f, layout %.2f: text %.1f..%.1f x %.1f..%.1f,")
					TEXT(" plate %.1f..%.1f x %.1f..%.1f"), Name, TextScale, LayoutScale, TextMin.X, TextMax.X, TextMin.Y,
					TextMax.Y, PlateMin.X, PlateMax.X, PlateMin.Y, PlateMax.Y);
				constexpr float Tolerance = 0.01f;
				TestTrue(TEXT("the plate holds the text and its padding: ") + Case,
					TextMin.X - PlateMin.X >= FAcRadarHoverLabel::PaddingX - Tolerance &&
					PlateMax.X - TextMax.X >= FAcRadarHoverLabel::PaddingX - Tolerance &&
					TextMin.Y - PlateMin.Y >= FAcRadarHoverLabel::PaddingY - Tolerance &&
					PlateMax.Y - TextMax.Y >= FAcRadarHoverLabel::PaddingY - Tolerance);
				TestTrue(TEXT("the plate stays on the radar, in its lower half: ") + Case,
					PlateMin.X >= 0.0f && PlateMax.X <= Surface.X && PlateMin.Y >= Surface.Y * 0.5f &&
					PlateMax.Y <= Surface.Y);
				if (FCString::Strlen(Name) < 30)
				{
					TestEqual(TEXT("a name that fits reads whole: ") + Case, Label.Text, FString(Name));
				}
				else
				{
					TestTrue(TEXT("a name too long for the radar ends in an ellipsis: ") + Case,
						Label.Text.EndsWith(TEXT("...")) && Label.Text.Len() > 10);
				}
			}
		}
	}
	return true;
}

// #5142: retail's coordinates line under the radar.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRadarRetailCoordinatesTest,
	"Mattekar.UI.Radar.OriginalView.RetailCoordinates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRadarRetailCoordinatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("north and east"), AcRadarRetail::FormatCoordinates(33.6f, 42.1f), FString(TEXT("42.1N,33.6E")));
	TestEqual(TEXT("south and west"), AcRadarRetail::FormatCoordinates(-101.9f, -0.5f), FString(TEXT("0.5S,101.9W")));
	TestEqual(TEXT("exactly zero has no letter"), AcRadarRetail::FormatCoordinates(0.0f, 12.3f), FString(TEXT("12.3N,0.0")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRadarBlackFogContactsTest,
	"Mattekar.UI.Radar.BlackFogContacts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRadarBlackFogContactsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcUiRadarState Radar;
	FAcUiRadarContact& Contact = Radar.Contacts.AddDefaulted_GetRef();
	Contact.ObjectIid = 0x80000002;
	const auto CheckVisible = [&]()
	{
		const TConstArrayView<FAcUiRadarContact> Visible = Radar.GetVisibleContacts();
		if (TestEqual(TEXT("Clear radar has one drawable and selectable contact"), Visible.Num(), 1))
		{
			TestEqual(TEXT("The visible blip keeps its object ID"), Visible[0].ObjectIid, Contact.ObjectIid);
		}
	};
	CheckVisible();
	Radar.bBlankBlips = true;
	TestTrue(TEXT("Black fog removes both drawable and selectable contacts"), Radar.GetVisibleContacts().IsEmpty());
	Radar.bBlankBlips = false;
	CheckVisible();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
