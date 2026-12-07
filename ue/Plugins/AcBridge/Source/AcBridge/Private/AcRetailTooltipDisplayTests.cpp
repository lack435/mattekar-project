#include "AcRetailTooltipDisplay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiHostWidget.h"
#include "AcRetailWindowSurface.h"
#include "AcUiInventoryModel.h"
#include "Engine/Texture2D.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Rendering/DrawElements.h"
#include "Styling/WidgetStyle.h"
#include "Types/PaintArgs.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SVirtualWindow.h"

// A tooltip template that keeps the text it was given and draws a brush with something to show.
class FAcRecordingTooltipWindow final : public IAcOriginalViewRetailWindow
{
public:
	FAcRecordingTooltipWindow()
	{
		Texture.Reset(UTexture2D::CreateTransient(40, 16));
		Brush.SetResourceObject(Texture.Get());
		Brush.ImageSize = FVector2D(40.0, 16.0);
	}
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override {}
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override {}
	bool SetTooltipText(uint32 ElementId, const FString& Text) override
	{
		Texts.Add(Text);
		return true;
	}
	const FSlateBrush& GetBrush() override { return Brush; }

	TArray<FString> Texts;

private:
	TStrongObjectPtr<UTexture2D> Texture;
	FSlateBrush Brush;
};

// #5403: retail's tooltip manager over a hosted window: the rest before a tooltip shows, how long it stays, a new owner
// starting the rest again, a press putting it away until the pointer moves, new text in place, and where it goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailTooltipDisplayTest,
	"Mattekar.UI.OriginalView.RetailUiHost.TooltipDisplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailTooltipDisplayTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailWindowSurface* Surface = NewObject<UAcRetailWindowSurface>(GetTransientPackage());
	Surface->Initialize();
	FAcRetailTooltipDisplay Display;
	FAcRecordingTooltipWindow Template;
	const double Delay = FAcRetailTooltipDisplay::DefaultHoverDelay;
	const auto Update = [&](uint64 Owner, const TCHAR* Text, double Now)
	{
		Display.Update(*Surface, Owner, Text, &Template, 0u, Delay, Now);
		return Display.IsShown();
	};

	TestFalse(TEXT("Nothing shows before the pointer is over the window"), Update(1u, TEXT("Axe"), 1.0));
	Display.TrackPointer(*Surface, FVector2D(10.0, 10.0), 1.0);
	TestFalse(TEXT("The pointer comes to rest over an owner"), Update(1u, TEXT("Axe"), 1.1));
	TestFalse(TEXT("Nothing shows before it has rested a quarter second"), Update(1u, TEXT("Axe"), 1.3));
	TestTrue(TEXT("Rested, the owner's tooltip shows"), Update(1u, TEXT("Axe"), 1.4));
	TestEqual(TEXT("with its text laid out in the template"), Template.Texts, TArray<FString>{TEXT("Axe")});
	Display.TrackPointer(*Surface, FVector2D(12.0, 10.0), 1.45);
	TestTrue(TEXT("It follows the pointer within its owner"), Update(1u, TEXT("Axe"), 1.5));
	TestTrue(TEXT("New text for the same owner shows in place"), Update(1u, TEXT("5 Pyreals"), 1.6) &&
		Display.GetShownText() == TEXT("5 Pyreals") && Template.Texts.Num() == 2);
	TestTrue(TEXT("It stays nearly ten seconds"), Update(1u, TEXT("5 Pyreals"), 11.3));
	TestFalse(TEXT("and then goes"), Update(1u, TEXT("5 Pyreals"), 11.4));

	// A move after it went starts the rest again; another owner under the pointer does too.
	Display.TrackPointer(*Surface, FVector2D(40.0, 10.0), 20.0);
	TestTrue(TEXT("Moved and rested over the first owner, it shows again"), Update(1u, TEXT("Axe"), 20.3));
	TestFalse(TEXT("The next slot hides it"), Update(2u, TEXT("Helm"), 20.4));
	TestFalse(TEXT("and waits its own rest"), Update(2u, TEXT("Helm"), 20.6));
	TestTrue(TEXT("then shows its own"), Update(2u, TEXT("Helm"), 20.7) && Display.GetShownText() == TEXT("Helm"));
	TestFalse(TEXT("Nothing with a tooltip under the pointer shows none"), Update(0u, TEXT(""), 20.8));

	// A press puts it away until the pointer moves again.
	Update(2u, TEXT("Helm"), 21.0);
	TestTrue(TEXT("Shown again after a rest"), Update(2u, TEXT("Helm"), 21.3));
	Display.Reset(*Surface);
	TestFalse(TEXT("A press puts it away"), Update(2u, TEXT("Helm"), 22.0));
	TestFalse(TEXT("and it stays away while the pointer is still"), Update(2u, TEXT("Helm"), 23.0));
	Display.TrackPointer(*Surface, FVector2D(41.0, 10.0), 24.0);
	Update(2u, TEXT("Helm"), 24.0);
	TestTrue(TEXT("Moved and rested, it shows again"), Update(2u, TEXT("Helm"), 24.3));

	// A tooltip with no template, or empty text, shows nothing.
	Display.Update(*Surface, 3u, TEXT("Cap"), nullptr, 0u, Delay, 30.0);
	TestFalse(TEXT("No template, no tooltip"), Display.IsShown());

	// Its corner goes 32 pixels past the pointer, kept inside the viewport.
	const FVector2D Size(50.0, 20.0);
	const FVector2D Min(0.0, 0.0);
	const FVector2D Max(1024.0, 768.0);
	TestEqual(TEXT("Below and right of the pointer"), FAcRetailTooltipDisplay::Place(FVector2D(100.0, 100.0), Size, Min,
		Max, 32.0), FVector2D(132.0, 132.0));
	TestEqual(TEXT("Kept inside the bottom-right corner"), FAcRetailTooltipDisplay::Place(FVector2D(1000.0, 750.0), Size,
		Min, Max, 32.0), FVector2D(974.0, 748.0));
	TestEqual(TEXT("Larger than the viewport, at its top-left corner"), FAcRetailTooltipDisplay::Place(
		FVector2D(10.0, 10.0), FVector2D(2000.0, 1000.0), Min, Max, 32.0), FVector2D(0.0, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWorldDragTooltipTest,
	"Mattekar.UI.OriginalView.RetailUiHost.WorldDragTooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWorldDragTooltipTest::RunTest(const FString& Parameters)
{
	UAcRetailWindowSurface* Surface = NewObject<UAcRetailWindowSurface>(GetTransientPackage());
	Surface->Initialize();
	FAcRetailTooltipDisplay Display;
	FAcRecordingTooltipWindow Template;
	const FVector2D Source(609.0, 514.0);
	const FVector2D Destination(244.0, 330.0);
	const FString Vendor(TEXT("Oneros the Gem Seller"));
	Display.UpdateWorld(*Surface, 4u, TEXT("Arrow"), &Template, Source, true, false, false, 1.0);
	TestFalse(TEXT("Press alone does not start the world tooltip"), Display.IsShown());
	Display.UpdateWorld(*Surface, 5u, Vendor, &Template, Destination, true, true, false, 1.1);
	TestTrue(TEXT("The drag immediately names the destination while the button is down"), Display.IsShown());
	TestEqual(TEXT("The displayed text names the picked destination"), Display.GetShownText(), Vendor);
	Display.UpdateWorld(*Surface, 5u, Vendor, &Template, Destination, false, false, false, 1.2);
	TestFalse(TEXT("Releasing ends the immediate tooltip on the same destination"), Display.IsShown());
	Display.UpdateWorld(*Surface, 5u, Vendor, &Template, Destination, false, false, false, 1.5);
	TestTrue(TEXT("Ordinary hover still shows after its rest"), Display.IsShown());
	Display.UpdateWorld(*Surface, 5u, Vendor, &Template, Destination, true, true, false, 1.6);
	Display.UpdateWorld(*Surface, 0u, FString(), &Template, Destination, true, true, false, 1.7);
	TestFalse(TEXT("A drag over empty space has no tooltip"), Display.IsShown());

	UAcRetailUiHostWidget* Host = NewObject<UAcRetailUiHostWidget>(GetTransientPackage());
	Host->Initialize();
	Host->SetDragIcon(UTexture2D::CreateTransient(16, 16), Destination);
	const FVector2D Size(1024.0, 768.0);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(Size);
	Window->SetContent(Host->TakeWidget());
	Window->SlatePrepass(1.0f);
	const auto PaintBoxes = [&Window, Size]()
	{
		FHittestGrid Grid;
		Grid.SetHittestArea(FVector2D::ZeroVector, Size);
		FSlateWindowElementList Elements(Window);
		const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
		Window->Paint(Args, FGeometry::MakeRoot(Size, FSlateLayoutTransform()),
			FSlateRect(FVector2D::ZeroVector, Size), Elements, 0, FWidgetStyle(), true);
		return Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>().Num();
	};
	const int32 DragOnlyBoxes = PaintBoxes();
	TestTrue(TEXT("The host paints the drag icon"), DragOnlyBoxes > 0);
	Host->SetTooltip(&Template.GetBrush(), Destination);
	TestEqual(TEXT("The host adds the world name while still painting the drag icon"), PaintBoxes(), DragOnlyBoxes + 1);
	return true;
}

// #5403: an item slot's tooltip text (UIElement_UIItem::UpdateTooltip): "%d %s" of a stack's size and plural, its name
// while the plural is not known, a single item's name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailItemTooltipTextTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ItemTooltipText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailItemTooltipTextTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcUiInventoryItem Item;
	Item.Name = TEXT("Pyreal");
	Item.StackSize = 5;
	TestEqual(TEXT("A stack with its plural"), AcInventoryRetail::MakeItemTooltip(Item.Name, Item.StackSize, TEXT("Pyreals")),
		FString(TEXT("5 Pyreals")));
	TestEqual(TEXT("A stack before its plural is known"), AcInventoryRetail::MakeItemTooltip(Item.Name, Item.StackSize, FString()),
		FString(TEXT("5 Pyreal")));
	Item.StackSize = 1;
	TestEqual(TEXT("One of a stackable item is its name"), AcInventoryRetail::MakeItemTooltip(Item.Name, Item.StackSize, TEXT("Pyreals")),
		FString(TEXT("Pyreal")));
	TestEqual(TEXT("The slot carries it"), AcInventoryRetail::MakeItemSlot(Item, 0).Tooltip, FString(TEXT("Pyreal")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailDollTooltipTextTest, "Mattekar.UI.OriginalView.RetailUiHost.DollTooltipText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailDollTooltipTextTest::RunTest(const FString& Parameters)
{
	using namespace AcInventoryRetail;
	const TConstArrayView<FDollList> Lists = DollLists();
	const FDollList* Shirt = Lists.FindByPredicate([](const FDollList& List) { return List.ListId == 0x100001E2u; });
	const FDollList* Ammunition = Lists.FindByPredicate([](const FDollList& List) { return List.ListId == 0x100001E0u; });
	if (!TestNotNull(TEXT("The shirt place"), Shirt) || !TestNotNull(TEXT("The ammunition place"), Ammunition))
	{
		return false;
	}
	FAcUiInventoryItem Equipment;
	Equipment.Name = TEXT("Test item");
	Equipment.StackSize = 5;
	TestEqual(TEXT("Empty clothing place"), MakeDollTooltip(*Shirt, nullptr),
		FString(TEXT("Drag clothing items here to wear them")));
	TestEqual(TEXT("Worn clothing"), MakeDollTooltip(*Shirt, &Equipment),
		FString(TEXT("Test item (worn)\nDouble-click to take off")));
	TestEqual(TEXT("Empty ammunition place"), MakeDollTooltip(*Ammunition, nullptr),
		FString(TEXT("Drag missile ammunition here to wield it")));
	TestEqual(TEXT("A wielded stack has removal instructions"), MakeDollTooltip(*Ammunition, &Equipment),
		FString(TEXT("Test item (wielded)\nDouble-click to unwield")));
	return true;
}

#endif
