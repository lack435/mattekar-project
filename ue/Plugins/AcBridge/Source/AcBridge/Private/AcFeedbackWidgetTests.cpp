#include "AcFeedbackWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcFeedback.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "MattekarFeedbackSubsystem.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextArea.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/GameInstance.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"

// #7423: the feedback window, driven with a subsystem the test makes (no game instance, no settings file) and a
// developer key on this machine that nothing here reaches: no test sends.

namespace AcFeedbackWidgetTests
{
	static const TCHAR* const LocalKey = TEXT("http://test@127.0.0.1:9/1");

	struct FFeedbackFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
		UMattekarFeedbackSubsystem* Feedback = NewObject<UMattekarFeedbackSubsystem>(GameInstance);
		UAcFeedbackWidget* Window = nullptr;
		IConsoleVariable* DevKey = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Feedback.DevDsn"));
		FString SavedKey;

		explicit FFeedbackFixture(bool bWithFeedback = true, bool bWithScreenshot = false)
		{
			if (DevKey)
			{
				SavedKey = DevKey->GetString();
				DevKey->Set(LocalKey, ECVF_SetByCode);
			}
			Feedback->DetachSettingsForTesting();
			if (bWithScreenshot)
			{
				AcFeedback::FScreenshot Shot;
				Shot.Size = FIntPoint(8, 6);
				Shot.Pixels.Init(FColor(40, 90, 160, 255), Shot.Size.X * Shot.Size.Y);
				Shot.Jpeg = {0xFF, 0xD8, 0xFF, 0xD9};
				Feedback->SetScreenshotForTesting(&Shot);
			}
			Window = CreateWidget<UAcFeedbackWidget>(Viewport.World, UAcFeedbackWidget::StaticClass());
			Window->SetFeedback(bWithFeedback ? Feedback : nullptr);
			WindowManager->Present(Window);
			Window->Begin(EAcFeedbackKind::Feedback, FString());
		}

		~FFeedbackFixture()
		{
			Window->RemoveFromParent();
			if (DevKey)
			{
				DevKey->Set(*SavedKey, ECVF_SetByCode);
			}
		}

		void Type(const TCHAR* Text) const
		{
			Window->GetMessageArea()->SetText(FText::FromString(Text));
			Window->GetMessageArea()->OnTextChanged.Broadcast(FText::FromString(Text));
		}

		void SetCheck(UAcUiCheckBox& Check, bool bChecked) const
		{
			Check.SetIsChecked(bChecked);
			Check.OnPayloadCheckChanged().Broadcast(Check, bChecked, Check.GetPayload());
		}

		FString SendReason() const
		{
			const UAcUiButton* Send = Window->GetSendButton();
			return Send->GetIsEnabled() ? FString() : Send->GetTooltipText().ToString();
		}

		void Paint() const
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
		}
	};
}

// Send is off, with the reason on its tooltip, until a message is long enough; while the player must wait; and in
// a build with no key. A bug report attaches the log by default, an idea does not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackWidgetSendStatesTest,
	"Mattekar.UI.Feedback.SendStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackWidgetSendStatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFeedbackWidgetTests;
	{
		FFeedbackFixture Fixture;
		TestTrue(TEXT("an empty message cannot go"), Fixture.SendReason().Contains(TEXT("at least 10 characters")));
		Fixture.Type(TEXT("The bank door does not open."));
		TestEqual(TEXT("a message long enough can go"), Fixture.SendReason(), FString());

		AcFeedback::FSendHistory Recent;
		Recent.LastSendUnix = FDateTime::UtcNow().ToUnixTimestamp();
		Recent.DayIndex = AcFeedback::LocalDayIndex(Recent.LastSendUnix, AcFeedback::LocalUtcOffsetSeconds());
		Recent.SendsToday = 1;
		Fixture.Feedback->SetHistoryForTesting(Recent);
		Fixture.Window->Refresh();
		TestTrue(TEXT("a report just sent makes the next wait"),
			Fixture.SendReason().Contains(TEXT("You can send another report in")));
		Recent.SendsToday = AcFeedback::MaximumSendsPerDay;
		Recent.LastSendUnix -= 2 * AcFeedback::MinimumSecondsBetweenSends;
		Fixture.Feedback->SetHistoryForTesting(Recent);
		Fixture.Window->Refresh();
		TestTrue(TEXT("today's reports spent"), Fixture.SendReason().Contains(TEXT("tomorrow")));

		TestFalse(TEXT("an idea leaves the log out"), Fixture.Window->IsLogAttached());
		Fixture.Window->GetKindStrip()->OnTabSelected.Broadcast(1);
		TestEqual(TEXT("the second tab is a bug report"), Fixture.Window->GetKind(), EAcFeedbackKind::Bug);
		TestTrue(TEXT("a bug report attaches the log"), Fixture.Window->IsLogAttached());
		Fixture.Window->Begin(EAcFeedbackKind::Feedback, TEXT("A second message"));
		TestEqual(TEXT("Begin keeps the message it is given"), Fixture.Window->GetMessage(), FString(TEXT("A second message")));

		Fixture.Window->ShowSendResult(EAcFeedbackSendResult::NetworkError);
		TestTrue(TEXT("a failed send says why on the status line"),
			Fixture.Window->GetStatusText().ToString().Contains(TEXT("Couldn't reach")));
	}
	{
		FFeedbackFixture Fixture(false);
		Fixture.Type(TEXT("The bank door does not open."));
		TestTrue(TEXT("with no owner nothing can go"), Fixture.SendReason().Contains(TEXT("can't be sent")));
	}
	return true;
}

// The screenshot check is off with no picture; with one it shows its preview while ticked, and the choice is kept
// for the next window.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackWidgetScreenshotTest,
	"Mattekar.UI.Feedback.ScreenshotPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackWidgetScreenshotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFeedbackWidgetTests;
	{
		FFeedbackFixture Fixture(true, false);
		TestFalse(TEXT("no picture, no check"), Fixture.Window->GetScreenshotCheck()->GetIsEnabled());
		TestFalse(TEXT("and nothing attached"), Fixture.Window->IsScreenshotAttached());
	}
	FFeedbackFixture Fixture(true, true);
	UAcUiCheckBox& Check = *Fixture.Window->GetScreenshotCheck();
	UWidget* Preview = AcUiKitChrome::Resolve(*Fixture.Window->WidgetTree, nullptr, TEXT("FeedbackScreenshotPreviewBox"));
	if (!TestNotNull(TEXT("the preview is in the window"), Preview))
	{
		return false;
	}
	TestTrue(TEXT("a picture enables the check"), Check.GetIsEnabled());
	TestFalse(TEXT("off until the player ticks it"), Fixture.Window->IsScreenshotAttached());
	TestFalse(TEXT("the preview waits for the tick"), Preview->IsVisible());
	Fixture.SetCheck(Check, true);
	TestTrue(TEXT("ticked, it is attached"), Fixture.Window->IsScreenshotAttached());
	TestTrue(TEXT("and previewed"), Preview->IsVisible());
	TestTrue(TEXT("the choice is remembered"), Fixture.Feedback->WantsScreenshot());
	{
		// The next window starts ticked.
		UAcFeedbackWidget* Next = CreateWidget<UAcFeedbackWidget>(Fixture.Viewport.World, UAcFeedbackWidget::StaticClass());
		Next->SetFeedback(Fixture.Feedback);
		Fixture.WindowManager->Present(Next);
		Next->Begin(EAcFeedbackKind::Feedback, FString());
		TestTrue(TEXT("a new window starts with the remembered choice"), Next->IsScreenshotAttached());
		Next->RemoveFromParent();
	}
	Fixture.SetCheck(Check, false);
	TestFalse(TEXT("unticked, the preview goes"), Preview->IsVisible());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceFeedbackTest,
	"Mattekar.UI.Kit.Conformance.Feedback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceFeedbackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFeedbackWidgetTests;
	FFeedbackFixture Fixture(true, true);
	TSet<FString> Walked;
	const auto Report = [this, &Fixture, &Walked](const TCHAR* When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Fixture.Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Feedback %s: %s"), When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: the Feedback window has no conformance finding"), When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Fixture.Window->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Report(TEXT("an empty idea"));
	Fixture.Type(TEXT("The bank door does not open when I use it."));
	Fixture.SetCheck(*Fixture.Window->GetScreenshotCheck(), true);
	Fixture.Window->Begin(EAcFeedbackKind::Bug, FString());
	Report(TEXT("a bug report with a screenshot"));
	for (const TCHAR* Expected : {TEXT("FeedbackKind"), TEXT("FeedbackMessage"), TEXT("FeedbackAttachScreenshot"),
		TEXT("FeedbackAttachLog"), TEXT("FeedbackSend"), TEXT("FeedbackCancel"), TEXT("WindowClose")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// The window's words read clean: no developer text, ids, jargon or shouted capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackTextCheckCleanTest,
	"Mattekar.UI.Feedback.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFeedbackWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FFeedbackFixture Fixture(true, true);
	const auto Check = [this, &Fixture](const TCHAR* When)
	{
		Fixture.Paint();
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Fixture.Window->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() >= 5);
	};
	Check(TEXT("an empty idea"));
	Fixture.Window->Begin(EAcFeedbackKind::Bug, TEXT("The bank door does not open when I use it."));
	Fixture.SetCheck(*Fixture.Window->GetScreenshotCheck(), true);
	Check(TEXT("a bug report with a screenshot"));
	Fixture.Window->ShowSendResult(EAcFeedbackSendResult::Refused);
	Check(TEXT("a refused report"));
	return true;
}

// The window opens at its registry size and its grip stops at the registry minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackResizableAtRegistryMinimumTest,
	"Mattekar.UI.Feedback.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFeedbackWidgetTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Feedback"));
	if (!TestNotNull(TEXT("the Feedback window has a registry row"), Descriptor))
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FFeedbackFixture Fixture;
	Fixture.Paint();
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Fixture.Window->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	return true;
}

// A screenshot is made small enough to send: a 4K frame comes down to 1920 wide, a JPEG under the cap.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackEncodeScreenshotTest,
	"Mattekar.Feedback.EncodesTheScreenshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackEncodeScreenshotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FIntPoint Size(3840, 2160);
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(Size.X * Size.Y);
	// Gradients with a little grain, as a game frame has: not trivially small once compressed.
	for (int32 Index = 0; Index < Pixels.Num(); ++Index)
	{
		const int32 X = Index % Size.X;
		const int32 Y = Index / Size.X;
		const uint8 Grain = static_cast<uint8>((static_cast<uint32>(Index) * 2654435761u) >> 28);
		Pixels[Index] = FColor(static_cast<uint8>(X * 255 / Size.X) ^ Grain, static_cast<uint8>(Y * 255 / Size.Y),
			static_cast<uint8>((X + Y) & 0xFF), 255);
	}
	AcFeedback::FScreenshot Shot;
	TestTrue(TEXT("it encodes"), AcFeedback::EncodeScreenshot(Pixels, Size, Shot));
	TestTrue(TEXT("no wider than the cap"), Shot.Size.X <= AcFeedback::MaximumScreenshotWidth && Shot.Size.X > 0);
	TestEqual(TEXT("the preview keeps the picture's pixels"), Shot.Pixels.Num(), Shot.Size.X * Shot.Size.Y);
	TestTrue(TEXT("a JPEG"), Shot.Jpeg.Num() > 2 && Shot.Jpeg[0] == 0xFF && Shot.Jpeg[1] == 0xD8);
	TestTrue(TEXT("under the screenshot cap"), Shot.Jpeg.Num() <= AcFeedback::MaximumScreenshotBytes);
	TestFalse(TEXT("an empty frame does not"), AcFeedback::EncodeScreenshot({}, FIntPoint(0, 0), Shot));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
