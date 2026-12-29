#include "Kit/AcUiKitSkin.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBarberWidget.h"
#include "AcChat.h"
#include "AcChatSettingsWidget.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLobbyScreen.h"
#include "AcMusicLabWidget.h"
#include "AcPreWorldRosterButton.h"
#include "AcPreWorldScreen.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcSettingsWidget.h"
#include "AcSettingsWidgetTestAccess.h"
#include "AcTargetHud.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiHeadedList.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSkinScrollBar.h"
#include "Kit/AcUiSkinTab.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiTextWrap.h"
#include "Kit/SAcUiSkinPaint.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/BasicLayoutWidgetSlot.h"
#include "Layout/Children.h"
#include "Layout/Geometry.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Types/PaintArgs.h"
#include "UObject/Package.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/SVirtualWindow.h"

// #8689: a control's pointer state maps to the skin's state names in each family's vocabulary, and its role and size
// to a family: the strongest interaction wins, a press is "held" where the family says so, and a short plated button
// takes its low piece.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinStateTest, "Mattekar.UI.Kit.Skin.States",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinStateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitSkin;
	TestTrue(TEXT("disabled beats a press"), GetInteraction(false, true, true) == EInteraction::Disabled);
	TestTrue(TEXT("a press beats a hover"), GetInteraction(true, true, true) == EInteraction::Pressed);
	TestTrue(TEXT("a hover"), GetInteraction(true, false, true) == EInteraction::Hover);
	TestTrue(TEXT("at rest"), GetInteraction(true, false, false) == EInteraction::Ready);

	TestEqual(TEXT("a button's press"), PressState(EInteraction::Pressed), FName(TEXT("pressed")));
	TestEqual(TEXT("a held family's press"), HeldState(EInteraction::Pressed), FName(TEXT("held")));
	TestEqual(TEXT("at rest is ready"), HeldState(EInteraction::Ready), FName(TEXT("ready")));
	TestEqual(TEXT("a check box held while on"), OnOffState(true, EInteraction::Pressed), FName(TEXT("on_held")));
	TestEqual(TEXT("a check box hovered while off"), OnOffState(false, EInteraction::Hover), FName(TEXT("off_hover")));
	TestEqual(TEXT("a disabled check box keeps its value"), OnOffState(true, EInteraction::Disabled),
		FName(TEXT("disabled_on")));
	TestEqual(TEXT("an unlit gem's press is held"), GemState(false, EInteraction::Pressed), FName(TEXT("held")));
	TestEqual(TEXT("a lit gem hovered"), GemState(true, EInteraction::Hover), FName(TEXT("on_hover")));
	TestEqual(TEXT("a disabled gem"), GemState(true, EInteraction::Disabled), FName(TEXT("disabled")));
	TestEqual(TEXT("a sign over a lit gem"), SignState(true), FName(TEXT("on")));

	TestEqual(TEXT("primary is red"), ButtonFamily(EAcUiButtonRole::Primary, 32.0f), FName(TEXT("button_red")));
	TestEqual(TEXT("destructive is red"), ButtonFamily(EAcUiButtonRole::Destructive, 32.0f), FName(TEXT("button_red")));
	TestEqual(TEXT("secondary is grey"), ButtonFamily(EAcUiButtonRole::Secondary, 32.0f), FName(TEXT("button_grey")));
	TestEqual(TEXT("a short button is low"), ButtonFamily(EAcUiButtonRole::Secondary, 24.0f),
		FName(TEXT("button_grey_low")));
	TestEqual(TEXT("an unknown height is full"), ButtonFamily(EAcUiButtonRole::Primary, 0.0f), FName(TEXT("button_red")));
	TestTrue(TEXT("an icon button has no plate"), ButtonFamily(EAcUiButtonRole::Icon, 32.0f).IsNone());
	TestEqual(TEXT("a large gem"), GemFamily(38.0f), FName(TEXT("gem")));
	TestEqual(TEXT("a small gem"), GemFamily(28.0f), FName(TEXT("gem_sm")));
	TestEqual(TEXT("a tiny gem"), GemFamily(20.0f), FName(TEXT("gem_xs")));
	TestEqual(TEXT("a toggle"), CheckFamily(EAcUiCheckBoxLook::Toggle), FName(TEXT("toggle")));
	return true;
}

// #8689: under ACUI's skin every family the kit asks for is there (so no control silently keeps its token drawing),
// and under Mattekar's and Classic's themes none is, so those draw exactly as before. A plated button follows: its
// style plates draw nothing while the skin paints it, and keep their rounded box otherwise.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinFallbackTest, "Mattekar.UI.Kit.Skin.Fallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinFallbackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	// A developer's forced theme (ac.Ui.Style) would win over the override below: the test chooses its own.
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};
	static const TCHAR* const Families[] = {
		TEXT("button_red"), TEXT("button_red_low"), TEXT("button_grey"), TEXT("button_grey_low"),
		TEXT("gem"), TEXT("gem_sm"), TEXT("gem_xs"), TEXT("check"), TEXT("radio"), TEXT("toggle"),
		TEXT("slider_track"), TEXT("slider_handle"), TEXT("scroll_track"), TEXT("scroll_thumb"),
		TEXT("drop"), TEXT("drop_list"), TEXT("drop_row"), TEXT("input"), TEXT("input_low"),
		TEXT("stepper_field"), TEXT("stepper_up"), TEXT("stepper_down"), TEXT("winbtn"), TEXT("winbtn_close"),
		TEXT("sym_character_xs"), TEXT("sym_spells_xs"), TEXT("sym_community_xs"), TEXT("sym_world_xs"),
	};
	const auto MakePrimary = []()
	{
		UAcUiButton* Button = NewObject<UAcUiButton>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiButton::StaticClass(), TEXT("SkinFallback")));
		Button->SetRole(EAcUiButtonRole::Primary);
		return Button;
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic})
	{
		AcUiPresentation::SetUiStyleOverride(Style);
		AcUiTheme::Reload();
		for (const TCHAR* Family : Families)
		{
			TestFalse(FString::Printf(TEXT("%s is not drawn from a skin under style %d"), Family,
				static_cast<int32>(Style)), AcUiKitSkin::HasFamily(Family));
		}
		const UAcUiButton* Button = MakePrimary();
		TestFalse(TEXT("a primary button keeps its own drawing"), Button->IsSkinDrawn());
		TestTrue(TEXT("so its plate draws"),
			Button->GetStyle().Normal.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);
	}

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	if (!AcUiKitSkin::HasFamily(TEXT("button_red")))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: its family checks are skipped"));
		return true;
	}
	for (const TCHAR* Family : Families)
	{
		TestTrue(FString::Printf(TEXT("ACUI has %s"), Family), AcUiKitSkin::HasFamily(Family));
	}
	const UAcUiButton* Button = MakePrimary();
	TestTrue(TEXT("a primary button is drawn from the skin"), Button->IsSkinDrawn());
	TestTrue(TEXT("so its own plate draws nothing"),
		Button->GetStyle().Normal.DrawAs.GetValue() == ESlateBrushDrawType::NoDrawType);

	// A dropdown refreshes from its current style: leaving ACUI must bring back the token arrow the skin hid.
	const FComboBoxStyle& Engine = FCoreStyle::Get().GetWidgetStyle<FComboBoxStyle>(TEXT("ComboBox"));
	const FComboBoxStyle Skinned = AcUiKitStyle::MakeDropdownStyle(Engine, false);
	TestTrue(TEXT("under ACUI the face carries the arrow"),
		Skinned.ComboButtonStyle.DownArrowImage.DrawAs.GetValue() == ESlateBrushDrawType::NoDrawType);
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiTheme::Reload();
	const FComboBoxStyle Restored = AcUiKitStyle::MakeDropdownStyle(Skinned, false);
	TestTrue(TEXT("after ACUI the token arrow draws again"),
		Restored.ComboButtonStyle.DownArrowImage.DrawAs.GetValue() == ESlateBrushDrawType::Image);
	return true;
}

// #8689: under ACUI a panel's scroll box is fitted with the skin's painter (its style slots draw nothing, at the
// skin's width); under Mattekar's theme and on a vellum page it keeps the kit's bar and nothing is fitted.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinScrollBarTest, "Mattekar.UI.Kit.Skin.ScrollBar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinScrollBarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};
	const auto MakeBuiltBox = []()
	{
		UScrollBox* Box = NewObject<UScrollBox>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UScrollBox::StaticClass(), TEXT("SkinScrollBar")));
		Box->TakeWidget();
		return Box;
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	UScrollBox* Plain = MakeBuiltBox();
	AcUiKitStyle::ApplyScrollBar(*Plain, false, EAcUiSurface::Panel, EAcUiScrollLook::Chain);
	TestFalse(TEXT("without a skin nothing is fitted"), AcUiSkinScrollBar::IsFitted(*Plain));
	TestEqual(TEXT("and the bar keeps the kit's width"), Plain->GetScrollbarThickness().X,
		static_cast<double>(AcUiKitStyle::ScrollBarThickness()));

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard) || !AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Chain))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: its scroll bar checks are skipped"));
		return true;
	}
	UScrollBox* Chain = MakeBuiltBox();
	AcUiKitStyle::ApplyScrollBar(*Chain, false, EAcUiSurface::Panel, EAcUiScrollLook::Chain);
	TestTrue(TEXT("under ACUI a panel's bar is fitted with the painter"), AcUiSkinScrollBar::IsFitted(*Chain));
	TestTrue(TEXT("so its thumb slot draws nothing"),
		Chain->GetWidgetBarStyle().NormalThumbImage.DrawAs.GetValue() == ESlateBrushDrawType::NoDrawType);
	TestEqual(TEXT("at the skin's width"), Chain->GetScrollbarThickness().X,
		static_cast<double>(AcUiKitStyle::ScrollBarThickness()));
	AcUiKitStyle::ApplyScrollBar(*Chain, false, EAcUiSurface::Panel, EAcUiScrollLook::Chain);
	TestTrue(TEXT("a refresh keeps the one painter"), AcUiSkinScrollBar::IsFitted(*Chain));

	UScrollBox* Page = MakeBuiltBox();
	AcUiKitStyle::ApplyScrollBar(*Page, false, EAcUiSurface::Vellum);
	TestFalse(TEXT("a vellum page keeps its ink bar"), AcUiSkinScrollBar::IsFitted(*Page));
	return true;
}

// #8714: a panel text area's internal scroll bars carry the skin painter (standard by default, chain for an
// inscription) at the skin's thickness, while vellum pages and non-skinned themes keep their own bar and restore
// SMultiLineEditableTextBox's default thickness on a live theme change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinTextAreaScrollBarTest, "Mattekar.UI.Kit.Skin.TextAreaScrollBar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinTextAreaScrollBarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();

	UAcUiTextArea* Area = NewObject<UAcUiTextArea>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiTextArea::StaticClass(), TEXT("SkinTextArea")));
	Area->TakeWidget();
	TestFalse(TEXT("without a skin the text area bar is not fitted"), Area->IsScrollBarSkinFitted());
	TestTrue(TEXT("and its thumb style draws"),
		Area->WidgetStyle.ScrollBarStyle.NormalThumbImage.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard) || !AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Chain))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: text area scroll bar checks are skipped"));
		return true;
	}
	TestTrue(TEXT("switching to ACUI fits the text area's bar"), Area->IsScrollBarSkinFitted());
	TestTrue(TEXT("its thumb style draws nothing while the painter paints it"),
		Area->WidgetStyle.ScrollBarStyle.NormalThumbImage.DrawAs.GetValue() == ESlateBrushDrawType::NoDrawType);
	const TSharedPtr<SWidget> SlateArea = Area->GetCachedWidget();
	TestTrue(TEXT("default look is Standard"),
		SlateArea.IsValid() && AcUiSkinScrollBar::GetFittedLookUnder(SlateArea.ToSharedRef()) == EAcUiScrollLook::Standard);

	Area->SetUseChainScrollBar(true);
	TestTrue(TEXT("inscription look switches to Chain"),
		SlateArea.IsValid() && AcUiSkinScrollBar::GetFittedLookUnder(SlateArea.ToSharedRef()) == EAcUiScrollLook::Chain);

	Area->SetSurface(EAcUiSurface::Vellum);
	TestFalse(TEXT("vellum surface silences the skin painter"), Area->IsScrollBarSkinFitted());
	TestTrue(TEXT("vellum surface restores its ink thumb"),
		Area->WidgetStyle.ScrollBarStyle.NormalThumbImage.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);

	Area->SetSurface(EAcUiSurface::Panel);
	TestTrue(TEXT("returning to panel re-enables the skin painter"), Area->IsScrollBarSkinFitted());

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiTheme::Reload();
	TestFalse(TEXT("leaving ACUI silences the text area painter"), Area->IsScrollBarSkinFitted());
	TestTrue(TEXT("leaving ACUI restores the kit thumb brush"),
		Area->WidgetStyle.ScrollBarStyle.NormalThumbImage.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);
	return true;
}

// #8714: a dropdown's open list draws drop_list at density with glow (MenuBorderBrush NoDrawType, padding 2) and fits
// AcUiSkinScrollBar onto its internal SScrollBar; Mattekar and Classic keep their own border and scroll bar.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinDropdownListTest, "Mattekar.UI.Kit.Skin.DropdownList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinDropdownListTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();

	UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiDropdown::StaticClass(), TEXT("SkinDropdown")));
	Dropdown->SetOptions({
		{TEXT("One"), FText::FromString(TEXT("One"))},
		{TEXT("Two"), FText::FromString(TEXT("Two"))},
	});
	Dropdown->TakeWidget();
	TestFalse(TEXT("without a skin the dropdown scroll bar is not fitted"), Dropdown->IsListScrollBarFitted());
	TestFalse(TEXT("without a skin the dropdown list frame is not skin-painted"), Dropdown->IsListFrameSkinPainted());
	TestTrue(TEXT("without a skin the dropdown's item panels clip to bounds"), Dropdown->AreListItemsClipped());
	TestTrue(TEXT("without a skin MenuBorderBrush draws"),
		Dropdown->GetWidgetStyle().ComboButtonStyle.MenuBorderBrush.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);
	TestTrue(TEXT("without a skin the list scroll bar thumb draws"),
		Dropdown->GetScrollBarStyle().NormalThumbImage.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard) || !AcUiKitSkin::HasFamily(AcUiKitStyle::DropdownFaceFamily))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: dropdown list checks are skipped"));
		return true;
	}
	TestTrue(TEXT("under ACUI the dropdown list frame is painted from drop_list"), Dropdown->IsListFrameSkinPainted());
	TestTrue(TEXT("under ACUI the dropdown's item panels still clip scrolled rows to bounds"),
		Dropdown->AreListItemsClipped());
	TestEqual(TEXT("open list padding stays at DropdownMenuPadding"),
		Dropdown->GetWidgetStyle().ComboButtonStyle.MenuBorderPadding,
		FMargin(AcUiKitMetrics::DropdownMenuPadding));
	TestTrue(TEXT("under ACUI the dropdown list scroll bar is fitted"), Dropdown->IsListScrollBarFitted());
	TestTrue(TEXT("its thumb style draws nothing while the painter paints it"),
		Dropdown->GetScrollBarStyle().NormalThumbImage.DrawAs.GetValue() == ESlateBrushDrawType::NoDrawType);
	TestEqual(TEXT("its style thickness matches the skin"),
		Dropdown->GetScrollBarStyle().Thickness, AcUiKitStyle::ScrollBarThickness());

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiTheme::Reload();
	TestFalse(TEXT("leaving ACUI silences the dropdown list scroll bar"), Dropdown->IsListScrollBarFitted());
	TestFalse(TEXT("leaving ACUI stops skin-painting the list frame"), Dropdown->IsListFrameSkinPainted());
	TestTrue(TEXT("leaving ACUI keeps the dropdown's item panels clipped to bounds"), Dropdown->AreListItemsClipped());
	TestTrue(TEXT("leaving ACUI restores MenuBorderBrush"),
		Dropdown->GetWidgetStyle().ComboButtonStyle.MenuBorderBrush.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);
	TestTrue(TEXT("leaving ACUI restores the kit scroll bar thumb"),
		Dropdown->GetScrollBarStyle().NormalThumbImage.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);
	return true;
}

// #8714: Chat (chain), Settings and Credits (standard, keeping row wrap reservation), and Target Details (chain) wear
// the skin painter under ACUI and leave Mattekar and Classic untouched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinWindowScrollBarsTest, "Mattekar.UI.Kit.Skin.WindowScrollBars",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinWindowScrollBarsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	FHudLayoutTestViewport Viewport;
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();

	UAcChatWidget* Chat = CreateWidget<UAcChatWidget>(Viewport.World);
	UAcTargetHudWidget* Target = CreateWidget<UAcTargetHudWidget>(Viewport.World);
	UAcSettingsWidget* Settings = CreateWidget<UAcSettingsWidget>(Viewport.World);
	if (!TestNotNull(TEXT("chat created"), Chat) || !TestNotNull(TEXT("target created"), Target) ||
		!TestNotNull(TEXT("settings created"), Settings))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Chat->RemoveFromParent();
		Target->RemoveFromParent();
		Settings->RemoveFromParent();
	};
	FAcSettingsWidgetTestAccess::Initialize(*Settings);
	Settings->ShowSettings(true, TEXT("Interface"));
	Chat->AddToViewport();
	Target->AddToViewport();
	Settings->AddToViewport();

	UScrollBox* ChatScroll = Cast<UScrollBox>(Chat->WidgetTree->FindWidget(TEXT("ChatScroll")));
	UScrollBox* TargetScroll = Cast<UScrollBox>(Target->WidgetTree->FindWidget(TEXT("TargetDetailsScroll")));
	UScrollBox* SettingsScroll = Cast<UScrollBox>(Settings->WidgetTree->FindWidget(TEXT("SettingsScroll")));
	UScrollBox* CreditsScroll = Cast<UScrollBox>(Settings->WidgetTree->FindWidget(TEXT("CreditsScroll")));
	if (!TestNotNull(TEXT("ChatScroll exists"), ChatScroll) ||
		!TestNotNull(TEXT("TargetDetailsScroll exists"), TargetScroll) ||
		!TestNotNull(TEXT("SettingsScroll exists"), SettingsScroll) ||
		!TestNotNull(TEXT("CreditsScroll exists"), CreditsScroll))
	{
		return false;
	}

	const double DefaultThickness = GetDefault<UScrollBox>()->GetScrollbarThickness().X;
	TestFalse(TEXT("Mattekar ChatScroll is not skin-fitted"), AcUiSkinScrollBar::IsFitted(*ChatScroll));
	TestFalse(TEXT("Mattekar TargetDetailsScroll is not skin-fitted"), AcUiSkinScrollBar::IsFitted(*TargetScroll));
	TestFalse(TEXT("Mattekar SettingsScroll is not skin-fitted"), AcUiSkinScrollBar::IsFitted(*SettingsScroll));
	TestFalse(TEXT("Mattekar CreditsScroll is not skin-fitted"), AcUiSkinScrollBar::IsFitted(*CreditsScroll));
	TestEqual(TEXT("Mattekar SettingsScroll keeps default thickness"), SettingsScroll->GetScrollbarThickness().X,
		DefaultThickness);

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard) || !AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Chain))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: window scroll bar checks are skipped"));
		return true;
	}
	const double SkinThickness = static_cast<double>(AcUiKitStyle::ScrollBarThickness());
	TestTrue(TEXT("ACUI ChatScroll is fitted with Chain"),
		AcUiSkinScrollBar::GetFittedLook(*ChatScroll) == EAcUiScrollLook::Chain);
	TestTrue(TEXT("ACUI TargetDetailsScroll is fitted with Chain"),
		AcUiSkinScrollBar::GetFittedLook(*TargetScroll) == EAcUiScrollLook::Chain);
	TestTrue(TEXT("ACUI SettingsScroll is fitted with Standard"),
		AcUiSkinScrollBar::GetFittedLook(*SettingsScroll) == EAcUiScrollLook::Standard);
	TestTrue(TEXT("ACUI CreditsScroll is fitted with Standard"),
		AcUiSkinScrollBar::GetFittedLook(*CreditsScroll) == EAcUiScrollLook::Standard);
	TestEqual(TEXT("ACUI SettingsScroll uses skin thickness"), SettingsScroll->GetScrollbarThickness().X, SkinThickness);
	const float AcuiReserved = AcUiTextWrap::ReserveScrollBarRoom(*SettingsScroll);
	TestTrue(TEXT("SettingsScroll reserves at least the skin bar's width"), AcuiReserved >= SkinThickness);

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiTheme::Reload();
	TestFalse(TEXT("leaving ACUI unfits ChatScroll"), AcUiSkinScrollBar::IsFitted(*ChatScroll));
	TestFalse(TEXT("leaving ACUI unfits TargetDetailsScroll"), AcUiSkinScrollBar::IsFitted(*TargetScroll));
	TestFalse(TEXT("leaving ACUI unfits SettingsScroll"), AcUiSkinScrollBar::IsFitted(*SettingsScroll));
	TestFalse(TEXT("leaving ACUI unfits CreditsScroll"), AcUiSkinScrollBar::IsFitted(*CreditsScroll));
	TestEqual(TEXT("leaving ACUI restores SettingsScroll thickness"), SettingsScroll->GetScrollbarThickness().X,
		DefaultThickness);
	return true;
}

// #8722: Barber, ChatSettings, MusicLab, Lobby (all four pages' lists and detail scrolls) and PreWorld
// (PreWorldRosterScroll and CreationSkillDetailScroll, leaving vellum PreWorldLoreScroll on ink) wear the Standard
// skin painter under ACUI and restore engine defaults on leave.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinRemainingScrollBoxesTest, "Mattekar.UI.Kit.Skin.RemainingScrollBoxes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinRemainingScrollBoxesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	const AcPreWorldScreenTests::FOldScreens Old;
	FHudLayoutTestViewport Viewport;
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();

	UAcBarberWidget* Barber = CreateWidget<UAcBarberWidget>(Viewport.World);
	UAcChatSettingsWidget* ChatSettings = CreateWidget<UAcChatSettingsWidget>(Viewport.World);
	UAcMusicLabWidget* MusicLab = CreateWidget<UAcMusicLabWidget>(Viewport.World);
	UAcLobbyScreen* Lobby = CreateWidget<UAcLobbyScreen>(Viewport.World);
	UAcPreWorldScreen* PreWorld = CreateWidget<UAcPreWorldScreen>(Viewport.World);
	if (!TestNotNull(TEXT("barber created"), Barber) ||
		!TestNotNull(TEXT("chat settings created"), ChatSettings) ||
		!TestNotNull(TEXT("music lab created"), MusicLab) ||
		!TestNotNull(TEXT("lobby created"), Lobby) ||
		!TestNotNull(TEXT("pre-world created"), PreWorld))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Barber->RemoveFromParent();
		ChatSettings->RemoveFromParent();
		MusicLab->RemoveFromParent();
		Lobby->RemoveFromParent();
		PreWorld->RemoveFromParent();
	};
	Lobby->NativeOnInitialized();
	FAcPreWorldScreenTestAccess::Initialize(*PreWorld);
	Barber->AddToViewport();
	ChatSettings->AddToViewport();
	MusicLab->AddToViewport();
	Lobby->AddToViewport();
	PreWorld->AddToViewport();

	struct FNamedScroll
	{
		const TCHAR* Name;
		UScrollBox* Scroll;
	};
	TArray<FNamedScroll> SkinnedScrolls;
	const auto RequireScroll = [this, &SkinnedScrolls](UUserWidget* Owner, const TCHAR* Name) -> bool
	{
		UScrollBox* Scroll = Cast<UScrollBox>(Owner->WidgetTree->FindWidget(FName(Name)));
		if (!TestNotNull(FString::Printf(TEXT("%s exists"), Name), Scroll))
		{
			return false;
		}
		SkinnedScrolls.Add({Name, Scroll});
		return true;
	};
	const bool bAllFound =
		RequireScroll(Barber, TEXT("BarberRowsScroll")) &&
		RequireScroll(ChatSettings, TEXT("ChatSettingsKinds")) &&
		RequireScroll(ChatSettings, TEXT("ChatSettingsEditorScroll")) &&
		RequireScroll(MusicLab, TEXT("MusicLabScroll")) &&
		RequireScroll(Lobby, TEXT("LobbyPlayDetailScroll")) &&
		RequireScroll(Lobby, TEXT("LobbyPlayServers")) &&
		RequireScroll(Lobby, TEXT("LobbyBrowseDetailScroll")) &&
		RequireScroll(Lobby, TEXT("LobbyBrowseServers")) &&
		RequireScroll(Lobby, TEXT("LobbyServersDetailScroll")) &&
		RequireScroll(Lobby, TEXT("LobbyServersList")) &&
		RequireScroll(Lobby, TEXT("LobbyAccountsDetailScroll")) &&
		RequireScroll(Lobby, TEXT("LobbyAccountsList")) &&
		RequireScroll(PreWorld, TEXT("PreWorldRosterScroll")) &&
		RequireScroll(PreWorld, TEXT("CreationSkillDetailScroll"));
	UScrollBox* LoreScroll = Cast<UScrollBox>(PreWorld->WidgetTree->FindWidget(TEXT("PreWorldLoreScroll")));
	UWidget* BrowseHeader = Lobby->WidgetTree->FindWidget(TEXT("LobbyBrowseColumns"));
	if (!bAllFound || !TestNotNull(TEXT("PreWorldLoreScroll exists"), LoreScroll) ||
		!TestNotNull(TEXT("LobbyBrowseColumns exists"), BrowseHeader))
	{
		return false;
	}

	const double DefaultThickness = GetDefault<UScrollBox>()->GetScrollbarThickness().X;
	for (const FNamedScroll& Entry : SkinnedScrolls)
	{
		TestFalse(FString::Printf(TEXT("Mattekar %s is not skin-fitted"), Entry.Name),
			AcUiSkinScrollBar::IsFitted(*Entry.Scroll));
		TestEqual(FString::Printf(TEXT("Mattekar %s keeps default thickness"), Entry.Name),
			Entry.Scroll->GetScrollbarThickness().X, DefaultThickness);
	}
	TestFalse(TEXT("Mattekar PreWorldLoreScroll is not skin-fitted"), AcUiSkinScrollBar::IsFitted(*LoreScroll));

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: remaining scroll box checks are skipped"));
		return true;
	}
	const double SkinThickness = static_cast<double>(AcUiKitStyle::ScrollBarThickness());
	for (const FNamedScroll& Entry : SkinnedScrolls)
	{
		TestTrue(FString::Printf(TEXT("ACUI %s is fitted with Standard"), Entry.Name),
			AcUiSkinScrollBar::GetFittedLook(*Entry.Scroll) == EAcUiScrollLook::Standard);
		TestEqual(FString::Printf(TEXT("ACUI %s uses skin thickness"), Entry.Name),
			Entry.Scroll->GetScrollbarThickness().X, SkinThickness);
	}
	TestFalse(TEXT("ACUI PreWorldLoreScroll stays on vellum (not skin-fitted)"), AcUiSkinScrollBar::IsFitted(*LoreScroll));
	// #8779: the community list's header sits inside its list's list_box (UAcUiHeadedList).
	const UAcUiHeadedList* BrowseTable = Cast<UAcUiHeadedList>(BrowseHeader->GetParent());
	if (TestNotNull(TEXT("LobbyBrowseColumns heads a table"), BrowseTable))
	{
		TestTrue(TEXT("ACUI puts LobbyBrowseColumns inside its list's list_box"), BrowseTable->IsHeadInListBox());
	}

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiTheme::Reload();
	for (const FNamedScroll& Entry : SkinnedScrolls)
	{
		TestFalse(FString::Printf(TEXT("leaving ACUI unfits %s"), Entry.Name),
			AcUiSkinScrollBar::IsFitted(*Entry.Scroll));
		TestEqual(FString::Printf(TEXT("leaving ACUI restores %s thickness"), Entry.Name),
			Entry.Scroll->GetScrollbarThickness().X, DefaultThickness);
	}
	TestFalse(TEXT("leaving ACUI keeps PreWorldLoreScroll unfitted"), AcUiSkinScrollBar::IsFitted(*LoreScroll));
	return true;
}

// #8689: fitted ACUI scroll bars arrange clickable up/down (or left/right) arrow caps around SScrollBarTrack while
// active and needed, keep desired size unchanged, step the bar when clicked, and collapse back to full-length Track
// when un-needed or inactive (Mattekar/Classic).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinScrollBarCapsTest, "Mattekar.UI.Kit.Skin.ScrollBarCaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinScrollBarCapsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	TestFalse(TEXT("Mattekar has no vertical standard cap pieces"),
		AcUiSkinScrollBar::HasCapPieces(EAcUiScrollLook::Standard, Orient_Vertical));
	TestFalse(TEXT("Mattekar has no horizontal chain cap pieces"),
		AcUiSkinScrollBar::HasCapPieces(EAcUiScrollLook::Chain, Orient_Horizontal));

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard) || !AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Chain))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: scroll bar cap checks are skipped"));
		return true;
	}
	TestTrue(TEXT("ACUI has vertical standard caps"),
		AcUiSkinScrollBar::HasCapPieces(EAcUiScrollLook::Standard, Orient_Vertical));
	TestTrue(TEXT("ACUI has vertical chain caps"),
		AcUiSkinScrollBar::HasCapPieces(EAcUiScrollLook::Chain, Orient_Vertical));
	TestTrue(TEXT("ACUI has horizontal standard caps"),
		AcUiSkinScrollBar::HasCapPieces(EAcUiScrollLook::Standard, Orient_Horizontal));
	TestTrue(TEXT("ACUI has horizontal chain caps"),
		AcUiSkinScrollBar::HasCapPieces(EAcUiScrollLook::Chain, Orient_Horizontal));

	const auto FindDescendant = [](const TSharedRef<SWidget>& Root, FName Type) -> TSharedPtr<SWidget>
	{
		TArray<TSharedRef<SWidget>> Level{Root};
		while (!Level.IsEmpty())
		{
			TArray<TSharedRef<SWidget>> Next;
			for (const TSharedRef<SWidget>& Widget : Level)
			{
				if (Widget->GetType() == Type)
				{
					return Widget;
				}
				FChildren* Children = Widget->GetChildren();
				for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
				{
					Next.Add(Children->GetChildAt(Index));
				}
			}
			Level = MoveTemp(Next);
		}
		return nullptr;
	};

	const FScrollBarStyle BarStyle = AcUiKitStyle::MakeSkinScrollBarNoDrawStyle();
	const float Thickness = AcUiKitStyle::ScrollBarThickness();
	const auto CheckOrientation = [&](EOrientation Orientation, EAcUiScrollLook Look, const TCHAR* Label)
	{
		float LastScrolled = -1.0f;
		const TSharedRef<SScrollBar> Bar = SNew(SScrollBar)
			.Orientation(Orientation)
			.Style(&BarStyle)
			.Padding(FMargin(0.0f))
			.OnUserScrolled_Lambda([&LastScrolled](float Offset) { LastScrolled = Offset; });
		Bar->SlatePrepass(1.0f);
		const FVector2D DesiredBefore = Bar->GetDesiredSize();

		TestTrue(FString::Printf(TEXT("%s fits cleanly"), Label), AcUiSkinScrollBar::Fit(Bar, Look));
		Bar->SetState(0.0f, 0.5f, false);
		Bar->SlatePrepass(1.0f);
		TestTrue(FString::Printf(TEXT("%s keeps desired size with caps"), Label),
			Bar->GetDesiredSize().Equals(DesiredBefore, 0.01f));

		const TSharedPtr<SWidget> Track = FindDescendant(Bar, TEXT("SScrollBarTrack"));
		const TSharedPtr<SWidget> Box = Track ? Track->GetParentWidget() : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s has cap box parent of Track"), Label), Box.Get()))
		{
			return;
		}
		const FVector2D BoxSize = Orientation == Orient_Horizontal ? FVector2D(200.0, Thickness)
			: FVector2D(Thickness, 200.0);
		const FGeometry BoxGeometry = FGeometry::MakeRoot(BoxSize, FSlateLayoutTransform());
		FArrangedChildren Arranged(EVisibility::Visible);
		Box->ArrangeChildren(BoxGeometry, Arranged);
		if (!TestEqual(FString::Printf(TEXT("%s arranges StartCap, Track, EndCap while needed"), Label), Arranged.Num(), 3))
		{
			return;
		}
		const int32 Axis = Orientation == Orient_Horizontal ? 0 : 1;
		const FGeometry StartGeom = Arranged[0].Geometry;
		const FGeometry TrackGeom = Arranged[1].Geometry;
		const FGeometry EndGeom = Arranged[2].Geometry;
		const float TrackStart = static_cast<float>(BoxGeometry.AbsoluteToLocal(TrackGeom.GetAbsolutePosition())[Axis]);
		const float EndStart = static_cast<float>(BoxGeometry.AbsoluteToLocal(EndGeom.GetAbsolutePosition())[Axis]);
		TestEqual(FString::Printf(TEXT("%s track starts right after StartCap"), Label),
			TrackStart, static_cast<float>(StartGeom.GetLocalSize()[Axis]), 0.1f);
		TestEqual(FString::Printf(TEXT("%s track spans exact space between caps"), Label),
			static_cast<float>(TrackGeom.GetLocalSize()[Axis]),
			200.0f - static_cast<float>(StartGeom.GetLocalSize()[Axis]) - static_cast<float>(EndGeom.GetLocalSize()[Axis]),
			0.1f);
		TestEqual(FString::Printf(TEXT("%s EndCap sits flush at bar end"), Label),
			EndStart + static_cast<float>(EndGeom.GetLocalSize()[Axis]), 200.0f, 0.1f);

		const FPointerEvent DownEvent(0, FVector2D::ZeroVector, FVector2D::ZeroVector, TSet<FKey>{EKeys::LeftMouseButton},
			EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		const FReply DownReply = Arranged[2].Widget->OnMouseButtonDown(EndGeom, DownEvent);
		TestTrue(FString::Printf(TEXT("%s EndCap handles click"), Label), DownReply.IsEventHandled());
		TestTrue(FString::Printf(TEXT("%s EndCap steps bar forward"), Label), Bar->DistanceFromTop() > 0.0f);
		TestTrue(FString::Printf(TEXT("%s EndCap invokes OnUserScrolled"), Label), LastScrolled > 0.0f);
		Arranged[2].Widget->OnMouseButtonUp(EndGeom, DownEvent);

		const float AfterForward = Bar->DistanceFromTop();
		const FReply UpReply = Arranged[0].Widget->OnMouseButtonDown(StartGeom, DownEvent);
		TestTrue(FString::Printf(TEXT("%s StartCap handles click"), Label), UpReply.IsEventHandled());
		TestTrue(FString::Printf(TEXT("%s StartCap steps bar back"), Label), Bar->DistanceFromTop() < AfterForward);
		Arranged[0].Widget->OnMouseButtonUp(StartGeom, DownEvent);

		// When scrolling is not needed, caps disappear and Track spans the full box.
		Bar->SetState(0.0f, 1.0f, false);
		FArrangedChildren IdleArranged(EVisibility::Visible);
		Box->ArrangeChildren(BoxGeometry, IdleArranged);
		TestEqual(FString::Printf(TEXT("%s arranges Track alone when not needed"), Label), IdleArranged.Num(), 1);
		if (IdleArranged.Num() == 1)
		{
			TestTrue(FString::Printf(TEXT("%s Track spans full length when not needed"), Label),
				FMath::IsNearlyEqual(IdleArranged[0].Geometry.GetLocalSize()[Axis], 200.0, 0.1));
		}

		// When deactivated (leaving ACUI), caps disappear even while needed.
		Bar->SetState(0.0f, 0.5f, false);
		AcUiSkinScrollBar::SetActive(*Bar, false);
		FArrangedChildren InactiveArranged(EVisibility::Visible);
		Box->ArrangeChildren(BoxGeometry, InactiveArranged);
		TestEqual(FString::Printf(TEXT("%s arranges Track alone when inactive"), Label), InactiveArranged.Num(), 1);
	};

	CheckOrientation(Orient_Vertical, EAcUiScrollLook::Standard, TEXT("Vertical Standard"));
	CheckOrientation(Orient_Vertical, EAcUiScrollLook::Chain, TEXT("Vertical Chain"));
	CheckOrientation(Orient_Horizontal, EAcUiScrollLook::Standard, TEXT("Horizontal Standard"));
	CheckOrientation(Orient_Horizontal, EAcUiScrollLook::Chain, TEXT("Horizontal Chain"));

	// Watching a UScrollBox relaxes SScrollBox clipping so cap/thumb glows can overhang while keeping SScrollPanel
	// clipped to ClipToBounds; Unwatch restores SScrollBox clipping so Mattekar/Classic stay unchanged.
	UWidgetTree* ScrollTree = NewObject<UWidgetTree>(GetTransientPackage());
	UScrollBox* WatchedBox = ScrollTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("WatchedScrollBox"));
	const TSharedRef<SWidget> WatchedSlate = WatchedBox->TakeWidget();
	ON_SCOPE_EXIT
	{
		AcUiSkinScrollBar::Unwatch(*WatchedBox);
		WatchedBox->ReleaseSlateResources(true);
	};
	const TSharedPtr<SWidget> ScrollPanel = FindDescendant(WatchedSlate, TEXT("SScrollPanel"));
	TestEqual(TEXT("UScrollBox starts with ClipToBounds"), WatchedSlate->GetClipping(), EWidgetClipping::ClipToBounds);
	AcUiSkinScrollBar::Watch(*WatchedBox, EAcUiScrollLook::Standard);
	TestEqual(TEXT("watched ACUI UScrollBox relaxes outer clip to Inherit"),
		WatchedSlate->GetClipping(), EWidgetClipping::Inherit);
	if (TestNotNull(TEXT("SScrollPanel exists inside UScrollBox"), ScrollPanel.Get()))
	{
		TestEqual(TEXT("SScrollPanel keeps ClipToBounds while outer box inherits"),
			ScrollPanel->GetClipping(), EWidgetClipping::ClipToBounds);
	}
	AcUiSkinScrollBar::Unwatch(*WatchedBox);
	TestEqual(TEXT("unwatching restores UScrollBox ClipToBounds"),
		WatchedSlate->GetClipping(), EWidgetClipping::ClipToBounds);

	// Paint checks: track stays strictly between caps (never behind them) and thumb's cross-axis box matches the
	// track and caps after fractional-pad alignment (vertical & horizontal, standard & chain).
	if (FApp::CanEverRender())
	{
		const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(256.0, 256.0));
		FHittestGrid Grid;
		const FPaintArgs PaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
		const auto CheckPaintBounds = [&](EOrientation Orientation, EAcUiScrollLook Look, const TCHAR* Label)
		{
			const TSharedRef<SScrollBar> Bar = SNew(SScrollBar)
				.Orientation(Orientation)
				.Style(&BarStyle)
				.Padding(FMargin(0.0f));
			TestTrue(FString::Printf(TEXT("%s paint fit"), Label), AcUiSkinScrollBar::Fit(Bar, Look));
			Bar->SetState(0.25f, 0.35f, false);
			Bar->SlatePrepass(1.0f);
			const TSharedPtr<SWidget> TrackWidget = FindDescendant(Bar, TEXT("SScrollBarTrack"));
			const TSharedPtr<SWidget> BoxWidget = TrackWidget ? TrackWidget->GetParentWidget() : nullptr;
			if (!BoxWidget)
			{
				return;
			}
			const FVector2D BoxSize = Orientation == Orient_Horizontal ? FVector2D(200.0, Thickness)
				: FVector2D(Thickness, 200.0);
			const FGeometry BoxGeometry = FGeometry::MakeRoot(BoxSize, FSlateLayoutTransform());
			FSlateWindowElementList Elements(Window);
			BoxWidget->Paint(PaintArgs, BoxGeometry, FSlateRect(0.0f, 0.0f, 256.0f, 256.0f), Elements, 0,
				FWidgetStyle(), true);

			const bool bHorizontal = Orientation == Orient_Horizontal;
			const bool bChain = Look == EAcUiScrollLook::Chain;
			const AcUiSkin::FPiece* TrackPiece = AcUiSkin::Find(bHorizontal
				? (bChain ? TEXT("hscroll_chain_track_tile") : TEXT("hscroll_track"))
				: (bChain ? TEXT("scroll_chain_track_tile") : TEXT("scroll_track")));
			const AcUiSkin::FPiece* StartCapPiece = AcUiSkin::Find(bHorizontal
				? (bChain ? TEXT("hscroll_chain_cap_left") : TEXT("hscroll_cap_left"))
				: (bChain ? TEXT("scroll_chain_cap_up") : TEXT("scroll_cap_up")), TEXT("ready"));
			const AcUiSkin::FPiece* ThumbPiece = AcUiSkin::Find(bHorizontal
				? (bChain ? TEXT("hscroll_chain_thumb") : TEXT("hscroll_thumb"))
				: (bChain ? TEXT("scroll_chain_thumb") : TEXT("scroll_thumb")), TEXT("ready"));
			if (!TrackPiece || !StartCapPiece || !ThumbPiece)
			{
				return;
			}
			const auto ProxyOf = [](const FSlateBrush& Brush)
			{
				return Brush.GetRenderingResource(Brush.ImageSize, 1.0f).GetResourceProxy();
			};
			const FSlateShaderResourceProxy* TrackProxy = ProxyOf(*TrackPiece->PickSet(1.0f).Brush);
			const FSlateShaderResourceProxy* ThumbProxy = ProxyOf(*ThumbPiece->PickSet(1.0f).Brush);
			const int32 Axis = bHorizontal ? 0 : 1;
			const int32 CrossAxis = bHorizontal ? 1 : 0;
			const float CapLen = static_cast<float>(StartCapPiece->GetBoxSize()[Axis]);
			bool bSawTrack = false;
			bool bSawThumb = false;
			for (const FSlateBoxElement& Box :
				Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
			{
				const FVector2f Origin(Box.GetRenderTransform().GetTranslation());
				const FVector2f DrawnSize(Box.GetRenderTransform().GetMatrix().TransformVector(Box.GetLocalSize()));
				if (Box.GetResourceProxy() == TrackProxy)
				{
					bSawTrack = true;
					TestEqual(FString::Printf(TEXT("%s track starts at cap end"), Label), Origin[Axis], CapLen, 0.05f);
					TestEqual(FString::Printf(TEXT("%s track ends at far cap"), Label),
						Origin[Axis] + DrawnSize[Axis], 200.0f - CapLen, 0.05f);
					TestEqual(FString::Printf(TEXT("%s track cross origin is 0"), Label), Origin[CrossAxis], 0.0f, 0.05f);
					TestEqual(FString::Printf(TEXT("%s track cross width matches Thickness"), Label),
						DrawnSize[CrossAxis], Thickness, 0.05f);
				}
				else if (Box.GetResourceProxy() == ThumbProxy)
				{
					bSawThumb = true;
					// Drawn from the set for this scale: the handle sits at [0, Thickness] whatever that set's rounding
					// of the pad (set 160: 22 leading of 45 pad texels; set 100: 14 of 28).
					const float Density = ThumbPiece->PickSet(1.0f).TexelsPerUnit;
					const float TotalPadTexels = FMath::RoundToFloat(2.0f * ThumbPiece->Pad * Density);
					const float LeadingUnits = FMath::FloorToFloat(TotalPadTexels * 0.5f) / Density;
					const float TrailingUnits = (TotalPadTexels - FMath::FloorToFloat(TotalPadTexels * 0.5f)) / Density;
					TestEqual(FString::Printf(TEXT("%s thumb art leading cross edge is 0"), Label),
						Origin[CrossAxis] + LeadingUnits, 0.0f, 0.05f);
					TestEqual(FString::Printf(TEXT("%s thumb art trailing cross edge matches Thickness"), Label),
						Origin[CrossAxis] + DrawnSize[CrossAxis] - TrailingUnits, Thickness, 0.05f);
				}
			}
			TestTrue(FString::Printf(TEXT("%s painted track"), Label), bSawTrack);
			TestTrue(FString::Printf(TEXT("%s painted thumb"), Label), bSawThumb);
		};
		CheckPaintBounds(Orient_Vertical, EAcUiScrollLook::Standard, TEXT("Vertical Standard"));
		CheckPaintBounds(Orient_Vertical, EAcUiScrollLook::Chain, TEXT("Vertical Chain"));
		CheckPaintBounds(Orient_Horizontal, EAcUiScrollLook::Standard, TEXT("Horizontal Standard"));
		CheckPaintBounds(Orient_Horizontal, EAcUiScrollLook::Chain, TEXT("Horizontal Chain"));
	}
	return true;
}

// #8689: premultiplied ACUI whole pieces (check_on, check_disabled_on, radio_on) keep their green fill strictly inside
// the gold frame under Slate bilinear filtering and mips at both UI scale 1.0 and 1.5, with no green bleed outside.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinCheckNoGreenHaloTest, "Mattekar.UI.Kit.Skin.CheckNoGreenHalo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinCheckNoGreenHaloTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Check halo check requires a Slate renderer."));
		return true;
	}
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	ON_SCOPE_EXIT
	{
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiTheme::Reload();
	};
	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkin::Find(TEXT("check"), TEXT("on")) || !AcUiSkin::Find(TEXT("radio"), TEXT("on")))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: halo checks are skipped."));
		return true;
	}

	const FLinearColor GroundColor = FLinearColor::FromSRGBColor(FColor(0x14, 0x0E, 0x0A, 0xFF));
	struct FTargetPiece { const TCHAR* Family; const TCHAR* State; };
	const FTargetPiece Pieces[] = {
		{TEXT("check"), TEXT("on")},
		{TEXT("check"), TEXT("disabled_on")},
		{TEXT("radio"), TEXT("on")},
	};
	const FVector2f BoxSize(20.0f, 20.0f);
	const FIntPoint LayoutSize(64, 64);
	const FVector2f CenterPos(22.0f, 22.0f);

	for (const FTargetPiece& Entry : Pieces)
	{
		const AcUiSkin::FPiece* Piece = AcUiSkin::Find(Entry.Family, Entry.State);
		if (!Piece)
		{
			continue;
		}
		const TSharedRef<SWidget> Board = SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.BorderBackgroundColor(GroundColor)
			.Padding(0.0f)
			[
				SNew(SAcUiSkinPaint)
				.Paint([Piece, CenterPos, BoxSize](const SWidget&, const FGeometry& Geometry,
					FSlateWindowElementList& OutDrawElements, int32 LayerId, ESlateDrawEffect Effect,
					const FLinearColor& Tint)
				{
					AcUiSkin::Draw(*Piece, OutDrawElements, LayerId, Geometry, CenterPos, BoxSize, Effect, Tint);
					return LayerId;
				})
			];

		for (const float Scale : {1.0f, 1.5f})
		{
			const FIntPoint PixelSize(FMath::RoundToInt(LayoutSize.X * Scale), FMath::RoundToInt(LayoutSize.Y * Scale));
			FWidgetRenderer* Renderer = new FWidgetRenderer(true);
			ON_SCOPE_EXIT { BeginCleanup(Renderer); };
			UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(FVector2D(PixelSize), TF_Bilinear, true);
			if (!TestNotNull(TEXT("render target created"), Target))
			{
				return false;
			}
			ON_SCOPE_EXIT { Target->ReleaseResource(); };
			Renderer->DrawWidget(Target, Board, Scale, FVector2D(PixelSize), 0.0f);
			FlushRenderingCommands();
			TArray<FColor> Pixels;
			FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
			if (!TestTrue(TEXT("pixels read"), Resource && Resource->ReadPixels(Pixels) &&
				Pixels.Num() == PixelSize.X * PixelSize.Y))
			{
				return false;
			}
			const int32 CenterPx = FMath::RoundToInt(32.0f * Scale);
			const int32 InnerHalf = FMath::CeilToInt(10.5f * Scale);
			const int32 OuterHalf = FMath::FloorToInt(20.0f * Scale);
			int32 MaxGreenExcess = -255;
			for (int32 Y = CenterPx - OuterHalf; Y <= CenterPx + OuterHalf; ++Y)
			{
				for (int32 X = CenterPx - OuterHalf; X <= CenterPx + OuterHalf; ++X)
				{
					if (FMath::Abs(X - CenterPx) <= InnerHalf && FMath::Abs(Y - CenterPx) <= InnerHalf)
					{
						continue;
					}
					const FColor& Px = Pixels[Y * PixelSize.X + X];
					const int32 Excess = static_cast<int32>(Px.G) - FMath::Max<int32>(Px.R, Px.B);
					MaxGreenExcess = FMath::Max(MaxGreenExcess, Excess);
				}
			}
			TestTrue(FString::Printf(TEXT("%s_%s at scale %.1f has no green halo outside frame (max G-max(R,B)=%d)"),
				Entry.Family, Entry.State, Scale, MaxGreenExcess), MaxGreenExcess <= 0);
		}
	}
	return true;
}

// #8689: under ACUI, vertical kit list containers holding UAcUiListRow or UAcPreWorldRosterButton draw the skin's
// list_box frame around rows and scrollbar and inset their content cleanly inside its gold rim; non-list scroll boxes
// and Mattekar/Classic stay unframed with zero padding.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSkinListBoxFrameTest, "Mattekar.UI.Kit.Skin.ListBoxFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSkinListBoxFrameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	const auto GetChildPadding = [](UScrollBox& Box) -> FMargin
	{
		const TSharedPtr<SWidget> Root = Box.GetCachedWidget();
		if (!Root || Root->GetType() != TEXT("SScrollBox") || !Root->GetChildren())
		{
			return FMargin(0.0f);
		}
		using FScrollBoxSlot = TSingleWidgetChildrenWithBasicLayoutSlot<EInvalidateWidgetReason::None>;
		return static_cast<FScrollBoxSlot*>(Root->GetChildren())->GetPadding();
	};

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	if (!AcUiSkin::Find(TEXT("list_box")) || !AcUiSkinScrollBar::HasPieces(EAcUiScrollLook::Standard))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: list_box checks are skipped"));
		return true;
	}

	UPackage* Package = GetTransientPackage();
	UScrollBox* RowList = NewObject<UScrollBox>(Package,
		MakeUniqueObjectName(Package, UScrollBox::StaticClass(), TEXT("ListBoxRows")));
	UAcUiListRow* Row = NewObject<UAcUiListRow>(Package,
		MakeUniqueObjectName(Package, UAcUiListRow::StaticClass(), TEXT("ListBoxRow")));
	TArray<FAcUiListColumn> Columns;
	Columns.AddDefaulted();
	Row->SetColumns(Columns);
	Row->SetCells({FText::FromString(TEXT("Holtburg"))});
	Row->SetSelected(true);
	RowList->AddChild(Row);
	const TSharedRef<SWidget> RowListSlate = RowList->TakeWidget();
	ON_SCOPE_EXIT { AcUiSkinScrollBar::Unwatch(*RowList); RowList->ReleaseSlateResources(true); };

	AcUiKitStyle::ApplyScrollBar(*RowList, false, EAcUiSurface::Panel, EAcUiScrollLook::Standard);
	TestTrue(TEXT("ACUI frames a list scroll box with list_box"), AcUiSkinScrollBar::HasListBoxFrame(*RowList));
	TestEqual(TEXT("ACUI insets list content inside list_box rim"), GetChildPadding(*RowList).Left, 2.0f, 0.01f);

	// #8689 (F04): a list in list_box gives up its bar's room while nothing scrolls, and a header over it follows;
	// a box outside list_box keeps the room (#2475).
	TestEqual(TEXT("a list in list_box keeps no bar room while nothing scrolls"),
		AcUiTextWrap::ReserveScrollBarRoom(*RowList), 0.0f, 0.01f);
	TestEqual(TEXT("so a header over it steps in by nothing"), AcUiTextWrap::ScrollBarRoomNow(*RowList), 0.0f, 0.01f);
	UScrollBox* PlainBox = NewObject<UScrollBox>(Package,
		MakeUniqueObjectName(Package, UScrollBox::StaticClass(), TEXT("PlainScroll")));
	PlainBox->TakeWidget();
	ON_SCOPE_EXIT { PlainBox->ReleaseSlateResources(true); };
	TestTrue(TEXT("a box outside list_box keeps its bar's room"), AcUiTextWrap::ReserveScrollBarRoom(*PlainBox) > 0.0f);
	TestTrue(TEXT("and a header over it steps in by that room"), AcUiTextWrap::ScrollBarRoomNow(*PlainBox) > 0.0f);

	// Paint order: list_box must paint strictly underneath the rows and their text (never darkening them).
	RowListSlate->SlatePrepass(1.0f);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(400.0, 200.0));
	FSlateWindowElementList Elements(Window);
	FHittestGrid Grid;
	const FPaintArgs PaintArgs(nullptr, Grid, FVector2D::ZeroVector, FApp::GetCurrentTime(), FApp::GetDeltaTime());
	const FGeometry ListGeom = FGeometry::MakeRoot(FVector2D(400.0, 200.0), FSlateLayoutTransform());
	RowListSlate->Paint(PaintArgs, ListGeom, ListGeom.GetLayoutBoundingRect(), Elements, 0, FWidgetStyle(), true);

	int32 MinTextLayer = MAX_int32;
	for (const FSlateShapedTextElement& Text :
		Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_ShapedText)>())
	{
		MinTextLayer = FMath::Min(MinTextLayer, Text.GetLayer());
	}
	for (const FSlateTextElement& Text :
		Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>())
	{
		MinTextLayer = FMath::Min(MinTextLayer, Text.GetLayer());
	}
	TestTrue(TEXT("row text drew"), MinTextLayer != MAX_int32);

	// Which skin piece a draw element came from is known only by its texture's resource proxy, and the null
	// renderer of a headless (-nullrhi) run gives every brush the same empty one, so the piece checks need a
	// Slate renderer (#8767).
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No Slate renderer: the list_box paint-order checks are skipped"));
	}
	else
	{
		const AcUiSkin::FPiece* ListBoxPiece = AcUiSkin::Find(TEXT("list_box"));
		const AcUiSkin::FPiece* SelectedRowPiece = AcUiSkin::Find(TEXT("row"), TEXT("selected"));
		const auto ProxyOf = [](const FSlateBrush& Brush)
		{
			return Brush.GetRenderingResource(Brush.ImageSize, 1.0f).GetResourceProxy();
		};
		const FSlateShaderResourceProxy* ListBoxProxy = ListBoxPiece ? ProxyOf(*ListBoxPiece->PickSet(1.0f).Brush) : nullptr;
		const FSlateShaderResourceProxy* RowProxy = SelectedRowPiece ? ProxyOf(*SelectedRowPiece->PickSet(1.0f).Brush) : nullptr;
		int32 MaxListBoxLayer = INDEX_NONE;
		int32 MinRowLayer = MAX_int32;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			if (ListBoxProxy && Box.GetResourceProxy() == ListBoxProxy)
			{
				MaxListBoxLayer = FMath::Max(MaxListBoxLayer, Box.GetLayer());
			}
			if (RowProxy && Box.GetResourceProxy() == RowProxy)
			{
				MinRowLayer = FMath::Min(MinRowLayer, Box.GetLayer());
			}
		}
		TestTrue(TEXT("list_box and selected row both drew"), MaxListBoxLayer != INDEX_NONE && MinRowLayer != MAX_int32);
		TestTrue(FString::Printf(TEXT("list_box (layer %d) paints strictly below selected row (layer %d)"),
			MaxListBoxLayer, MinRowLayer), MaxListBoxLayer < MinRowLayer);
		TestTrue(FString::Printf(TEXT("list_box (layer %d) paints strictly below row text (layer %d)"),
			MaxListBoxLayer, MinTextLayer), MaxListBoxLayer < MinTextLayer);
	}

	// Pre-world roster rows inside a VBox container also receive list_box.
	UScrollBox* RosterList = NewObject<UScrollBox>(Package,
		MakeUniqueObjectName(Package, UScrollBox::StaticClass(), TEXT("ListBoxRoster")));
	UVerticalBox* RosterVBox = NewObject<UVerticalBox>(Package,
		MakeUniqueObjectName(Package, UVerticalBox::StaticClass(), TEXT("ListBoxRosterVBox")));
	UAcPreWorldRosterButton* RosterRow = NewObject<UAcPreWorldRosterButton>(Package,
		MakeUniqueObjectName(Package, UAcPreWorldRosterButton::StaticClass(), TEXT("ListBoxRosterRow")));
	RosterVBox->AddChildToVerticalBox(RosterRow);
	RosterList->AddChild(RosterVBox);
	RosterList->TakeWidget();
	ON_SCOPE_EXIT { AcUiSkinScrollBar::Unwatch(*RosterList); RosterList->ReleaseSlateResources(true); };

	AcUiKitStyle::ApplyScrollBar(*RosterList, false, EAcUiSurface::Panel, EAcUiScrollLook::Standard);
	TestTrue(TEXT("ACUI frames a pre-world roster scroll box with list_box"),
		AcUiSkinScrollBar::HasListBoxFrame(*RosterList));

	// Plain text scroll box (non-list) stays unframed.
	UScrollBox* PlainScroll = NewObject<UScrollBox>(Package,
		MakeUniqueObjectName(Package, UScrollBox::StaticClass(), TEXT("ListBoxPlain")));
	UTextBlock* Prose = NewObject<UTextBlock>(Package,
		MakeUniqueObjectName(Package, UTextBlock::StaticClass(), TEXT("ListBoxProse")));
	PlainScroll->AddChild(Prose);
	PlainScroll->TakeWidget();
	ON_SCOPE_EXIT { AcUiSkinScrollBar::Unwatch(*PlainScroll); PlainScroll->ReleaseSlateResources(true); };

	AcUiKitStyle::ApplyScrollBar(*PlainScroll, false, EAcUiSurface::Panel, EAcUiScrollLook::Standard);
	TestFalse(TEXT("ACUI does not wrap non-list scroll boxes in list_box"),
		AcUiSkinScrollBar::HasListBoxFrame(*PlainScroll));
	TestEqual(TEXT("non-list scroll box keeps zero padding"), GetChildPadding(*PlainScroll).Left, 0.0f, 0.01f);

	// Leaving ACUI removes list_box and restores original zero padding.
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiTheme::Reload();
	AcUiKitStyle::ApplyScrollBar(*RowList, false, EAcUiSurface::Panel, EAcUiScrollLook::Standard);
	TestFalse(TEXT("Mattekar clears list_box framing"), AcUiSkinScrollBar::HasListBoxFrame(*RowList));
	TestEqual(TEXT("Mattekar restores zero padding"), GetChildPadding(*RowList).Left, 0.0f, 0.01f);
	return true;
}

// #8689: ACUI page tabs join flush along tab_line (zero horizontal gap, tab_line painted under the selected tab) and
// carry symmetric vertical padding on both HUD and Shell surfaces so descenders ("y" in "Play") clear tab_line at
// Text Scale 1.0 and 1.5; Mattekar keeps its own spacing and zero min-height.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinTabGeometryAndDescendersTest,
	"Mattekar.UI.Theme.Skin.TabGeometryAndDescenders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinTabGeometryAndDescendersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	const TOptional<float> TextScaleBefore = AcUiPresentation::GetTextScaleOverride();
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		AcUiPresentation::SetTextScaleOverride(TextScaleBefore);
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	const auto MakeStrip = [](bool bShell)
	{
		UAcUiTabStrip* Strip = NewObject<UAcUiTabStrip>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiTabStrip::StaticClass(), TEXT("SkinTabGeom")));
		if (bShell)
		{
			Strip->SetShellFocusable(true);
		}
		Strip->SetStyle(EAcUiTabStripStyle::Tabs);
		Strip->SetLabels({FText::FromString(TEXT("Play")), FText::FromString(TEXT("Browse Servers"))});
		return Strip;
	};

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiTheme::Reload();

	UAcUiTabStrip* MattekarShell = MakeStrip(true);
	const TSharedRef<SWidget> MattekarRoot = MattekarShell->TakeWidget();
	ON_SCOPE_EXIT { MattekarShell->ReleaseSlateResources(true); };
	MattekarRoot->SlatePrepass(1.0f);
	const UAcUiKitButton* MattekarTab0 = Cast<UAcUiKitButton>(MattekarShell->GetTabButton(0));
	if (TestNotNull(TEXT("Mattekar shell tab 0 exists"), MattekarTab0))
	{
		TestEqual(TEXT("Mattekar tab keeps its top padding"), MattekarTab0->GetStyle().NormalPadding.Top,
			AcUiKitMetrics::TabPaddingTop, 0.01f);
	}

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();
	const AcUiSkin::FPiece* TabLine = AcUiSkin::Find(TEXT("tab_line"));
	if (!AcUiSkinTab::IsShown(TEXT("tab")) || !TabLine)
	{
		AddWarning(TEXT("ACUI's kit is not imported here: tab geometry checks are skipped"));
		return true;
	}

	const float LineThickness = static_cast<float>(TabLine->GetBoxSize().Y);
	for (const bool bShell : {false, true})
	{
		UAcUiTabStrip* Strip = MakeStrip(bShell);
		const TSharedRef<SWidget> Root = Strip->TakeWidget();
		ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
		const TCHAR* SurfaceLabel = bShell ? TEXT("Shell") : TEXT("Hud");

		for (const float Scale : {1.0f, 1.5f})
		{
			AcUiPresentation::SetTextScaleOverride(Scale);
			AcUiTheme::Reload();
			Root->SlatePrepass(1.0f);

			const UAcUiKitButton* Tab0 = Cast<UAcUiKitButton>(Strip->GetTabButton(0));
			const UAcUiKitButton* Tab1 = Cast<UAcUiKitButton>(Strip->GetTabButton(1));
			if (!TestNotNull(TEXT("ACUI tab 0 exists"), Tab0) || !TestNotNull(TEXT("ACUI tab 1 exists"), Tab1))
			{
				return false;
			}
			TestEqual(FString::Printf(TEXT("ACUI %s %.1fx symmetric top padding"), SurfaceLabel, Scale),
				Tab0->GetStyle().NormalPadding.Top, AcUiKitMetrics::SkinTabPaddingY, 0.01f);
			TestEqual(FString::Printf(TEXT("ACUI %s %.1fx symmetric bottom padding"), SurfaceLabel, Scale),
				Tab0->GetStyle().NormalPadding.Bottom, AcUiKitMetrics::SkinTabPaddingY, 0.01f);

			const FVector2D Tab0Desired = Tab0->GetCachedWidget()->GetDesiredSize();
			const FVector2D LabelDesired = Tab0->GetLabelText()->GetCachedWidget()->GetDesiredSize();
			TestTrue(FString::Printf(TEXT("ACUI %s %.1fx tab meets theme minimum height (%.1f >= %.1f)"),
				SurfaceLabel, Scale, Tab0Desired.Y, AcUiTheme::Get().Refs.Size.TabHeight),
				Tab0Desired.Y >= AcUiTheme::Get().Refs.Size.TabHeight - 0.01f);
			// Symmetric padding keeps descenders clear of tab_line even with Quattrocento's CapHeightOffsetY shift.
			const float CapNudge = AcTextStyle::CapHeightOffsetY(Tab0->GetLabelText()->GetFont());
			const float DescenderBottom = static_cast<float>((Tab0Desired.Y + LabelDesired.Y) * 0.5) + CapNudge;
			const float LineTop = static_cast<float>(Tab0Desired.Y) - LineThickness;
			TestTrue(FString::Printf(TEXT("ACUI %s %.1fx descenders (%.1f) stay above tab_line (%.1f)"),
				SurfaceLabel, Scale, DescenderBottom, LineTop),
				DescenderBottom < LineTop);

			// Neighbouring tabs sit flush (0 horizontal gap) inside SAcUiTabRow.
			FChildren* TrackChildren = Root->GetChildren();
			const TSharedPtr<SWidget> RowWidget = TrackChildren && TrackChildren->Num() > 0
				? TSharedPtr<SWidget>(TrackChildren->GetChildAt(0)) : nullptr;
			if (TestNotNull(TEXT("tab row child exists"), RowWidget.Get()))
			{
				const FGeometry RowGeom = FGeometry::MakeRoot(FVector2D(600.0, Tab0Desired.Y), FSlateLayoutTransform());
				FArrangedChildren Arranged(EVisibility::Visible);
				RowWidget->ArrangeChildren(RowGeom, Arranged);
				if (TestEqual(FString::Printf(TEXT("ACUI %s %.1fx arranges both tabs"), SurfaceLabel, Scale),
					Arranged.Num(), 2))
				{
					const float Right0 = static_cast<float>(RowGeom.AbsoluteToLocal(
						Arranged[0].Geometry.GetAbsolutePosition()).X + Arranged[0].Geometry.GetLocalSize().X);
					const float Left1 = static_cast<float>(RowGeom.AbsoluteToLocal(
						Arranged[1].Geometry.GetAbsolutePosition()).X);
					TestEqual(FString::Printf(TEXT("ACUI %s %.1fx neighbouring tabs abut with zero gap"),
						SurfaceLabel, Scale), Left1, Right0, 0.05f);
				}
			}
		}
	}

	// Verify paint order: tab_line paints strictly below the selected tab's frame so the selected miter sits cleanly on top.
	// A draw element names its skin piece only by the texture's resource proxy, which a headless (-nullrhi) run's null
	// renderer leaves empty for every brush, so this check needs a Slate renderer (#8767).
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("No Slate renderer: the tab_line paint-order check is skipped"));
		return true;
	}
	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiTheme::Reload();
	UAcUiTabStrip* PaintStrip = MakeStrip(true);
	const TSharedRef<SWidget> PaintRoot = PaintStrip->TakeWidget();
	ON_SCOPE_EXIT { PaintStrip->ReleaseSlateResources(true); };
	PaintRoot->SlatePrepass(1.0f);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(600.0, 80.0));
	FSlateWindowElementList Elements(Window);
	FHittestGrid Grid;
	const FPaintArgs PaintArgs(nullptr, Grid, FVector2D::ZeroVector, FApp::GetCurrentTime(), FApp::GetDeltaTime());
	const FGeometry PaintGeom = FGeometry::MakeRoot(FVector2D(600.0, 44.0), FSlateLayoutTransform());
	PaintRoot->Paint(PaintArgs, PaintGeom, PaintGeom.GetLayoutBoundingRect(), Elements, 0, FWidgetStyle(), true);

	const AcUiSkin::FPiece* SelectedFrame = AcUiSkin::Find(TEXT("tab_frame"), TEXT("selected"));
	const auto ProxyOf = [](const FSlateBrush& Brush)
	{
		return Brush.GetRenderingResource(Brush.ImageSize, 1.0f).GetResourceProxy();
	};
	const FSlateShaderResourceProxy* LineProxy = ProxyOf(*TabLine->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* SelectedProxy = SelectedFrame ? ProxyOf(*SelectedFrame->PickSet(1.0f).Brush) : nullptr;
	int32 MaxLineLayer = INDEX_NONE;
	int32 MinSelectedLayer = MAX_int32;
	for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
	{
		if (LineProxy && Box.GetResourceProxy() == LineProxy)
		{
			MaxLineLayer = FMath::Max(MaxLineLayer, Box.GetLayer());
		}
		if (SelectedProxy && Box.GetResourceProxy() == SelectedProxy)
		{
			MinSelectedLayer = FMath::Min(MinSelectedLayer, Box.GetLayer());
		}
	}
	TestTrue(TEXT("tab_line and selected tab_frame both drew"),
		MaxLineLayer != INDEX_NONE && MinSelectedLayer != MAX_int32);
	TestTrue(FString::Printf(TEXT("selected tab_frame (layer %d) paints over tab_line (layer %d)"),
		MinSelectedLayer, MaxLineLayer), MinSelectedLayer > MaxLineLayer);
	return true;
}

#endif
