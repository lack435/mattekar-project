#include "AcChat.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcUiSettleTestHelpers.h"

// #2475 S3: the chat log lays out on the paint that shows a new line. A pooled line block wraps in the log's column
// from its first paint, and the log keeps its scroll bar's room, so a line that wraps, or the log starting to scroll,
// moves nothing a frame later (the log still ends on the newest line).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleChatLogTest,
	"Mattekar.UI.Settle.ChatLog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleChatLogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiModel* Model = NewObject<UAcUiModel>();
	UAcChatDomain* Domain = NewObject<UAcChatDomain>();
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	Domain->BindUiModel(Model);
	Domain->BindForTesting(Viewport.World, Manager);
	Domain->EnsureWindowsForTesting();
	ON_SCOPE_EXIT
	{
		Domain->OnBridgeLost();
		Domain->BindUiModel(nullptr);
	};
	UAcChatWidget* Chat = Domain->GetPrimaryWindow();
	if (!TestNotNull(TEXT("the Chat window"), Chat))
	{
		return false;
	}
	const auto Say = [Model](const FString& Text)
	{
		FAcUiChatMessage Message;
		Message.SenderName = TEXT("Ann");
		Message.Text = Text;
		Message.ChatType = 0x02;
		Model->OnChatMessage.Broadcast(Message);
	};
	const FString Long = FString::ChrN(12, TEXT('x')).Replace(TEXT("x"), TEXT("A long line that wraps "));
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open with a short line"), [&]() { Say(TEXT("hail")); }});
	Steps.Add({TEXT("a line that wraps"), [&]() { Say(Long + TEXT("0")); }});
	Steps.Add({TEXT("seven more that wrap, the log starts to scroll"), [&]()
	{
		for (int32 Index = 1; Index < 8; ++Index)
		{
			Say(FString::Printf(TEXT("%s%d"), *Long, Index));
		}
	}});
	Steps.Add({TEXT("another that wraps, scrolled to the end"), [&]() { Say(Long + TEXT("9")); }});
	Steps.Add({TEXT("a short line"), [&]() { Say(TEXT("ok")); }});
	AcUiSettleTests::CheckSteps(*this, *Chat, [&Viewport]()
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	}, Steps);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
