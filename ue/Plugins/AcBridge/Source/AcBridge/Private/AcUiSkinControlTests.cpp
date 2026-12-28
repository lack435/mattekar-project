#include "AcUiSkin.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldRosterButton.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSkinBorder.h"
#include "Kit/AcUiSkinMeter.h"
#include "Kit/AcUiSkinSlot.h"
#include "Kit/AcUiSkinTab.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiVitalMeter.h"
#include "Kit/AcUiWindowFrame.h"
#include "Kit/SAcUiItemSlot.h"
#include "Kit/SAcUiListRowButton.h"
#include "Kit/SAcUiPlateButton.h"
#include "Kit/SAcUiTabButton.h"
#include "Kit/SAcUiTabRow.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Widgets/Text/STextBlock.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "Layout/FlowDirection.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Types/PaintArgs.h"
#include "UObject/Package.h"
#include "Widgets/SVirtualWindow.h"

// #8689: a skinned tab draws, bottom first, its face mask at ACUI's 35% then its frame when closed; the hover picture's
// own face under the pointer; the frame alone when open; and its whole picture where it stands over the world.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinTabPlanTest, "Mattekar.UI.Theme.Skin.TabPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinTabPlanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSkinTab;
	const FName Tab(TEXT("tab"));
	const auto Describe = [&Tab](FName State, bool bFilledFace)
	{
		TArray<FString> Parts;
		for (const FLayer& Layer : Plan(Tab, State, bFilledFace))
		{
			Parts.Add(FString::Printf(TEXT("%s/%s@%.2f"), *Layer.Family.ToString(), *Layer.State.ToString(), Layer.Alpha));
		}
		return FString::Join(Parts, TEXT(" "));
	};
	TestEqual(TEXT("a closed tab: mask face, then frame"), Describe(Ready, false),
		FString(TEXT("tab_face_mask/ready@0.35 tab_frame/ready@1.00")));
	TestEqual(TEXT("a hovered tab: the hover picture's own face"), Describe(Hover, false),
		FString(TEXT("tab/hover@0.35 tab_frame/hover@1.00")));
	TestEqual(TEXT("a pressed tab keeps the mask"), Describe(Held, false),
		FString(TEXT("tab_face_mask/held@0.35 tab_frame/held@1.00")));
	TestEqual(TEXT("the open tab: its frame over the ground"), Describe(Selected, false),
		FString(TEXT("tab_frame/selected@1.00")));
	TestEqual(TEXT("a filled strip: the whole picture"), Describe(Ready, true), FString(TEXT("tab/ready@1.00")));
	return true;
}

// #8689: a slot shows slot_drop over everything while an item would land on it, then slot_selected, then its family in
// held, hover or ready; an equipment place stands on slot_equip filled or not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinSlotPieceTest, "Mattekar.UI.Theme.Skin.SlotPiece",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinSlotPieceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSkinSlot;
	const auto Describe = [](const TPair<FName, FName>& Piece)
	{
		return Piece.Key.ToString() + TEXT("/") + Piece.Value.ToString();
	};
	TestEqual(TEXT("an empty tile"), FamilyFor(true, false), Empty);
	TestEqual(TEXT("a filled tile"), FamilyFor(false, false), Filled);
	TestEqual(TEXT("an equipment place, filled or not"), FamilyFor(false, true), Equip);
	TestEqual(TEXT("drop wins"), Describe(PieceFor(Filled, true, true, AcUiKitSkin::EInteraction::Pressed)), FString(TEXT("slot_drop/None")));
	TestEqual(TEXT("then selected"), Describe(PieceFor(Filled, false, true, AcUiKitSkin::EInteraction::Pressed)), FString(TEXT("slot_selected/None")));
	TestEqual(TEXT("then held"), Describe(PieceFor(Filled, false, false, AcUiKitSkin::EInteraction::Pressed)), FString(TEXT("slot_filled/held")));
	TestEqual(TEXT("then hover"), Describe(PieceFor(Empty, false, false, AcUiKitSkin::EInteraction::Hover)), FString(TEXT("slot_empty/hover")));
	TestEqual(TEXT("else ready"), Describe(PieceFor(Equip, false, false, AcUiKitSkin::EInteraction::Ready)), FString(TEXT("slot_equip/ready")));
	return true;
}

// #8689: a vital's full picture is drawn in the tallest of its heights that fits the bar, the shortest below them all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinMeterHeightTest, "Mattekar.UI.Theme.Skin.MeterHeight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinMeterHeightTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("below every height"), AcUiSkinMeter::HeightState(6.0f), FName(TEXT("13")));
	TestEqual(TEXT("an exact height"), AcUiSkinMeter::HeightState(17.0f), FName(TEXT("17")));
	TestEqual(TEXT("between heights"), AcUiSkinMeter::HeightState(20.5f), FName(TEXT("19")));
	TestEqual(TEXT("above every height"), AcUiSkinMeter::HeightState(42.0f), FName(TEXT("25")));
	AcUiSkin::FPiece Full;
	Full.Brush.ImageSize = FVector2D(200.0, 24.0);
	AcUiSkin::FPiece Empty = Full;
	TestTrue(TEXT("a meter with both pictures draws them"), AcUiSkinMeter::Pair(&Full, &Empty, 24.0f).Full == &Full);
	TestNull(TEXT("a missing empty picture keeps the bar's own drawing"), AcUiSkinMeter::Pair(&Full, nullptr, 24.0f).Full);
	TestNull(TEXT("as does a missing full one"), AcUiSkinMeter::Pair(nullptr, &Empty, 24.0f).Full);
	TestNull(TEXT("a bar under half the picture's height keeps its own drawing"), AcUiSkinMeter::Pair(&Full, &Empty, 11.0f).Full);
	TestTrue(TEXT("half its height is enough"), AcUiSkinMeter::Pair(&Full, &Empty, 12.0f).Full == &Full);
	return true;
}

// #8689: ACUI's skin file has every piece the tabs, slots and meters ask for, and under Mattekar's theme none of them
// resolves, so those controls keep their token drawing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinControlPiecesTest, "Mattekar.UI.Theme.Skin.ControlPieces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinControlPiecesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSkin;
	const FSkinSpec* Skin = FindSkin(TEXT("acui"));
	if (!TestNotNull(TEXT("ACUI's skin file reads"), Skin))
	{
		return false;
	}
	const auto NameOf = [Skin](const TCHAR* Family, const TCHAR* State)
	{
		const FPieceSpec* Spec = Resolve(*Skin, FName(Family), State ? FName(State) : NAME_None);
		return Spec ? Spec->Name.ToString() : FString(TEXT("<none>"));
	};
	for (const TCHAR* State : {TEXT("ready"), TEXT("hover"), TEXT("held"), TEXT("selected")})
	{
		for (const TCHAR* Part : {TEXT("frame"), TEXT("face_mask")})
		{
			TestEqual(FString::Printf(TEXT("a tab's %s in %s"), Part, State), NameOf(*FString::Printf(TEXT("tab_%s"), Part), State),
				FString::Printf(TEXT("tab_%s_%s"), State, Part));
		}
	}
	TestEqual(TEXT("the tab row's line"), NameOf(TEXT("tab_line"), nullptr), FString(TEXT("tab_line")));
	for (const FName Family : {AcUiSkinSlot::Empty, AcUiSkinSlot::Filled, AcUiSkinSlot::Equip})
	{
		TestEqual(TEXT("a slot family's hover"), NameOf(*Family.ToString(), TEXT("hover")), Family.ToString() + TEXT("_hover"));
	}
	TestEqual(TEXT("the drop slot"), NameOf(TEXT("slot_drop"), nullptr), FString(TEXT("slot_drop")));
	TestEqual(TEXT("the protected mark"), NameOf(TEXT("mark_protected"), nullptr), FString(TEXT("mark_protected")));
	for (const TCHAR* Height : {TEXT("13"), TEXT("19"), TEXT("25")})
	{
		TestEqual(TEXT("a vital's height"), NameOf(TEXT("vital_health_full"), Height),
			FString::Printf(TEXT("vital_health_full_%s"), Height));
	}
	if (const FPieceSpec* Xp = Resolve(*Skin, TEXT("meter_xp"), TEXT("full")))
	{
		TestEqual(TEXT("the XP meter keeps its end caps, as ACUI's layouts draw it"), Xp->Draw, EDraw::NineSlice);
	}
	else
	{
		AddError(TEXT("meter_xp full resolves"));
	}

	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	TestFalse(TEXT("Mattekar's tabs keep their drawing"), AcUiSkinTab::IsShown(TEXT("tab")));
	TestFalse(TEXT("Mattekar's slots keep their drawing"), AcUiSkinSlot::IsShown());
	TestNull(TEXT("Mattekar's vitals keep their drawing"), AcUiSkinMeter::Find(TEXT("vital_health_full"), 20.0f).Full);
	TestNull(TEXT("Mattekar's XP bar keeps its drawing"), AcUiSkinMeter::Find(TEXT("meter_xp"), 24.0f).Full);

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	const AcUiSkinMeter::FArt Xp = AcUiSkinMeter::Find(TEXT("meter_xp"), 24.0f);
	if (!Xp.Full)
	{
		AddWarning(TEXT("ACUI's kit is not imported here: its drawn-piece checks are skipped"));
		return true;
	}
	TestNotNull(TEXT("the XP meter has its empty picture"), Xp.Empty);
	TestNull(TEXT("a bar under half the meter's height keeps its own drawing"), AcUiSkinMeter::Find(TEXT("meter_xp"), 6.0f).Full);
	TestTrue(TEXT("a vital draws its long strip at its own width"), AcUiSkinMeter::Find(TEXT("vital_mana_full"), 15.0f).bOwnWidth);
	TestTrue(TEXT("ACUI dresses slots"), AcUiSkinSlot::IsShown());
	TestTrue(TEXT("ACUI dresses tabs"), AcUiSkinTab::IsShown(TEXT("tab")));

	const TOptional<bool> ContrastBefore = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(ContrastBefore); };
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));
	AcUiPresentation::SetHighContrastOverride(true);
	const AcUiSkinMeter::FArt Small = AcUiSkinMeter::Find(TEXT("meter_vital_sm_health"), 14.0f);
	TestNotNull(TEXT("high contrast keeps the small meter's frame"), Small.Empty);
	TestEqual(TEXT("the small fill follows health"), Small.FillToken, FName(TEXT("meter.health")));
	TestEqual(TEXT("the long fill follows mana"), AcUiSkinMeter::Find(TEXT("vital_mana_full"), 15.0f).FillToken,
		FName(TEXT("meter.mana")));
	TestEqual(TEXT("the character fill follows XP"), AcUiSkinMeter::Find(TEXT("meter_xp"), 24.0f).FillToken,
		FName(TEXT("meter.xp")));
	TestTrue(TEXT("jump keeps its textured fill"), AcUiSkinMeter::Find(TEXT("jump_bar"), 20.0f).FillToken.IsNone());
	AcUiPresentation::SetHighContrastOverride(false);
	TestTrue(TEXT("normal contrast restores the vital picture"),
		AcUiSkinMeter::Find(TEXT("vital_mana_full"), 15.0f).FillToken.IsNone());

	// The creator's skill steps: a cost of three characters has no room on a gem, so it asks for the ordinary button.
	UAcUiButton* Step = NewObject<UAcUiButton>();
	Step->SetRole(EAcUiButtonRole::Compact);
	Step->SetLabel(FText::FromString(TEXT("+16")));
	Step->SetAccessibleLabel(FText::FromString(TEXT("Train")));
	Step->TakeWidget();
	ON_SCOPE_EXIT { Step->ReleaseSlateResources(true); };
	const auto SkinOf = [Step]() { return StaticCastSharedPtr<SAcUiPlateButton>(Step->GetSlateButton())->GetSkin(); };
	TestTrue(TEXT("a compact button is a gem"), SkinOf().Kind == FAcUiButtonSkin::EKind::Gem);
	Step->SetSkinPlated(true);
	TestTrue(TEXT("one with a number is the grey button"), SkinOf().Kind == FAcUiButtonSkin::EKind::Plate &&
		SkinOf().Role == EAcUiButtonRole::Secondary);
	return true;
}

// #8689: under ACUI the hover card and the context menu stand on its tooltip and menu_frame pieces, a menu's entries on
// menu_row, and a list row's plates are its row pictures (a selected row's in every state); under Mattekar's theme
// all of them keep their own drawing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinMenuPiecesTest, "Mattekar.UI.Theme.Skin.MenuPieces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinMenuPiecesTest::RunTest(const FString& Parameters)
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
	UPackage* Package = GetTransientPackage();
	const auto MakeBorder = [Package](const TCHAR* Family)
	{
		UAcUiSkinBorder* Border = NewObject<UAcUiSkinBorder>(Package,
			MakeUniqueObjectName(Package, UAcUiSkinBorder::StaticClass(), TEXT("SkinMenuBorder")));
		Border->SetSkinFamily(FName(Family));
		return Border;
	};
	const auto MakeMenuRow = [Package]()
	{
		UAcUiButton* Button = NewObject<UAcUiButton>(Package,
			MakeUniqueObjectName(Package, UAcUiButton::StaticClass(), TEXT("SkinMenuRow")));
		Button->SetRole(EAcUiButtonRole::Ghost);
		Button->SetSkinFamily(TEXT("menu_row"), false);
		return Button;
	};
	const auto MakeListRow = [Package](bool bSelected)
	{
		UAcUiListRow* Row = NewObject<UAcUiListRow>(Package,
			MakeUniqueObjectName(Package, UAcUiListRow::StaticClass(), TEXT("SkinListRow")));
		TArray<FAcUiListColumn> Columns;
		Columns.AddDefaulted();
		Row->SetColumns(Columns);
		Row->SetSelected(bSelected);
		return Row;
	};
	const auto PictureOf = [](const FSlateBrush& Brush) { return Brush.GetResourceObject(); };

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	TestFalse(TEXT("Mattekar's hover card keeps its panel"), MakeBorder(TEXT("tooltip"))->IsSkinDrawn());
	TestFalse(TEXT("Mattekar's menu keeps its panel"), MakeBorder(TEXT("menu_frame"))->IsSkinDrawn());
	TestFalse(TEXT("Mattekar's menu entries keep their drawing"), MakeMenuRow()->IsSkinDrawn());
	const UAcUiListRow* PlainRow = MakeListRow(false);
	TestFalse(TEXT("Mattekar's list row keeps its procedural plate"), PlainRow->IsSkinDrawn());
	TestNull(TEXT("Mattekar's list row puts no skin texture on its style"), PictureOf(PlainRow->GetStyle().Normal));

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	if (!AcUiSkin::Find(TEXT("row"), TEXT("ready")))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: its drawn-piece checks are skipped"));
		return true;
	}
	TestTrue(TEXT("ACUI's hover card stands on its tooltip piece"), MakeBorder(TEXT("tooltip"))->IsSkinDrawn());
	TestTrue(TEXT("ACUI's menu stands on its menu frame"), MakeBorder(TEXT("menu_frame"))->IsSkinDrawn());
	TestFalse(TEXT("a family the skin lacks keeps the panel"), MakeBorder(TEXT("no_such_piece"))->IsSkinDrawn());
	TestTrue(TEXT("ACUI's menu entries are its menu rows"), MakeMenuRow()->IsSkinDrawn());

	const AcUiSkin::FPiece* Ready = AcUiSkin::Find(TEXT("row"), TEXT("ready"));
	const AcUiSkin::FPiece* Hover = AcUiSkin::Find(TEXT("row"), TEXT("hover"));
	const AcUiSkin::FPiece* Held = AcUiSkin::Find(TEXT("row"), TEXT("held"));
	const AcUiSkin::FPiece* Selected = AcUiSkin::Find(TEXT("row"), TEXT("selected"));
	if (!TestNotNull(TEXT("ACUI has a hovered row"), Hover) || !TestNotNull(TEXT("a held row"), Held)
		|| !TestNotNull(TEXT("and a selected one"), Selected))
	{
		return false;
	}
	UAcUiListRow* IdleRow = MakeListRow(false);
	const TSharedRef<SAcUiListRowButton> IdleButton = StaticCastSharedRef<SAcUiListRowButton>(IdleRow->TakeWidget());
	ON_SCOPE_EXIT { IdleRow->ReleaseSlateResources(true); };
	TestTrue(TEXT("ACUI's list row paints through AcUiSkin::Draw"), IdleRow->IsSkinDrawn());
	TestEqual(TEXT("so SButton's own normal plate draws nothing"), IdleRow->GetStyle().Normal.DrawAs.GetValue(),
		ESlateBrushDrawType::NoDrawType);
	TestEqual(TEXT("an idle row resolves row_ready"), IdleButton->FindSkinPiece(AcUiKitSkin::EInteraction::Ready), Ready);
	TestEqual(TEXT("and lights on hover"), IdleButton->FindSkinPiece(AcUiKitSkin::EInteraction::Hover), Hover);
	TestEqual(TEXT("and deepens when held"), IdleButton->FindSkinPiece(AcUiKitSkin::EInteraction::Pressed), Held);
	UAcUiListRow* ChosenRow = MakeListRow(true);
	const TSharedRef<SAcUiListRowButton> ChosenButton = StaticCastSharedRef<SAcUiListRowButton>(ChosenRow->TakeWidget());
	ON_SCOPE_EXIT { ChosenRow->ReleaseSlateResources(true); };
	TestTrue(TEXT("a selected row is also skin-drawn"), ChosenRow->IsSkinDrawn());
	TestEqual(TEXT("a selected row resolves row_selected"),
		ChosenButton->FindSkinPiece(AcUiKitSkin::EInteraction::Ready), Selected);
	TestEqual(TEXT("even under the pointer"),
		ChosenButton->FindSkinPiece(AcUiKitSkin::EInteraction::Hover), Selected);
	return true;
}

// #8689: UAcUiListRow paints ACUI row pieces through AcUiSkin::Draw at the skin's density (texel-space LocalSize
// scaled down by 1/TexelsPerUnit, never MakeBoxedBrush at 1 texel/unit) below its cells, leaves headers unskinned,
// and restores its fallback plates when leaving ACUI for Mattekar or Classic.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinListRowPaintTest, "Mattekar.UI.Theme.Skin.ListRowPaint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinListRowPaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("List row paint requires a Slate renderer."));
		return true;
	}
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

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	const AcUiSkin::FPiece* Ready = AcUiSkin::Find(TEXT("row"), TEXT("ready"));
	const AcUiSkin::FPiece* Selected = AcUiSkin::Find(TEXT("row"), TEXT("selected"));
	if (!Ready || !Selected)
	{
		AddWarning(TEXT("ACUI's kit is not imported here: list row paint checks are skipped"));
		return true;
	}

	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	TArray<FAcUiListColumn> Columns;
	Columns.AddDefaulted();
	UAcUiListRow* Row = Tree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(), TEXT("SkinPaintRow"));
	Row->SetColumns(Columns);
	Row->SetCells({FText::FromString(TEXT("Strength"))});
	const TSharedRef<SAcUiListRowButton> SlateRow = StaticCastSharedRef<SAcUiListRowButton>(Row->TakeWidget());
	ON_SCOPE_EXIT { Row->ReleaseSlateResources(true); };

	UAcUiListRow* Header = UAcUiListRow::MakeHeader(*Tree, TEXT("SkinPaintHeader"), Columns,
		{FText::FromString(TEXT("Name"))});
	const TSharedRef<SAcUiListRowButton> SlateHeader = StaticCastSharedRef<SAcUiListRowButton>(Header->TakeWidget());
	ON_SCOPE_EXIT { Header->ReleaseSlateResources(true); };
	TestFalse(TEXT("a column header is never skin-drawn as a row plate"), Header->IsSkinDrawn());

	const FVector2D RowExtent(300.0, 32.0);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(400.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	const auto PaintRow = [&](const TSharedRef<SAcUiListRowButton>& Widget, TArray<FSlateBoxElement>& OutBoxes,
		TArray<FSlateRoundedBoxElement>& OutRoundedBoxes, TArray<int32>& OutTextLayers)
	{
		const FGeometry Geometry = FGeometry::MakeRoot(RowExtent, FSlateLayoutTransform(1.0f));
		Widget->SlatePrepass(1.0f);
		FSlateWindowElementList Elements(Window);
		Widget->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 400.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
		OutBoxes.Reset();
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			OutBoxes.Add(Box);
		}
		OutRoundedBoxes.Reset();
		for (const FSlateRoundedBoxElement& Rounded :
			Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_RoundedBox)>())
		{
			OutRoundedBoxes.Add(Rounded);
		}
		OutTextLayers.Reset();
		for (const FSlateTextElement& Text : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>())
		{
			OutTextLayers.Add(Text.GetLayer());
		}
		for (const FSlateShapedTextElement& Text :
			Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_ShapedText)>())
		{
			OutTextLayers.Add(Text.GetLayer());
		}
	};

	const auto ProxyOf = [](const FSlateBrush& Brush)
	{
		return Brush.GetRenderingResource(Brush.ImageSize, 1.0f).GetResourceProxy();
	};
	// Painted at layout scale 1, so each piece draws from the set for 1 pixel a unit.
	const FSlateShaderResourceProxy* ReadyProxy = ProxyOf(*Ready->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* SelectedProxy = ProxyOf(*Selected->PickSet(1.0f).Brush);

	TArray<FSlateBoxElement> Boxes;
	TArray<FSlateRoundedBoxElement> RoundedBoxes;
	TArray<int32> TextLayers;
	PaintRow(SlateHeader, Boxes, RoundedBoxes, TextLayers);
	for (const FSlateBoxElement& Box : Boxes)
	{
		TestTrue(TEXT("column header never draws ACUI row_ready or row_selected"),
			Box.GetResourceProxy() != ReadyProxy && Box.GetResourceProxy() != SelectedProxy);
	}

	PaintRow(SlateRow, Boxes, RoundedBoxes, TextLayers);
	TestTrue(TEXT("ACUI row draws at least its row plate and cell text"), Boxes.Num() >= 1 && TextLayers.Num() >= 1);
	if (Boxes.Num() >= 1 && TextLayers.Num() >= 1)
	{
		const FSlateBoxElement& Plate = Boxes[0];
		TestEqual(TEXT("idle row draws row_ready"), Plate.GetResourceProxy(), ReadyProxy);
		const float Density = Ready->PickSet(1.0f).TexelsPerUnit;
		const FVector2f ExpectedTexelSize(static_cast<float>(RowExtent.X) * Density,
			static_cast<float>(RowExtent.Y) * Density);
		TestTrue(TEXT("drawn in texel space for skin density, not 1 texel per unit"),
			FVector2f(Plate.GetLocalSize()).Equals(ExpectedTexelSize, 0.1f));
		const FVector2f Rendered = Plate.GetRenderTransform().TransformPoint(FVector2f(Plate.GetLocalSize()))
			- Plate.GetRenderTransform().TransformPoint(FVector2f::ZeroVector);
		TestTrue(TEXT("scaled back to the row's layout box"),
			Rendered.Equals(FVector2f(static_cast<float>(RowExtent.X), static_cast<float>(RowExtent.Y)), 0.1f));
		TestTrue(TEXT("row plate sits on a lower layer than cell text"), Plate.GetLayer() < TextLayers[0]);
	}

	Row->SetSelected(true);
	PaintRow(SlateRow, Boxes, RoundedBoxes, TextLayers);
	TestTrue(TEXT("selected row draws row_selected"), Boxes.Num() >= 1 && Boxes[0].GetResourceProxy() == SelectedProxy);

	// Fallback: leaving ACUI restores Mattekar's procedural plate (and Classic's selected row).
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	TestFalse(TEXT("leaving ACUI disables skin row paint"), Row->IsSkinDrawn());
	TestTrue(TEXT("and restores SButton's procedural plate"),
		Row->GetStyle().Normal.DrawAs.GetValue() != ESlateBrushDrawType::NoDrawType);
	PaintRow(SlateRow, Boxes, RoundedBoxes, TextLayers);
	for (const FSlateBoxElement& Box : Boxes)
	{
		TestTrue(TEXT("fallback never draws ACUI row plates"),
			Box.GetResourceProxy() != ReadyProxy && Box.GetResourceProxy() != SelectedProxy);
	}
	const FVector2f ExpectedLayoutSize(static_cast<float>(RowExtent.X), static_cast<float>(RowExtent.Y));
	bool bHasFallbackPlate = false;
	for (const FSlateRoundedBoxElement& Rounded : RoundedBoxes)
	{
		if (FVector2f(Rounded.GetLocalSize()).Equals(ExpectedLayoutSize, 0.1f))
		{
			bHasFallbackPlate = true;
		}
	}
	for (const FSlateBoxElement& Box : Boxes)
	{
		if (FVector2f(Box.GetLocalSize()).Equals(ExpectedLayoutSize, 0.1f))
		{
			bHasFallbackPlate = true;
		}
	}
	TestTrue(TEXT("fallback paints its row plate at 1:1 layout size, not skin texel space"), bHasFallbackPlate);

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	AcUiTheme::Reload();
	TestFalse(TEXT("Classic stays on its own fallback row paint"), Row->IsSkinDrawn());
	return true;
}

// #8689: ACUI item slots follow guide/08_slots: the slot piece (68 centered on a 40 slot, overhang 14; scaled with
// tile size), then the underlay, then the icon inset inside the 2 px border (36x36 in 40), then marks, then count
// text; slot_drop or slot_selected replace the slot piece while they apply, and Mattekar keeps ArtInset=0 untouched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinSlotDrawOrderTest, "Mattekar.UI.Theme.Skin.SlotDrawOrderAndInset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinSlotDrawOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Pure math checks against guide/08_slots (40 slot, 68 piece with pad 14, 2 px border -> 36x36 art).
	AcUiSkin::FPiece GuideSlot;
	GuideSlot.Brush.ImageSize = FVector2D(68.0, 68.0);
	GuideSlot.Pad = 14.0f;
	GuideSlot.TexelsPerUnit = 1.6f;
	const TPair<FVector2f, FVector2f> NativeDraw = AcUiSkinSlot::DrawBoxFor(FVector2f::ZeroVector, 40.0f, GuideSlot);
	TestTrue(TEXT("40 slot centers 68 piece with overhang 14"),
		NativeDraw.Key.Equals(FVector2f::ZeroVector, 0.01f) && NativeDraw.Value.Equals(FVector2f(40.0f, 40.0f), 0.01f));
	TestEqual(TEXT("40 slot with ArtInset=0 insets art by 2 for 36x36"),
		AcUiSkinSlot::ArtInsetFor(40.0f, 0.0f, GuideSlot), 2.0f);
	const TPair<FVector2f, FVector2f> MediumDraw = AcUiSkinSlot::DrawBoxFor(FVector2f::ZeroVector, 48.0f, GuideSlot);
	const FVector2f MediumOrigin = MediumDraw.Key - FVector2f(GuideSlot.Pad, GuideSlot.Pad);
	const FVector2f MediumGrown = MediumDraw.Value + FVector2f(2.0f * GuideSlot.Pad, 2.0f * GuideSlot.Pad);
	TestTrue(TEXT("48 slot scales overhang proportionally (16.8 each side, 81.6 total)"),
		MediumOrigin.Equals(FVector2f(-16.8f, -16.8f), 0.05f)
		&& MediumGrown.Equals(FVector2f(81.6f, 81.6f), 0.05f));
	TestTrue(TEXT("48 slot scales inset to clear the scaled 2 px border (2.4)"),
		FMath::IsNearlyEqual(AcUiSkinSlot::ArtInsetFor(48.0f, 0.0f, GuideSlot), 2.4f, 0.01f));
	TestEqual(TEXT("36 pack slot preserves caller ArtInset=2"),
		AcUiSkinSlot::ArtInsetFor(36.0f, 2.0f, GuideSlot), 2.0f);

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Slot paint requires a Slate renderer."));
		return true;
	}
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

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	if (!AcUiSkinSlot::IsShown())
	{
		AddWarning(TEXT("ACUI's kit is not imported here: slot paint checks are skipped"));
		return true;
	}
	const AcUiSkin::FPiece* FilledPiece = AcUiSkin::Find(AcUiSkinSlot::Filled, TEXT("ready"));
	const AcUiSkin::FPiece* SelectedPiece = AcUiSkin::Find(AcUiSkinSlot::Selected);
	const AcUiSkin::FPiece* DropPiece = AcUiSkin::Find(AcUiSkinSlot::Drop);
	const AcUiSkin::FPiece* ProtectedPiece = AcUiSkin::Find(AcUiSkinSlot::Protected);
	if (!TestNotNull(TEXT("slot_filled"), FilledPiece) || !TestNotNull(TEXT("slot_selected"), SelectedPiece)
		|| !TestNotNull(TEXT("slot_drop"), DropPiece) || !TestNotNull(TEXT("mark_protected"), ProtectedPiece))
	{
		return false;
	}

	const auto MakeTestTexture = []() -> UTexture2D*
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);
		if (Texture)
		{
			Texture->UpdateResource();
		}
		return Texture;
	};
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UAcUiItemSlot* Slot = Tree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), TEXT("SkinSlotOrder"));
	Slot->SetTileSize(40);
	Slot->SetArtInset(0);
	FAcUiItemArt Art;
	Art.Underlay = MakeTestTexture();
	Art.Base = MakeTestTexture();
	Slot->SetArt(Art);
	Slot->SetMarks(false, true);
	Slot->SetCount(12);
	const TSharedRef<SAcUiItemSlot> SlateSlot = StaticCastSharedRef<SAcUiItemSlot>(Slot->TakeWidget());
	ON_SCOPE_EXIT { Slot->ReleaseSlateResources(true); };

	const auto ProxyOf = [](const FSlateBrush& Brush)
	{
		return Brush.GetRenderingResource(Brush.ImageSize, 1.0f).GetResourceProxy();
	};
	const auto TextureProxy = [](UTexture2D* Texture)
	{
		FSlateBrush Brush;
		Brush.SetResourceObject(Texture);
		Brush.ImageSize = FVector2D(40.0, 40.0);
		return Brush.GetRenderingResource(Brush.ImageSize, 1.0f).GetResourceProxy();
	};
	// Painted at layout scale 1, each piece at its own box: the set for 1 pixel a unit.
	const FSlateShaderResourceProxy* FilledProxy = ProxyOf(*FilledPiece->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* SelectedProxy = ProxyOf(*SelectedPiece->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* DropProxy = ProxyOf(*DropPiece->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* ProtectedProxy = ProxyOf(*ProtectedPiece->PickSet(1.0f).Brush);
	const FSlateShaderResourceProxy* UnderlayProxy = TextureProxy(Art.Underlay);
	const FSlateShaderResourceProxy* BaseProxy = TextureProxy(Art.Base);
	if (!TestNotNull(TEXT("underlay proxy"), UnderlayProxy) || !TestNotNull(TEXT("base proxy"), BaseProxy)
		|| !TestTrue(TEXT("distinct art proxies"), UnderlayProxy != BaseProxy))
	{
		return false;
	}

	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(128.0, 128.0));
	FHittestGrid Grid;
	const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
	struct FPainted
	{
		TArray<FSlateBoxElement> Boxes;
		TArray<FSlateTextElement> Texts;
		TArray<FSlateLineElement> Lines;
		const FSlateBoxElement* FindBox(const FSlateShaderResourceProxy* Proxy) const
		{
			for (const FSlateBoxElement& Box : Boxes)
			{
				if (Box.GetResourceProxy() == Proxy)
				{
					return &Box;
				}
			}
			return nullptr;
		}
	};
	const auto Bounds = [](const FSlateBoxElement& Box)
	{
		const FVector2f Min = Box.GetRenderTransform().TransformPoint(FVector2f::ZeroVector);
		const FVector2f Max = Box.GetRenderTransform().TransformPoint(FVector2f(Box.GetLocalSize()));
		return TPair<FVector2f, FVector2f>(Min, Max);
	};
	const auto Paint = [&]()
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(40.0, 40.0), FSlateLayoutTransform(1.0f));
		SlateSlot->SlatePrepass(1.0f);
		FSlateWindowElementList Elements(Window);
		SlateSlot->OnPaint(Args, Geometry, FSlateRect(-32.0f, -32.0f, 128.0f, 128.0f), Elements, 0, FWidgetStyle(), true);
		FPainted Result;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			Result.Boxes.Add(Box);
		}
		for (const FSlateTextElement& Text : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>())
		{
			Result.Texts.Add(Text);
		}
		for (const FSlateLineElement& Line : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Line)>())
		{
			Result.Lines.Add(Line);
		}
		return Result;
	};

	const FPainted Filled = Paint();
	const FSlateBoxElement* SlotBox = Filled.FindBox(FilledProxy);
	const FSlateBoxElement* UnderlayBox = Filled.FindBox(UnderlayProxy);
	const FSlateBoxElement* BaseBox = Filled.FindBox(BaseProxy);
	const FSlateBoxElement* MarkBox = Filled.FindBox(ProtectedProxy);
	if (TestNotNull(TEXT("filled slot draws slot_filled"), SlotBox)
		&& TestNotNull(TEXT("draws underlay"), UnderlayBox)
		&& TestNotNull(TEXT("draws base icon"), BaseBox)
		&& TestNotNull(TEXT("draws mark_protected"), MarkBox)
		&& TestTrue(TEXT("draws count text"), Filled.Texts.Num() >= 1))
	{
		TestTrue(TEXT("guide/08_slots draw order: slot < underlay < icon < mark < count"),
			SlotBox->GetLayer() < UnderlayBox->GetLayer()
			&& UnderlayBox->GetLayer() < BaseBox->GetLayer()
			&& BaseBox->GetLayer() < MarkBox->GetLayer()
			&& MarkBox->GetLayer() < Filled.Texts[0].GetLayer());
		const TPair<FVector2f, FVector2f> SlotRect = Bounds(*SlotBox);
		TestTrue(TEXT("slot piece is ~68x68 centered on 40x40 (overhang ~14)"),
			SlotRect.Key.Equals(FVector2f(-14.0f, -14.0f), 0.25f)
			&& (SlotRect.Value - SlotRect.Key).Equals(FVector2f(68.0f, 68.0f), 0.5f));
		const TPair<FVector2f, FVector2f> UnderlayRect = Bounds(*UnderlayBox);
		const TPair<FVector2f, FVector2f> BaseRect = Bounds(*BaseBox);
		TestTrue(TEXT("underlay and icon are inset by 2 to ~36x36 inside the 40 slot"),
			UnderlayRect.Key.Equals(FVector2f(2.0f, 2.0f), 0.1f)
			&& (UnderlayRect.Value - UnderlayRect.Key).Equals(FVector2f(36.0f, 36.0f), 0.2f)
			&& BaseRect.Key.Equals(FVector2f(2.0f, 2.0f), 0.1f)
			&& (BaseRect.Value - BaseRect.Key).Equals(FVector2f(36.0f, 36.0f), 0.2f));
	}

	Slot->SetSelected(true);
	const FPainted Selected = Paint();
	TestNotNull(TEXT("selected slot draws slot_selected"), Selected.FindBox(SelectedProxy));
	TestNull(TEXT("replacing slot_filled"), Selected.FindBox(FilledProxy));
	const FSlateBoxElement* SelBox = Selected.FindBox(SelectedProxy);
	if (const FSlateBoxElement* SelBase = Selected.FindBox(BaseProxy); SelBox && SelBase)
	{
		TestTrue(TEXT("slot_selected sits under the inset icon"), SelBox->GetLayer() < SelBase->GetLayer());
	}

	UTexture2D* VerdictArt = MakeTestTexture();
	const FSlateShaderResourceProxy* VerdictProxy = TextureProxy(VerdictArt);
	if (!TestNotNull(TEXT("verdict proxy"), VerdictProxy)
		|| !TestTrue(TEXT("verdict proxy is distinct"), VerdictProxy != BaseProxy && VerdictProxy != UnderlayProxy))
	{
		return false;
	}
	Slot->SetDropFeedback(EAcUiItemSlotDrop::Accept, VerdictArt);
	const FPainted DropAccept = Paint();
	TestNotNull(TEXT("accept drop draws slot_drop"), DropAccept.FindBox(DropProxy));
	TestNull(TEXT("replacing slot_selected"), DropAccept.FindBox(SelectedProxy));
	TestNull(TEXT("and suppressing retail accept ring over slot_drop"), DropAccept.FindBox(VerdictProxy));
	TestEqual(TEXT("accept drop draws no fallback into chevron"), DropAccept.Lines.Num(), 0);

	Slot->SetDropFeedback(EAcUiItemSlotDrop::Into, VerdictArt);
	const FPainted DropIntoWithArt = Paint();
	TestNotNull(TEXT("into drop with verdict art draws slot_drop"), DropIntoWithArt.FindBox(DropProxy));
	TestNotNull(TEXT("and keeps retail drop-in arrow art"), DropIntoWithArt.FindBox(VerdictProxy));
	TestEqual(TEXT("without doubling the kit chevron"), DropIntoWithArt.Lines.Num(), 0);

	Slot->SetDropFeedback(EAcUiItemSlotDrop::Into, nullptr);
	const FPainted DropIntoNoArt = Paint();
	TestNotNull(TEXT("into drop without verdict art draws slot_drop"), DropIntoNoArt.FindBox(DropProxy));
	TestTrue(TEXT("and keeps the kit drop-in chevron (keyline + colored arrow)"), DropIntoNoArt.Lines.Num() >= 2);
	if (DropIntoNoArt.Lines.Num() >= 2)
	{
		TestTrue(TEXT("the chevron arrow line is visible (non-transparent)"),
			DropIntoNoArt.Lines.Last().GetTint().A > 0.0f);
	}

	Slot->SetDropFeedback(EAcUiItemSlotDrop::Reject, VerdictArt);
	const FPainted DropReject = Paint();
	TestNotNull(TEXT("reject keeps the skinned slot piece"), DropReject.FindBox(SelectedProxy));
	TestNotNull(TEXT("and draws retail reject slash over the art"), DropReject.FindBox(VerdictProxy));
	Slot->SetDropFeedback(EAcUiItemSlotDrop::None);

	// Fallback: Mattekar keeps ArtInset=0 full-bleed (40x40) with no skin piece.
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	const FPainted Mattekar = Paint();
	TestNull(TEXT("Mattekar draws no skin slot piece"), Mattekar.FindBox(SelectedProxy));
	if (const FSlateBoxElement* PlainBase = Mattekar.FindBox(BaseProxy))
	{
		const TPair<FVector2f, FVector2f> PlainRect = Bounds(*PlainBase);
		TestTrue(TEXT("Mattekar keeps ArtInset=0 full-tile 40x40 art"),
			PlainRect.Key.Equals(FVector2f::ZeroVector, 0.01f)
			&& (PlainRect.Value - PlainRect.Key).Equals(FVector2f(40.0f, 40.0f), 0.01f));
	}
	else
	{
		AddError(TEXT("Mattekar paints the base icon"));
	}
	return true;
}

// #8689: a full own-width vital strip narrower than its 600-unit capsule draws a leading body slice plus the opposite
// 12-unit rounded end cap at the trailing edge (right cap in LTR, left cap in RTL, matching ACUI's vitals layouts);
// partial, wide and paired meters stay one slice.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinMeterCapTest, "Mattekar.UI.Theme.Skin.MeterCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinMeterCapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiSkinMeter;
	const auto Nearly = [](float Actual, float Expected) { return FMath::IsNearlyEqual(Actual, Expected, 0.01f); };

	// ACUI horizontal vitals layout: 210-unit bar at x=2 with 600-unit vital picture, 100% full.
	const TArray<FSlice, TInlineAllocator<2>> Full = Plan(600.0f, 0.0f, true, 1.0f, false, 2.0f, 210.0f);
	if (TestEqual(TEXT("full narrow vital splits into body + right cap"), Full.Num(), 2))
	{
		TestTrue(TEXT("body draws from leading edge"), Nearly(Full[0].DrawX, 2.0f) && Nearly(Full[0].DrawWidth, 600.0f));
		TestTrue(TEXT("body clips to width minus 12-unit cap"), Nearly(Full[0].ClipX, 2.0f) && Nearly(Full[0].ClipWidth, 198.0f));
		TestTrue(TEXT("cap aligns right edge of 600-unit picture to bar right"),
			Nearly(Full[1].DrawX, -388.0f) && Nearly(Full[1].DrawWidth, 600.0f));
		TestTrue(TEXT("cap clips to trailing 12 units"), Nearly(Full[1].ClipX, 200.0f) && Nearly(Full[1].ClipWidth, 12.0f));
	}

	// Narrow bar (< 24 units) clamps the cap to half the bar so left and right ends never overlap.
	const TArray<FSlice, TInlineAllocator<2>> Tiny = Plan(600.0f, 0.0f, true, 1.0f, false, 0.0f, 16.0f);
	if (TestEqual(TEXT("tiny full vital still splits cleanly"), Tiny.Num(), 2))
	{
		TestTrue(TEXT("tiny body takes first half"), Nearly(Tiny[0].ClipX, 0.0f) && Nearly(Tiny[0].ClipWidth, 8.0f));
		TestTrue(TEXT("tiny cap takes trailing half"), Nearly(Tiny[1].ClipX, 8.0f) && Nearly(Tiny[1].ClipWidth, 8.0f));
	}

	// Right-to-left full vital keeps the right cap on the leading body and draws the left cap at the left edge.
	const TArray<FSlice, TInlineAllocator<2>> Rtl = Plan(600.0f, 0.0f, true, 1.0f, true, 2.0f, 210.0f);
	if (TestEqual(TEXT("RTL full vital splits into body + left cap"), Rtl.Num(), 2))
	{
		TestTrue(TEXT("RTL body fills from right"), Nearly(Rtl[0].DrawX, -388.0f) && Nearly(Rtl[0].ClipX, 14.0f)
			&& Nearly(Rtl[0].ClipWidth, 198.0f));
		TestTrue(TEXT("RTL left cap samples picture left edge"), Nearly(Rtl[1].DrawX, 2.0f) && Nearly(Rtl[1].ClipX, 2.0f)
			&& Nearly(Rtl[1].ClipWidth, 12.0f));
	}

	// Partial vital bars draw one slice cut cleanly at the share (no right cap).
	const TArray<FSlice, TInlineAllocator<2>> Partial = Plan(600.0f, 0.0f, true, 0.72f, false, 2.0f, 210.0f);
	if (TestEqual(TEXT("partial vital is a single slice"), Partial.Num(), 1))
	{
		TestTrue(TEXT("partial slice cuts at share"), Nearly(Partial[0].DrawX, 2.0f) && Nearly(Partial[0].ClipX, 2.0f)
			&& Nearly(Partial[0].ClipWidth, 210.0f * 0.72f));
	}
	TestEqual(TEXT("99% vital stays partial without cap"), Plan(600.0f, 0.0f, true, 0.99f, false, 0.0f, 210.0f).Num(), 1);

	// Full bar at or wider than its own picture already includes its right cap in one draw.
	const TArray<FSlice, TInlineAllocator<2>> Wide = Plan(600.0f, 0.0f, true, 1.0f, false, 0.0f, 600.0f);
	if (TestEqual(TEXT("600-unit vital needs no split"), Wide.Num(), 1))
	{
		TestTrue(TEXT("wide vital draws full box"), Nearly(Wide[0].DrawWidth, 600.0f) && Nearly(Wide[0].ClipWidth, 600.0f));
	}

	// Paired meter (meter_xp, pad=4): partial clips at the share; full keeps the trailing glow pad too.
	const TArray<FSlice, TInlineAllocator<2>> XpHalf = Plan(276.0f, 4.0f, false, 0.5f, false, 32.0f, 300.0f);
	if (TestEqual(TEXT("partial paired meter is one slice"), XpHalf.Num(), 1))
	{
		TestTrue(TEXT("partial paired meter clips trailing edge at fill"),
			Nearly(XpHalf[0].ClipX, 28.0f) && Nearly(XpHalf[0].ClipWidth, 154.0f));
	}
	const TArray<FSlice, TInlineAllocator<2>> XpFull = Plan(276.0f, 4.0f, false, 1.0f, false, 32.0f, 300.0f);
	if (TestEqual(TEXT("full paired meter is one slice"), XpFull.Num(), 1))
	{
		TestTrue(TEXT("full paired meter preserves both pads"),
			Nearly(XpFull[0].ClipX, 28.0f) && Nearly(XpFull[0].ClipWidth, 308.0f));
	}

	TestEqual(TEXT("empty bar emits no slices"), Plan(600.0f, 0.0f, true, 0.0f, false, 0.0f, 210.0f).Num(), 0);
	TestEqual(TEXT("zero-width bar emits no slices"), Plan(600.0f, 0.0f, true, 1.0f, false, 0.0f, 0.0f).Num(), 0);
	return true;
}

// #8689: ACUI skins the target health meter (toolbar_meter_health), the CharacterSheet XP meter (meter_xp at 24 units),
// and the HUD thin border on Vitals/Chat; under Mattekar and Classic all of them fall back cleanly, and the 7-unit HUD
// XP strip stays on tokens everywhere.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinHudMetersAndBorderTest, "Mattekar.UI.Theme.Skin.HudMetersAndBorder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinHudMetersAndBorderTest::RunTest(const FString& Parameters)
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

	UPackage* Package = GetTransientPackage();
	UAcUiSkinBorder* HudBorder = NewObject<UAcUiSkinBorder>(Package,
		MakeUniqueObjectName(Package, UAcUiSkinBorder::StaticClass(), TEXT("SkinHudBorder")));
	HudBorder->SetThinBorder(true);

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	TestNull(TEXT("Mattekar target bar falls back to UProgressBar"),
		AcUiSkinMeter::Find(TEXT("toolbar_meter_health"), 14.0f).Full);
	TestNull(TEXT("Mattekar CharacterSheet XP bar falls back to UProgressBar"),
		AcUiSkinMeter::Find(TEXT("meter_xp"), 24.0f).Full);
	TestFalse(TEXT("Mattekar HUD border keeps stock UBorder"), HudBorder->IsSkinDrawn());

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	AcUiTheme::Reload();
	TestNull(TEXT("Classic target bar falls back to UProgressBar"),
		AcUiSkinMeter::Find(TEXT("toolbar_meter_health"), 14.0f).Full);
	TestNull(TEXT("Classic CharacterSheet XP bar falls back to UProgressBar"),
		AcUiSkinMeter::Find(TEXT("meter_xp"), 24.0f).Full);
	TestFalse(TEXT("Classic HUD border keeps stock UBorder"), HudBorder->IsSkinDrawn());

	SkinVariable->Set(TEXT("acui"), ECVF_SetByConsole);
	AcUiTheme::Reload();
	const AcUiSkinMeter::FArt TargetArt = AcUiSkinMeter::Find(TEXT("toolbar_meter_health"), 14.0f);
	if (!TargetArt.Full)
	{
		AddWarning(TEXT("ACUI's kit is not imported here: its drawn-piece checks are skipped"));
		return true;
	}
	TestNotNull(TEXT("ACUI target bar resolves empty track too"), TargetArt.Empty);
	TestFalse(TEXT("ACUI target bar fills its box rather than own-width"), TargetArt.bOwnWidth);
	const AcUiSkinMeter::FArt SheetXp = AcUiSkinMeter::Find(TEXT("meter_xp"), 24.0f);
	TestNotNull(TEXT("ACUI CharacterSheet XP bar draws meter_xp full"), SheetXp.Full);
	TestNotNull(TEXT("ACUI CharacterSheet XP bar draws meter_xp empty"), SheetXp.Empty);
	TestNull(TEXT("7-unit HUD XP strip stays on tokens under ACUI"), AcUiSkinMeter::Find(TEXT("meter_xp"), 7.0f).Full);
	TestTrue(TEXT("ACUI HUD border draws thin_border"), HudBorder->IsSkinDrawn());
	FSlateBrush HiddenBrush = HudBorder->Background;
	HiddenBrush.DrawAs = ESlateBrushDrawType::NoDrawType;
	HudBorder->SetBrush(HiddenBrush);
	TestFalse(TEXT("hidden HUD border draws no thin_border"), HudBorder->IsSkinDrawn());
	return true;
}

// #8689: regression coverage for ACUI control drawing, sizing, cap-height centring, wrapped tab_line,
// backed top-right hotkeys, segmented strips, selection colours, combat/jump bars, and shell/roster focus.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinControlsParityTest, "Mattekar.UI.Theme.Skin.ControlsParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinControlsParityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	const TOptional<float> TextScaleBefore = AcUiPresentation::GetTextScaleOverride();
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
		AcUiPresentation::SetTextScaleOverride(TextScaleBefore);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	UPackage* Package = GetTransientPackage();

	// 1. Mattekar & Classic baselines must remain completely unchanged.
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic})
	{
		AcUiPresentation::SetUiStyleOverride(Style);
		AcUiTheme::Reload();
		TestEqual(TEXT("non-ACUI check size stays 16"),
			AcUiKitStyle::CheckBoxBoxExtent(EAcUiCheckBoxSize::Regular, EAcUiCheckBoxLook::Check),
			FVector2D(AcUiKitMetrics::CheckBoxSize, AcUiKitMetrics::CheckBoxSize));
		const FSliderStyle SliderStyle = AcUiKitStyle::MakeSliderStyle(AcUiKitStyle::ResolveSlider(false));
		TestEqual(TEXT("non-ACUI slider thumb width stays 18"), static_cast<double>(SliderStyle.NormalThumbImage.ImageSize.X),
			static_cast<double>(AcUiKitMetrics::SliderThumbWidth));
		TestTrue(TEXT("non-ACUI slider thumb grows on hover"),
			SliderStyle.HoveredThumbImage.ImageSize.X > SliderStyle.NormalThumbImage.ImageSize.X);
		TestEqual(TEXT("non-ACUI cap-height nudge is zero"),
			AcTextStyle::CapHeightOffsetY(AcTextStyle::Font(AcTextStyle::EAcTextRole::Button, AcTextStyle::EAcTextSurface::Hud)),
			0.0f);
	}

	// 2. ACUI active checks.
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();
	if (!AcUiKitSkin::HasFamily(TEXT("page_arrow_left")))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: ACUI control checks are skipped"));
		return true;
	}

	// Item 1: Arrows (page_arrow_left/right on compact arrow & choice stepper; no exact disabled state -> dimmed).
	TestFalse(TEXT("page_arrow_left has no exact disabled piece"),
		AcUiSkin::HasExactState(TEXT("page_arrow_left"), TEXT("disabled")));
	TestTrue(TEXT("page_arrow_left has exact ready piece"),
		AcUiSkin::HasExactState(TEXT("page_arrow_left"), TEXT("ready")));
	UAcUiButton* ArrowButton = NewObject<UAcUiButton>(Package,
		MakeUniqueObjectName(Package, UAcUiButton::StaticClass(), TEXT("CompactArrow")));
	ArrowButton->SetRole(EAcUiButtonRole::Compact);
	ArrowButton->SetLabel(FText::FromString(TEXT("<")));
	ArrowButton->SetSkinFamily(TEXT("page_arrow_left"), true);
	TSharedRef<SWidget> ArrowSlate = ArrowButton->TakeWidget();
	TestTrue(TEXT("compact arrow is skin-drawn under ACUI"), ArrowButton->IsSkinDrawn());
	{
		TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(64.0, 64.0));
		FSlateWindowElementList Elements(Window);
		FHittestGrid Grid;
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(22.0, 22.0), FSlateLayoutTransform());
		ArrowSlate->Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f), Geometry,
			FSlateRect(0.0f, 0.0f, 64.0f, 64.0f), Elements, 0, FWidgetStyle(), true);
		const int32 BoxCount = Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>().Num();
		TestTrue(TEXT("compact 22x22 arrow paints its page_arrow_left piece"), BoxCount >= 1);
		// Under RTL flow, semantic page_arrow_left resolves page_arrow_right's piece (and vice versa).
		const TSharedRef<SAcUiPlateButton> PlateArrow = StaticCastSharedRef<SAcUiPlateButton>(ArrowSlate);
		const AcUiSkin::FPiece* LeftPiece = AcUiSkin::Find(TEXT("page_arrow_left"), TEXT("ready"));
		const AcUiSkin::FPiece* RightPiece = AcUiSkin::Find(TEXT("page_arrow_right"), TEXT("ready"));
		const EFlowDirection ArrowFlowBefore = GSlateFlowDirection;
		ON_SCOPE_EXIT
		{
			GSlateFlowDirection = ArrowFlowBefore;
		};
		GSlateFlowDirection = EFlowDirection::LeftToRight;
		TestTrue(TEXT("LTR page_arrow_left resolves left piece"),
			PlateArrow->FindSkinPiece(AcUiKitSkin::EInteraction::Ready, FVector2f(22.0f, 22.0f)) == LeftPiece);
		GSlateFlowDirection = EFlowDirection::RightToLeft;
		TestTrue(TEXT("RTL page_arrow_left mirrors to right piece"),
			PlateArrow->FindSkinPiece(AcUiKitSkin::EInteraction::Ready, FVector2f(22.0f, 22.0f)) == RightPiece);
		GSlateFlowDirection = ArrowFlowBefore;
	}
	ArrowButton->ReleaseSlateResources(true);

	// Item 2: Backed top-right hotkey + separate count space at Text Scale 1.5x.
	AcUiPresentation::SetTextScaleOverride(1.5f);
	UAcUiItemSlot* Slot = NewObject<UAcUiItemSlot>(Package,
		MakeUniqueObjectName(Package, UAcUiItemSlot::StaticClass(), TEXT("SkinHotkeySlot")));
	Slot->SetTileSize(48);
	FAcUiItemArt Art;
	Art.Base = NewObject<UTexture2D>(Package);
	Slot->SetArt(Art);
	Slot->SetCount(100);
	Slot->SetKeyLabel(FText::FromString(TEXT("Ctrl+1")));
	TSharedRef<SWidget> SlotSlate = Slot->TakeWidget();
	{
		TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(64.0, 64.0));
		FSlateWindowElementList Elements(Window);
		FHittestGrid Grid;
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(48.0, 48.0), FSlateLayoutTransform());
		SlotSlate->Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f), Geometry,
			FSlateRect(0.0f, 0.0f, 64.0f, 64.0f), Elements, 0, FWidgetStyle(), true);
		bool bFoundKeyBacking = false;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			if (Box.GetTint().Equals(FLinearColor(0.0f, 0.0f, 0.0f, 0.80f), 0.02f))
			{
				bFoundKeyBacking = true;
			}
		}
		TestTrue(TEXT("ACUI slot key label draws 80% black backing"), bFoundKeyBacking);
		float KeyBottom = -1.0f;
		float CountTop = 999.0f;
		float KeyLeft = -1.0f;
		for (const FSlateTextElement& Text : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>())
		{
			const FString Value(Text.GetText());
			if (Value == TEXT("Ctrl+1"))
			{
				KeyLeft = Text.GetPosition().X;
				KeyBottom = Text.GetPosition().Y + Text.GetLocalSize().Y;
			}
			else if (Value == TEXT("100"))
			{
				CountTop = FMath::Min(CountTop, Text.GetPosition().Y);
			}
		}
		TestTrue(TEXT("ACUI key label is aligned toward the right edge"), KeyLeft > 4.0f);
		TestTrue(TEXT("ACUI key label and count do not overlap at Text Scale 1.5x"),
			KeyBottom > 0.0f && CountTop < 999.0f && KeyBottom <= CountTop + 1.0f);
	}
	// Keyed favorite slot: favorite indicator must stay clear of the ACUI key badge in both LTR and RTL,
	// for both a short key ("1") and a wide chord ("Ctrl+1").
	Slot->SetMarks(true, false);
	const EFlowDirection FlowBefore = GSlateFlowDirection;
	ON_SCOPE_EXIT
	{
		GSlateFlowDirection = FlowBefore;
	};
	for (const EFlowDirection Flow : {EFlowDirection::LeftToRight, EFlowDirection::RightToLeft})
	{
		GSlateFlowDirection = Flow;
		for (const TCHAR* KeyText : {TEXT("1"), TEXT("Ctrl+1")})
		{
			Slot->SetKeyLabel(FText::FromString(KeyText));
			TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(64.0, 64.0));
			FSlateWindowElementList Elements(Window);
			FHittestGrid Grid;
			const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(48.0, 48.0), FSlateLayoutTransform());
			SlotSlate->Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f), Geometry,
				FSlateRect(0.0f, 0.0f, 64.0f, 64.0f), Elements, 0, FWidgetStyle(), true);
			bool bFoundKey = false;
			bool bFoundFav = false;
			FBox2f KeyBox(ForceInit);
			FBox2f FavBox(ForceInit);
			const float ExpectedDisc = AcUiKitMetrics::ItemSlotMarkSize(48);
			const FLinearColor Keyline = AcUiKitStyle::ResolveItemSlotPaint(AcUiKitStyle::FItemSlotState(), false).Keyline;
			for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
			{
				const FVector2f Pos = Box.GetRenderTransform().TransformPoint(FVector2f::ZeroVector);
				const FVector2f LocalSize = Box.GetLocalSize();
				if (Box.GetTint().Equals(FLinearColor(0.0f, 0.0f, 0.0f, 0.80f), 0.02f))
				{
					KeyBox = FBox2f(Pos, Pos + LocalSize);
					bFoundKey = true;
				}
			}
			for (const FSlateRoundedBoxElement& Rounded : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_RoundedBox)>())
			{
				const FVector2f Pos = Rounded.GetRenderTransform().TransformPoint(FVector2f::ZeroVector);
				const FVector2f LocalSize = Rounded.GetLocalSize();
				if (LocalSize.Equals(FVector2f(ExpectedDisc, ExpectedDisc), 0.25f)
					&& Rounded.GetTint().Equals(Keyline, 0.02f))
				{
					FavBox = FBox2f(Pos, Pos + LocalSize);
					bFoundFav = true;
				}
			}
			const int32 StarLineCount = Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Line)>().Num();
			const FString CaseLabel = FString::Printf(TEXT("keyed favorite (%s, %s)"),
				Flow == EFlowDirection::RightToLeft ? TEXT("RTL") : TEXT("LTR"), KeyText);
			TestTrue(CaseLabel + TEXT(": key backing painted"), bFoundKey);
			TestTrue(CaseLabel + TEXT(": favorite disc painted"), bFoundFav);
			TestTrue(CaseLabel + TEXT(": favorite star painted"), StarLineCount >= 1);
			TestFalse(CaseLabel + TEXT(": favorite disc stays clear of ACUI key backing"),
				bFoundKey && bFoundFav && KeyBox.Intersect(FavBox));
		}
	}
	GSlateFlowDirection = FlowBefore;
	Slot->ReleaseSlateResources(true);
	AcUiPresentation::SetTextScaleOverride(1.0f);

	// Item 4: Wrapped tab_line paints a baseline on each visual row.
	if (const AcUiSkin::FPiece* TabLine = AcUiSkin::Find(TEXT("tab_line")))
	{
		TSharedRef<SAcUiTabRow> Row = SNew(SAcUiTabRow).Spacing(4.0f).CompactSpacing(2.0f).SpareWidth(0.0f);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Row->AddTab(SNew(SBox).WidthOverride(80.0f).HeightOverride(34.0f));
		}
		Row->SetBaseline(nullptr, 0, TabLine);
		Row->SlatePrepass(1.0f);
		TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(200.0, 100.0));
		FSlateWindowElementList Elements(Window);
		FHittestGrid Grid;
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(170.0, 70.0), FSlateLayoutTransform());
		Row->Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f), Geometry,
			FSlateRect(0.0f, 0.0f, 200.0f, 100.0f), Elements, 0, FWidgetStyle(), true);
		TArray<float> LineYs;
		for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			const float Y = Box.GetRenderTransform().TransformPoint(FVector2f::ZeroVector).Y;
			if (!LineYs.ContainsByPredicate([Y](float Existing) { return FMath::IsNearlyEqual(Existing, Y, 1.0f); }))
			{
				LineYs.Add(Y);
			}
		}
		TestEqual(TEXT("wrapped 2-row tab strip draws tab_line on both rows"), LineYs.Num(), 2);
		// Classic's non-skin BaselineBrush keeps its single bottom baseline even when wrapped.
		FSlateBrush ClassicRule;
		ClassicRule.DrawAs = ESlateBrushDrawType::Box;
		ClassicRule.ImageSize = FVector2D(16.0, 2.0);
		Row->SetBaseline(&ClassicRule, 0, nullptr);
		FSlateWindowElementList ClassicElements(Window);
		Row->Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f), Geometry,
			FSlateRect(0.0f, 0.0f, 200.0f, 100.0f), ClassicElements, 0, FWidgetStyle(), true);
		TArray<float> ClassicLineYs;
		for (const FSlateBoxElement& Box : ClassicElements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			const float Y = Box.GetRenderTransform().TransformPoint(FVector2f::ZeroVector).Y;
			if (!ClassicLineYs.ContainsByPredicate([Y](float Existing) { return FMath::IsNearlyEqual(Existing, Y, 1.0f); }))
			{
				ClassicLineYs.Add(Y);
			}
		}
		TestEqual(TEXT("wrapped 2-row Classic baseline brush stays a single bottom line"), ClassicLineYs.Num(), 1);
	}

	// Item 5: Cap-height nudge active under ACUI Quattrocento.
	TestTrue(TEXT("ACUI button cap-height nudge is positive"),
		AcTextStyle::CapHeightOffsetY(AcTextStyle::Font(AcTextStyle::EAcTextRole::Button, AcTextStyle::EAcTextSurface::Hud)) > 0.0f);

	// Item 6: Segmented strip uses ACUI button_red_low / button_grey_low.
	UAcUiTabStrip* Segmented = NewObject<UAcUiTabStrip>(Package,
		MakeUniqueObjectName(Package, UAcUiTabStrip::StaticClass(), TEXT("SkinSegmented")));
	Segmented->SetStyle(EAcUiTabStripStyle::Segmented);
	Segmented->SetLabels({FText::FromString(TEXT("All")), FText::FromString(TEXT("Beneficial"))});
	Segmented->TakeWidget();
	const UAcUiKitButton* FirstSeg = Cast<UAcUiKitButton>(Segmented->GetTabButton(0));
	TestTrue(TEXT("segmented tab draws ACUI skin segment"),
		FirstSeg && FirstSeg->GetTabSlateButton().IsValid() && FirstSeg->GetTabSlateButton()->IsSkinSegment());
	Segmented->ReleaseSlateResources(true);

	// Item 7: Selection edge is ACUI gold (#F6EAB3), textHighlight is #6DD1FF@0.35, selected list row text is gold.
	const FLinearColor SelectionEdge = AcUiTheme::Get().Get(TEXT("color.selectionEdge"), false);
	const FLinearColor Gold = AcUiTheme::Get().Get(TEXT("color.accent"), false);
	TestTrue(TEXT("ACUI selectionEdge is gold, not cyan"), SelectionEdge.Equals(Gold, 0.01f));
	const FLinearColor Highlight = AcUiKitStyle::ResolveTextField(false, EAcUiSurface::Panel).TextSelection;
	TestTrue(TEXT("ACUI text field selection uses translucent cyan #6DD1FF@0.35"),
		FMath::IsNearlyEqual(Highlight.A, 0.35f, 0.02f) && Highlight.B > Highlight.R);
	UAcUiListRow* SelectedRow = NewObject<UAcUiListRow>(Package,
		MakeUniqueObjectName(Package, UAcUiListRow::StaticClass(), TEXT("SkinSelectedRow")));
	TArray<FAcUiListColumn> RowColumns;
	RowColumns.AddDefaulted();
	SelectedRow->SetColumns(RowColumns);
	SelectedRow->SetCells({FText::FromString(TEXT("Gold Row"))});
	SelectedRow->SetSelected(true);
	SelectedRow->TakeWidget();
	const TSharedPtr<SWidget> CellBox = SelectedRow->GetCellWidget(0);
	const TSharedPtr<STextBlock> CellText = (CellBox.IsValid() && CellBox->GetChildren()->Num() > 0)
		? StaticCastSharedRef<STextBlock>(CellBox->GetChildren()->GetChildAt(0)).ToSharedPtr()
		: TSharedPtr<STextBlock>();
	TestTrue(TEXT("selected ACUI list row paints Normal cell in gold with shadow"),
		CellText.IsValid() && CellText->GetColorAndOpacity().GetSpecifiedColor().Equals(Gold, 0.01f) &&
		CellText->GetShadowColorAndOpacity().A > 0.5f);
	SelectedRow->ReleaseSlateResources(true);

	// Item 8: Sizes (check 20x20, radio 20x20, toggle 40x22, slider handle 14x22 with no hover resize).
	TestEqual(TEXT("ACUI check size is 20x20"),
		AcUiKitStyle::CheckBoxBoxExtent(EAcUiCheckBoxSize::Regular, EAcUiCheckBoxLook::Check),
		FVector2D(20.0, 20.0));
	TestEqual(TEXT("ACUI radio size is 20x20"),
		AcUiKitStyle::CheckBoxBoxExtent(EAcUiCheckBoxSize::Regular, EAcUiCheckBoxLook::Radio),
		FVector2D(20.0, 20.0));
	TestEqual(TEXT("ACUI toggle size is 40x22"),
		AcUiKitStyle::CheckBoxBoxExtent(EAcUiCheckBoxSize::Regular, EAcUiCheckBoxLook::Toggle),
		FVector2D(40.0, 22.0));
	const FSliderStyle AcuiSlider = AcUiKitStyle::MakeSliderStyle(AcUiKitStyle::ResolveSlider(false));
	TestEqual(TEXT("ACUI slider thumb is 14x22"), FVector2D(AcuiSlider.NormalThumbImage.ImageSize), FVector2D(14.0, 22.0));
	TestEqual(TEXT("ACUI slider thumb does not resize on hover"), FVector2D(AcuiSlider.HoveredThumbImage.ImageSize),
		FVector2D(14.0, 22.0));

	// Item 9: Combat & jump bar pieces resolve under ACUI.
	TestNotNull(TEXT("ACUI jump_bar resolves on 28-unit JumpBar"), AcUiSkinMeter::Find(TEXT("jump_bar"), 28.0f).Full);
	TestNotNull(TEXT("ACUI power_bar empty resolves"), AcUiSkin::Find(TEXT("power_bar"), TEXT("empty")));
	TestNotNull(TEXT("ACUI power_bar full resolves"), AcUiSkin::Find(TEXT("power_bar"), TEXT("full")));
	TestNotNull(TEXT("ACUI power_marker resolves"), AcUiSkin::Find(TEXT("power_marker")));
	UAcUiSkinBorder* HeightSkin = NewObject<UAcUiSkinBorder>(Package,
		MakeUniqueObjectName(Package, UAcUiSkinBorder::StaticClass(), TEXT("SkinHeightBtn")));
	HeightSkin->SetButtonSkinFamily(TEXT("button_grey_low"));
	TestTrue(TEXT("ACUI attack height button skin resolves"), HeightSkin->IsSkinDrawn());

	// Item 10: PreWorld roster button skins under ACUI without white focus edge.
	UAcPreWorldRosterButton* RosterRow = NewObject<UAcPreWorldRosterButton>(Package,
		MakeUniqueObjectName(Package, UAcPreWorldRosterButton::StaticClass(), TEXT("SkinRosterRow")));
	AcTextStyle::StyleRosterRow(RosterRow, true, false);
	TestTrue(TEXT("ACUI PreWorld roster row uses row skin"), RosterRow->IsSkinRow());
	TestEqual(TEXT("ACUI PreWorld roster row clears SButton normal plate"),
		RosterRow->GetStyle().Normal.DrawAs.GetValue(), ESlateBrushDrawType::NoDrawType);
	return true;
}

// #8689: ACUI window titles default to title gold (#F6EAB3), Settings headings convert ALL CAPS to Title Case
// (preserving acronyms like HUD), level frames and list header rules use thin_line (#907854), small vital meters
// size up to resolve meter_vital_sm_*, multi-line text areas skin with input, and title-bar settings icons draw
// sym_settings_xs; under Mattekar and Classic every one of those keeps its own tokens and geometry.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSkinWindowAndHudChromeTest, "Mattekar.UI.Theme.Skin.WindowAndHudChrome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSkinWindowAndHudChromeTest::RunTest(const FString& Parameters)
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

	UPackage* Package = GetTransientPackage();
	UAcUiVitalMeter* Vital = NewObject<UAcUiVitalMeter>(Package,
		MakeUniqueObjectName(Package, UAcUiVitalMeter::StaticClass(), TEXT("SkinVitalMeter")));
	UAcUiTextArea* Area = NewObject<UAcUiTextArea>(Package,
		MakeUniqueObjectName(Package, UAcUiTextArea::StaticClass(), TEXT("SkinTextArea")));
	UAcUiButton* SettingsIcon = NewObject<UAcUiButton>(Package,
		MakeUniqueObjectName(Package, UAcUiButton::StaticClass(), TEXT("SkinTitleSettings")));
	SettingsIcon->SetRole(EAcUiButtonRole::Icon);
	SettingsIcon->SetTitleBarControl(true);
	SettingsIcon->SetSkinSign(TEXT("sym_settings_xs"));

	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();
	Vital->SynchronizeProperties();
	SettingsIcon->SynchronizeProperties();
	TestEqual(TEXT("Mattekar default window title is body text"),
		UAcUiWindowFrame::ResolvePaint(false).Title,
		AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text, false));
	TestEqual(TEXT("Mattekar keeps ALL CAPS System Menu title"),
		AcSettingsWidgetPrivate::FormatHeadingText(FText::FromString(TEXT("SYSTEM MENU"))).ToString(),
		FString(TEXT("SYSTEM MENU")));
	TestEqual(TEXT("Mattekar level frame edge is accent"),
		AcUiKitStyle::ResolveLevelFrame(false).Edge,
		AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, false));
	TestEqual(TEXT("Mattekar vital meter stays 6u tall"),
		static_cast<float>(Vital->GetWidgetStyle().BackgroundImage.ImageSize.Y),
		AcUiKitMetrics::VitalMeterHeight, 0.01f);
	TestFalse(TEXT("Mattekar text area keeps its procedural well"), Area->IsSkinDrawn());
	TestFalse(TEXT("Mattekar titlebar settings icon keeps its glyph"), SettingsIcon->IsSkinDrawn());

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();
	Vital->SynchronizeProperties();
	SettingsIcon->SynchronizeProperties();
	TestEqual(TEXT("ACUI default window title is title gold (accent)"),
		UAcUiWindowFrame::ResolvePaint(false).Title,
		AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, false));
	TestEqual(TEXT("ACUI System Menu title is Title Case"),
		AcSettingsWidgetPrivate::FormatHeadingText(FText::FromString(TEXT("SYSTEM MENU"))).ToString(),
		FString(TEXT("System Menu")));
	TestEqual(TEXT("ACUI preserves HUD acronym in Title Case"),
		AcSettingsWidgetPrivate::FormatHeadingText(FText::FromString(TEXT("HUD LAYOUT"))).ToString(),
		FString(TEXT("HUD Layout")));
	TestEqual(TEXT("ACUI lowercases minor joiner in Title Case"),
		AcSettingsWidgetPrivate::FormatHeadingText(FText::FromString(TEXT("RADAR AND TARGETING"))).ToString(),
		FString(TEXT("Radar and Targeting")));
	const FLinearColor ThinLine = AcUiTheme::Get().Get(TEXT("control.fieldEdge"), false);
	TestEqual(TEXT("ACUI level frame edge is thin_line"),
		AcUiKitStyle::ResolveLevelFrame(false).Edge, ThinLine);
	TestEqual(TEXT("ACUI list header rule is thin_line"),
		AcUiKitStyle::ListHeaderRule(false), ThinLine);
	if (AcUiSkin::Find(TEXT("meter_vital_sm_health"), TEXT("full")) != nullptr)
	{
		const float VitalHeight = static_cast<float>(Vital->GetWidgetStyle().BackgroundImage.ImageSize.Y);
		TestTrue(TEXT("ACUI vital meter sizes up past minimum height share"), VitalHeight >= 12.0f);
		TestNotNull(TEXT("ACUI vital meter resolves meter_vital_sm_health at its height"),
			AcUiSkinMeter::Find(TEXT("meter_vital_sm_health"), VitalHeight).Full);
		TestTrue(TEXT("ACUI text area skins with input"), Area->IsSkinDrawn());
		TestTrue(TEXT("ACUI titlebar settings icon draws sym_settings_xs gem"), SettingsIcon->IsSkinDrawn());
	}
	return true;
}

#endif
