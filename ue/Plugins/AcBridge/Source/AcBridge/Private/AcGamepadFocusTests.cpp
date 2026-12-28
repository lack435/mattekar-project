#include "AcGamepadFocus.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalContainerTestFixture.h"
#include "AcGamepadCursor.h"
#include "AcGamepadStops.h"
#include "AcGamepadTestPointer.h"
#include "AcShellGamepad.h"
#include "AcUiSlateTestHost.h"
#include "AcVendorWidgetTestFixture.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStepper.h"
#include "Kit/SAcUiPlateButton.h"

#include "Algo/AnyOf.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCanvas.h"
#include "Widgets/Text/STextBlock.h"

// #9506: a gamepad's mark in the windows, stepped over a window of kit slots painted in a virtual window. What a press
// sends is noted and goes no further; picking an item up is Slate's own drag, seen only in a real game window.

namespace AcGamepadFocusTests
{
	const FVector2D View(640.0, 360.0);
	const FVector2D SlotSize(40.0, 40.0);

	/** A window with a button over a grid of items three wide, and a column of packs beside it. */
	struct FTestWindow
	{
		TStrongObjectPtr<UWidgetTree> Tree{NewObject<UWidgetTree>(GetTransientPackage())};
		TArray<UAcUiItemSlot*> Items;
		TArray<UAcUiItemSlot*> Packs;
		UAcUiListRow* Row = Tree->ConstructWidget<UAcUiListRow>();
		TSharedRef<SCanvas> Root = SNew(SCanvas);
		TSharedRef<SCanvas> Grid = SNew(SCanvas);
		TSharedRef<SCanvas> Column = SNew(SCanvas);
		TSharedRef<SButton> Button = SNew(SButton);
		/** A line of two buttons under it all, stepped to as one. */
		TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)[SNew(SButton)]
			+ SHorizontalBox::Slot().FillWidth(1.0f)[SNew(SButton)];
		int32 MainPresses = 0;
		int32 OtherPresses = 0;
		int32 LineAmount = 1;
		int32 LinePresses = 0;
		int32 Acts = 0;
		int32 Menus = 0;
		int32 RowMains = 0;

		FTestWindow()
		{
			Root->AddSlot().Position(FVector2D(0.0, 0.0)).Size(FVector2D(120.0, 24.0))[Button];
			Root->AddSlot().Position(FVector2D(0.0, 40.0)).Size(FVector2D(120.0, 80.0))[Grid];
			Root->AddSlot().Position(FVector2D(200.0, 40.0)).Size(FVector2D(40.0, 80.0))[Column];
			Root->AddSlot().Position(FVector2D(0.0, 140.0)).Size(FVector2D(120.0, 24.0))[Line];
			for (int32 Index = 0; Index < 6; ++Index)
			{
				Items.Add(AddSlot(*Grid, FVector2D(Index % 3, Index / 3) * SlotSize, 101 + Index));
			}
			for (int32 Index = 0; Index < 2; ++Index)
			{
				Packs.Add(AddSlot(*Column, FVector2D(0, Index) * SlotSize, 201 + Index));
			}
		}

		UAcUiItemSlot* AddSlot(SCanvas& Canvas, const FVector2D& At, int64 Id)
		{
			UAcUiItemSlot* Slot = Tree->ConstructWidget<UAcUiItemSlot>();
			Show(*Slot, Id);
			Canvas.AddSlot().Position(At).Size(SlotSize)[Slot->TakeWidget()];
			return Slot;
		}

		/** Id 0 empties it. */
		void Show(UAcUiItemSlot& Slot, int64 Id) const
		{
			if (Id != 0)
			{
				FAcUiItemArt Art;
				Art.Base = NewObject<UTexture2D>(Tree.Get());
				Slot.SetArt(Art);
			}
			else
			{
				Slot.ClearArt();
			}
			FAcUiPayload Payload;
			Payload.Id = Id;
			Slot.SetPayload(Payload);
		}

		void ShowItems(std::initializer_list<int64> Ids) const
		{
			int32 Index = 0;
			for (const int64 Id : Ids)
			{
				Show(*Items[Index++], Id);
			}
		}
	};

	constexpr int64 LineId = 401;

	/** The mark over that window, with a frame at a time. */
	struct FTestFocus
	{
		FTestWindow Window;
		FAcUiSlateTestHost Host{Window.Root, View};
		/** With bBag, a window that opens with the first and over it. */
		TSharedRef<SCanvas> Bag = SNew(SCanvas)
			+ SCanvas::Slot().Position(FVector2D(160.0, 0.0)).Size(FVector2D(20.0, 20.0))[SNew(SButton)];
		FAcUiSlateTestHost BagHost{Bag, View};
		bool bBag = false;
		/** Set, the bag is the window that was opened, and the mark starts in this one. */
		FName BagOpensOn;
		/** Where the mark starts when this one opens. */
		FName OpensOn;
		FAcGamepadCursor Cursor;
		FAcGamepadFocus Focus;
		TSharedRef<FAcTestPointerRecorder> Sent = MakeShared<FAcTestPointerRecorder>(Cursor);
		TSharedPtr<SWidget> Menu;
		/** What the game asks over them: Yes, then No. */
		TSharedRef<SButton> Yes = SNew(SButton);
		TSharedRef<SButton> No = SNew(SButton);
		TSharedRef<SCanvas> Plate = SNew(SCanvas)
			+ SCanvas::Slot().Position(FVector2D(300.0, 200.0)).Size(FVector2D(60.0, 24.0))[Yes]
			+ SCanvas::Slot().Position(FVector2D(370.0, 200.0)).Size(FVector2D(60.0, 24.0))[No];
		FAcUiSlateTestHost PlateHost{Plate, View};
		TOptional<int32> Asked;
		int32 Declined = 0;
		int32 Raises = 0;
		int64 ItemsKey = 1;
		bool bMainHeld = false;
		bool bOther = false;
		bool bActs = false;
		bool bNoClick = false;
		bool bOnlyIfSeen = false;
		int32 Steps = 0;
		bool bNoMenu = false;
		bool bOpen = true;
		FBox2D Place{FVector2D::ZeroVector, View};

		FTestFocus()
		{
			Cursor.SetInterfaceForTest(FBox2D(FVector2D::ZeroVector, View));
			FSlateApplication::Get().RegisterInputPreProcessor(Sent, 0);
			Follow();
			Frame();
			Frame();
		}
		~FTestFocus()
		{
			Cursor.Dismiss();
			FSlateApplication::Get().UnregisterInputPreProcessor(Sent);
		}

		TArray<const void*> Open() const
		{
			TArray<const void*> Out;
			if (bOpen)
			{
				Out.Add(&Window);
				if (bBag)
				{
					Out.Add(&Bag);
				}
			}
			return Out;
		}
		void Follow(bool bPadPlays = true)
		{
			Ask(0.016f);
			Cursor.Follow(true, bPadPlays, Open());
			Focus.Follow(Cursor, Open(), false);
		}
		void Ask(float Seconds)
		{
			FAcGamepadQuestion Question;
			Question.Id = &Plate;
			Question.Serial = Asked.Get(0);
			Question.Root = Plate;
			Question.Safe = No;
			Question.Decline = [this]() { ++Declined; };
			Focus.Ask(Asked ? &Question : nullptr, false, Seconds);
		}
		bool IsOn(const TSharedRef<SButton>& Button) const
		{
			const TOptional<FBox2D> Mark = Focus.GetMark();
			return Mark && AcGamepadStops::FindRect(Button->GetTickSpaceGeometry()).IsInside(Mark->GetCenter());
		}
		void SetOpen(bool bNewOpen)
		{
			bOpen = bNewOpen;
			Follow();
			Frame();
			Frame();
		}

		FAcGamepadFocus::FScene Scene()
		{
			FAcGamepadFocus::FScene Out;
			Out.Menu = Menu;
			if (bOpen)
			{
				FAcGamepadFocus::FWindow& Each = Out.Windows.AddDefaulted_GetRef();
				Each.Id = &Window;
				Each.Name = TEXT("Test");
				Each.Root = Window.Root;
				Each.Place = Place;
				Each.Raise = [this]() { ++Raises; };
				Each.Offer.Panes = {{Window.Grid, ItemsKey}, {Window.Column}};
				Each.Offer.OpensOn = OpensOn;
				Each.Offer.MainLabel = FText::FromString(TEXT("All"));
				Each.Offer.Main = [this]() { ++Window.MainPresses; };
				if (bOther)
				{
					Each.Offer.OtherLabel = INVTEXT("Other");
					Each.Offer.Other = [this]() { ++Window.OtherPresses; };
				}
				Each.Offer.Stepped = [this]() { ++Steps; };
				Each.Offer.bMainHeld = bMainHeld;
				Each.Offer.ItemPress = [this](const UAcUiItemSlot& Slot)
				{
					FAcGamepadWindow::FItemPress Press{FText::GetEmpty(), Window.Packs.Contains(&Slot)};
					Press.bNoMenu = bNoMenu;
					if (bActs)
					{
						Press.Act = [this]() { ++Window.Acts; };
						Press.bNoClick = bNoClick;
						Press.bOnlyIfSeen = bOnlyIfSeen;
					}
					return Press;
				};
				Each.Offer.RowPress = [this](const UAcUiListRow&)
				{
					FAcGamepadWindow::FItemPress Press{INVTEXT("Put")};
					Press.Act = [this]() { ++Window.Acts; };
					Press.Options = [this]() { ++Window.Menus; };
					Press.MainLabel = INVTEXT("Cast");
					Press.Main = [this]() { ++Window.RowMains; };
					return Press;
				};
				FAcGamepadWindow::FLine& Line = Each.Offer.Lines.AddDefaulted_GetRef();
				Line.Root = Window.Line;
				Line.Id = LineId;
				Line.Press = [this]() { ++Window.LinePresses; };
				Line.Step = [this](int32 By) { Window.LineAmount += By; };
			}
			if (bOpen && bBag)
			{
				FAcGamepadFocus::FWindow& Each = Out.Windows.AddDefaulted_GetRef();
				Each.Id = &Bag;
				Each.Name = TEXT("Bag");
				Each.Root = Bag;
				Each.bCameAlong = BagOpensOn.IsNone();
				Each.Offer.OpensOn = BagOpensOn;
			}
			return Out;
		}

		void Frame(float Seconds = 0.016f)
		{
			Host.Prepass();
			Host.Paint(View);
			BagHost.Prepass();
			BagHost.Paint(View);
			PlateHost.Prepass();
			PlateHost.Paint(View);
			Focus.Tick([this]() { return Scene(); }, Cursor, 0.2f, Seconds);
		}
		void Press(const FKey& Key)
		{
			Focus.Press(Key, false);
			Frame();
			Focus.Release(Key);
			Frame();
		}

		/** The id of the item under the mark; 0 on the button, -1 with no mark. */
		int64 At() const
		{
			const TOptional<FBox2D> Mark = Focus.GetMark();
			if (!Mark)
			{
				return -1;
			}
			TArray<UAcUiItemSlot*> All = Window.Items;
			All.Append(Window.Packs);
			for (const UAcUiItemSlot* Slot : All)
			{
				if (AcGamepadStops::FindRect(Slot->GetCachedWidget()->GetTickSpaceGeometry()).IsInside(Mark->GetCenter()))
				{
					return Slot->GetPayload().Id;
				}
			}
			return AcGamepadStops::FindRect(Window.Line->GetTickSpaceGeometry()).IsInside(Mark->GetCenter()) ? LineId : 0;
		}
	};

	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey Up = EKeys::Gamepad_DPad_Up;
	const FKey Down = EKeys::Gamepad_DPad_Down;
	const FKey Left = EKeys::Gamepad_DPad_Left;
	const FKey Right = EKeys::Gamepad_DPad_Right;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadStopsTest, "Mattekar.Input.Gamepad.FocusFindsWhatIsBeside",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadStopsTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	const TSharedRef<SCanvas> Root = SNew(SCanvas);
	const auto Add = [&Root](double X, double Y, double Width, double Height)
	{
		const TSharedRef<SButton> Button = SNew(SButton);
		Root->AddSlot().Position(FVector2D(X, Y)).Size(FVector2D(Width, Height))[Button];
		return Button;
	};
	const TSharedRef<SButton> Header = Add(0, 0, 300, 20);
	const TSharedRef<SButton> Near = Add(44, 40, 40, 40);
	const TSharedRef<SButton> Low = Add(0, 100, 40, 40);
	const TSharedRef<SButton> Far = Add(200, 100, 40, 40);
	const TSharedRef<SButton> Below = Add(120, 160, 40, 40);
	const FAcUiSlateTestHost Host(Root, View);
	Host.Paint(View);
	TArray<FArrangedWidget> Stops;
	AcGamepadStops::Gather(*Root, [](const SWidget& Widget) { return Widget.IsInteractable(); },
		[](const SWidget&) { return true; }, nullptr, Stops);
	TestEqual(TEXT("every button is a stop"), Stops.Num(), 5);
	const auto Beside = [&Stops](const TSharedRef<SButton>& From, FIntPoint Way) -> TSharedPtr<SWidget>
	{
		const FArrangedWidget* To = AcGamepadStops::FindBeside(Stops, AcGamepadStops::FindRect(From->GetTickSpaceGeometry()), From, Way);
		return To ? To->Widget.ToSharedPtr() : nullptr;
	};
	TestTrue(TEXT("straight on, however far"), Beside(Low, FIntPoint(1, 0)) == Far);
	TestTrue(TEXT("a little to the side is ahead too, and nearer than the header"), Beside(Low, FIntPoint(0, -1)) == Near);
	TestTrue(TEXT("and on from there"), Beside(Near, FIntPoint(0, -1)) == Header);
	TestTrue(TEXT("far to the side when nothing else lies that way"), Beside(Far, FIntPoint(0, 1)) == Below);
	TestFalse(TEXT("nothing past the last"), Beside(Far, FIntPoint(1, 0)).IsValid());

	const TSharedRef<SScrollBox> List = SNew(SScrollBox);
	TArray<TSharedRef<SButton>> Rows;
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Rows.Add(SNew(SButton));
		List->AddSlot()[SNew(SBox).HeightOverride(30.0f)[Rows.Last()]];
	}
	const TSharedRef<SButton> Footer = SNew(SButton);
	const TSharedRef<SWidget> Page = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(60.0f)[List]]
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(30.0f)[Footer]];
	const FAcUiSlateTestHost Scrolled(Page, View);
	Scrolled.Paint(View);
	Stops.Reset();
	AcGamepadStops::Gather(*Page, [](const SWidget& Widget) { return Widget.IsInteractable() && Widget.GetType() == TEXT("SButton"); },
		[](const SWidget&) { return true; }, nullptr, Stops);
	TestTrue(TEXT("down a list goes on through what is out of sight"), Beside(Rows[1], FIntPoint(0, 1)) == Rows[2]);
	TestTrue(TEXT("back in, only to a row in sight"), Beside(Footer, FIntPoint(0, -1)) == Rows[1]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusStepsTest, "Mattekar.Input.Gamepad.FocusStepsAndPresses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusStepsTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	FTestFocus Test;
	FAcGamepadFocus& Focus = Test.Focus;
	TestTrue(TEXT("a window has the pad"), Focus.IsOn());
	TestEqual(TEXT("it opens on its first item, not the button over it"), Test.At(), int64(101));
	Test.Press(Right);
	TestEqual(TEXT("a step to the next"), Test.At(), int64(102));
	Test.Press(Down);
	TestEqual(TEXT("and down"), Test.At(), int64(105));
	Test.Press(Left);
	Focus.Press(Right, false);
	Test.Frame();
	for (int32 Each = 0; Each < 20; ++Each)
	{
		Test.Frame(0.1f);
	}
	TestEqual(TEXT("held on it goes to the row's end, not into the packs beside it"), Test.At(), int64(106));
	Focus.Release(Right);
	Test.Press(Right);
	TestEqual(TEXT("a new press goes there"), Test.At(), int64(202));
	Test.Press(Up);
	Test.Press(Left);
	Test.Press(Left);
	Focus.Press(Up, false);
	Test.Frame();
	TestEqual(TEXT("and to the button over the items"), Test.At(), int64(0));
	Test.Frame();
	Focus.Release(Up);
	Test.Press(Down);
	TestEqual(TEXT("and back"), Test.At(), int64(102));

	Test.Sent->Take();
	Test.Press(A);
	TestEqual(TEXT("A does to an item what a double click does"), Test.Sent->Take(), TEXT("down up double up"));
	TestTrue(TEXT("at the mark"), Test.Cursor.GetPosition().Equals(Focus.GetMark()->GetCenter(), 1.0));
	Focus.Press(A, false);
	Test.Frame();
	TestTrue(TEXT("on the release, as a hold picks it up"), Test.Sent->Take().IsEmpty());
	Focus.Press(Right, false);
	Test.Frame();
	TestEqual(TEXT("a step before the release still presses first"), Test.Sent->Take(), TEXT("down up double up"));
	TestEqual(TEXT("then goes"), Test.At(), int64(103));
	Focus.Release(A);
	Focus.Release(Right);
	Test.Frame();
	TestTrue(TEXT("and once"), Test.Sent->Take().IsEmpty());
	Test.Press(EKeys::Gamepad_FaceButton_Left);
	TestEqual(TEXT("X is its menu"), Test.Sent->Take(), TEXT("right-down right-up"));
	Test.Press(EKeys::Gamepad_FaceButton_Top);
	TestEqual(TEXT("Y the window's own action"), Test.Window.MainPresses, 1);

	Test.Press(EKeys::Gamepad_RightTrigger);
	TestEqual(TEXT("RT is the next part of the window"), Test.At(), int64(201));
	Test.Press(Down);
	Test.Press(A);
	TestEqual(TEXT("where the window opens it with one click"), Test.Sent->Take(), TEXT("down up"));
	Test.Press(EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("LT comes back to the same item"), Test.At(), int64(103));
	Test.Press(EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("and round to the other's"), Test.At(), int64(202));

	TestFalse(TEXT("Start is the menu's"), Focus.Press(EKeys::Gamepad_Special_Right, false));
	Focus.ToggleCursor();
	Test.Follow();
	TestTrue(TEXT("L3 gives the free cursor"), !Focus.IsOn() && !Focus.GetMark() && Test.Cursor.IsOn());
	TestFalse(TEXT("whose presses are its own"), Focus.Press(A, false));
	Test.Cursor.PlaceAt(FVector2D(60.0, 100.0));
	Focus.ToggleCursor();
	Test.Follow();
	Test.Frame();
	TestEqual(TEXT("and stepping goes on from where it was left"), Test.At(), int64(105));

	Test.Press(Up);
	Test.Press(Up);
	Test.Sent->Take();
	Focus.Press(A, false);
	Test.Frame();
	TestTrue(TEXT("A holds the button over the list down"), Test.Cursor.IsPressed());
	Focus.ToggleCursor();
	Test.Follow();
	TestEqual(TEXT("and changing to the cursor lets it go"), Test.Sent->Take(), TEXT("down up"));
	TestTrue(TEXT("with its own release still the windows'"), !Test.Cursor.IsPressed() && Focus.Release(A));
	Test.Cursor.PlaceAt(FVector2D(60.0, 100.0));
	Focus.ToggleCursor();
	Test.Follow();
	Test.Frame();

	Focus.NoteStick(EKeys::Gamepad_LeftX, 1.0f);
	Test.Frame();
	TestEqual(TEXT("the stick steps as the D-pad"), Test.At(), int64(106));
	Test.Follow(false);
	TestFalse(TEXT("the mouse takes the windows back"), Focus.IsOn());
	Test.Follow();
	Test.Frame();
	Test.Frame();
	TestEqual(TEXT("a stick held since before steps nothing"), Test.At(), int64(106));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusArrivesTest, "Mattekar.Input.Gamepad.FocusWaitsForAWindowsPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusArrivesTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	FTestFocus Test;
	FAcGamepadFocus& Focus = Test.Focus;
	Test.SetOpen(false);
	Test.Cursor.PlaceAt(FVector2D(5.0, 5.0));
	Test.bOpen = true;
	Test.Follow();
	Focus.Press(Right, false);
	Focus.Release(Right);
	Test.Frame();
	TestTrue(TEXT("a window that just came shows no mark"), Focus.IsArriving() && !Focus.GetMark());
	Test.Place = Test.Place.ShiftBy(FVector2D(40.0, 0.0));
	Test.Frame();
	TestTrue(TEXT("nor while it still moves"), Focus.IsArriving() && !Focus.GetMark());
	TestTrue(TEXT("nor is the pointer there"), Test.Cursor.GetPosition().Equals(FVector2D(5.0, 5.0)));
	Test.Frame();
	TestFalse(TEXT("then it is there"), Focus.IsArriving());
	TestEqual(TEXT("and a step pressed meanwhile counts"), Test.At(), int64(102));

	Test.Menu = Test.Plate;
	Test.Frame();
	TestTrue(TEXT("so with a menu"), Focus.IsArriving() && !Focus.GetMark());
	Test.Frame();
	TestTrue(TEXT("in its place"), Test.IsOn(Test.Yes));
	Test.Menu.Reset();
	Test.Frame();
	TestEqual(TEXT("and what was under it needs no wait"), Test.At(), int64(102));

	Test.SetOpen(false);
	Test.bOpen = true;
	Test.Follow();
	for (int32 Each = 0; Each < 16; ++Each)
	{
		Test.Place = Test.Place.ShiftBy(FVector2D(1.0, 0.0));
		Test.Frame(0.05f);
	}
	TestTrue(TEXT("one that never rests is used all the same"), Focus.GetMark().IsSet());
	return true;
}

// Looting: a press is for the item that was under the mark when the button went down.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusSeenTest, "Mattekar.Input.Gamepad.FocusTakesWhatWasSeen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusSeenTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	FTestFocus Test;
	Test.bActs = true;
	Test.bNoClick = true;
	Test.bOnlyIfSeen = true;
	Test.Press(A);
	TestEqual(TEXT("A takes the item under the mark"), Test.Window.Acts, 1);
	Test.Focus.Press(A, false);
	Test.Window.ShowItems({102, 103, 104, 105, 106, 0});
	Test.Frame();
	Test.Focus.Release(A);
	Test.Frame();
	TestEqual(TEXT("not the one that took its place meanwhile"), Test.Window.Acts, 1);
	Test.Press(A);
	TestEqual(TEXT("which the next press takes"), Test.Window.Acts, 2);
	const int32 Steps = Test.Steps;
	Test.Focus.Press(Right, false);
	Test.Focus.Press(A, false);
	Test.Frame();
	Test.Focus.Release(A);
	Test.Focus.Release(Right);
	Test.Frame();
	TestEqual(TEXT("a press after a step is for where the step went"), Test.Window.Acts, 3);
	TestTrue(TEXT("and the window hears of the step"), Test.Steps > Steps);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusKeepsTest, "Mattekar.Input.Gamepad.FocusKeepsItsPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusKeepsTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	FTestFocus Test;
	Test.Press(Right);
	Test.Window.ShowItems({103, 101, 104, 105, 102, 106});
	Test.Frame();
	Test.Frame();
	TestEqual(TEXT("a list sorted anew keeps the mark on its item"), Test.At(), int64(102));
	Test.Window.ShowItems({103, 101, 104, 105, 106, 0});
	Test.Frame();
	Test.Frame();
	TestEqual(TEXT("an item gone leaves it on what took its place"), Test.At(), int64(106));
	Test.Press(Right);
	TestEqual(TEXT("an empty place is stepped over"), Test.At(), int64(202));
	Test.Press(Left);
	Test.Window.ShowItems({103, 101, 104, 105, 0, 0});
	Test.Frame();
	Test.Frame();
	TestEqual(TEXT("nor is one emptied under the mark kept"), Test.At(), int64(105));
	Test.Window.ShowItems({103, 101, 104, 105, 106, 0});
	Test.Press(Right);
	Test.Press(EKeys::Gamepad_RightTrigger);
	Test.SetOpen(false);
	TestTrue(TEXT("closed, the pad is the game's"), !Test.Focus.IsOn() && !Test.Focus.GetMark());
	Test.SetOpen(true);
	TestEqual(TEXT("opened again it is on the last item, not in a part only gone through"), Test.At(), int64(106));
	Test.Press(EKeys::Gamepad_RightTrigger);
	Test.Press(A);
	Test.SetOpen(false);
	Test.SetOpen(true);
	TestEqual(TEXT("and in that part once something in it was used"), Test.At(), int64(202));
	Test.Press(EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("and so is each of its parts"), Test.At(), int64(106));

	// Another pack: another place, and the first pack's kept.
	Test.ItemsKey = 2;
	Test.Window.ShowItems({301, 302, 303, 0, 0, 0});
	Test.Frame();
	Test.Frame();
	Test.Press(Right);
	TestTrue(TEXT("another pack is on an item of its own"), Test.At() > 300);
	Test.ItemsKey = 1;
	Test.Window.ShowItems({103, 101, 104, 105, 106, 0});
	Test.Frame();
	Test.Frame();
	TestEqual(TEXT("and back in the first it is on the first's"), Test.At(), int64(106));

	Test.Press(Up);
	Test.Press(Up);
	TestEqual(TEXT("over the items is the button"), Test.At(), int64(0));
	Test.Window.Button->SetEnabled(false);
	Test.Frame(0.1f);
	Test.Window.Button->SetEnabled(true);
	Test.Frame(0.1f);
	TestEqual(TEXT("off for a moment, it keeps the mark"), Test.At(), int64(0));
	Test.Window.Button->SetEnabled(false);
	for (int32 Each = 0; Each < 4; ++Each)
	{
		Test.Frame(0.1f);
	}
	const int64 Beside = Test.At();
	TestTrue(TEXT("off for good, it gives it to an item beside it"), Test.Window.Items.ContainsByPredicate(
		[Beside](const UAcUiItemSlot* Slot) { return Beside > 0 && Slot->GetPayload().Id == Beside; }));
	Test.Sent->Take();
	Test.Press(A);
	TestTrue(TEXT("where a press meant for the button does nothing"), Test.Sent->Take().IsEmpty());
	Test.Window.Button->SetEnabled(true);
	Test.Press(Down);
	TestEqual(TEXT("and stepping goes on from there"), Test.At(), int64(106));

	const TSharedRef<SButton> Use = SNew(SButton);
	const TSharedRef<SButton> Drop = SNew(SButton);
	const TSharedRef<SAcUiPlateButton> Off = SNew(SAcUiPlateButton);
	Off->SetEnabled(false);
	const TSharedRef<SWidget> Menu = SNew(SVerticalBox)
		+ SVerticalBox::Slot().FillHeight(1.0f)[Off]
		+ SVerticalBox::Slot().FillHeight(1.0f)[Use]
		+ SVerticalBox::Slot().FillHeight(1.0f)[Drop];
	const FAcUiSlateTestHost MenuHost(Menu, FVector2D(100.0, 60.0));
	MenuHost.Paint(FVector2D(100.0, 60.0));
	Test.Menu = Menu;
	Test.Frame();
	Test.Frame();
	const auto IsOver = [&Test](const TSharedRef<SWidget>& Button)
	{
		return Test.Focus.GetMark() && AcGamepadStops::FindRect(Button->GetTickSpaceGeometry()).IsInside(Test.Focus.GetMark()->GetCenter());
	};
	TestTrue(TEXT("an open menu has the pad, on the first entry that can be chosen"), IsOver(Use));
	Test.Press(Up);
	TestTrue(TEXT("one that is off is stopped on, to say why"), IsOver(Off));
	Test.Sent->Take();
	Test.Press(A);
	TestTrue(TEXT("and A does nothing there"), Test.Sent->Take().IsEmpty());
	TArray<FAcGamepadHint> Hints;
	Test.Focus.DescribeButtons(Test.Scene(), Hints);
	TestFalse(TEXT("nor says it does"), Hints.ContainsByPredicate([](const FAcGamepadHint& Hint) { return Hint.Key == A; }));
	Test.Press(Up);
	TestTrue(TEXT("round to its last"), IsOver(Drop));
	Test.Press(EKeys::Gamepad_FaceButton_Top);
	TestEqual(TEXT("and the window under it does nothing"), Test.Window.MainPresses, 0);
	const FKey RightStick = EKeys::Gamepad_RightThumbstick;
	Test.bOther = true;
	Test.Press(RightStick);
	TestEqual(TEXT("nor its other action"), Test.Window.OtherPresses, 0);
	Test.Press(RightStick);
	Test.Menu.Reset();
	Test.Frame();
	Test.Frame();
	TestEqual(TEXT("closed, the mark is back on the item"), Test.At(), int64(106));
	Test.Press(RightStick);
	TestTrue(TEXT("the right stick's press does it, and shows no details"),
		Test.Window.OtherPresses == 1 && !Test.Focus.ShowsDetail());
	Test.bOther = false;
	Test.Press(RightStick);
	TestTrue(TEXT("which it does where a window has none"), Test.Window.OtherPresses == 1 && Test.Focus.ShowsDetail());
	Test.Press(RightStick);

	const auto FindLabel = [&Hints](const FKey& Key)
	{
		const FAcGamepadHint* Hint = Hints.FindByPredicate([&Key](const FAcGamepadHint& Each) { return Each.Key == Key; });
		return Hint ? Hint->Label.ToString() : FString();
	};
	FAcGamepadFocus::FScene Scene = Test.Scene();
	Hints.Reset();
	Test.Focus.DescribeButtons(Scene, Hints);
	TestEqual(TEXT("B closes the window"), FindLabel(EKeys::Gamepad_FaceButton_Right), FString(TEXT("Close")));
	TestEqual(TEXT("and View leaves it"), FindLabel(EKeys::Gamepad_Special_Left), FString(TEXT("Back to Game")));
	Scene.bCancelsFirst = true;
	Scene.bAimsAtWorld = true;
	Hints.Reset();
	Test.Focus.DescribeButtons(Scene, Hints);
	TestEqual(TEXT("while an item waits for its target B says it ends that"), FindLabel(EKeys::Gamepad_FaceButton_Right),
		FString(TEXT("Cancel")));
	TestEqual(TEXT("and View that the target can be chosen in the world"), FindLabel(EKeys::Gamepad_Special_Left),
		FString(TEXT("Choose in the World")));

	Test.Press(A);
	Test.SetOpen(false);
	Test.bBag = true;
	Test.SetOpen(true);
	TestEqual(TEXT("a window that brings another along keeps the mark"), Test.At(), int64(106));
	Test.bBag = false;
	Test.Frame();
	Test.Follow();
	Test.BagOpensOn = TEXT("Test");
	Test.bBag = true;
	Test.Follow();
	Test.Frame();
	Test.Frame();
	TestEqual(TEXT("and one that is filled from it leaves the mark there"), Test.At(), int64(106));

	const auto IsInBag = [&Test]()
	{
		return Test.Focus.GetMark() && AcGamepadStops::FindRect(Test.Bag->GetTickSpaceGeometry()).IsInside(Test.Focus.GetMark()->GetCenter()) && Test.Focus.GetMark()->Min.X >= 160.0;
	};
	Test.SetOpen(false);
	Test.bBag = false;
	Test.BagOpensOn = NAME_None;
	Test.OpensOn = TEXT("Bag");
	Test.SetOpen(true);
	TestEqual(TEXT("filled from one that isn't there, it has the mark itself"), Test.At(), int64(106));
	Test.bBag = true;
	Test.Follow();
	Test.Frame();
	Test.Frame();
	TestTrue(TEXT("until that one comes along, a frame later"), IsInBag());
	Test.Press(Left);
	Test.Press(Down);
	TestTrue(TEXT("stepped back to its items"), Test.At() > 100);
	Test.bBag = false;
	Test.Follow();
	Test.Frame();
	Test.bBag = true;
	Test.Follow();
	Test.Frame();
	Test.Frame();
	TestFalse(TEXT("where the mark stays when the other is opened again"), IsInBag());
	Test.Window.ShowItems({0, 0, 0, 0, 0, 0});
	Test.Frame(0.1f);
	TestFalse(TEXT("emptied for a moment, it waits"), IsInBag());
	for (int32 Each = 0; Each < 4; ++Each)
	{
		Test.Frame(0.1f);
	}
	Test.Frame();
	TestTrue(TEXT("emptied, the mark goes where more comes from"), IsInBag());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusHeldTest, "Mattekar.Input.Gamepad.FocusHeldAndLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusHeldTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	const FKey Y = EKeys::Gamepad_FaceButton_Top;
	FTestFocus Test;
	FAcGamepadFocus& Focus = Test.Focus;
	Test.bMainHeld = true;
	Test.Press(Y);
	TestEqual(TEXT("a light press doesn't do what takes something away"), Test.Window.MainPresses, 0);
	Focus.Press(Y, false);
	Test.Frame(5.0f);
	TestEqual(TEXT("nor does one long frame"), Test.Window.MainPresses, 0);
	Test.Frame(0.1f);
	TestTrue(TEXT("a ring fills"), Focus.GetMainHeld() > 0.2f && Focus.GetMainHeld() < 0.9f);
	Focus.Release(Y);
	Test.Frame();
	TestEqual(TEXT("and is empty when it is let go"), Focus.GetMainHeld(), 0.0f);
	Focus.Press(Y, false);
	for (int32 Each = 0; Each < 20; ++Each)
	{
		Test.Frame(0.1f);
	}
	TestEqual(TEXT("held until it is full, it is done once"), Test.Window.MainPresses, 1);
	Focus.Release(Y);

	Test.bActs = true;
	Test.Sent->Take();
	Focus.Press(A, false);
	Test.Frame();
	Test.bActs = false;
	Focus.Release(A);
	Test.Frame();
	TestEqual(TEXT("a release does what the button meant when it went down"), Test.Window.Acts, 1);
	TestEqual(TEXT("after one click"), Test.Sent->Take(), TEXT("down up"));
	Test.bActs = true;
	Test.bNoClick = true;
	Test.Press(A);
	TestTrue(TEXT("or with none, where the item must not hear of it"), Test.Window.Acts == 2 && Test.Sent->Take().IsEmpty());
	Focus.Press(A, false);
	for (int32 Each = 0; Each < 10; ++Each)
	{
		Test.Frame(0.1f);
	}
	Focus.Release(A);
	Test.Frame();
	Test.Press(EKeys::Gamepad_FaceButton_Left);
	TestTrue(TEXT("held it is not picked up, nor has it a menu"), Test.Window.Acts == 4 && Test.Sent->Take().IsEmpty());
	Test.bActs = false;
	Test.bNoClick = false;
	Test.Press(EKeys::Gamepad_FaceButton_Left);
	TestFalse(TEXT("X right clicks an item"), Test.Sent->Take().IsEmpty());
	Test.bNoMenu = true;
	Test.Press(EKeys::Gamepad_FaceButton_Left);
	TestTrue(TEXT("but not one with no menu, which would send the click on into the world"), Test.Sent->Take().IsEmpty());
	Test.bNoMenu = false;
	Focus.Press(A, false);
	Test.Frame();
	Test.Window.ShowItems({107, 102, 103, 104, 105, 106});
	for (int32 Each = 0; Each < 6; ++Each)
	{
		Test.Frame(0.1f);
	}
	Focus.Release(A);
	Test.Frame();
	TestTrue(TEXT("and nothing to an item that came under it, however long it is held"), Test.At() != 101 && Test.Sent->Take().IsEmpty());

	Test.Press(Down);
	Test.Press(Down);
	TestEqual(TEXT("a line of controls is one stop"), Test.At(), LineId);
	Test.Press(Right);
	Test.Press(Right);
	Test.Press(Left);
	TestEqual(TEXT("left and right are its amount"), Test.Window.LineAmount, 2);
	Test.Press(EKeys::Gamepad_RightShoulder);
	TestEqual(TEXT("the shoulder buttons ten of it"), Test.Window.LineAmount, 12);
	Test.Press(A);
	TestTrue(TEXT("and A is the line's own"), Test.Window.LinePresses == 1 && Test.Sent->Take().IsEmpty());
	Test.Press(Up);
	TestTrue(TEXT("up and down still leave it"), Test.At() > 100 && Test.At() < LineId);

	FTestFocus Two;
	Two.bBag = true;
	Two.Follow();
	Two.Frame();
	Two.Press(EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("LT goes to the other window"), Two.At(), int64(0));
	Two.Press(EKeys::Gamepad_LeftTrigger);
	TestEqual(TEXT("and into this one where it opens, not at its last part"), Two.At(), int64(101));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusQuestionTest, "Mattekar.Input.Gamepad.FocusAnswersTheGame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusQuestionTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	FTestFocus Test;
	FAcGamepadFocus& Focus = Test.Focus;
	const auto Wait = [&Test](float Seconds)
	{
		Test.Ask(Seconds);
		Test.Frame();
	};
	Test.Press(Right);
	const int64 Before = Test.At();
	Test.Sent->Take();
	Focus.Press(Right, false);
	Test.Frame();
	Test.Asked = 1;
	Test.Follow();
	Test.Frame();
	Test.Frame();
	TestTrue(TEXT("a question takes the mark to the answer that changes nothing"), Test.IsOn(Test.No));
	Test.Frame(1.0f);
	TestTrue(TEXT("where a direction still held for the window does not move it"), Test.IsOn(Test.No));
	Focus.Release(Right);
	Test.Press(Left);
	TestTrue(TEXT("it steps to the other"), Test.IsOn(Test.Yes));
	Test.Press(A);
	TestTrue(TEXT("a press meant for the window is no answer"), Test.Sent->Take().IsEmpty() && Focus.IsQuestionFresh());
	TestTrue(TEXT("nor is B"), Focus.DeclineQuestion() && Test.Declined == 0);
	Wait(0.6f);
	Test.Press(A);
	TestEqual(TEXT("a moment later it answers"), Test.Sent->Take(), TEXT("down up"));
	TestTrue(TEXT("and so does B"), Focus.DeclineQuestion() && Test.Declined == 1);
	Test.Asked = 2;
	Wait(0.016f);
	TestTrue(TEXT("the next one starts over"), Test.IsOn(Test.No) && Focus.IsQuestionFresh());
	// The window's companion, as the Inventory with a vendor.
	Test.bBag = true;
	Test.Follow();
	Test.Asked.Reset();
	Wait(0.016f);
	Test.Frame(1.0f);
	Test.Frame();
	TestTrue(TEXT("with none left the mark is where it was"), Test.At() > Before && !Focus.DeclineQuestion());
	TestEqual(TEXT("in a window that comes back over the one that asked"), Test.Raises, 1);

	Focus.ToggleCursor();
	Test.Follow();
	TestFalse(TEXT("the free cursor"), Focus.IsOn());
	Test.Asked = 3;
	Test.Follow();
	TestTrue(TEXT("leaves a question to the mark"), Focus.IsOn());
	Test.Asked.Reset();
	Test.Follow();
	TestFalse(TEXT("and is back after it"), Focus.IsOn());

	Test.Cursor.Dismiss();
	Test.Asked = 4;
	Test.Follow();
	TestFalse(TEXT("a question does not take the pad from the game"), Focus.IsOn());
	Test.SetOpen(false);
	Test.Cursor.Toggle();
	Test.Follow();
	Test.Frame();
	Test.Frame();
	TestTrue(TEXT("the player goes to it, with no window open too"), Focus.IsOn() && Test.IsOn(Test.No));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusRowTest, "Mattekar.Input.Gamepad.FocusRowActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusRowTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	FTestFocus Test;
	FTestWindow& Window = Test.Window;
	Window.Row->SetColumns({FAcUiListColumn()});
	Window.Root->AddSlot().Position(FVector2D(0.0, 180.0)).Size(FVector2D(120.0, 24.0))[Window.Row->TakeWidget()];
	Test.Frame();
	for (int32 Step = 0; Step < 3; ++Step)
	{
		Test.Press(Down);
	}
	const TOptional<FBox2D> Mark = Test.Focus.GetMark();
	if (!TestTrue(TEXT("the mark is on the row"), Mark && Mark->GetCenter().Y > 180.0))
	{
		return false;
	}
	Test.Sent->Take();
	Test.Press(A);
	TestTrue(TEXT("A selects it and does what the window says"), Test.Sent->Take() == TEXT("down up") && Window.Acts == 1);
	Test.Press(EKeys::Gamepad_FaceButton_Left);
	TestTrue(TEXT("X opens its menu, no right click"), Test.Sent->Take().IsEmpty() && Window.Menus == 1);
	Test.Press(EKeys::Gamepad_FaceButton_Top);
	TestTrue(TEXT("Y does its own main action, not the window's"), Window.RowMains == 1 && Window.MainPresses == 0);
	TArray<FAcGamepadHint> Hints;
	Test.Focus.DescribeButtons(Test.Scene(), Hints);
	const auto Says = [&Hints](const FKey& Key, const TCHAR* Words)
	{
		return Hints.ContainsByPredicate([&Key, Words](const FAcGamepadHint& Hint) { return Hint.Key == Key && Hint.Label.ToString() == Words; });
	};
	TestTrue(TEXT("and the button line says so"), Says(A, TEXT("Put")) && Says(EKeys::Gamepad_FaceButton_Top, TEXT("Cast")));

	Window.Row->SetVisibility(ESlateVisibility::Collapsed);
	Test.Press(A);
	Test.Press(EKeys::Gamepad_FaceButton_Left);
	TestTrue(TEXT("a row that is gone takes no press, before the mark has left it"),
		Window.Acts == 1 && Window.Menus == 1 && Test.Sent->Take().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadVendorTest, "Mattekar.UI.Vendor.GamepadButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadVendorTest::RunTest(const FString&)
{
	using namespace AcVendorWidgetTests;
	constexpr int64 SwordIid = 0x80000500;
	FVendorWindow Shop;
	if (!Shop.Open(*this))
	{
		return false;
	}
	PublishVendorSelling(*Shop.Domain, 3, {MakeSellCandidate(SwordIid, 350, TEXT("Sword"), 40, 1, 40)}, 100000);
	const auto Describe = [&Shop]()
	{
		FAcGamepadWindow Offer;
		Shop.Vendor->DescribeForGamepad(Offer);
		return Offer;
	};
	const auto CountOf = [&Shop](int64 Iid)
	{
		const TArray<FAcUiVendorStageEntry> Stage = Shop.Model().GetVendorStage();
		const FAcUiVendorStageEntry* Entry = Stage.FindByPredicate([Iid](const FAcUiVendorStageEntry& Each) { return Each.Iid == Iid; });
		return Entry ? Entry->Quantity : 0;
	};
	constexpr int64 StoneIid = 0x80000501;
	constexpr int64 NoteIid = 0x80000502;
	Publish(Shop.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(SwordIid, TEXT("Sword"), PackIid, 0),
		MakeItem(StoneIid, TEXT("Mana Stone"), PackIid, 1), MakeItem(NoteIid, TEXT("Note"), PackIid, 2)});
	FAcUiVendorItem Stone = MakeSellCandidate(StoneIid, 2436, TEXT("Mana Stone"), 30, 1, 30);
	Stone.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_REJECTED_MAGIC;
	PublishVendorSelling(*Shop.Domain, 3, {MakeSellCandidate(SwordIid, 350, TEXT("Sword"), 40, 1, 40), Stone}, 100000);
	const auto PressOf = [&Shop](int64 Iid)
	{
		FAcGamepadWindow Packs;
		Shop.Inventory->DescribeForGamepad(Packs);
		UAcUiItemSlot* const Place = NewObject<UAcUiItemSlot>(Shop.Inventory);
		FAcUiPayload Payload;
		Payload.Id = Iid;
		Place->SetPayload(Payload);
		return Packs.ItemPress(*Place);
	};
	TestEqual(TEXT("A sells the player's sword"), PressOf(SwordIid).Label.ToString(), TEXT("Sell"));
	TestEqual(TEXT("and what the vendor has said nothing of"), PressOf(NoteIid).Label.ToString(), TEXT("Sell"));
	const FAcGamepadWindow::FItemPress Refused = PressOf(StoneIid);
	TestTrue(TEXT("no Sell for what it won't buy"), Refused.Label.IsEmpty() && Refused.Act);
	Refused.Act();
	TestEqual(TEXT("whose press says why"), Shop.Footer(), FString(TEXT("This vendor doesn't buy magical items.")));
	const UAcUiListRow* Potions = Shop.Find<UAcUiListRow>(TEXT("VendorStockRow0"));
	FAcGamepadWindow Offer = Describe();
	if (!TestTrue(TEXT("a goods row adds"), Potions && Offer.RowPress && Offer.RowPress(*Potions).Add))
	{
		return false;
	}
	TestFalse(TEXT("nothing to buy yet"), static_cast<bool>(Offer.Main));
	const TFunction<void(int32)> Add = Offer.RowPress(*Potions).Add;
	Add(1);
	Add(1);
	TestEqual(TEXT("one more each time"), CountOf(PotionIid), int64(2));
	Add(10);
	TestEqual(TEXT("by tens, to a round number"), CountOf(PotionIid), int64(10));
	Add(100);
	TestEqual(TEXT("and no more than the vendor has"), CountOf(PotionIid), int64(20));

	Offer = Describe();
	TestTrue(TEXT("Y buys, at a press"), Offer.Main && Offer.MainLabel.ToString() == TEXT("Buy") && !Offer.bMainHeld);
	if (TestTrue(TEXT("the purchase is a line with an amount"), Offer.Lines.Num() == 1 && Offer.Lines[0].Step))
	{
		Offer.Lines[0].Step(-5);
		TestEqual(TEXT("which its steps change"), CountOf(PotionIid), int64(15));
	}
	TestTrue(TEXT("the player's sword is put on the sell list"), Shop.StageSale(SwordIid));
	Offer = Describe();
	TestTrue(TEXT("with a sale in it Y is held"), Offer.Main && Offer.bMainHeld);
	TestTrue(TEXT("a sale has no amount to change"), Offer.Lines.Num() == 2 && !Offer.Lines[0].Step);
	Offer.Lines[1].Press();
	TestEqual(TEXT("A takes a line off"), CountOf(PotionIid), int64(0));
	Offer = Describe();
	Offer.Main();
	TestTrue(TEXT("and Y sends the sale"), Shop.Sent.Num() == 1 && Shop.Sent[0].Action == AC_INVENTORY_ACTION_VENDOR_COMMIT);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadVendorLinesTest, "Mattekar.UI.Vendor.GamepadLinesKeepUp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadVendorLinesTest::RunTest(const FString&)
{
	using namespace AcVendorWidgetTests;
	FVendorWindow Shop;
	if (!Shop.Open(*this))
	{
		return false;
	}
	PublishVendorSelling(*Shop.Domain, 3, {}, 100000);
	const auto Add = [&Shop](const TCHAR* Row)
	{
		// What the mark holds for the length of a press.
		FAcGamepadWindow Offer;
		Shop.Vendor->DescribeForGamepad(Offer);
		Offer.RowPress(*Shop.Find<UAcUiListRow>(Row)).Add(1);
		return Offer;
	};
	const auto Shows = [](const FAcGamepadWindow::FLine& Line, const TCHAR* Text)
	{
		TArray<TSharedRef<SWidget>> Rest = {Line.Root.ToSharedRef()};
		while (!Rest.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Rest.Pop();
			if (Widget->GetType() == TEXT("STextBlock") && StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString() == Text)
			{
				return true;
			}
			FChildren* const Children = Widget->GetChildren();
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				Rest.Add(Children->GetChildAt(Index));
			}
		}
		return false;
	};
	Add(TEXT("VendorStockRow0"));
	const FAcGamepadWindow One = Add(TEXT("VendorStockRow1"));
	if (!TestTrue(TEXT("a line, with its price"), One.Lines.Num() == 1 && One.Lines[0].Root && Shows(One.Lines[0], TEXT("150"))))
	{
		return false;
	}
	One.Lines[0].Step(1);
	TestTrue(TEXT("its price follows its amount after another line came"), Shows(One.Lines[0], TEXT("300")));

	FAcGamepadWindow Two;
	Shop.Vendor->DescribeForGamepad(Two);
	if (!TestEqual(TEXT("two lines"), Two.Lines.Num(), 2))
	{
		return false;
	}
	Two.Lines[0].Press();
	TestTrue(TEXT("the line that moved up shows its own price"), Shows(Two.Lines[0], TEXT("400")));
	Two.Lines[0].Step(1);
	TestTrue(TEXT("and keeps up"), Shows(Two.Lines[0], TEXT("800")));

	const UAcUiStepper* Amount = Shop.Find<UAcUiStepper>(TEXT("VendorStagedQty0"));
	const UWidget* Buttons[] = {Amount->GetDecreaseButton(), Amount->GetIncreaseButton(), Shop.Find<UAcUiButton>(TEXT("VendorStagedRemove0"))};
	const auto AreAll = [&Buttons](ESlateVisibility Wanted)
	{
		return !Algo::AnyOf(Buttons, [Wanted](const UWidget* Each) { return !Each || Each->GetVisibility() != Wanted; });
	};
	TestTrue(TEXT("the mouse has the line's buttons"), AreAll(ESlateVisibility::Visible));
	FAcVendorWidgetTestAccess::ShowLineButtons(*Shop.Vendor, false);
	TestTrue(TEXT("stepped to as one, their room stays"), AreAll(ESlateVisibility::Hidden));
	Shop.Tick();
	TestTrue(TEXT("and they are back with no pad stepping"), AreAll(ESlateVisibility::Visible));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLootWindowsTest, "Mattekar.UI.ExternalContainer.GamepadButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLootWindowsTest::RunTest(const FString&)
{
	using namespace AcGamepadFocusTests;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Loot;
	if (!Loot.Open(*this, true))
	{
		return false;
	}
	constexpr int64 SackIid = 0x80000300;
	constexpr int64 AppleIid = 0x80000400;
	constexpr int64 CapIid = 0x80000401;
	FAcUiInventoryItem Sack = MakeItem(SackIid, TEXT("Sack"), PlayerIid, 0, true);
	Sack.ItemCapacity = 24;
	FAcUiInventoryItem Cap = MakeItem(CapIid, TEXT("Cap"), PlayerIid, 0);
	Cap.bWielded = true;
	PublishInventory(Loot.Model(), 20, {Sack, MakeItem(AppleIid, TEXT("Apple"), PlayerIid, 0), Cap});
	PublishContainer(Loot.Model(), 30, ThreeCoins());

	UAcUiItemSlot* Place = NewObject<UAcUiItemSlot>(Loot.Container);
	const auto Label = [Place](const FAcGamepadWindow& Offer, int64 Iid)
	{
		FAcUiPayload Payload;
		Payload.Id = Iid;
		Place->SetPayload(Payload);
		return Offer.ItemPress ? Offer.ItemPress(*Place).Label.ToString() : FString();
	};
	FAcGamepadWindow Chest;
	Loot.Container->DescribeForGamepad(Chest);
	TestEqual(TEXT("A takes loot"), Label(Chest, CoinIid), FString(TEXT("Take")));
	TestEqual(TEXT("and opens the chest itself"), Label(Chest, RootIid), FString(TEXT("Open")));
	FAcGamepadWindow Pack;
	Loot.Inventory->DescribeForGamepad(Pack);
	TestEqual(TEXT("beside an open chest A stores"), Label(Pack, AppleIid), FString(TEXT("Store")));
	TestEqual(TEXT("and takes off what is worn"), Label(Pack, CapIid), FString(TEXT("Take Off")));
	if (TestTrue(TEXT("its shoulder buttons are the packs'"), Pack.Shoulder && Pack.Panes.IsValidIndex(1)))
	{
		const int64 Main = Pack.Panes[1].Key;
		Pack.Shoulder(1);
		FAcGamepadWindow Next;
		Loot.Inventory->DescribeForGamepad(Next);
		TestEqual(TEXT("which step to the next pack"), Next.Panes[1].Key, SackIid);
		Next.Shoulder(1);
		Loot.Inventory->DescribeForGamepad(Next);
		TestEqual(TEXT("and round to the first"), Next.Panes[1].Key, Main);
	}

	if (TestTrue(TEXT("Y takes it all"), Chest.Main && Chest.MainLabel.ToString() == TEXT("Loot All")))
	{
		Chest.Main();
		TestEqual(TEXT("one at a time, as the button does"), Loot.Sent.Num(), 1);
		Loot.Inventory->DescribeForGamepad(Pack);
		TestEqual(TEXT("while it runs A still means what it did"), Label(Pack, AppleIid), FString(TEXT("Store")));
		const TFunction<void()> Store = Pack.ItemPress(*Place).Act;
		if (TestTrue(TEXT("straight to the chest"), static_cast<bool>(Store)))
		{
			Store();
			TestEqual(TEXT("which takes nothing now, and nothing is used or worn instead"), Loot.Sent.Num(), 1);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
