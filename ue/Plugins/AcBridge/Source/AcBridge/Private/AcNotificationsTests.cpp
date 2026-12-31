#include "AcNotificationsDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatDomain.h"
#include "AcChatTabs.h"
#include "AcEscapeDismissable.h"
#include "AcHudLayoutTestViewport.h"
#include "AcNotificationsWidget.h"
#include "AcUiModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// F6b: the game's messages centre-screen and in Chat (#1844).

static FAcNotificationLine AcTestLine(const TCHAR* Text)
{
	FAcNotificationLine Line;
	Line.Text = FText::FromString(Text);
	return Line;
}

static TArray<FString> AcTestTexts(const FAcNotificationStack& Stack)
{
	TArray<FString> Texts;
	for (const FAcNotificationLine& Line : Stack.GetLines())
	{
		Texts.Add(Line.Text.ToString());
	}
	return Texts;
}

// Retail's spew box: newest on top, four at most (the oldest drops off the bottom), a line equal to the
// newest replaces it and starts again, each holds, fades, then goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNotificationStackTest,
	"Mattekar.UI.Notifications.Stack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNotificationStackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcNotificationStack Stack;
	for (const TCHAR* Text : {TEXT("One"), TEXT("Two"), TEXT("Three"), TEXT("Four"), TEXT("Five")})
	{
		Stack.Push(AcTestLine(Text));
	}
	TestEqual(TEXT("four at most, newest first, the oldest gone"), AcTestTexts(Stack),
		TArray<FString>{TEXT("Five"), TEXT("Four"), TEXT("Three"), TEXT("Two")});

	Stack.Tick(3.0f);
	Stack.Push(AcTestLine(TEXT("Five")));
	TestEqual(TEXT("a repeat of the newest does not stack"), Stack.GetLines().Num(), 4);
	TestEqual(TEXT("it starts its time again"), Stack.GetLines()[0].AgeSeconds, 0.0f);
	Stack.Push(AcTestLine(TEXT("Three")));
	TestEqual(TEXT("a repeat of an older line is a new line"), AcTestTexts(Stack),
		TArray<FString>{TEXT("Three"), TEXT("Five"), TEXT("Four"), TEXT("Three")});
	Stack.Push(AcTestLine(TEXT("  ")));
	TestEqual(TEXT("a blank line is never shown"), Stack.GetLines()[0].Text.ToString(), FString(TEXT("Three")));

	// #10364: refusals that Chat does not show now.
	Stack.Clear();
	Stack.PushChatRefusal(AcTestLine(TEXT("The key doesn't fit this lock.")));
	Stack.Push(AcTestLine(TEXT("You're too busy!")));
	Stack.Tick(2.0f);
	Stack.PushChatRefusal(AcTestLine(TEXT("The key doesn't fit this lock.")));
	TestEqual(TEXT("the same refusal does not stack, under another line either"), AcTestTexts(Stack),
		TArray<FString>{TEXT("You're too busy!"), TEXT("The key doesn't fit this lock.")});
	TestEqual(TEXT("it starts its time again"), Stack.GetLines()[1].AgeSeconds, 0.0f);
	Stack.PushChatRefusal(AcTestLine(TEXT("You're too busy!")));
	TestEqual(TEXT("one that the game shows already is not doubled, and takes the older refusal's place"), AcTestTexts(Stack),
		TArray<FString>{TEXT("You're too busy!")});
	Stack.PushChatRefusal(AcTestLine(TEXT("You do not own that item!")));
	TestEqual(TEXT("another refusal takes the first one's place"), AcTestTexts(Stack),
		TArray<FString>{TEXT("You do not own that item!"), TEXT("You're too busy!")});
	Stack.Clear();
	for (int32 Try = 0; Try < 6; ++Try)
	{
		Stack.Push(AcTestLine(TEXT("Using the Key with the Chest")));
		Stack.PushChatRefusal(AcTestLine(TEXT("The key doesn't fit this lock.")));
	}
	TestEqual(TEXT("six tries keep one line of each"), AcTestTexts(Stack),
		TArray<FString>{TEXT("Using the Key with the Chest"), TEXT("The key doesn't fit this lock.")});

	Stack.Clear();
	Stack.Push(AcTestLine(TEXT("Held")));
	Stack.Tick(FAcNotificationStack::HoldSeconds - 0.1f);
	TestEqual(TEXT("fully shown while it holds"), FAcNotificationStack::Opacity(Stack.GetLines()[0]), 1.0f);
	Stack.Tick(0.1f + FAcNotificationStack::FadeSeconds * 0.5f);
	TestEqual(TEXT("half through its fade"), FAcNotificationStack::Opacity(Stack.GetLines()[0]), 0.5f, 0.01f);
	TestTrue(TEXT("gone after hold and fade"), Stack.Tick(FAcNotificationStack::FadeSeconds) && Stack.IsEmpty());
	return true;
}

// Only the lines the game shows centre-screen reach the stack, in its own words; Mattekar's own lines keep
// their source and severity (for a later tone); a lost bridge clears them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNotificationGameLinesTest,
	"Mattekar.UI.Notifications.GameLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNotificationGameLinesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcNotificationsDomain* Domain = NewObject<UAcNotificationsDomain>();
	FAcUiSystemMessage ChatOnly;
	ChatOnly.Text = TEXT("Ring (8000437D): PropertyInt.Level = 1");
	ChatOnly.ChatType = 0;
	Domain->AddGameLine(ChatOnly);
	TestTrue(TEXT("a chat-only line is not shown centre-screen"), Domain->GetStack().IsEmpty());

	FAcUiSystemMessage Screen;
	Screen.Text = TEXT("Re is already at full health!");
	Screen.ChatType = 0x1A;
	Screen.bScreen = true;
	Domain->AddGameLine(Screen);
	if (!TestEqual(TEXT("a screen line is"), Domain->GetStack().GetLines().Num(), 1))
	{
		return false;
	}
	const FAcNotificationLine& Game = Domain->GetStack().GetLines()[0];
	TestEqual(TEXT("in the game's own words"), Game.Text.ToString(), FString(TEXT("Re is already at full health!")));
	TestTrue(TEXT("kept as the game's, with its chat type"), Game.Source == EAcNotificationSource::Game &&
		Game.ChatType == 0x1A);

	Domain->Post(FText::FromString(TEXT("Those don't combine.")), EAcNotificationSeverity::Warning);
	const FAcNotificationLine& Ours = Domain->GetStack().GetLines()[0];
	TestTrue(TEXT("a Mattekar line keeps its source and severity"), Ours.Source == EAcNotificationSource::Mattekar &&
		Ours.Severity == EAcNotificationSeverity::Warning);

	// #10470: a refused gift is the Inventory's to say while it is open, and said here while it is not.
	FAcUiSystemMessage Gift = Screen;
	Gift.Text = TEXT("The Ust can't be given");
	Gift.bGiftRefusal = true;
	FText Shown;
	TestFalse(TEXT("a refused gift isn't said twice"), UAcNotificationsDomain::ShapeGameLine(Gift, true, Shown));
	TestTrue(TEXT("it is said with the Inventory closed"), UAcNotificationsDomain::ShapeGameLine(Gift, false, Shown));
	TestTrue(TEXT("and any other line always is"), UAcNotificationsDomain::ShapeGameLine(Screen, true, Shown));

	Domain->OnBridgeLost();
	TestTrue(TEXT("a lost bridge clears the lines"), Domain->GetStack().IsEmpty());
	return true;
}

// #10470: the lines cover no open window: they go to the first free place under it, and stay while they show.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNotificationsOverWindowsTest,
	"Mattekar.UI.Notifications.OverWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNotificationsOverWindowsTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the widget checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcNotificationsWidget* Widget = CreateWidget<UAcNotificationsWidget>(Viewport.World,
		UAcNotificationsWidget::StaticClass());
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	if (!TestTrue(TEXT("presented"), Widget && Manager->Present(Widget)))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	const UBorder* Plate = Cast<UBorder>(Widget->WidgetTree->FindWidget(TEXT("NotificationsPlate")));
	if (!TestNotNull(TEXT("a plate"), Plate))
	{
		return false;
	}
	const FVector2D View(1920.0, 1080.0);
	const TArray<FBox2D> Window{FBox2D(FVector2D(690.0, 24.0), FVector2D(1174.0, 542.0))};
	const TArray<FBox2D> Beside{FBox2D(FVector2D(20.0, 24.0), FVector2D(300.0, 542.0))};
	Widget->ShowLines({});
	Widget->PlateOver(Window, View);
	const float Without = Plate->GetBrushColor().A;
	const float TextTop = Plate->GetPadding().Top;
	Widget->ShowLines({AcTestLine(TEXT("Your backpack is full."))});
	Widget->PlateOver(Beside, View);
	TestEqual(TEXT("a window beside the line changes nothing"), Plate->GetBrushColor().A, Without);
	Widget->PlateOver(Window, View);
	TestEqual(TEXT("one behind it puts a solid plate there"), Plate->GetBrushColor().A, 1.0f);
	TestEqual(TEXT("with the same room above and below the text"), Plate->GetPadding().Top, Plate->GetPadding().Bottom);
	const UWidget* Frame = Widget->WidgetTree->FindWidget(TEXT("NotificationsFrame"));
	TestEqual(TEXT("and the text stays where it is"),
		Plate->GetPadding().Top + static_cast<float>(Frame->GetRenderTransform().Translation.Y), TextTop);
	Widget->PlateOver({}, View);
	TestEqual(TEXT("gone with the window"), Plate->GetBrushColor().A, Without);
	return true;
}

// The surface: a read-only HUD element of server text in its own zone, hosted above every window and under
// the kit menus; it takes no focus, no Escape, no layout (no grip, no pointer blocker) and passes the
// pointer through while it shows a line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNotificationSurfaceTest,
	"Mattekar.UI.Notifications.Surface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNotificationSurfaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Notifications"));
	if (!TestNotNull(TEXT("registered"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("a read-only HUD element of server-authored text in the notifications zone"),
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->Control == EAcUiPanelControl::ReadOnly &&
		Descriptor->bServerAuthoredText && Descriptor->DefaultZone == EAcUiZone::Notifications &&
		Descriptor->ToggleAction.IsNone());
	const FAcUiPanelZ Z = UAcUiWindowManager::ResolvePanelZ(TEXT("Notifications"), EAcUiPresentSource::FirstParty);
	TestTrue(TEXT("its band in both layout modes"), Z.Normal == AcUiZBands::GameMessages &&
		Z.LayoutEdit == AcUiZBands::GameMessages);
	TestTrue(TEXT("hosted above every window"),
		AcUiZBands::HostedUmg(Z.Normal) > AcUiZBands::HostedUmg(AcUiZBands::WindowLast));
	TestTrue(TEXT("and above an open kit menu"), AcUiZBands::HostedUmg(Z.Normal) > AcUiZBands::KitMenu);

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the widget checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcNotificationsWidget* Widget = CreateWidget<UAcNotificationsWidget>(Viewport.World,
		UAcNotificationsWidget::StaticClass());
	if (!TestNotNull(TEXT("created"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	TestTrue(TEXT("presented"), Manager->Present(Widget));
	TestFalse(TEXT("takes no keyboard focus"), Widget->IsFocusable());
	TestNull(TEXT("is nothing Escape dismisses"), Cast<IAcEscapeDismissable>(Widget));
	Widget->ShowLines({});
	TestEqual(TEXT("collapsed with nothing to show"), Widget->GetVisibility(), ESlateVisibility::Collapsed);
	Widget->ShowLines({AcTestLine(TEXT("You are restricted to clothes and armor created for your race."))});
	TestEqual(TEXT("a line passes the pointer through"), Widget->GetVisibility(), ESlateVisibility::HitTestInvisible);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	Widget->NativeTick(Widget->GetCachedGeometry(), 0.0f);
	const FAcHudPanelLayoutFacts Facts = Widget->MeasureLayoutFacts();
	TestTrue(TEXT("and takes no part in the HUD layout (no grip, no placement)"),
		Facts.DragHandle.Kind == EAcHudDragHandleKind::None && !Facts.bCapturedDefault);
	TestFalse(TEXT("nor blocks the world's pointer"), UAcHudPanel::IsPointerOverHud(FVector2D(960.0, 120.0)));
	return true;
}

// Every line the game shows reaches the log as bare text: no speaker. A centre-screen line is screen
// (review C9-2): no default tab shows it, a tab whose filters name `screen` does, and the client's
// repeated prints of one line (a portal's "In Portal Space") are one line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSystemLineTest,
	"Mattekar.UI.Chat.SystemLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSystemLineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcChatLog Log;
	FAcUiSystemMessage Message;
	Message.Text = TEXT("In Portal Space - Please Wait...");
	Message.ChatType = 0x1A;
	Message.bScreen = true;
	TestTrue(TEXT("a screen line is logged"), Log.AddSystem(Message));
	int32 Repeats = 0;
	for (int32 Print = 0; Print < 4; ++Print)
	{
		Repeats += Log.AddSystem(Message) ? 1 : 0;
	}
	TestEqual(TEXT("the same line printed four more times is not logged again"), Repeats, 0);
	FAcUiSystemMessage ChatOnly;
	ChatOnly.Text = TEXT("Available help: @help");
	ChatOnly.ChatType = 0;
	TestTrue(TEXT("a system line is logged"), Log.AddSystem(ChatOnly));
	TestTrue(TEXT("after another line, the screen line is logged again"), Log.AddSystem(Message));
	FAcUiSystemMessage Empty;
	Empty.ChatType = 0x1A;
	Empty.bScreen = true;
	TestFalse(TEXT("an empty line is not"), Log.AddSystem(Empty));
	TestTrue(TEXT("a screen line, a system line, the screen line"), Log.GetLines().Num() == 3 &&
		Log.GetLines()[0].Kind == EAcChatKind::Screen && Log.GetLines()[1].Kind == EAcChatKind::System &&
		Log.GetLines()[2].Kind == EAcChatKind::Screen);
	TestEqual(TEXT("a chat view shows the system line alone, bare, never \"Unknown:\""), Log.Select({AcChatTabs::ChatGroupKey}),
		TArray<FString>{ChatOnly.Text});
	TestTrue(TEXT("a combat view shows none"), Log.Select({AcChatTabs::CombatGroupKey}).IsEmpty());
	TestEqual(TEXT("a tab with screen on shows the screen lines"), Log.Select({AcChatTabs::ChatGroupKey, TEXT("screen")}),
		TArray<FString>{Message.Text, ChatOnly.Text, Message.Text});
	return true;
}

// Mattekar's own lines (Post) also reach the chat log, as screen lines like the game's centre-screen
// lines (review C9-2), a repeat of the newest collapsed; a line the game showed reaches it once, through
// the model, never through Post.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNotificationsPostReachesChatTest,
	"Mattekar.UI.Notifications.PostReachesChat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNotificationsPostReachesChatTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
	UAcChatDomain* Chat = NewObject<UAcChatDomain>();
	Chat->BindNotifications(Notifications);
	ON_SCOPE_EXIT { Chat->BindNotifications(nullptr); };
	int32 Announced = 0;
	Chat->OnChatLine().AddLambda([&Announced](const FAcChatLogLine&) { ++Announced; });
	Notifications->Post(FText::FromString(TEXT("You can't use that while busy.")));
	Notifications->AddGameLine(FAcUiSystemMessage{});
	TestEqual(TEXT("the line is centre-screen"), Notifications->GetStack().GetLines().Num(), 1);
	const TArray<FAcChatLogLine>& Lines = Chat->GetChatLog().GetLines();
	TestTrue(TEXT("and in the log once, as a screen line"), Lines.Num() == 1 && Announced == 1 &&
		Lines[0].Kind == EAcChatKind::Screen && Lines[0].Line == TEXT("You can't use that while busy."));
	Notifications->Post(FText::FromString(TEXT("You can't use that while busy.")));
	TestTrue(TEXT("posted again at once, it is not logged again"), Chat->GetChatLog().GetLines().Num() == 1 && Announced == 1);
	Notifications->Post(FText::GetEmpty());
	TestEqual(TEXT("an empty line never reaches Chat"), Chat->GetChatLog().GetLines().Num(), 1);
	Chat->BindNotifications(nullptr);
	Notifications->Post(FText::FromString(TEXT("After.")));
	TestEqual(TEXT("unbound, Chat hears nothing"), Chat->GetChatLog().GetLines().Num(), 1);
	return true;
}

// #8689: under ACUI, notices draw frameless (no plate, no toast frame/fill) in bold 17 design px
// (12.75 pt) on a 24-unit line with 1 px dark outline and drop shadow; Mattekar and Classic stay unchanged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNotificationsSkinTest,
	"Mattekar.UI.Notifications.Skin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNotificationsSkinTest::RunTest(const FString& Parameters)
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
	const TOptional<bool> HighContrastBefore = AcUiPresentation::GetHighContrastOverride();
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
		AcUiPresentation::SetTextScaleOverride(TextScaleBefore);
		AcUiPresentation::SetHighContrastOverride(HighContrastBefore);
		AcUiTheme::Reload();
	};

	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiPresentation::SetHighContrastOverride(false);
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic})
	{
		AcUiPresentation::SetUiStyleOverride(Style);
		AcUiTheme::Reload();
		TestFalse(TEXT("Mattekar and Classic do not use ACUI notice style"), UAcNotificationsWidget::IsAcuiStyled());
	}

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();
	TestTrue(TEXT("ACUI enables frameless notice typography"), UAcNotificationsWidget::IsAcuiStyled());

	if (FApp::CanEverRender())
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		UAcNotificationsWidget* Widget = CreateWidget<UAcNotificationsWidget>(Viewport.World,
			UAcNotificationsWidget::StaticClass());
		if (TestNotNull(TEXT("notifications widget created"), Widget))
		{
			ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
			TestTrue(TEXT("notifications presented"), Manager->Present(Widget));
			const UBorder* Plate = Cast<UBorder>(Widget->WidgetTree->FindWidget(TEXT("NotificationsPlate")));
			const UTextBlock* InfoLine = Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("NotificationLine0")));
			const UTextBlock* WarnLineBlock = Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("NotificationLine1")));
			TestNull(TEXT("no per-line toast frame wrapper"), Widget->WidgetTree->FindWidget(TEXT("NotificationToast0")));
			if (TestTrue(TEXT("notifications tree built"), Plate && InfoLine && WarnLineBlock))
			{
				TestEqual(TEXT("ACUI normal contrast drops plate padding"), Plate->GetPadding().Left, 0.0f);
				TestEqual(TEXT("ACUI normal contrast has transparent plate"), Plate->GetBrushColor().A, 0.0f, 0.001f);
				TestEqual(TEXT("ACUI notice font is Bold"), InfoLine->GetFont().TypefaceFontName, FName(TEXT("Bold")));
				TestEqual(TEXT("ACUI notice font is 12.75pt (17px)"), InfoLine->GetFont().Size, 12.75f, 0.01f);
				TestEqual(TEXT("ACUI notice carries 1px outline"), InfoLine->GetFont().OutlineSettings.OutlineSize, 1);
				TestEqual(TEXT("ACUI notice carries drop shadow"), InfoLine->GetShadowOffset(), FVector2D(1.0f, 1.0f));

				// Both Info (including game 0x1A lines) and Warning render through the same frameless stack,
				// with Info in ACUI ink text (#F9F9F3) and Warning in warning red (#E26054).
				FAcNotificationLine GameLine = AcTestLine(TEXT("Using the Corpse of Olthoi Worker"));
				GameLine.Source = EAcNotificationSource::Game;
				GameLine.ChatType = 0x1A;
				FAcNotificationLine WarnLine = AcTestLine(TEXT("You cannot use that while busy."));
				WarnLine.Source = EAcNotificationSource::Mattekar;
				WarnLine.Severity = EAcNotificationSeverity::Warning;
				const TArray<FAcNotificationLine> SampleLines = {GameLine, WarnLine};
				Widget->ShowLines(SampleLines);
				TestEqual(TEXT("notices pass pointer through"), Widget->GetVisibility(), ESlateVisibility::HitTestInvisible);
				TestEqual(TEXT("ACUI info line uses color.text (#F9F9F3)"),
					InfoLine->GetColorAndOpacity().GetSpecifiedColor().ToFColor(true), FColor(0xF9, 0xF9, 0xF3));
				TestEqual(TEXT("ACUI warning line uses color.negative (#E26054)"),
					WarnLineBlock->GetColorAndOpacity().GetSpecifiedColor().ToFColor(true), FColor(0xE2, 0x60, 0x54));

				const FIntPoint RenderSize(640, 140);
				TArray<FColor> AcuiPixels;
				if (TestTrue(TEXT("ACUI offscreen render succeeds"),
					PaintHudLayoutTestViewport(Viewport, RenderSize, &AcuiPixels)))
				{
					TestEqual(TEXT("ACUI pixel count matches render size"), AcuiPixels.Num(), RenderSize.X * RenderSize.Y);
					// Frameless: empty corner pixels outside glyph bounds stay transparent (no toast box/plate).
					TestEqual(TEXT("ACUI top-left corner has no frame fill"), AcuiPixels[0].A, static_cast<uint8>(0));
					int32 BrightInfoPixels = 0;
					int32 RedWarningPixels = 0;
					for (const FColor& Px : AcuiPixels)
					{
						if (Px.A > 200 && Px.R > 210 && Px.G > 210 && Px.B > 200)
						{
							++BrightInfoPixels;
						}
						if (Px.A > 200 && Px.R > 180 && Px.R > static_cast<int32>(Px.G) + 40 &&
							Px.R > static_cast<int32>(Px.B) + 40)
						{
							++RedWarningPixels;
						}
					}
					TestTrue(TEXT("ACUI renders bright info glyphs"), BrightInfoPixels > 40);
					TestTrue(TEXT("ACUI renders red warning glyphs"), RedWarningPixels > 40);
				}

				// Live switch back to Mattekar and Classic restores exact properties and rendered pixels.
				for (const EAcUiStyle NonAcuiStyle : {EAcUiStyle::Mattekar, EAcUiStyle::Classic})
				{
					const TCHAR* StyleLabel = NonAcuiStyle == EAcUiStyle::Mattekar ? TEXT("Mattekar") : TEXT("Classic");
					AcUiPresentation::SetUiStyleOverride(NonAcuiStyle);
					AcUiTheme::Reload();
					TestEqual(FString::Printf(TEXT("%s restores plate horizontal padding"), StyleLabel),
						Plate->GetPadding().Left, 10.0f, 0.01f);
					TestEqual(FString::Printf(TEXT("%s restores plate vertical padding"), StyleLabel),
						Plate->GetPadding().Top, 4.0f, 0.01f);
					TestEqual(FString::Printf(TEXT("%s restores no outline"), StyleLabel),
						InfoLine->GetFont().OutlineSettings.OutlineSize, 0);
					TestEqual(FString::Printf(TEXT("%s restores Regular body weight"), StyleLabel),
						InfoLine->GetFont().TypefaceFontName, FName(TEXT("Regular")));
					TestEqual(FString::Printf(TEXT("%s paints warning in accent gold"), StyleLabel),
						WarnLineBlock->GetColorAndOpacity().GetSpecifiedColor().ToFColor(true),
						AcUiTheme::Get().Get(TEXT("color.accent"), false).ToFColor(true));

					TArray<FColor> SwitchedPixels;
					TestTrue(FString::Printf(TEXT("%s switched offscreen render succeeds"), StyleLabel),
						PaintHudLayoutTestViewport(Viewport, RenderSize, &SwitchedPixels));

					FHudLayoutTestViewport FreshViewport;
					UAcUiWindowManager* FreshManager = NewObject<UAcUiWindowManager>();
					UAcNotificationsWidget* FreshWidget = CreateWidget<UAcNotificationsWidget>(FreshViewport.World,
						UAcNotificationsWidget::StaticClass());
					if (TestNotNull(FString::Printf(TEXT("%s fresh widget created"), StyleLabel), FreshWidget))
					{
						ON_SCOPE_EXIT { FreshWidget->RemoveFromParent(); };
						FreshManager->Present(FreshWidget);
						FreshWidget->ShowLines(SampleLines);
						TArray<FColor> FreshPixels;
						if (TestTrue(FString::Printf(TEXT("%s fresh offscreen render succeeds"), StyleLabel),
							PaintHudLayoutTestViewport(FreshViewport, RenderSize, &FreshPixels)) &&
							TestEqual(FString::Printf(TEXT("%s pixel buffer size matches"), StyleLabel),
								SwitchedPixels.Num(), FreshPixels.Num()))
						{
							int32 DiffPixels = 0;
							for (int32 PixelIndex = 0; PixelIndex < SwitchedPixels.Num(); ++PixelIndex)
							{
								if (SwitchedPixels[PixelIndex] != FreshPixels[PixelIndex])
								{
									++DiffPixels;
								}
							}
							TestEqual(FString::Printf(TEXT("%s switched pixels match fresh widget"), StyleLabel),
								DiffPixels, 0);
						}
					}
				}
			}
		}
	}
	return true;
}

#endif
