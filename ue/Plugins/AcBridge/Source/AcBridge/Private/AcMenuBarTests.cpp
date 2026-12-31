#include "AcMenuBarDomain.h"
#include "AcMenuBarWidget.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcEditHudDomain.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcPresentationFrame.h"
#include "AcInputActionCatalog.h"
#include "AcUiHudZones.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/Texture2D.h"
#include "Misc/App.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// ADR 0046 P4-7 (#2225): the HUD's menu bar. Its row and zone, a click running its panel's own toggle
// (through a window manager hook, as AcUiPanels::Control does), the gate disabling it, the key hints
// following the committed bindings, and the unspent-credits count in Character's tooltip.

struct FAcMenuBarTestAccess
{
	/** Attach Widget to Domain, reading and toggling through the test's fakes (no bridge in a test). */
	static void Attach(UAcMenuBarDomain& Domain, UAcMenuBarWidget& Widget, TFunction<bool(FAcMenuBarReading&)> Read,
		TFunction<bool(FName, FAcUiControlOutcome&)> Toggle)
	{
		Domain.Widget = &Widget;
		Domain.ReadOverride = MoveTemp(Read);
		Domain.ToggleOverride = MoveTemp(Toggle);
		Widget.SetMenuBarDomain(&Domain);
		Domain.Refresh();
	}

	static void Detach(UAcMenuBarDomain& Domain)
	{
		Domain.Widget = nullptr;
		Domain.ReadOverride = nullptr;
		Domain.ToggleOverride = nullptr;
		Domain.StanceToggleOverride = nullptr;
	}

	/** #7432: the stance button's request goes to Toggle instead of the input layer. */
	static void SetStanceToggle(UAcMenuBarDomain& Domain, TFunction<bool()> Toggle)
	{
		Domain.StanceToggleOverride = MoveTemp(Toggle);
	}
};

namespace AcMenuBarTests
{
	/**
	 * The registry as the bar reads it, without a bridge: which panels are open, the gate, the
	 * credits, and the key hints from a real input's committed bindings. Toggling runs Control's
	 * rule (ResolveGatedOp) and then the window manager's hook, as AcUiPanels::Control does.
	 */
	struct FFakeRegistry
	{
		TSet<FName> Open;
		FAcUiGateInputs Gate;
		int32 SkillCredits = 0;
		UAcBridgeInput* Input = nullptr;
		UAcUiWindowManager* WindowManager = nullptr;
		/** Edit HUD reads as open while this domain edits (the registry's EditHud toolbar shows then). */
		const UAcEditHudDomain* EditHud = nullptr;
		/** #7432: the stance as the bar reads it (peace, known, by default). */
		FAcMenuBarStanceReading Stance;

		bool IsOpen(FName Id) const
		{
			return Open.Contains(Id) || (EditHud && Id == AcUiPanels::EditHudPanelId && EditHud->IsEditing());
		}

		FFakeRegistry()
		{
			Gate.bInWorld = true;
			Gate.bShellOpen = false;
			Gate.bPresentationAllowed = true;
			Stance.bKnown = true;
			Stance.Mode = 1u;
		}

		bool Read(FAcMenuBarReading& Out) const
		{
			Out.Gate = Gate;
			Out.SkillCredits = SkillCredits;
			Out.Stance = Stance;
			for (const FAcMenuBarEntry& Entry : UAcMenuBarDomain::GetEntries())
			{
				const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Entry.PanelId);
				FString Hint;
				if (Input && Descriptor && !Descriptor->ToggleAction.IsNone())
				{
					Hint = Input->GetCommittedActionDisplayString(Descriptor->ToggleAction);
				}
				Out.Panels.Add(FAcMenuBarPanelReading{Entry.PanelId, IsOpen(Entry.PanelId), Hint});
			}
			return true;
		}

		bool Toggle(FName Id, FAcUiControlOutcome& Outcome) const
		{
			const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
			if (!Descriptor || !WindowManager)
			{
				return false;
			}
			FAcUiGateInputs PanelGate = Gate;
			PanelGate.Tier = Descriptor->Tier;
			Outcome.Resolution = AcUiPanels::ResolveGatedOp(EAcUiPanelOp::Toggle, Descriptor->Control, IsOpen(Id),
				false, PanelGate);
			return Outcome.Resolution.Decision != EAcUiControlDecision::None &&
				WindowManager->RunWindowHook(Id, Outcome.Resolution.Decision, INDEX_NONE, Outcome);
		}
	};

	/** The bar presented on a test viewport, attached to a domain reading Registry. */
	struct FBar
	{
		FHudLayoutTestViewport Viewport;
		FFakeRegistry Registry;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcMenuBarDomain* Domain = NewObject<UAcMenuBarDomain>();
		UAcMenuBarWidget* Widget = nullptr;
		/** How often each panel's Toggle hook ran. */
		TMap<FName, int32> Toggles;

		FBar()
		{
			Registry.WindowManager = WindowManager;
			for (const FAcMenuBarEntry& Entry : UAcMenuBarDomain::GetEntries())
			{
				FAcUiWindowHooks Hooks;
				const FName Id = Entry.PanelId;
				Hooks.Toggle = [this, Id](FAcUiControlOutcome& Outcome)
				{
					++Toggles.FindOrAdd(Id);
					Outcome.Via = TEXT("toggle");
					if (Registry.Open.Contains(Id))
					{
						Registry.Open.Remove(Id);
					}
					else
					{
						Registry.Open.Add(Id);
					}
					return true;
				};
				WindowManager->RegisterWindowHooks(Id, MoveTemp(Hooks));
			}
			Widget = CreateWidget<UAcMenuBarWidget>(Viewport.World, UAcMenuBarWidget::StaticClass());
			if (Widget)
			{
				WindowManager->Present(Widget);
				FAcMenuBarTestAccess::Attach(*Domain, *Widget,
					[this](FAcMenuBarReading& Out) { return Registry.Read(Out); },
					[this](FName Id, FAcUiControlOutcome& Outcome) { return Registry.Toggle(Id, Outcome); });
			}
		}

		~FBar()
		{
			FAcMenuBarTestAccess::Detach(*Domain);
			if (Widget)
			{
				Widget->RemoveFromParent();
			}
		}

		int32 ToggleCount(FName Id) const
		{
			const int32* Count = Toggles.Find(Id);
			return Count ? *Count : 0;
		}

		/** A player's click on Id's button (UButton's click event, as Slate raises it). */
		void Click(FName Id) const
		{
			if (UAcUiButton* Button = Widget ? Widget->GetButton(Id) : nullptr)
			{
				Button->OnClicked.Broadcast();
			}
		}
	};

	bool Overlaps(const FBox2D& A, const FBox2D& B)
	{
		return A.Min.X < B.Max.X && B.Min.X < A.Max.X && A.Min.Y < B.Max.Y && B.Min.Y < A.Max.Y;
	}

	FBox2D Reserved(FName Id, const FVector2D& View)
	{
		FBox2D Rect(ForceInit);
		AcUiHudZones::FindReservedRect(Id, View, Rect);
		return Rect;
	}

	FBox2D AbsoluteRect(const UWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		const FVector2D Position(Geometry.GetAbsolutePosition());
		return FBox2D(Position, Position + FVector2D(Geometry.GetAbsoluteSize()));
	}
}

// The registry row, the zone and the HUD row; eight kit buttons under their tooling names that take no
// keyboard focus, and nothing outside the kit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarRegistryTest,
	"Mattekar.UI.MenuBar.Registry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarRegistryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("MenuBar"));
	if (!TestNotNull(TEXT("registered"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("a read-only HUD element in the menu bar zone, with no key"),
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->Control == EAcUiPanelControl::ReadOnly &&
		Descriptor->DefaultZone == EAcUiZone::MenuBar && Descriptor->ToggleAction.IsNone());
	TestFalse(TEXT("its zone is no longer reserved"), AcUiHudZones::IsReservedId(TEXT("MenuBar")));
	TestEqual(TEXT("its own HUD row"), UAcUiWindowManager::ResolvePanelZ(TEXT("MenuBar"), EAcUiPresentSource::FirstParty).Normal,
		AcUiZBands::HudZ(AcUiZBands::EHudRow::MenuBar));
	for (const FAcMenuBarEntry& Entry : UAcMenuBarDomain::GetEntries())
	{
		TestNotNull(FString::Printf(TEXT("%s toggles a registered panel"), *Entry.ButtonName.ToString()),
			AcUiPanels::FindDescriptor(Entry.PanelId));
	}

	FBar Bar;
	if (!TestNotNull(TEXT("the bar is created"), Bar.Widget))
	{
		return false;
	}
	const TCHAR* const Names[] = {TEXT("MenuBarInventory"), TEXT("MenuBarCharacter"), TEXT("MenuBarMagic"),
		TEXT("MenuBarSocial"), TEXT("MenuBarJournal"), TEXT("MenuBarMap"), TEXT("MenuBarEditHud"), TEXT("MenuBarSystemMenu")};
	const TConstArrayView<FAcMenuBarEntry> Entries = UAcMenuBarDomain::GetEntries();
	TestEqual(TEXT("eight buttons"), Entries.Num(), static_cast<int32>(UE_ARRAY_COUNT(Names)));
	for (int32 Index = 0; Index < Entries.Num() && Index < static_cast<int32>(UE_ARRAY_COUNT(Names)); ++Index)
	{
		const UAcUiButton* Button = Bar.Widget->GetButton(Entries[Index].PanelId);
		if (!TestNotNull(FString::Printf(TEXT("%s is built"), Names[Index]), Button))
		{
			continue;
		}
		TestEqual(TEXT("under its tooling name"), Button->GetFName(), FName(Names[Index]));
		TestTrue(FString::Printf(TEXT("%s is a Compact kit button that takes no keyboard focus"), Names[Index]),
			Button->GetRole() == EAcUiButtonRole::Compact && !Button->GetIsFocusable());
		// #2247: its authored glyph (imported from ue/SourceArt/Mattekar/UI/MenuBarIcons), not a word. The imported
		// size, not the platform data's: a -nullrhi run builds no platform data, so GetSizeX is 0 there (#4739).
		const UImage* Glyph = Button->GetLabelImage();
		const UTexture2D* Texture = Glyph ? Cast<UTexture2D>(Glyph->GetBrush().GetResourceObject()) : nullptr;
		TestTrue(FString::Printf(TEXT("%s shows its glyph texture"), Names[Index]), Texture &&
			Texture == UAcMenuBarWidget::LoadGlyph(Entries[Index]) && Texture->GetImportedSize() == FIntPoint(64, 64));
		TestTrue(FString::Printf(TEXT("%s has no word on it"), Names[Index]), Button->GetLabel().IsEmpty());
	}
	// #7432: the stance button, first in the row, a Compact kit button showing its stance's glyph.
	const UAcUiButton* Stance = Bar.Widget->GetStanceButton();
	if (TestNotNull(TEXT("the stance button is built"), Stance))
	{
		TestEqual(TEXT("under its tooling name"), Stance->GetFName(), FName(TEXT("MenuBarStance")));
		TestTrue(TEXT("a Compact kit button that takes no keyboard focus"),
			Stance->GetRole() == EAcUiButtonRole::Compact && !Stance->GetIsFocusable());
		for (const EAcMenuBarStance Each : {EAcMenuBarStance::Peace, EAcMenuBarStance::Melee, EAcMenuBarStance::Missile,
			EAcMenuBarStance::Magic})
		{
			const UTexture2D* Texture = UAcMenuBarWidget::LoadStanceGlyph(Each);
			TestTrue(FString::Printf(TEXT("stance %d has its 64 px glyph"), static_cast<int32>(Each)),
				Texture && Texture->GetImportedSize() == FIntPoint(64, 64));
		}
		const UImage* Glyph = Stance->GetLabelImage();
		TestTrue(TEXT("in peace it shows the peace glyph"), Glyph &&
			Glyph->GetBrush().GetResourceObject() == UAcMenuBarWidget::LoadStanceGlyph(EAcMenuBarStance::Peace));
	}
	TArray<AcUiKitConformance::FFinding> Findings;
	AcUiKitConformance::Check(*Bar.Widget, Findings);
	for (const AcUiKitConformance::FFinding& Finding : Findings)
	{
		AddError(FString::Printf(TEXT("conformance: %s on %s"), *Finding.Rule.ToString(), *Finding.Widget));
	}
	TestEqual(TEXT("nothing outside the kit"), Findings.Num(), 0);
	return true;
}

// The bar fills its zone, bottom-right and clear of the combat cluster and the chat, the world tooltip's
// zone above it; one row of eight 36-unit glyph buttons 3 apart (#2247; Edit HUD and the slimmer buttons, #2304), each glyph inside its plate at its own size,
// at 1920x1080 and 1536x864 (1080p at UI Scale 1.25), at Text Scale 1.0 and 1.5.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarFitsZoneTest,
	"Mattekar.UI.MenuBar.FitsItsZone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarFitsZoneTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is not measured"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FBar Bar;
	if (!TestNotNull(TEXT("the bar is created"), Bar.Widget))
	{
		return false;
	}
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	Input->ApplyCommittedBindings(Bindings);
	Bar.Registry.Input = Input;
	Bar.Registry.Open.Add(TEXT("Inventory"));
	Bar.Registry.SkillCredits = 3;
	Bar.Domain->Refresh();
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		for (const FIntPoint Size : {FIntPoint(1920, 1080), FIntPoint(1536, 864)})
		{
			const FString Case = FString::Printf(TEXT("%dx%d at Text Scale %.1f"), Size.X, Size.Y, Scale);
			const FVector2D View(Size);
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Bar.Viewport, Size);
			}
			const FAcHudPanelLayoutFacts Facts = Bar.Widget->MeasureLayoutFacts();
			if (!TestTrue(Case + TEXT(": laid out"), Facts.bHasLiveRect && Facts.LiveParentSize.Equals(View, 0.5)))
			{
				return false;
			}
			const FBox2D Rect = Facts.LiveRectLocal;
			const FBox2D Zone = Reserved(TEXT("MenuBar"), View);
			TestTrue(FString::Printf(TEXT("%s: it is its zone (%.1f,%.1f %.1fx%.1f; zone %.1f,%.1f %.1fx%.1f)"), *Case,
				Rect.Min.X, Rect.Min.Y, Rect.GetSize().X, Rect.GetSize().Y, Zone.Min.X, Zone.Min.Y, Zone.GetSize().X,
				Zone.GetSize().Y), Rect.Min.Equals(Zone.Min, 0.5) && Rect.Max.Equals(Zone.Max, 0.5));
			TestTrue(Case + TEXT(": inside the viewport"), Rect.Min.X >= 0.0 && Rect.Min.Y >= 0.0 &&
				Rect.Max.X <= View.X && Rect.Max.Y <= View.Y);
			for (const FName Id : {FName(TEXT("ActionBar")), FName(TEXT("ItemShortcuts")), FName(TEXT("JumpBar")),
				FName(TEXT("Chat")), FName(TEXT("WorldTooltip"))})
			{
				TestFalse(Case + TEXT(": clear of ") + Id.ToString(), Overlaps(Rect, Reserved(Id, View)));
			}
			TestTrue(Case + TEXT(": the world tooltip's zone is above it"),
				Reserved(TEXT("WorldTooltip"), View).Max.Y <= Rect.Min.Y);
			// One row of square buttons a gap apart, each glyph inside its plate (#2247).
			const UWidget* Frame = Bar.Widget->GetWidgetFromName(TEXT("MenuBarFrame"));
			const FBox2D BarRect = Frame ? AbsoluteRect(*Frame) : FBox2D(ForceInit);
			// The stance button first (#7432), then the panels.
			TArray<const UAcUiButton*> Row;
			Row.Add(Bar.Widget->GetStanceButton());
			for (const FAcMenuBarEntry& Entry : UAcMenuBarDomain::GetEntries())
			{
				Row.Add(Bar.Widget->GetButton(Entry.PanelId));
			}
			const UAcUiButton* Previous = nullptr;
			for (const UAcUiButton* Button : Row)
			{
				const UImage* Glyph = Button ? Button->GetLabelImage() : nullptr;
				if (!TestTrue(Case + TEXT(": the button and its glyph exist"), Button && Glyph))
				{
					continue;
				}
				const FString What = FString::Printf(TEXT("%s: %s"), *Case, *Button->GetName());
				const FBox2D Plate = AbsoluteRect(*Button);
				const FBox2D Image = AbsoluteRect(*Glyph);
				const double Pixels = Button->GetCachedGeometry().Scale;
				const FVector2D PlateUnits = Plate.GetSize() / Pixels;
				TestTrue(FString::Printf(TEXT("%s is %.0f square (%.1fx%.1f)"), *What, UAcMenuBarWidget::ButtonSize, PlateUnits.X,
					PlateUnits.Y), PlateUnits.Equals(FVector2D(UAcMenuBarWidget::ButtonSize), 0.5));
				TestTrue(What + TEXT(" is inside the bar"), BarRect.IsInsideOrOn(Plate.Min) && BarRect.IsInsideOrOn(Plate.Max));
				TestTrue(FString::Printf(TEXT("%s's glyph is inside its plate (glyph %.1f,%.1f-%.1f,%.1f; plate %.1f,%.1f-%.1f,%.1f)"),
					*What, Image.Min.X, Image.Min.Y, Image.Max.X, Image.Max.Y, Plate.Min.X, Plate.Min.Y, Plate.Max.X, Plate.Max.Y),
					Plate.IsInsideOrOn(Image.Min) && Plate.IsInsideOrOn(Image.Max) && Image.GetArea() > 0.0);
				TestTrue(FString::Printf(TEXT("%s's glyph keeps its size at any Text Scale (%.1fx%.1f)"), *What,
					Image.GetSize().X / Pixels, Image.GetSize().Y / Pixels),
					(Image.GetSize() / Pixels).Equals(FVector2D(UAcMenuBarWidget::GlyphSize), 0.5));
				if (!Previous)
				{
					TestTrue(What + TEXT(" starts the bar"), FMath::IsNearlyEqual(Plate.Min.X, BarRect.Min.X, 0.5));
				}
				else
				{
					const FBox2D Before = AbsoluteRect(*Previous);
					TestTrue(What + TEXT(" is on the same row as the button before it"), FMath::IsNearlyEqual(Before.Min.Y,
						Plate.Min.Y, 0.5));
					TestTrue(What + TEXT(" follows it a gap along"), FMath::IsNearlyEqual((Plate.Min.X - Before.Max.X) / Pixels,
						static_cast<double>(UAcMenuBarWidget::ButtonGap), 0.5));
				}
				Previous = Button;
			}
			if (Previous)
			{
				TestTrue(Case + TEXT(": the last button ends the bar"),
					FMath::IsNearlyEqual(AbsoluteRect(*Previous).Max.X, BarRect.Max.X, 0.5));
			}
		}
	}
	return true;
}

// A click runs its panel's toggle hook exactly once and lights the button; a second click closes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarClickTest,
	"Mattekar.UI.MenuBar.ClickTogglesOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	FBar Bar;
	UAcUiButton* Inventory = Bar.Widget ? Bar.Widget->GetButton(TEXT("Inventory")) : nullptr;
	if (!TestNotNull(TEXT("the Inventory button is built"), Inventory))
	{
		return false;
	}
	TestTrue(TEXT("closed: enabled and unlit"), Inventory->GetIsEnabled() && !Inventory->IsToggled());
	Bar.Click(TEXT("Inventory"));
	TestEqual(TEXT("one click, one toggle"), Bar.ToggleCount(TEXT("Inventory")), 1);
	TestTrue(TEXT("the Inventory is open"), Bar.Registry.Open.Contains(TEXT("Inventory")));
	TestTrue(TEXT("and its button lit at once (the refresh after the click)"), Inventory->IsToggled());
	TestEqual(TEXT("no other panel toggled"), Bar.Toggles.Num(), 1);
	Bar.Click(TEXT("Inventory"));
	TestEqual(TEXT("a second click toggles once more"), Bar.ToggleCount(TEXT("Inventory")), 2);
	TestTrue(TEXT("closed and unlit"), !Bar.Registry.Open.Contains(TEXT("Inventory")) && !Inventory->IsToggled());
	// The panel's key closes it while the bar is not looking: the next refresh unlights the button.
	Bar.Click(TEXT("Map"));
	TestTrue(TEXT("the Map is lit"), Bar.Widget->GetButton(TEXT("Map"))->IsToggled());
	Bar.Registry.Open.Remove(TEXT("Map"));
	Bar.Domain->Refresh();
	TestFalse(TEXT("closed by its key, the Map unlights at the next refresh"), Bar.Widget->GetButton(TEXT("Map"))->IsToggled());
	return true;
}

// The gate refuses an opening toggle (the System Menu open, out of world, Original View for a window):
// the button is disabled and a click calls nothing. Closing is never gated, and the System Menu's own
// button is never refused (with the menu open it closes it: SystemMenuButtonClosesIt, #2259).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarGatedTest,
	"Mattekar.UI.MenuBar.GatedIsDisabled",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarGatedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	FBar Bar;
	if (!TestNotNull(TEXT("the bar is created"), Bar.Widget))
	{
		return false;
	}
	UAcUiButton* Inventory = Bar.Widget->GetButton(TEXT("Inventory"));
	UAcUiButton* Map = Bar.Widget->GetButton(TEXT("Map"));
	UAcUiButton* SystemMenu = Bar.Widget->GetButton(TEXT("SystemMenu"));
	if (!TestTrue(TEXT("the buttons are built"), Inventory && Map && SystemMenu))
	{
		return false;
	}
	Bar.Registry.Open.Add(TEXT("Map"));
	Bar.Registry.Open.Add(TEXT("SystemMenu"));
	Bar.Registry.Gate.bShellOpen = true;
	Bar.Domain->Refresh();
	TestFalse(TEXT("System Menu open: a closed window's button is disabled"), Inventory->GetIsEnabled());
	Bar.Click(TEXT("Inventory"));
	TestEqual(TEXT("and its click calls nothing"), Bar.ToggleCount(TEXT("Inventory")), 0);
	TestFalse(TEXT("nor opens it"), Bar.Registry.Open.Contains(TEXT("Inventory")));
	for (const FAcMenuBarEntry& Entry : UAcMenuBarDomain::GetEntries())
	{
		if (Entry.PanelId != TEXT("Map") && Entry.PanelId != TEXT("SystemMenu"))
		{
			TestFalse(Entry.ButtonName.ToString() + TEXT(" is disabled"), Bar.Widget->GetButton(Entry.PanelId)->GetIsEnabled());
		}
	}
	TestTrue(TEXT("an open window still closes (closing is never gated)"), Map->GetIsEnabled());
	TestTrue(TEXT("the System Menu's own button is never refused"), SystemMenu->GetIsEnabled());

	Bar.Registry.Open.Reset();
	Bar.Registry.Gate.bShellOpen = false;
	Bar.Registry.Gate.bPresentationAllowed = false;
	Bar.Domain->Refresh();
	TestFalse(TEXT("Original View exclusive: a window's button is disabled"), Inventory->GetIsEnabled());
	Bar.Click(TEXT("Inventory"));
	TestEqual(TEXT("and calls nothing"), Bar.ToggleCount(TEXT("Inventory")), 0);
	TestTrue(TEXT("the System Menu still opens"), SystemMenu->GetIsEnabled());

	Bar.Registry.Gate.bPresentationAllowed = true;
	Bar.Registry.Gate.bInWorld = false;
	Bar.Domain->Refresh();
	TestFalse(TEXT("out of world: disabled"), Inventory->GetIsEnabled());
	Bar.Click(TEXT("Inventory"));
	TestEqual(TEXT("and calls nothing"), Bar.ToggleCount(TEXT("Inventory")), 0);
	TestEqual(TEXT("no hook ran at all"), Bar.Toggles.Num(), 0);

	Bar.Registry.Gate.bInWorld = true;
	Bar.Domain->Refresh();
	TestTrue(TEXT("ungated again: enabled"), Inventory->GetIsEnabled());
	return true;
}

// #2259: with the System Menu open over the bar, its pointer blocker leaves the bar's System Menu button
// uncovered (the scrim takes no press), so the button takes the click and closes the menu, as Escape does;
// every other button stays covered, and disabled. On a page of the menu (Credits) Escape backs out first,
// so the button is covered there too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarSystemMenuClosesTest,
	"Mattekar.UI.MenuBar.SystemMenuButtonClosesIt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarSystemMenuClosesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted shell is not measured"));
		return true;
	}
	FBar Bar;
	UAcUiButton* SystemMenu = Bar.Widget ? Bar.Widget->GetButton(TEXT("SystemMenu")) : nullptr;
	if (!TestNotNull(TEXT("the System Menu button is built"), SystemMenu))
	{
		return false;
	}
	Bar.Registry.Open.Add(TEXT("SystemMenu"));
	Bar.Registry.Gate.bShellOpen = true;
	Bar.Domain->Refresh();

	UAcSettingsWidget* Shell = CreateWidget<UAcSettingsWidget>(Bar.Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the System Menu is created"), Shell))
	{
		return false;
	}
	ON_SCOPE_EXIT { Shell->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Shell);
	Shell->ShowSystemRoot();
	Shell->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Shell->AddToViewport(AcUiZBands::SystemMenu);
	FAcSettingsWidgetTestAccess::SetPointerPassThrough(*Shell, SystemMenu);
	const FIntPoint Size(1920, 1080);
	auto Settle = [&Bar, Shell, &Size]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Bar.Viewport, Size);
			FAcSettingsWidgetTestAccess::UpdatePointerPassThrough(*Shell);
		}
	};
	auto Covered = [Shell](const FVector2D& Point)
	{
		return FAcSettingsWidgetTestAccess::BlockerRects(*Shell).ContainsByPredicate(
			[&Point](const FBox2D& Rect) { return Rect.IsInsideOrOn(Point); });
	};
	Settle();

	const FBox2D Button = AbsoluteRect(*SystemMenu);
	TestTrue(TEXT("the button is laid out"), Button.GetArea() > 0.0);
	for (const FBox2D& Rect : FAcSettingsWidgetTestAccess::BlockerRects(*Shell))
	{
		TestFalse(FString::Printf(TEXT("no blocker piece covers the button (%.1f,%.1f-%.1f,%.1f)"), Rect.Min.X, Rect.Min.Y,
			Rect.Max.X, Rect.Max.Y), Overlaps(Rect.ExpandBy(-0.5), Button));
	}
	TestTrue(TEXT("the rest of the viewport is still blocked"), Covered(FVector2D(10.0, 10.0)) &&
		Covered(FVector2D(Button.Min.X - 2.0, Button.GetCenter().Y)) && Covered(FVector2D(Button.GetCenter().X, Button.Min.Y - 2.0)));
	for (const FAcMenuBarEntry& Entry : UAcMenuBarDomain::GetEntries())
	{
		if (Entry.PanelId == TEXT("SystemMenu"))
		{
			continue;
		}
		const UAcUiButton* Other = Bar.Widget->GetButton(Entry.PanelId);
		TestTrue(Entry.ButtonName.ToString() + TEXT(" stays covered and disabled"), Other &&
			Covered(AbsoluteRect(*Other).GetCenter()) && !Other->GetIsEnabled());
	}
	Bar.Click(TEXT("Inventory"));
	TestEqual(TEXT("a covered button's click calls nothing"), Bar.ToggleCount(TEXT("Inventory")), 0);

	Shell->ShowCredits();
	Settle();
	TestTrue(TEXT("on a page of the menu the button is covered (Escape backs out first)"), Covered(Button.GetCenter()));
	Shell->ShowSystemRoot();
	Settle();
	TestFalse(TEXT("back on the menu it is open again"), Covered(Button.GetCenter()));

	TestTrue(TEXT("the System Menu's own button is enabled"), SystemMenu->GetIsEnabled());
	Bar.Click(TEXT("SystemMenu"));
	TestEqual(TEXT("its click toggles once"), Bar.ToggleCount(TEXT("SystemMenu")), 1);
	TestFalse(TEXT("and closes the System Menu"), Bar.Registry.Open.Contains(TEXT("SystemMenu")));
	TestFalse(TEXT("the button unlights"), SystemMenu->IsToggled());
	return true;
}

// Each tooltip names the panel key's committed binding and follows a rebind ("Inventory (B)"), never says its
// panel is open (#2318; the accessible label does: "Map (M), open"), names no key when unbound, and the System
// Menu's names Esc.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarKeyHintTest,
	"Mattekar.UI.MenuBar.KeyHintFollowsBinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarKeyHintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	FBar Bar;
	if (!TestNotNull(TEXT("the bar is created"), Bar.Widget))
	{
		return false;
	}
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	TestTrue(TEXT("the defaults commit"), Input->ApplyCommittedBindings(Bindings));
	Bar.Registry.Input = Input;
	Bar.Domain->Refresh();
	TestEqual(TEXT("Inventory shows B"), Bar.Widget->GetHintText(TEXT("Inventory")).ToString(), FString(TEXT("B")));
	TestEqual(TEXT("Character shows K"), Bar.Widget->GetHintText(TEXT("CharacterSheet")).ToString(), FString(TEXT("K")));
	TestEqual(TEXT("the System Menu shows Esc"), Bar.Widget->GetHintText(TEXT("SystemMenu")).ToString(), FString(TEXT("Esc")));
	TestEqual(TEXT("the tooltip names the key"), Bar.Widget->GetButton(TEXT("Inventory"))->GetAccessibleLabel().ToString(),
		FString(TEXT("Inventory (B)")));

	FAcInputChord* InventoryKey = Bindings.FindMutable(TEXT("ui.inventory"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	FAcInputChord* MagicKey = Bindings.FindMutable(TEXT("ui.magic"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	if (!TestTrue(TEXT("both keys have a keyboard binding"), InventoryKey && MagicKey))
	{
		return false;
	}
	InventoryKey->Key = EKeys::F9;
	*MagicKey = FAcInputChord();
	Input->ApplyCommittedBindings(Bindings);
	Bar.Domain->Refresh();
	TestEqual(TEXT("a rebind moves the hint"), Bar.Widget->GetHintText(TEXT("Inventory")).ToString(),
		EKeys::F9.GetDisplayName().ToString());
	TestTrue(TEXT("an unbound key shows no hint"), Bar.Widget->GetHintText(TEXT("Magic")).IsEmpty());
	TestEqual(TEXT("and its tooltip names no key"), Bar.Widget->GetButton(TEXT("Magic"))->GetAccessibleLabel().ToString(),
		FString(TEXT("Magic")));
	TestEqual(TEXT("the rebound key is in the tooltip"), Bar.Widget->GetButton(TEXT("Inventory"))->GetAccessibleLabel().ToString(),
		FString::Printf(TEXT("Inventory (%s)"), *EKeys::F9.GetDisplayName().ToString()));
	Bar.Click(TEXT("Map"));
	TestTrue(TEXT("the Map is open"), Bar.Widget->GetButton(TEXT("Map"))->IsToggled());
	TestEqual(TEXT("an open panel's tooltip is its name and key alone (#2318)"),
		UAcTooltipWidget::GetText(Bar.Widget->GetButton(TEXT("Map"))).ToString(), FString(TEXT("Map (M)")));
	TestEqual(TEXT("a screen reader hears that it is open"), Bar.Widget->GetButton(TEXT("Map"))->GetAccessibleLabel().ToString(),
		FString(TEXT("Map (M), open")));
	Bar.Click(TEXT("SystemMenu"));
	TestEqual(TEXT("the System Menu's names Esc"), UAcTooltipWidget::GetText(Bar.Widget->GetButton(TEXT("SystemMenu"))).ToString(),
		FString(TEXT("System Menu (Esc)")));
	TestEqual(TEXT("and its accessible label says it is open"),
		Bar.Widget->GetButton(TEXT("SystemMenu"))->GetAccessibleLabel().ToString(), FString(TEXT("System Menu (Esc), open")));
	return true;
}

// #2318 (review 23): a menu-bar tooltip's panel fits its words ("Magic (P)" had a box far wider than its text), and
// says nothing about the panel being open; a plain tooltip elsewhere keeps its minimum width.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarTooltipFitsTextTest,
	"Mattekar.UI.MenuBar.TooltipFitsText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarTooltipFitsTextTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No renderer: the tooltip is not measured"));
		return true;
	}
	FBar Bar;
	if (!TestNotNull(TEXT("the bar is created"), Bar.Widget))
	{
		return false;
	}
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	Input->ApplyCommittedBindings(Bindings);
	Bar.Registry.Input = Input;
	Bar.Click(TEXT("Magic"));
	UAcUiButton* Magic = Bar.Widget->GetButton(TEXT("Magic"));
	if (!TestTrue(TEXT("Magic is open and lit"), Magic && Magic->IsToggled()))
	{
		return false;
	}
	const FString Words = FString::Printf(TEXT("Magic (%s)"), *Input->GetCommittedActionDisplayString(TEXT("ui.magic")));
	TestEqual(TEXT("its tooltip is the name and the key, no \"open\""), UAcTooltipWidget::GetText(Magic).ToString(), Words);
	TestEqual(TEXT("while a screen reader hears it is open"), Magic->GetAccessibleLabel().ToString(), Words + TEXT(", open"));
	TestTrue(TEXT("and it fits its words"), UAcTooltipWidget::FitsToText(Magic));

	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	// The panel's 8-unit padding each side.
	constexpr double Padding = 16.0;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	for (const float TextScale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(TextScale);
		UAcTooltipWidget* Preview = UAcTooltipWidget::CreatePreview(*Magic);
		if (!TestNotNull(TEXT("its tooltip renders"), Preview))
		{
			return false;
		}
		const TSharedRef<SWidget> Held = Preview->TakeWidget();
		const FVector2D Panel = Preview->MeasurePreview();
		const double TextWidth = Measure->Measure(FText::FromString(Words),
			AcTextStyle::Font(AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Settings)).X;
		TestTrue(FString::Printf(TEXT("at Text Scale %.1f the panel (%.1f) fits its text (%.1f) and padding"), TextScale,
			Panel.X, TextWidth), Panel.X > TextWidth && Panel.X <= TextWidth + Padding + 2.0);
		TestTrue(FString::Printf(TEXT("at Text Scale %.1f it is under the plain tooltip's floor (%.1f < %.1f)"), TextScale,
			Panel.X, 220.0 * TextScale), Panel.X < 220.0 * TextScale);
	}

	// Another tooltip keeps its floor: the same words through Apply.
	AcUiPresentation::SetTextScaleOverride(1.0f);
	UAcUiButton* Plain = Bar.Widget->WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("PlainTooltipSource"));
	UAcTooltipWidget::Apply(Plain, FText::FromString(Words));
	TestFalse(TEXT("a plain tooltip does not fit its words"), UAcTooltipWidget::FitsToText(Plain));
	if (UAcTooltipWidget* PlainPreview = UAcTooltipWidget::CreatePreview(*Plain))
	{
		const TSharedRef<SWidget> Held = PlainPreview->TakeWidget();
		TestTrue(TEXT("and keeps the 220-unit minimum"), PlainPreview->MeasurePreview().X >= 220.0);
	}
	else
	{
		AddError(TEXT("the plain tooltip renders"));
	}
	return true;
}

// Unspent skill credits are a count in Character's tooltip, there only while some are unspent.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarSkillCreditsTest,
	"Mattekar.UI.MenuBar.SkillCreditTooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarSkillCreditsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	FBar Bar;
	UAcUiButton* Character = Bar.Widget ? Bar.Widget->GetButton(TEXT("CharacterSheet")) : nullptr;
	if (!TestNotNull(TEXT("the Character button is built"), Character))
	{
		return false;
	}
	Bar.Registry.SkillCredits = 0;
	Bar.Domain->Refresh();
	TestEqual(TEXT("no credits: no count in the tooltip"), Character->GetAccessibleLabel().ToString(), FString(TEXT("Character")));
	Bar.Registry.SkillCredits = 3;
	Bar.Domain->Refresh();
	TestEqual(TEXT("the tooltip gives the count"), Character->GetAccessibleLabel().ToString(),
		FString(TEXT("Character\n3 unspent skill credits")));
	Bar.Registry.SkillCredits = 1;
	Bar.Domain->Refresh();
	TestEqual(TEXT("one credit, singular"), Character->GetAccessibleLabel().ToString(),
		FString(TEXT("Character\n1 unspent skill credit")));
	Bar.Registry.SkillCredits = 0;
	Bar.Domain->Refresh();
	TestEqual(TEXT("spent: the count goes"), Character->GetAccessibleLabel().ToString(), FString(TEXT("Character")));
	return true;
}

// ADR 0046 P5-1 (#2304): the eighth button enters Edit HUD through the mode's own toggle (the registry's EditHud
// hooks, as the ui.edit_hud key's), is lit while editing (its tooltip still "Edit HUD (Ctrl+H)"), and a second click is Done.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarEditHudTest,
	"Mattekar.UI.MenuBar.EditHudLitWhileEditing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarEditHudTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;
	FBar Bar;
	UAcUiButton* EditHud = Bar.Widget ? Bar.Widget->GetButton(AcUiPanels::EditHudPanelId) : nullptr;
	if (!TestNotNull(TEXT("the Edit HUD button is built"), EditHud))
	{
		return false;
	}
	const FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("MenuBarEditHud"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000eb");
	Scope.bWritable = true;
	constexpr uint32 Gid = 0x50000001u;
	Bar.WindowManager->GetLayoutProfiles().SetRoot(Root);
	Bar.WindowManager->ActivateLayoutProfile(Scope, Gid);
	UAcEditHudDomain* Domain = NewObject<UAcEditHudDomain>();
	// The mode's own hooks replace the fake's for EditHud.
	Domain->ConnectForTesting(*Bar.WindowManager, Bar.Viewport.World, nullptr, Gid, nullptr);
	Bar.Registry.EditHud = Domain;
	ON_SCOPE_EXIT
	{
		Domain->Deinitialize();
		Bar.WindowManager->GetLayoutProfiles().Deactivate();
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	};
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	Input->ApplyCommittedBindings(Bindings);
	Bar.Registry.Input = Input;
	Bar.Domain->Refresh();
	TestTrue(TEXT("not editing: enabled and unlit"), EditHud->GetIsEnabled() && !EditHud->IsToggled());
	TestEqual(TEXT("its tooltip names its key"), EditHud->GetAccessibleLabel().ToString(),
		FString::Printf(TEXT("Edit HUD (%s)"), *Input->GetCommittedActionDisplayString(TEXT("ui.edit_hud"))));
	Bar.Click(AcUiPanels::EditHudPanelId);
	TestTrue(TEXT("a click enters Edit HUD"), Domain->IsEditing());
	TestTrue(TEXT("and lights the button"), EditHud->IsToggled());
	TestFalse(TEXT("its tooltip says nothing of it (#2318)"), UAcTooltipWidget::GetText(EditHud).ToString().Contains(TEXT("open")));
	TestTrue(TEXT("its accessible label does"), EditHud->GetAccessibleLabel().ToString().EndsWith(TEXT(", open")));
	Bar.Click(AcUiPanels::EditHudPanelId);
	TestFalse(TEXT("a second click is Done"), Domain->IsEditing());
	TestFalse(TEXT("and the button unlights"), EditHud->IsToggled());
	Bar.Registry.Gate.bShellOpen = true;
	Bar.Domain->Refresh();
	TestFalse(TEXT("with the System Menu open it is disabled"), EditHud->GetIsEnabled());
	return true;
}

// #7432: the stance button shows the character's stance from the state the hotkey reads, the stance a change goes to
// (faded) while it is on its way, never one the character has not reached; a click sends the hotkey's request once, and
// does nothing while the stance is unknown. Its tooltip names the stance and the stance key.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMenuBarStanceTest,
	"Mattekar.UI.MenuBar.Stance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMenuBarStanceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMenuBarTests;

	// Pure: what each reading shows.
	const auto Resolve = [](bool bKnown, uint32 Mode, uint32 Requested)
	{
		FAcMenuBarStanceReading Reading;
		Reading.bKnown = bKnown;
		Reading.Mode = Mode;
		Reading.RequestedMode = Requested;
		return UAcMenuBarDomain::ResolveStance(Reading);
	};
	TestTrue(TEXT("peace"), Resolve(true, 1u, 0u).Shown == EAcMenuBarStance::Peace && !Resolve(true, 1u, 0u).bPending);
	TestTrue(TEXT("melee"), Resolve(true, 2u, 0u).Shown == EAcMenuBarStance::Melee);
	TestTrue(TEXT("missile"), Resolve(true, 4u, 0u).Shown == EAcMenuBarStance::Missile);
	TestTrue(TEXT("magic"), Resolve(true, 8u, 0u).Shown == EAcMenuBarStance::Magic);
	const FAcMenuBarStanceState Going = Resolve(true, 1u, 2u);
	TestTrue(TEXT("a change on its way shows where it goes, pending"), Going.Shown == EAcMenuBarStance::Melee && Going.bPending);
	TestFalse(TEXT("arrived, it is no longer pending"), Resolve(true, 2u, 2u).bPending);
	const FAcMenuBarStanceState Unknown = Resolve(false, 2u, 2u);
	TestTrue(TEXT("an unknown stance is disabled peace, never pending"),
		!Unknown.bEnabled && !Unknown.bPending && Unknown.Shown == EAcMenuBarStance::Peace);

	FBar Bar;
	UAcUiButton* Stance = Bar.Widget ? Bar.Widget->GetStanceButton() : nullptr;
	if (!TestNotNull(TEXT("the stance button is built"), Stance))
	{
		return false;
	}
	int32 Requests = 0;
	FAcMenuBarTestAccess::SetStanceToggle(*Bar.Domain, [&Requests]() { ++Requests; return true; });
	Bar.Registry.Stance.KeyHint = TEXT("`");
	Bar.Domain->Refresh();
	const auto GlyphTexture = [Stance]()
	{
		const UImage* Glyph = Stance->GetLabelImage();
		return Glyph ? Glyph->GetBrush().GetResourceObject() : nullptr;
	};
	const auto GlyphOpacity = [Stance]()
	{
		const UImage* Glyph = Stance->GetLabelImage();
		return Glyph ? Glyph->GetRenderOpacity() : -1.0f;
	};
	TestTrue(TEXT("in peace: enabled, the peace glyph at full strength"), Stance->GetIsEnabled() &&
		GlyphTexture() == UAcMenuBarWidget::LoadStanceGlyph(EAcMenuBarStance::Peace) && GlyphOpacity() == 1.0f);
	TestEqual(TEXT("its tooltip names the stance, the key and the click"), Stance->GetTooltipText().ToString(),
		FString(TEXT("Peace mode (`)\nClick to enter combat.")));

	Stance->OnClicked.Broadcast();
	TestEqual(TEXT("a click sends one request"), Requests, 1);
	TestTrue(TEXT("and no panel toggled"), Bar.Toggles.IsEmpty());

	// The request is on its way to melee: the melee glyph, faded; the character still in peace.
	Bar.Registry.Stance.RequestedMode = 2u;
	Bar.Domain->Refresh();
	TestTrue(TEXT("pending: the melee glyph, faded"), GlyphTexture() == UAcMenuBarWidget::LoadStanceGlyph(
		EAcMenuBarStance::Melee) && FMath::IsNearlyEqual(GlyphOpacity(), UAcMenuBarWidget::GetPendingGlyphOpacity()));
	TestEqual(TEXT("its tooltip says so"), Stance->GetTooltipText().ToString(), FString(TEXT("Changing to melee mode... (`)")));

	// Arrived.
	Bar.Registry.Stance.Mode = 2u;
	Bar.Registry.Stance.RequestedMode = 0u;
	Bar.Domain->Refresh();
	TestTrue(TEXT("in melee: the melee glyph at full strength"),
		GlyphTexture() == UAcMenuBarWidget::LoadStanceGlyph(EAcMenuBarStance::Melee) && GlyphOpacity() == 1.0f);
	TestEqual(TEXT("its tooltip offers peace"), Stance->GetTooltipText().ToString(),
		FString(TEXT("Melee mode (`)\nClick to return to peace.")));

	// The hotkey (or the server) moves the character to magic while the bar is not looking: the next refresh shows it.
	Bar.Registry.Stance.Mode = 8u;
	Bar.Domain->Refresh();
	TestTrue(TEXT("magic shows at the next refresh"), GlyphTexture() == UAcMenuBarWidget::LoadStanceGlyph(EAcMenuBarStance::Magic));
	Bar.Registry.Stance.Mode = 4u;
	Bar.Domain->Refresh();
	TestTrue(TEXT("and missile"), GlyphTexture() == UAcMenuBarWidget::LoadStanceGlyph(EAcMenuBarStance::Missile));

	// Unbound: no key in the tooltip.
	Bar.Registry.Stance.KeyHint.Reset();
	Bar.Domain->Refresh();
	TestEqual(TEXT("unbound, the tooltip names no key"), Stance->GetTooltipText().ToString(),
		FString(TEXT("Missile mode\nClick to return to peace.")));

	// Unknown (no character state yet): disabled, and a click sends nothing.
	Bar.Registry.Stance.bKnown = false;
	Bar.Registry.Stance.KeyHint = TEXT("`");
	Bar.Domain->Refresh();
	TestFalse(TEXT("an unknown stance disables the button"), Stance->GetIsEnabled());
	TestEqual(TEXT("an unknown stance names no key, even one bound"), Stance->GetTooltipText().ToString(),
		FString(TEXT("Combat Mode")));
	TestFalse(TEXT("and the domain refuses a click"), Bar.Domain->ToggleStanceFromBar());
	TestEqual(TEXT("no request went"), Requests, 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
