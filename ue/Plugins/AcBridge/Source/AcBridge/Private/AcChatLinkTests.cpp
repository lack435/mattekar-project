#include "AcChatLinks.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatLineText.h"
#include "AcChatTestFixture.h"
#include "AcUiCommandPointer.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"

// #5489: retail's <Tell:IIDString:id:text>label<\Tell> links in a plugin's chat line. The log shows the label,
// underlined; a click on it hands the id and text to the plugins, as the retail client's link click does.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLinksParseTest,
	"Mattekar.UI.Chat.Links.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLinksParseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FString Shown;
	TArray<FAcChatLink> Links;
	const bool bVTank = AcChatLinks::Parse(
		TEXT("[VTank] WARNING: No loot profile set. To use Alinco, <Tell:IIDString:0:vt3:setalinco>click here<\\Tell>."),
		Shown, Links);
	TestTrue(TEXT("a plugin's link is found"), bVTank && Links.Num() == 1);
	TestEqual(TEXT("the line shows the label"), Shown,
		FString(TEXT("[VTank] WARNING: No loot profile set. To use Alinco, click here.")));
	if (Links.Num() == 1)
	{
		TestEqual(TEXT("the label's span"), Shown.Mid(Links[0].Start, Links[0].Length), FString(TEXT("click here")));
		TestEqual(TEXT("its id"), Links[0].Id, 0u);
		TestEqual(TEXT("its text keeps every colon after the id"), Links[0].Text, FString(TEXT("vt3:setalinco")));
	}

	TestTrue(TEXT("two links on a line"), AcChatLinks::Parse(
		TEXT("<Tell:IIDString:2017943899:GoArrow_ChatCommand>Update Now<\\Tell> | <Tell:IIDString:0x0000000A:No>Later<\\Tell>"),
		Shown, Links) && Links.Num() == 2);
	if (Links.Num() == 2)
	{
		TestEqual(TEXT("shown"), Shown, FString(TEXT("Update Now | Later")));
		TestEqual(TEXT("a decimal id"), Links[0].Id, 2017943899u);
		TestEqual(TEXT("a 0x id, as retail writes it"), Links[1].Id, 10u);
		TestEqual(TEXT("the second label's span"), Shown.Mid(Links[1].Start, Links[1].Length), FString(TEXT("Later")));
	}

	TestTrue(TEXT("both close forms can appear together"), AcChatLinks::Parse(
		TEXT("<Tell:IIDString:9:-7>(Rare)<\\\\Tell> Pearl | <Tell:IIDString:8:details>Details<\\Tell>"),
		Shown, Links) && Links.Num() == 2 && Shown == TEXT("(Rare) Pearl | Details") && Links[0].Id == 9u &&
		Links[0].Text == TEXT("-7") && Shown.Mid(Links[0].Start, Links[0].Length) == TEXT("(Rare)") &&
		Shown.Mid(Links[1].Start, Links[1].Length) == TEXT("Details"));

	const FString Coordinate(TEXT("12.34N, 56.78E"));
	const FString Inner = FString::Printf(TEXT("<Tell:IIDString:110011:%s>%s<\\Tell>"), *Coordinate, *Coordinate);
	const FString Wrapped = FString::Printf(TEXT("<Tell:IIDString:9:-7>(Trophy)<\\\\Tell> Example (<Tell:IIDString:110011:%s>%s<\\Tell>)"),
		*Inner, *Inner);
	TestTrue(TEXT("a repeated coordinate tag becomes one link beside the item link"), AcChatLinks::Parse(Wrapped, Shown, Links) &&
		Links.Num() == 2 && Shown == TEXT("(Trophy) Example (12.34N, 56.78E)") && Links[0].Id == 9u &&
		Links[1].Id == 110011u && Links[1].Text == Coordinate && Shown.Mid(Links[1].Start, Links[1].Length) == Coordinate);

	TestFalse(TEXT("a line with no link"), AcChatLinks::Parse(TEXT("Hello there."), Shown, Links));
	TestTrue(TEXT("leaves nothing"), Shown.IsEmpty() && Links.IsEmpty());
	TestFalse(TEXT("an unclosed link is not one"), AcChatLinks::Parse(TEXT("<Tell:IIDString:1:x>open"), Shown, Links));
	TestFalse(TEXT("nor an id that is not a number"), AcChatLinks::Parse(TEXT("<Tell:IIDString:z:x>a<\\Tell>"), Shown, Links));
	TestFalse(TEXT("nor one past 32 bits"), AcChatLinks::Parse(TEXT("<Tell:IIDString:4294967296:x>a<\\Tell>"), Shown, Links));
	TestFalse(TEXT("nor one with no label"), AcChatLinks::Parse(TEXT("<Tell:IIDString:1:x><\\Tell>"), Shown, Links));
	TestTrue(TEXT("a link nested in another: the outer markup stays as written, the inner one is a link"), AcChatLinks::Parse(
		TEXT("<Tell:IIDString:1:a>x <Tell:IIDString:2:b>y<\\Tell> z<\\Tell>"), Shown, Links) && Links.Num() == 1 &&
		Shown == TEXT("<Tell:IIDString:1:a>x y z<\\Tell>") && Links[0].Id == 2u &&
		Shown.Mid(Links[0].Start, Links[0].Length) == TEXT("y"));
	TestTrue(TEXT("markup that is not a link stays as written beside one"), AcChatLinks::Parse(
		TEXT("<Tell:IIDString:bad>x <Tell:IIDString:7:go>Go<\\Tell>"), Shown, Links) && Links.Num() == 1 &&
		Shown == TEXT("<Tell:IIDString:bad>x Go") && Links[0].Id == 7u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLinksLogTest,
	"Mattekar.UI.Chat.Links.Log",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLinksLogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcChatLog Log;
	FAcUiSystemMessage Plugin;
	Plugin.Text = TEXT("<{ GoArrow }> Update? <Tell:IIDString:2017943899:GoArrow_ChatCommand>Update Now<\\Tell>");
	Plugin.ChatType = 13;
	Log.AddSystem(Plugin);
	const FAcChatLogLine& Line = Log.GetLines().Last();
	TestEqual(TEXT("the log shows the label"), Line.Line, FString(TEXT("<{ GoArrow }> Update? Update Now")));
	TestTrue(TEXT("and keeps the link"), Line.Links.Num() == 1 && Line.Links[0].Text == TEXT("GoArrow_ChatCommand") &&
		Line.Line.Mid(Line.Links[0].Start, Line.Links[0].Length) == TEXT("Update Now"));
	TestEqual(TEXT("in the plugin's colour"), Line.ChatType, 13);

	FAcUiSystemMessage Said;
	Said.Text = TEXT("Ann says, \"<Tell:IIDString:1:x>a<\\Tell>\"");
	Said.SpeakerName = TEXT("Ann");
	Said.SpeakerStart = 0;
	Said.SpeakerLength = 3;
	Log.AddSystem(Said);
	TestTrue(TEXT("a line with a speaker is left as written"), Log.GetLines().Last().Links.IsEmpty() &&
		Log.GetLines().Last().Line == Said.Text);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLinksClickTest,
	"Mattekar.UI.Chat.Links.Click",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLinksClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat link checks are skipped"));
		return true;
	}
	AcChatDragTests::FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	TArray<FAcChatLink> Clicked;
	Fixture.Domain->SetLinkClickForTests([&Clicked](const FAcChatLink& Link)
	{
		Clicked.Add(Link);
		return true;
	});
	FAcUiSystemMessage Plugin;
	Plugin.Text = TEXT("[VTank] To use Alinco, <Tell:IIDString:0:vt3:setalinco>click here<\\\\Tell>.");
	Fixture.Model->OnSystemMessage.Broadcast(Plugin);
	Fixture.Settle(Chat);

	int32 Index = INDEX_NONE;
	for (int32 Candidate = 0; Candidate < Chat->GetShownLineCount(); ++Candidate)
	{
		FString Text;
		FLinearColor Color;
		if (Chat->GetShownLine(Candidate, Text, Color) && Text.StartsWith(TEXT("[VTank]")))
		{
			Index = Candidate;
		}
	}
	UAcChatLineText* Line = Index != INDEX_NONE
		? Cast<UAcChatLineText>(Chat->FindLogLine(FString::Printf(TEXT("ChatLogLine%d"), Index))) : nullptr;
	if (!TestTrue(TEXT("the plugin's line"), Line != nullptr && Line->HasLinks()))
	{
		return false;
	}
	const FGeometry& Geometry = Line->GetCachedGeometry();
	TArray<FSlateRect> Rects;
	Line->GetLinkRects(Geometry, Rects);
	if (!TestEqual(TEXT("the link is laid out on one row"), Rects.Num(), 1))
	{
		return false;
	}
	const FVector2D OnLink(Geometry.LocalToAbsolute(FVector2D(Rects[0].GetCenter())));
	const FVector2D OffLink(Geometry.LocalToAbsolute(FVector2D(Rects[0].Left * 0.5f, Rects[0].GetCenter().Y)));
	int32 Link = INDEX_NONE;
	TestEqual(TEXT("the point is on the link"), Chat->FindLinkAt(OnLink, Link), Index);
	TestEqual(TEXT("and off it, not"), Chat->FindLinkAt(OffLink, Link), static_cast<int32>(INDEX_NONE));

	const auto Press = [Chat](const FVector2D& At, bool bDown)
	{
		TSet<FKey> Held;
		if (bDown)
		{
			Held.Add(EKeys::LeftMouseButton);
		}
		const FPointerEvent Event(0, At, At, Held, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		return bDown ? Chat->NativeOnMouseButtonDown(Chat->GetCachedGeometry(), Event)
			: Chat->NativeOnMouseButtonUp(Chat->GetCachedGeometry(), Event);
	};
	Press(OnLink, true);
	Press(OnLink, false);
	TestTrue(TEXT("a click on the link hands its id and text on"), Clicked.Num() == 1 && Clicked[0].Id == 0u &&
		Clicked[0].Text == TEXT("vt3:setalinco"));
	Press(OffLink, true);
	Press(OffLink, false);
	Press(OnLink, true);
	Press(OffLink, false);
	TestEqual(TEXT("a click off it, or a press released off it, clicks nothing"), Clicked.Num(), 1);

	// ac_ui reaches it: a left click on the line presses its first link; a line with no name or link is refused.
	AcUiPointer::FRequest Request;
	Request.WidgetName = FString::Printf(TEXT("ChatLogLine%d"), Index);
	AcUiPointer::FPlan Plan;
	TestNull(TEXT("ac_ui plans a click on the line's link"), AcUiPointer::PlanRequest(*Chat, Request, Plan));
	TestTrue(TEXT("at the link"), Plan.Points.Num() == 1 && Plan.Points[0].Equals(OnLink, 0.5));
	FAcUiSystemMessage Plain;
	Plain.Text = TEXT("Nothing to click here.");
	Fixture.Model->OnSystemMessage.Broadcast(Plain);
	Fixture.Settle(Chat);
	Request.WidgetName = TEXT("ChatLogLineLast");
	const TCHAR* Refusal = AcUiPointer::PlanRequest(*Chat, Request, Plan);
	TestEqual(TEXT("and refuses a line with none"), FString(Refusal ? Refusal : TEXT("")), FString(TEXT("not_clickable")));
	return true;
}

#endif
