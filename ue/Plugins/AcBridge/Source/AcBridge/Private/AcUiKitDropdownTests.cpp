#include "Kit/AcUiDropdown.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitStyle.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Layout/ArrangedChildren.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"

// ADR 0046 P3-14 kit: the dropdown. Its options are keyed, so a window acts on keys and never on
// labels; only the player's pick fires its change; it never takes the keyboard; and its open
// list shows the chosen row on the selection plate.

namespace AcUiKitDropdownTests
{
	const FName Pack(TEXT("Pack"));
	const FName Name(TEXT("Name"));
	const FName Value(TEXT("Value"));

	TArray<FAcUiDropdownOption> Options(const TCHAR* PackLabel = TEXT("Pack Order"))
	{
		return {{Pack, FText::FromString(PackLabel)}, {Name, FText::FromString(TEXT("Name"))},
			{Value, FText::FromString(TEXT("Value"))}};
	}
}

namespace
{
	/** Hosts a widget and asks for menus in the current window, as the game viewport does. */
	class SAcDropdownTestHost final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAcDropdownTestHost) {}
			SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			ChildSlot[InArgs._Content.Widget];
		}

		FPopupMethodReply OnQueryPopupMethod() const override
		{
			return FPopupMethodReply::UseMethod(EPopupMethod::UseCurrentWindow);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitDropdownKeyedOptionsTest,
	"Mattekar.UI.Kit.Dropdown.KeyedOptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitDropdownKeyedOptionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitDropdownTests;
	UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>(GetTransientPackage(), TEXT("TestSort"));
	TArray<FName> Changes;
	Dropdown->OnDropdownKeyChanged().AddLambda([&Changes](UAcUiDropdown&, FName Key) { Changes.Add(Key); });
	Dropdown->TakeWidget();
	Dropdown->SetOptions(Options());
	TestEqual(TEXT("the first option is shown by default"), Dropdown->GetSelectedKey(), Pack);
	TestEqual(TEXT("and the box reads its label"), Dropdown->GetSelectedOption(), FString(TEXT("Pack Order")));
	TestTrue(TEXT("the window sets a key"), Dropdown->SetSelectedKey(Value));
	TestEqual(TEXT("which shows its label"), Dropdown->GetSelectedOption(), FString(TEXT("Value")));
	TestFalse(TEXT("a key it does not offer is refused"), Dropdown->SetSelectedKey(TEXT("Missing")));
	TestEqual(TEXT("and changes nothing"), Dropdown->GetSelectedKey(), Value);
	TestEqual(TEXT("setting a key is not the player's change"), Changes.Num(), 0);

	Dropdown->SetOptions(Options(TEXT("My Order")));
	TestEqual(TEXT("relabelled options keep the chosen key"), Dropdown->GetSelectedKey(), Value);
	TestEqual(TEXT("still shown after the options change"), Dropdown->GetSelectedOption(), FString(TEXT("Value")));
	TestEqual(TEXT("new options are not the player's change either"), Changes.Num(), 0);

	TestTrue(TEXT("the player picks from the list"), Dropdown->SelectKey(Name));
	TestTrue(TEXT("which says which key"), Changes.Num() == 1 && Changes[0] == Name);
	Dropdown->SelectKey(Name);
	TestEqual(TEXT("picking the shown option again changes nothing"), Changes.Num(), 1);
	Dropdown->SetOptions({{Pack, FText::FromString(TEXT("Pack Order"))}});
	TestEqual(TEXT("a key no longer offered falls back to the first"), Dropdown->GetSelectedKey(), Pack);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitDropdownFocusAndPlateTest,
	"Mattekar.UI.Kit.Dropdown.NotFocusableAndSelectionPlate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitDropdownFocusAndPlateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitDropdownTests;
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorContrast); };
	UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>(GetTransientPackage(), TEXT("TestFilter"));
	Dropdown->SetOptions(Options());
	Dropdown->TakeWidget();
	TestFalse(TEXT("the dropdown never takes the keyboard"), Dropdown->IsFocusable());
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		Dropdown->SynchronizeProperties();
		const AcUiKitStyle::FListRowPaint Chosen = AcUiKitStyle::ResolveListRow(true, bHighContrast);
		const FTableRowStyle& Rows = Dropdown->GetItemStyle();
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		TestTrue(FString::Printf(TEXT("%s: the chosen row is on the selection plate"), Variant),
			Rows.ActiveBrush.TintColor.GetSpecifiedColor().Equals(Chosen.Fill) &&
			Rows.ActiveBrush.OutlineSettings.Color.GetSpecifiedColor().Equals(Chosen.Edge));
		const AcUiKitStyle::FButtonPaint Box = AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, bHighContrast);
		TestTrue(FString::Printf(TEXT("%s: the closed box is a Secondary button"), Variant),
			Dropdown->GetWidgetStyle().ComboButtonStyle.ButtonStyle.Normal.TintColor.GetSpecifiedColor().Equals(Box.Fill));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitDropdownOpenListSurvivesRefreshTest,
	"Mattekar.UI.Kit.Dropdown.OpenListSurvivesRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitDropdownOpenListSurvivesRefreshTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitDropdownTests;
	// #2467: a window re-sets its key and options on every refresh (the Vendor on each snapshot or
	// appraisal), and the open list must survive that; only a real change of choice closes it.
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized; the open list cannot be hosted here."));
		return true;
	}
	UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>(GetTransientPackage(), TEXT("TestCategory"));
	Dropdown->SetOptions(Options());
	TArray<FName> Changes;
	Dropdown->OnDropdownKeyChanged().AddLambda([&Changes](UAcUiDropdown&, FName Key) { Changes.Add(Key); });
	using FComboType = SComboBox<TSharedPtr<FString>>;
	const TSharedRef<FComboType> Combo = StaticCastSharedRef<FComboType>(Dropdown->TakeWidget());
	// A transient window (never shown) hosts the box, so the list opens as a hosted menu on the
	// application's menu stack, as in the game viewport.
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.ClientSize(FVector2D(400.0, 300.0))
		.SizingRule(ESizingRule::FixedSize)
		[
			SNew(SAcDropdownTestHost)
			[
				Combo
			]
		];
	FSlateApplication::Get().AddWindow(Window, false);
	ON_SCOPE_EXIT
	{
		if (Combo->IsOpen())
		{
			Combo->SetIsOpen(false);
		}
		FSlateApplication::Get().RequestDestroyWindow(Window);
	};
	Window->SlatePrepass(1.0f);

	Combo->SetIsOpen(true, false);
	if (!TestTrue(TEXT("the list opens in the hosting window"), Dropdown->IsOpen()))
	{
		return false;
	}
	TestTrue(TEXT("the kit knows a list is open (the tooltip hides then)"), UAcUiDropdown::IsAnyListOpen());

	TestTrue(TEXT("the window re-sets the shown key"), Dropdown->SetSelectedKey(Pack));
	TestTrue(TEXT("and the open list stays open"), Dropdown->IsOpen());
	Dropdown->SetOptions(Options());
	TestTrue(TEXT("the same options leave it open too"), Dropdown->IsOpen());
	TestEqual(TEXT("none of that is the player's change"), Changes.Num(), 0);

	// #9506: a gamepad marks options in the open list, and only its A chooses.
	TestTrue(TEXT("a gamepad moves in the list"), UAcUiDropdown::MoveInOpenList(1));
	TestTrue(TEXT("which stays open"), Dropdown->IsOpen());
	TestEqual(TEXT("with nothing chosen yet"), Changes.Num(), 0);

	TestTrue(TEXT("the window shows another key"), Dropdown->SetSelectedKey(Value));
	TestFalse(TEXT("which closes the list"), Dropdown->IsOpen());
	TestFalse(TEXT("and the kit knows it"), UAcUiDropdown::IsAnyListOpen());
	TestEqual(TEXT("and shows its label"), Dropdown->GetSelectedOption(), FString(TEXT("Value")));
	TestEqual(TEXT("still not the player's change"), Changes.Num(), 0);
	return true;
}

namespace AcUiKitDropdownTests
{
	/** The first widget under Root, Root included, whose type name starts with Type. */
	TSharedPtr<SWidget> FindByType(const TSharedRef<SWidget>& Root, const TCHAR* Type)
	{
		if (Root->GetType().ToString().StartsWith(Type))
		{
			return Root;
		}
		FChildren* Children = Root->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindByType(Children->GetChildAt(Index), Type))
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** Lays the open list out as a painted frame would, which is when it makes its rows. */
	void LayOutList(SWidget& List)
	{
		List.SlatePrepass(1.0f);
		List.Tick(FGeometry::MakeRoot(FVector2f(200.0f, 200.0f), FSlateLayoutTransform()), 0.0, 0.0f);
		List.SlatePrepass(1.0f);
	}

	/**
	 * How far the first label under Widget sits below the middle of the row holding it. Walks arranged
	 * geometry: the list's panel does not offer its rows through GetChildren.
	 */
	TOptional<float> LabelOffsetFromMiddle(const TSharedRef<SWidget>& Widget, const FGeometry& Geometry,
		const FGeometry* Row = nullptr)
	{
		if (Row && Widget->GetType() == FName(TEXT("STextBlock")))
		{
			// A text block draws from its top, however tall it is arranged.
			return static_cast<float>(Geometry.GetAbsolutePosition().Y + Widget->GetDesiredSize().Y * 0.5
				- Row->GetAbsolutePosition().Y - Row->GetLocalSize().Y * 0.5);
		}
		// SNew names a widget by the word it is given: SComboRow<OptionType>.
		if (Widget->GetType().ToString().StartsWith(TEXT("SComboRow")))
		{
			Row = &Geometry;
		}
		FArrangedChildren Arranged(EVisibility::Visible);
		Widget->ArrangeChildren(Geometry, Arranged);
		for (int32 Index = 0; Index < Arranged.Num(); ++Index)
		{
			const TOptional<float> Found =
				LabelOffsetFromMiddle(Arranged[Index].Widget, Arranged[Index].Geometry, Row);
			if (Found)
			{
				return Found;
			}
		}
		return {};
	}

	bool IsLabelCentred(const TSharedRef<SWidget>& List)
	{
		const TOptional<float> Offset = LabelOffsetFromMiddle(List,
			FGeometry::MakeRoot(FVector2f(200.0f, 200.0f), FSlateLayoutTransform()));
		return Offset && FMath::Abs(*Offset) <= 1.0f;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitDropdownListFollowsThemeTest,
	"Mattekar.UI.Kit.Dropdown.ListFollowsThemeChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitDropdownListFollowsThemeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitDropdownTests;
	// #9530: the open list's rows were never made again after a style change.
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized; the open list cannot be hosted here."));
		return true;
	}
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	if (!TestNotNull(TEXT("ac.Ui.Style exists"), Forced))
	{
		return false;
	}
	const int32 ForcedBefore = Forced->GetInt();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		Forced->Set(ForcedBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};
	Forced->Set(-1, ECVF_SetByConsole);
	const auto UseStyle = [](EAcUiStyle Style)
	{
		AcUiPresentation::SetUiStyleOverride(Style);
		AcUiTheme::Reload();
	};
	UseStyle(EAcUiStyle::Mattekar);

	UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiDropdown::StaticClass(), TEXT("ThemedList")));
	Dropdown->SetOptions(Options());
	using FComboType = SComboBox<TSharedPtr<FString>>;
	const TSharedRef<FComboType> Combo = StaticCastSharedRef<FComboType>(Dropdown->TakeWidget());
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.ClientSize(FVector2D(400.0, 300.0))
		.SizingRule(ESizingRule::FixedSize)
		[
			SNew(SAcDropdownTestHost)
			[
				Combo
			]
		];
	FSlateApplication::Get().AddWindow(Window, false);
	ON_SCOPE_EXIT
	{
		Combo->SetIsOpen(false);
		FSlateApplication::Get().RequestDestroyWindow(Window);
	};
	Window->SlatePrepass(1.0f);
	Combo->SetIsOpen(true, false);
	const TSharedPtr<SWidget> List = FindByType(Window, TEXT("SComboListType"));
	if (!TestTrue(TEXT("the open list is in the hosting window"), List.IsValid()))
	{
		return false;
	}
	LayOutList(*List);
	TestTrue(TEXT("a row's label starts in its middle"), IsLabelCentred(List.ToSharedRef()));
	TestTrue(TEXT("a gamepad marks the second option"), UAcUiDropdown::MoveInOpenList(1));

	// ACUI gives rows a set height, which the other themes leave to the label.
	UseStyle(EAcUiStyle::Acui);
	LayOutList(*List);
	TestTrue(TEXT("the theme change leaves the list open"), Dropdown->IsOpen());
	TestTrue(TEXT("and its rows take the new theme's layout, the label still in the middle"),
		IsLabelCentred(List.ToSharedRef()));
	const TArray<TSharedPtr<FString>> Marked =
		StaticCastSharedPtr<FComboType::SComboListType>(List)->GetSelectedItems();
	TestTrue(TEXT("and the marked option is kept"), Marked.Num() == 1 && *Marked[0] == TEXT("Name"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
