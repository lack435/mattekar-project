#include "AcNotificationsDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatDomain.h"
#include "AcChatTabs.h"
#include "AcEscapeDismissable.h"
#include "AcHudLayoutTestViewport.h"
#include "AcNotificationsWidget.h"
#include "AcUiModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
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

	Domain->OnBridgeLost();
	TestTrue(TEXT("a lost bridge clears the lines"), Domain->GetStack().IsEmpty());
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
	TestTrue(TEXT("its band in both layout modes"), Z.Normal == AcUiZBands::Notifications &&
		Z.LayoutEdit == AcUiZBands::Notifications);
	TestTrue(TEXT("hosted above every window"),
		AcUiZBands::HostedUmg(Z.Normal) > AcUiZBands::HostedUmg(AcUiZBands::WindowLast));
	TestTrue(TEXT("and under an open kit menu"), AcUiZBands::HostedUmg(Z.Normal) < AcUiZBands::KitMenu);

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

#endif
