#include "AcActionBar.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBarDomain.h"
#include "AcBridgeInput.h"
#include "AcHudLayoutTestViewport.h"
#include "AcMagicModel.h"
#include "AcShellGamepadTestLayer.h"
#include "AcUiModelTestAccess.h"
#include "AcUiWindowManager.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// #10473: the empty spell bar's tip shows while no tab holds a spell and the character knows one, names the player's
// own key, and takes no pointer from the cells a spell is dropped on.

namespace AcActionBarSpellTipTests
{
	/** The spell bar with eight tabs, one spell on tab FilledTab (none: INDEX_NONE). */
	FAcUiActionBarState MakeBar(int32 FilledTab)
	{
		FAcUiActionBarState Bar;
		Bar.bValid = true;
		Bar.bSpellsValid = true;
		Bar.bCombatValid = true;
		Bar.Presentation = EAcUiActionBarPresentation::Spell;
		Bar.ActiveTab = 0;
		Bar.Tabs.SetNum(8);
		if (Bar.Tabs.IsValidIndex(FilledTab))
		{
			FAcUiActionBarSpell& Spell = Bar.Tabs[FilledTab].Spells.AddDefaulted_GetRef();
			Spell.SpellId = 1;
			Spell.Name = TEXT("Strength Self I");
			Bar.Tabs[FilledTab].SourceCount = 1;
		}
		return Bar;
	}

	UAcActionBarWidget* MakeWidget(UWorld* World, UAcActionBarDomain& Domain)
	{
		UAcActionBarWidget* const Widget = CreateWidget<UAcActionBarWidget>(World, UAcActionBarWidget::StaticClass());
		if (Widget)
		{
			Widget->SetActionBarDomain(&Domain);
			Widget->TakeWidget();
		}
		return Widget;
	}

	void Show(UAcActionBarDomain& Domain, UAcActionBarWidget& Widget, const FAcUiActionBarState& Bar)
	{
		Domain.BindForTesting(&Widget, &Bar);
		Widget.RefreshSplitView();
	}

	/** What the tip says; empty while it is hidden. */
	FString ReadTip(const UAcActionBarWidget& Widget)
	{
		const UWidget* const Tip = Widget.WidgetTree->FindWidget(TEXT("ActionBarSpellTip"));
		const UTextBlock* const Text = Cast<UTextBlock>(Widget.WidgetTree->FindWidget(TEXT("ActionBarSpellTipText")));
		return Tip && Text && Tip->GetVisibility() == ESlateVisibility::HitTestInvisible ? Text->GetText().ToString()
			: FString();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSpellTipTest, "Mattekar.UI.ActionBar.SpellTip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSpellTipTest::RunTest(const FString&)
{
	using namespace AcActionBarSpellTipTests;
	FHudLayoutTestViewport Viewport;
	UAcActionBarDomain* const Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcActionBarWidget* const Widget = MakeWidget(Viewport.World, *Domain);
	if (!TestNotNull(TEXT("the bar"), Widget))
	{
		return false;
	}
	const FAcUiActionBarState Empty = MakeBar(INDEX_NONE);
	const FAcUiActionBarState SecondTab = MakeBar(1);
	ON_SCOPE_EXIT
	{
		Domain->BindForTesting(nullptr, nullptr);
		static_cast<UWidget*>(Widget)->ReleaseSlateResources(true);
	};
	const FText Key = FText::FromString(TEXT("P"));
	const FString Sentence = TEXT("Press P to open your spellbook, then drag spells here.");

	Show(*Domain, *Widget, Empty);
	TestEqual(TEXT("no known spells: no tip"), ReadTip(*Widget), FString());
	Widget->ForceLayoutPrepass();
	const FVector2D Size = Widget->GetDesiredSize();
	Widget->SetSpellTip(true, Key);
	TestEqual(TEXT("an empty bar and a known spell"), ReadTip(*Widget), Sentence);
	Widget->ForceLayoutPrepass();
	TestEqual(TEXT("the bar keeps its size"), Widget->GetDesiredSize(), Size);

	Show(*Domain, *Widget, SecondTab);
	TestEqual(TEXT("a spell on another tab ends it"), ReadTip(*Widget), FString());
	Show(*Domain, *Widget, Empty);
	TestEqual(TEXT("emptied again, it is back"), ReadTip(*Widget), Sentence);

	Widget->SetSpellTip(true, FText::FromString(TEXT("F6")));
	TestEqual(TEXT("the player's own key"), ReadTip(*Widget),
		FString(TEXT("Press F6 to open your spellbook, then drag spells here.")));
	Widget->SetSpellTip(true, FText::GetEmpty());
	TestEqual(TEXT("without one, the menu bar"), ReadTip(*Widget),
		FString(TEXT("Open your spellbook from the menu bar and drag spells here.")));

	Widget->SetSpellTip(true, Key);
	Widget->PreviewGridForTooling(FIntPoint(1, 5), true);
	TestEqual(TEXT("a narrow bar says it short"), ReadTip(*Widget), FString(TEXT("Press P")));
	Widget->ClearGridPreview();
	TestEqual(TEXT("and in full again"), ReadTip(*Widget), Sentence);

	Widget->SetSpellTip(false, Key);
	TestEqual(TEXT("Original View, or no known spell: gone"), ReadTip(*Widget), FString());
	return true;
}

// The domain asks for the tip once the character knows a spell, with the key bound to the spellbook now.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSpellTipSourceTest, "Mattekar.UI.ActionBar.SpellTipSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSpellTipSourceTest::RunTest(const FString&)
{
	using namespace AcActionBarSpellTipTests;
	FHudLayoutTestViewport Viewport;
	UAcActionBarDomain* const Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcActionBarWidget* const Widget = MakeWidget(Viewport.World, *Domain);
	if (!TestNotNull(TEXT("the bar"), Widget))
	{
		return false;
	}
	const FAcUiActionBarState Empty = MakeBar(INDEX_NONE);
	ON_SCOPE_EXIT
	{
		Domain->SetInputForTesting(nullptr);
		Domain->BindForTesting(nullptr, nullptr);
		static_cast<UWidget*>(Widget)->ReleaseSlateResources(true);
	};
	Show(*Domain, *Widget, Empty);

	UAcBridgeInput* const Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	FAcInputChord* const Spellbook = Bindings.FindMutable(TEXT("ui.magic"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	if (!TestNotNull(TEXT("the spellbook's binding"), Spellbook))
	{
		return false;
	}
	*Spellbook = FAcInputChord();
	Spellbook->Key = EKeys::F6;
	Input->ApplyCommittedBindings(Bindings);
	Domain->SetInputForTesting(Input);
	Domain->RefreshHotkeyLabels();

	UAcMagicModel* const Magic = NewObject<UAcMagicModel>(GetTransientPackage());
	Domain->RefreshSpellTip(nullptr);
	TestEqual(TEXT("no spellbook read yet: no tip"), ReadTip(*Widget), FString());
	FAcUiModelTestAccess::SetMagic(*Magic, {});
	Domain->RefreshSpellTip(Magic);
	TestEqual(TEXT("an empty spellbook: no tip"), ReadTip(*Widget), FString());
	FAcMagicSpellValue Spell;
	Spell.SpellId = 1;
	FAcUiModelTestAccess::SetMagic(*Magic, {Spell});
	Domain->RefreshSpellTip(Magic);
	TestEqual(TEXT("only a spell not learned: no tip"), ReadTip(*Widget), FString());
	Spell.bLearned = true;
	FAcUiModelTestAccess::SetMagic(*Magic, {Spell});
	Domain->RefreshSpellTip(Magic);
	TestEqual(TEXT("a known spell: the tip, with the bound key"), ReadTip(*Widget),
		FString(TEXT("Press F6 to open your spellbook, then drag spells here.")));

	// #10638: with a gamepad in use it names the pad's way, and the key again with the keyboard.
	using namespace AcShellGamepadTests;
	const FScopedPad Pad(true);
	FTestLayer Layer;
	const auto Read = [&](EAcInputDevice Device)
	{
		Layer.Device = Device;
		Layer.Frame();
		Input->ApplyCommittedBindings(Bindings);
		Domain->RefreshHotkeyLabels();
		Domain->RefreshSpellTip(Magic);
		return ReadTip(*Widget);
	};
	const FString Wheel = TEXT("Hold View and choose Magic, then press A on a spell.");
	TestEqual(TEXT("the pad: the wheel of windows"), Read(EAcInputDevice::Gamepad), Wheel);
	TestEqual(TEXT("the keyboard: its key"), Read(EAcInputDevice::MouseKeyboard),
		FString(TEXT("Press F6 to open your spellbook, then drag spells here.")));
	TestEqual(TEXT("the pad again"), Read(EAcInputDevice::Gamepad), Wheel);
	Widget->PreviewGridForTooling(FIntPoint(1, 5), true);
	TestEqual(TEXT("a narrow bar says it short"), ReadTip(*Widget), FString(TEXT("Hold View")));
	Widget->ClearGridPreview();
	Bindings.FindMutable(TEXT("ui.magic"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key =
		EKeys::Gamepad_LeftThumbstick;
	TestEqual(TEXT("a button of the player's own for the spellbook"), Read(EAcInputDevice::Gamepad),
		FString(TEXT("Press LS to open your spellbook, then A on a spell.")));
	return true;
}

// The tip stands in the middle of the cells on one line, and is there again after the bar was too narrow for one line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSpellTipPlaceTest, "Mattekar.UI.ActionBar.SpellTipPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSpellTipPlaceTest::RunTest(const FString&)
{
	using namespace AcActionBarSpellTipTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the tip's place is skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* const Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarDomain* const Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcActionBarWidget* const Widget = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("the bar"), Widget))
	{
		return false;
	}
	Widget->SetActionBarDomain(Domain);
	Manager->Present(Widget);
	const FAcUiActionBarState Empty = MakeBar(INDEX_NONE);
	ON_SCOPE_EXIT
	{
		Domain->BindForTesting(nullptr, nullptr);
		Widget->RemoveFromParent();
	};
	Show(*Domain, *Widget, Empty);
	Widget->SetSpellTip(true, FText::FromString(TEXT("P")));
	const auto Paint = [&Viewport]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	const auto FindPlace = [Widget](const TCHAR* Name)
	{
		const FGeometry& Geometry = Widget->WidgetTree->FindWidget(Name)->GetCachedGeometry();
		return FBox2D(FVector2D(Geometry.GetAbsolutePosition()),
			FVector2D(Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize()));
	};
	Paint();
	const FBox2D Cells = FindPlace(TEXT("ActionBarSpellTip"));
	const FBox2D Plate = FindPlace(TEXT("ActionBarSpellTipPlate"));
	TestTrue(FString::Printf(TEXT("in the middle of the cells (%s in %s)"), *Plate.ToString(), *Cells.ToString()),
		Plate.GetArea() > 0.0 && Plate.GetCenter().Equals(Cells.GetCenter(), 1.0));
	TestTrue(TEXT("on one line"), Plate.GetSize().Y < 0.6 * Cells.GetSize().Y);
	Widget->SetSpellTip(true, FText::FromString(TEXT("View")), UAcActionBarWidget::ESpellbookWay::PadWheel);
	Paint();
	TestTrue(TEXT("a gamepad's words too"), FindPlace(TEXT("ActionBarSpellTipPlate")).GetSize().Y < 0.6 * Cells.GetSize().Y);
	Widget->SetSpellTip(true, FText::FromString(TEXT("P")));
	Widget->PreviewGridForTooling(FIntPoint(1, 5), true);
	Paint();
	Widget->ClearGridPreview();
	Paint();
	const FBox2D Again = FindPlace(TEXT("ActionBarSpellTipPlate"));
	TestTrue(FString::Printf(TEXT("and back there after a narrow bar (%s)"), *Again.ToString()),
		Again.Min.Equals(Plate.Min, 1.0) && Again.Max.Equals(Plate.Max, 1.0));
	return true;
}

#endif
