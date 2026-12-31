#include "AcFeedbackWidget.h"
#include "AcTestScratch.h"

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
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Internationalization/Regex.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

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
// a build with no key. Either kind attaches the log by default.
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

		TestTrue(TEXT("an idea attaches the log"), Fixture.Window->IsLogAttached());
		Fixture.Window->GetKindStrip()->OnTabSelected.Broadcast(1);
		TestEqual(TEXT("the second tab is a bug report"), Fixture.Window->GetKind(), EAcFeedbackKind::Bug);
		TestTrue(TEXT("a bug report attaches the log"), Fixture.Window->IsLogAttached());
		// #10299: what the player unticked stays unticked, whichever way they switch.
		Fixture.SetCheck(*Fixture.Window->GetLogCheck(), false);
		Fixture.Window->GetKindStrip()->OnTabSelected.Broadcast(0);
		TestFalse(TEXT("unticked, the log stays out of an idea"), Fixture.Window->IsLogAttached());
		Fixture.Window->GetKindStrip()->OnTabSelected.Broadcast(1);
		TestFalse(TEXT("and out of a bug report"), Fixture.Window->IsLogAttached());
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

// The screenshot check is off with no picture; with one it shows its preview while ticked. It starts ticked for
// either kind in every new window, whatever the player chose last time.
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
	TestTrue(TEXT("an idea starts with it"), Fixture.Window->IsScreenshotAttached());
	TestTrue(TEXT("and previewed"), Preview->IsVisible());
	Fixture.SetCheck(Check, false);
	TestFalse(TEXT("unticked, the preview goes"), Preview->IsVisible());
	Fixture.Window->GetKindStrip()->OnTabSelected.Broadcast(1);
	TestFalse(TEXT("a switch to a bug report leaves it unticked"), Fixture.Window->IsScreenshotAttached());
	Fixture.SetCheck(Check, true);
	TestTrue(TEXT("ticked again, it is attached"), Fixture.Window->IsScreenshotAttached());
	TestTrue(TEXT("and shows its preview"), Preview->IsVisible());
	Fixture.SetCheck(Check, false);
	{
		// A new bug report starts ticked even though the player unticked it last time.
		UAcFeedbackWidget* Next = CreateWidget<UAcFeedbackWidget>(Fixture.Viewport.World, UAcFeedbackWidget::StaticClass());
		Next->SetFeedback(Fixture.Feedback);
		Fixture.WindowManager->Present(Next);
		Next->Begin(EAcFeedbackKind::Bug, FString());
		TestTrue(TEXT("a new bug report starts with the screenshot"), Next->IsScreenshotAttached());
		Next->RemoveFromParent();
	}
	return true;
}

// A bug report going without the screenshot or the log warns that it may not be fixable without them; an idea never
// does, and a screenshot that couldn't be taken is not the player's to attach. The contact field gives what was typed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackWidgetAttachWarningTest,
	"Mattekar.UI.Feedback.AttachWarning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackWidgetAttachWarningTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFeedbackWidgetTests;
	{
		FFeedbackFixture Fixture(true, true);
		UAcUiCheckBox& Screenshot = *Fixture.Window->GetScreenshotCheck();
		UAcUiCheckBox& Log = *Fixture.Window->GetLogCheck();
		TestFalse(TEXT("an idea never warns"), Fixture.Window->IsAttachWarningShown());
		Fixture.Window->GetKindStrip()->OnTabSelected.Broadcast(1);
		TestFalse(TEXT("a bug report starts with both attached, no warning"), Fixture.Window->IsAttachWarningShown());
		Fixture.SetCheck(Screenshot, false);
		TestTrue(TEXT("a bug report without its screenshot warns"),
			Fixture.Window->GetAttachWarningText().ToString().StartsWith(TEXT("Without a screenshot")));
		Fixture.SetCheck(Screenshot, true);
		TestFalse(TEXT("with both attached again, no warning"), Fixture.Window->IsAttachWarningShown());
		Fixture.SetCheck(Log, false);
		TestTrue(TEXT("the log unticked warns"),
			Fixture.Window->GetAttachWarningText().ToString().StartsWith(TEXT("Without the log")));
		Fixture.SetCheck(Screenshot, false);
		TestTrue(TEXT("both unticked names both"),
			Fixture.Window->GetAttachWarningText().ToString().Contains(TEXT("the screenshot and the log")));
		Fixture.Window->GetKindStrip()->OnTabSelected.Broadcast(0);
		TestFalse(TEXT("back to an idea, no warning"), Fixture.Window->IsAttachWarningShown());

		TestEqual(TEXT("the contact starts empty"), Fixture.Window->GetContact(), FString());
		Fixture.Window->GetContactField()->SetText(FText::FromString(TEXT("u/jane")));
		TestEqual(TEXT("the contact is what was typed"), Fixture.Window->GetContact(), FString(TEXT("u/jane")));
	}
	{
		FFeedbackFixture Fixture(true, false);
		Fixture.Window->Begin(EAcFeedbackKind::Bug, FString());
		TestFalse(TEXT("no screenshot could be taken and the log is on: no warning"), Fixture.Window->IsAttachWarningShown());
	}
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
		TEXT("FeedbackAttachLog"), TEXT("FeedbackContact"), TEXT("FeedbackSend"), TEXT("FeedbackCancel"), TEXT("WindowClose")})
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

// #7489: a send that failed with its report kept offers to save it or post it on GitHub; the blocked-host case says
// what may be blocking it. Nothing kept, a new send or a new window takes the offer away; with no issue page
// configured only Save is offered. The report saves to a folder with its attachments.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackWidgetFallbackTest,
	"Mattekar.UI.Feedback.Fallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackWidgetFallbackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFeedbackWidgetTests;
	FFeedbackFixture Fixture;
	Fixture.Type(TEXT("The bank door does not open."));
	Fixture.Window->ShowSendResult(EAcFeedbackSendResult::NetworkError);
	TestFalse(TEXT("nothing kept, nothing offered"), Fixture.Window->IsFallbackShown());

	AcFeedback::FReport Report;
	Report.Kind = EAcFeedbackKind::Bug;
	Report.Message = TEXT("The bank door does not open.");
	Report.Attachments.Add({TEXT("screenshot.jpg"), TEXT("image/jpeg"), {0xFF, 0xD8, 0xFF, 0xD9}});
	Report.Attachments.Add({TEXT("mattekar-log.txt"), TEXT("text/plain"), {'o', 'k', '\n'}});
	Fixture.Feedback->SetUnsentReportForTesting(Report, TEXT("0123456789abcdef0123456789abcdef"));
	Fixture.Feedback->SetIssueUrlForTesting(TEXT("https://github.com/example/game/issues/new"));
	Fixture.Window->ShowSendResult(EAcFeedbackSendResult::NetworkError);
	TestTrue(TEXT("a report that could not reach the service is offered"), Fixture.Window->IsFallbackShown());
	TestTrue(TEXT("with what may block it"), Fixture.Window->GetFallbackText().ToString().Contains(TEXT("ad blocker")));
	TestTrue(TEXT("the status line says it could not be reached"),
		Fixture.Window->GetStatusText().ToString().StartsWith(TEXT("Couldn't reach")));
	TestTrue(TEXT("Save is offered"), Fixture.Window->GetSaveReportButton()->IsVisible());
	TestTrue(TEXT("and GitHub"), Fixture.Window->GetPostIssueButton()->IsVisible());

	Fixture.Window->ShowSendResult(EAcFeedbackSendResult::Refused);
	TestTrue(TEXT("a refused report is offered too"), Fixture.Window->IsFallbackShown());
	TestFalse(TEXT("without blaming a blocker"), Fixture.Window->GetFallbackText().ToString().Contains(TEXT("ad blocker")));

	Fixture.Feedback->SetIssueUrlForTesting(TEXT("http://not-https.example/new"));
	Fixture.Window->Refresh();
	TestTrue(TEXT("with no usable issue page, Save stays"), Fixture.Window->GetSaveReportButton()->IsVisible());
	TestFalse(TEXT("and GitHub goes"), Fixture.Window->GetPostIssueButton()->IsVisible());

	const FString Folder = FPaths::Combine(AcTestScratch::Dir(), TEXT("FeedbackUnsent"), FGuid::NewGuid().ToString());
	FString Text;
	TestTrue(TEXT("the report writes"), Fixture.Feedback->WriteUnsentReport(Folder, Text));
	FString Saved;
	TestTrue(TEXT("report.txt is its text"), FFileHelper::LoadFileToString(Saved, *FPaths::Combine(Folder, TEXT("report.txt"))) &&
		Saved == Text && Saved.Contains(TEXT("The bank door does not open.")));
	TestEqual(TEXT("the screenshot beside it"), IFileManager::Get().FileSize(*FPaths::Combine(Folder, TEXT("screenshot.jpg"))), int64{4});
	TestEqual(TEXT("and the log"), IFileManager::Get().FileSize(*FPaths::Combine(Folder, TEXT("mattekar-log.txt"))), int64{3});
	IFileManager::Get().DeleteDirectory(*Folder, false, true);

	Fixture.Window->Begin(EAcFeedbackKind::Bug, FString());
	TestFalse(TEXT("a new report takes the offer away"), Fixture.Window->IsFallbackShown());
	Fixture.Window->ShowSendResult(EAcFeedbackSendResult::NetworkError);
	TestTrue(TEXT("offered again"), Fixture.Window->IsFallbackShown());
	Fixture.Feedback->CloseWindow();
	TestFalse(TEXT("closing the window forgets the report"), Fixture.Feedback->HasUnsentReport());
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

namespace AcFeedbackWidgetTests
{
	// Keeps the game log's "Feedback: report ..." lines.
	class FFeedbackLogCapture final : public FOutputDevice
	{
	public:
		FFeedbackLogCapture() { GLog->AddOutputDevice(this); }
		~FFeedbackLogCapture() override { GLog->RemoveOutputDevice(this); }

		void Serialize(const TCHAR* Text, ELogVerbosity::Type, const FName&) override
		{
			const FString Line(Text);
			if (Line.StartsWith(TEXT("Feedback: report")))
			{
				FScopeLock Lock(&Guard);
				Lines.Add(Line);
			}
		}

		TArray<FString> GetLines()
		{
			FScopeLock Lock(&Guard);
			return Lines;
		}

	private:
		FCriticalSection Guard;
		TArray<FString> Lines;
	};

	struct FSendState
	{
		TStrongObjectPtr<UGameInstance> GameInstance;
		TStrongObjectPtr<UMattekarFeedbackSubsystem> Feedback;
		FFeedbackLogCapture Log;
		IConsoleVariable* DevKey = nullptr;
		FString SavedKey;
		TOptional<EAcFeedbackSendResult> Result;
		double Deadline = 0.0;

		~FSendState()
		{
			if (DevKey)
			{
				DevKey->Set(*SavedKey, ECVF_SetByCode);
			}
		}
	};
}

// #7455: a send logs the Sentry event id it went as, with its result, so a report can be found by it. Sent to a
// port on this machine nothing listens on, the report fails, and the failure names the id too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFeedbackLogsEventIdTest,
	"Mattekar.Feedback.LogsTheEventId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFeedbackLogsEventIdTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFeedbackWidgetTests;
	const TSharedRef<FSendState> State = MakeShared<FSendState>();
	State->DevKey = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Feedback.DevDsn"));
	if (!TestNotNull(TEXT("a developer build has the local key"), State->DevKey))
	{
		return false;
	}
	State->SavedKey = State->DevKey->GetString();
	State->DevKey->Set(LocalKey, ECVF_SetByCode);
	State->GameInstance.Reset(NewObject<UGameInstance>(GetTransientPackage()));
	State->Feedback.Reset(NewObject<UMattekarFeedbackSubsystem>(State->GameInstance.Get()));
	State->Feedback->DetachSettingsForTesting();

	FAcFeedbackDraft Draft;
	Draft.Message = TEXT("Automation test of the feedback event id.");
	const TWeakPtr<FSendState> Weak = State;
	State->Feedback->Send(Draft, FAcFeedbackSendDone::CreateLambda([Weak](const EAcFeedbackSendResult Result)
	{
		if (const TSharedPtr<FSendState> Pinned = Weak.Pin())
		{
			Pinned->Result = Result;
		}
	}));
	State->Deadline = FPlatformTime::Seconds() + 30.0;
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		// The log may reach its devices a little after the send's answer.
		const bool bDone = State->Result.IsSet() && State->Log.GetLines().Num() > 0;
		if (!bDone && FPlatformTime::Seconds() < State->Deadline)
		{
			return false;
		}
		if (!TestTrue(TEXT("the send ended"), State->Result.IsSet()))
		{
			return true;
		}
		TestNotEqual(TEXT("nothing listens there"), State->Result.GetValue(), EAcFeedbackSendResult::Sent);
		// #7489: the report that did not go is kept for the player to save or post.
		TestTrue(TEXT("the unsent report is kept"), State->Feedback->HasUnsentReport());
		const TArray<FString> Lines = State->Log.GetLines();
		if (!TestEqual(TEXT("one result line"), Lines.Num(), 1))
		{
			return true;
		}
		const FRegexPattern Pattern(TEXT("^Feedback: report not sent \\(event [0-9a-f]{32}\\)$"));
		FRegexMatcher Matcher(Pattern, Lines[0]);
		TestTrue(FString::Printf(TEXT("the line names the event id: '%s'"), *Lines[0]), Matcher.FindNext());
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
