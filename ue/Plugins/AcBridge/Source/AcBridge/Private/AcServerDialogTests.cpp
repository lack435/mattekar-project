#include "AcServerDialogDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcGamepadWindow.h"
#include "AcNotificationsDomain.h"
#include "AcServerDialogWidget.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"

#include "Components/Border.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"

// #2902: the server's dialogs on the HUD. A popup shows with OK and goes when dismissed; a question shows with Yes
// and No and sends its answer by serial; the newest shows, a new popup replacing the one up and an open question
// coming back once a newer popup over it is dismissed (retail's separate popup and question); a question the bridge
// closes leaves;
// Escape answers OK or No; popups from before the first read are history, an open question is not. The domain
// runs without a bridge: snapshots come through the test access, answers go to a recorder.

namespace AcServerDialogTests
{
	constexpr uint32 Epoch = 5u;

	struct FSentAnswer
	{
		uint32 BridgeEpoch = 0u;
		uint32 Serial = 0u;
		bool bYes = false;
	};

	struct FDialogFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcServerDialogDomain* Domain = NewObject<UAcServerDialogDomain>();
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
		UAcServerDialogWidget* Prompt = nullptr;
		TArray<FSentAnswer> Sent;
		bool bAcceptAnswers = true;
		FAcServerDialogSnapshotState State;

		FDialogFixture()
		{
			Prompt = CreateWidget<UAcServerDialogWidget>(Viewport.World, UAcServerDialogWidget::StaticClass());
			WindowManager->Present(Prompt);
			Domain->ConnectForTesting(*Prompt, Notifications, [this](uint32 BridgeEpoch, uint32 Serial, bool bYes)
			{
				if (bAcceptAnswers)
				{
					Sent.Add({BridgeEpoch, Serial, bYes});
				}
				return bAcceptAnswers;
			});
			State.BridgeEpoch = Epoch;
		}

		~FDialogFixture() { Prompt->RemoveFromParent(); }

		/** Publish a dialog as the bridge's newest entry. */
		uint32 Add(uint32 Kind, const TCHAR* Text)
		{
			FAcServerDialogEntry& Entry = State.Entries.AddDefaulted_GetRef();
			Entry.Serial = ++State.LatestSerial;
			Entry.Kind = Kind;
			Entry.bOpen = Kind != AC_SERVER_DIALOG_KIND_NOTICE;
			Entry.Text = Text;
			return Entry.Serial;
		}

		void Close(uint32 Serial)
		{
			for (FAcServerDialogEntry& Entry : State.Entries)
			{
				if (Entry.Serial == Serial)
				{
					Entry.bOpen = false;
				}
			}
		}

		void Publish(bool bInWorld = true) { Domain->ApplySnapshotForTesting(State, bInWorld); }

		FString Shown() const { return Prompt->GetDialogText()->GetText().ToString(); }
		bool DeclineShows() const { return Prompt->GetDeclineButton()->GetVisibility() != ESlateVisibility::Collapsed; }
		int32 LineCount() const { return Notifications->GetStack().GetLines().Num(); }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDialogQuestionStyleTest,
	"Mattekar.UI.ServerDialog.QuestionFollowsTheme",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDialogQuestionStyleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	ON_SCOPE_EXIT { AcUiTheme::Apply(SavedTheme); };
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar));
	AcServerDialogTests::FDialogFixture Fixture;
	Fixture.Publish();
	Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("First line\nSecond line"));
	Fixture.Publish();
	UAcUiButton* Decline = Fixture.Prompt->GetDeclineButton();
	if (!TestNotNull(TEXT("question has a No button"), Decline))
	{
		return false;
	}
	TestEqual(TEXT("Mattekar No is secondary"), Decline->GetRole(), EAcUiButtonRole::Secondary);
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));
	TestEqual(TEXT("ACUI No uses the same red as Yes"), Decline->GetRole(), EAcUiButtonRole::Primary);
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Classic));
	TestEqual(TEXT("switching to Classic restores secondary"), Decline->GetRole(), EAcUiButtonRole::Secondary);
	Decline->OnClicked.Broadcast();
	TestTrue(TEXT("No still declines the question"), Fixture.Sent.Num() == 1 && !Fixture.Sent[0].bYes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDialogQueueTest,
	"Mattekar.UI.ServerDialog.NewestShowsAndPopupsReplace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDialogQueueTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcServerDialogTests;
	FDialogFixture Fixture;
	UAcServerDialogWidget& Prompt = *Fixture.Prompt;
	if (!TestTrue(TEXT("the prompt's controls are built"),
		Prompt.GetAcceptButton() && Prompt.GetDeclineButton() && Prompt.GetDialogText()))
	{
		return false;
	}
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Prompt.GetHudPanelId());
	TestTrue(TEXT("it is a registered HUD surface above every window, never placed"), Descriptor &&
		Descriptor->Tier == EAcUiTier::Hud && Descriptor->DefaultZone == EAcUiZone::Notifications &&
		!Prompt.TakesHudLayout());
	TestEqual(TEXT("its name is a player's word"), AcUiPanels::GetDisplayName(Prompt.GetHudPanelId()).ToString(),
		FString(TEXT("Game Message")));

	Fixture.Publish();
	TestFalse(TEXT("no dialog, no prompt"), Prompt.IsShowingDialog() || Prompt.IsVisible());

	Fixture.Add(AC_SERVER_DIALOG_KIND_NOTICE, TEXT("Welcome to Asheron's Call!"));
	Fixture.Publish();
	TestTrue(TEXT("a popup shows"), Prompt.IsShowingDialog() && Prompt.IsVisible() && !Prompt.IsShowingQuestion());
	TestEqual(TEXT("in the server's words"), Fixture.Shown(), FString(TEXT("Welcome to Asheron's Call!")));
	TestFalse(TEXT("with OK alone"), Fixture.DeclineShows());
	TestEqual(TEXT("labelled OK"), Prompt.GetAcceptButton()->GetLabel().ToString(), FString(TEXT("OK")));
	TestTrue(TEXT("it takes no keyboard"), !Fixture.WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("its plate holds the pointer from the world"), Prompt.IsPointerBlockerRegisteredForTesting());

	// A new popup replaces the one up (retail keeps one).
	Fixture.Add(AC_SERVER_DIALOG_KIND_NOTICE, TEXT("Speak to the Society Greeter."));
	Fixture.Publish();
	TestEqual(TEXT("a new popup replaces the one showing"), Fixture.Shown(), FString(TEXT("Speak to the Society Greeter.")));
	Prompt.GetAcceptButton()->OnClicked.Broadcast();
	TestEqual(TEXT("OK sends nothing to the server"), Fixture.Sent.Num(), 0);
	TestFalse(TEXT("and the replaced popup does not come back"), Prompt.IsShowingDialog());

	const uint32 Question = Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("There will be no refund. Continue?"));
	Fixture.Publish();
	TestTrue(TEXT("a question shows"), Prompt.IsShowingQuestion() &&
		Fixture.Shown() == TEXT("There will be no refund. Continue?"));
	TestTrue(TEXT("with Yes and No"), Fixture.DeclineShows() &&
		Prompt.GetAcceptButton()->GetLabel().ToString() == TEXT("Yes"));

	// A popup arriving over the open question shows; the question is still owed an answer, so it comes back.
	Fixture.Add(AC_SERVER_DIALOG_KIND_NOTICE, TEXT("Make sure you talk to Rufina."));
	Fixture.Publish();
	TestTrue(TEXT("the newer popup shows over the question"), !Prompt.IsShowingQuestion() &&
		Fixture.Shown() == TEXT("Make sure you talk to Rufina."));
	Prompt.GetAcceptButton()->OnClicked.Broadcast();
	TestTrue(TEXT("dismissed: the open question shows again"), Prompt.IsShowingQuestion() &&
		Fixture.Shown() == TEXT("There will be no refund. Continue?"));

	Prompt.GetAcceptButton()->OnClicked.Broadcast();
	if (!TestEqual(TEXT("Yes sends one answer"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("for that question, of this bridge"), Fixture.Sent[0].Serial == Question &&
		Fixture.Sent[0].BridgeEpoch == Epoch && Fixture.Sent[0].bYes);
	TestFalse(TEXT("answered: the prompt closes"), Prompt.IsShowingDialog() || Prompt.IsVisible());
	TestFalse(TEXT("and lets the pointer go"), Prompt.IsPointerBlockerRegisteredForTesting());

	// The bridge closes the question as it sends the answer: nothing comes back.
	Fixture.Close(Question);
	Fixture.Publish();
	TestFalse(TEXT("still closed"), Prompt.IsShowingDialog());

	const uint32 Second = Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("Again?"));
	Fixture.Publish();
	Prompt.GetDeclineButton()->OnClicked.Broadcast();
	TestTrue(TEXT("No sends the answer no"), Fixture.Sent.Num() == 2 && Fixture.Sent[1].Serial == Second &&
		!Fixture.Sent[1].bYes);
	TestEqual(TEXT("success says nothing centre-screen"), Fixture.LineCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDialogClosedTest,
	"Mattekar.UI.ServerDialog.ClosedQuestionLeaves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDialogClosedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcServerDialogTests;
	FDialogFixture Fixture;
	Fixture.Publish();
	const uint32 Question = Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("Continue?"));
	Fixture.Publish();
	TestTrue(TEXT("the question shows"), Fixture.Prompt->IsShowingQuestion());
	// The server's 30 s expiry (ConfirmationDone), or the player answering in the client's own window.
	Fixture.Close(Question);
	Fixture.Publish();
	TestFalse(TEXT("withdrawn: the prompt closes"), Fixture.Prompt->IsShowingDialog());
	TestEqual(TEXT("and nothing was sent for it"), Fixture.Sent.Num(), 0);

	// A refused answer keeps asking and says why.
	Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("Continue now?"));
	Fixture.Publish();
	Fixture.bAcceptAnswers = false;
	Fixture.Prompt->GetAcceptButton()->OnClicked.Broadcast();
	TestTrue(TEXT("refused: the question still shows"), Fixture.Prompt->IsShowingQuestion());
	TestEqual(TEXT("and a line says to try again"), Fixture.LineCount(), 1);

	// The bridge took the answer but the client refused to send it: the question is still open, so it comes back.
	Fixture.bAcceptAnswers = true;
	Fixture.Prompt->GetAcceptButton()->OnClicked.Broadcast();
	TestFalse(TEXT("handed to the bridge: the prompt closes"), Fixture.Prompt->IsShowingDialog());
	Fixture.Publish();
	TestFalse(TEXT("still open but not refused yet: it stays closed"), Fixture.Prompt->IsShowingDialog());
	Fixture.State.Entries.Last().AnswerRefusals = 1u;
	Fixture.Publish();
	TestTrue(TEXT("refused by the client: asked again"), Fixture.Prompt->IsShowingQuestion() &&
		Fixture.Shown() == TEXT("Continue now?"));
	TestTrue(TEXT("with a line saying so (a repeat of the newest line restarts it)"), Fixture.LineCount() >= 1 &&
		Fixture.Notifications->GetStack().GetLines()[0].Text.ToString().Contains(TEXT("Try again")));
	Fixture.Prompt->GetDeclineButton()->OnClicked.Broadcast();
	TestTrue(TEXT("and answered again"), Fixture.Sent.Num() == 2 && !Fixture.Sent[1].bYes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDialogEscapeTest,
	"Mattekar.UI.ServerDialog.EscapeAnswersOkOrNo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDialogEscapeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcServerDialogTests;
	FDialogFixture Fixture;
	Fixture.Publish();
	TestFalse(TEXT("nothing showing: Escape goes on"), Fixture.Domain->DismissForEscape());
	Fixture.Add(AC_SERVER_DIALOG_KIND_NOTICE, TEXT("Make sure you talk to Eiichi."));
	const uint32 Question = Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("Continue?"));
	Fixture.Publish();
	TestTrue(TEXT("the newer, the question, shows"), Fixture.Prompt->IsShowingQuestion());
	TestTrue(TEXT("Escape answers the question"), Fixture.Domain->DismissForEscape());
	TestTrue(TEXT("no"), Fixture.Sent.Num() == 1 && Fixture.Sent[0].Serial == Question && !Fixture.Sent[0].bYes);
	TestTrue(TEXT("then the popup under it shows"), Fixture.Prompt->IsShowingDialog() &&
		!Fixture.Prompt->IsShowingQuestion());
	TestTrue(TEXT("Escape dismisses the popup"), Fixture.Domain->DismissForEscape());
	TestEqual(TEXT("sending nothing"), Fixture.Sent.Num(), 1);
	TestFalse(TEXT("then nothing shows"), Fixture.Prompt->IsShowingDialog());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDialogGamepadTest,
	"Mattekar.UI.ServerDialog.GamepadAnswers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDialogGamepadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcServerDialogTests;
	FDialogFixture Fixture;
	Fixture.Publish();
	FAcGamepadQuestion Question;
	TestFalse(TEXT("nothing is asked"), Fixture.WindowManager->FindGamepadQuestion(Question));
	Fixture.Add(AC_SERVER_DIALOG_KIND_NOTICE, TEXT("Make sure you talk to Eiichi."));
	Fixture.Publish();
	TestTrue(TEXT("a notice"), Fixture.WindowManager->FindGamepadQuestion(Question) && Question.bNotice);
	TestTrue(TEXT("closes with OK"), Question.Safe && Question.Safe == Fixture.Prompt->GetAcceptButton()->GetCachedWidget());
	const int32 Notice = Question.Serial;
	Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("Continue?"));
	Fixture.Publish();
	Question = FAcGamepadQuestion();
	TestTrue(TEXT("a question over it is another one"), Fixture.WindowManager->FindGamepadQuestion(Question) &&
		!Question.bNotice && Question.Serial != Notice);
	TestTrue(TEXT("whose safe answer is No"), Question.Safe &&
		Question.Safe == Fixture.Prompt->GetDeclineButton()->GetCachedWidget());
	Question.Decline();
	TestTrue(TEXT("which B gives"), Fixture.Sent.Num() == 1 && !Fixture.Sent[0].bYes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDialogBaselineTest,
	"Mattekar.UI.ServerDialog.FirstReadAndWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDialogBaselineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcServerDialogTests;
	FDialogFixture Fixture;
	// Read for the first time with a popup and an open question already published.
	Fixture.Add(AC_SERVER_DIALOG_KIND_NOTICE, TEXT("An old hint."));
	Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("Still open?"));
	Fixture.Publish();
	TestTrue(TEXT("the open question is asked, the earlier popup is history"),
		Fixture.Prompt->IsShowingQuestion() && Fixture.Shown() == TEXT("Still open?"));
	Fixture.Domain->DismissForEscape();
	TestFalse(TEXT("and nothing follows it"), Fixture.Prompt->IsShowingDialog());

	// Out of world (a welcome published just before the player appears) it waits for the world.
	Fixture.Add(AC_SERVER_DIALOG_KIND_NOTICE, TEXT("Welcome!"));
	Fixture.Publish(false);
	TestFalse(TEXT("out of world, nothing shows"), Fixture.Prompt->IsShowingDialog());
	Fixture.Publish(true);
	TestTrue(TEXT("in world, it shows"), Fixture.Prompt->IsShowingDialog() && Fixture.Shown() == TEXT("Welcome!"));

	// A reinjected bridge starts over under its own epoch: the old dialogs go.
	FAcServerDialogSnapshotState Fresh;
	Fresh.BridgeEpoch = Epoch + 1u;
	Fixture.Domain->ApplySnapshotForTesting(Fresh, true);
	TestFalse(TEXT("a new bridge drops the old bridge's dialogs"), Fixture.Prompt->IsShowingDialog());

	FDialogFixture Native;
	Native.State.bFromNativeSession = true;
	Native.Add(AC_SERVER_DIALOG_KIND_NOTICE, TEXT("Welcome to the world."));
	Native.Publish();
	TestTrue(TEXT("the initial native snapshot can contain this character's welcome"),
		Native.Prompt->IsShowingDialog() && Native.Shown() == TEXT("Welcome to the world."));
	Native.Prompt->GetAcceptButton()->OnClicked.Broadcast();
	TestEqual(TEXT("acknowledging a native popup sends nothing"), Native.Sent.Num(), 0);
	return true;
}


// #3326: the client's own question (/die) is asked and answered as the server's is, and the two kinds stand apart:
// the newer shows, answering it brings the other back, and one the client stops showing leaves.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDialogClientQuestionTest,
	"Mattekar.UI.ServerDialog.ClientQuestion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDialogClientQuestionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcServerDialogTests;
	FDialogFixture Fixture;
	Fixture.Publish();
	const TCHAR* DieText = TEXT("Do you really want to kill your character? You may drop items and accrue a vitae penalty.");
	const uint32 Die = Fixture.Add(AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, DieText);
	Fixture.Publish();
	TestTrue(TEXT("the client's question shows with Yes and No"), Fixture.Prompt->IsShowingQuestion() &&
		Fixture.DeclineShows() && Fixture.Shown() == DieText);
	Fixture.Prompt->GetDeclineButton()->OnClicked.Broadcast();
	TestTrue(TEXT("No goes back by its serial"), Fixture.Sent.Num() == 1 && Fixture.Sent[0].Serial == Die &&
		!Fixture.Sent[0].bYes && Fixture.Sent[0].BridgeEpoch == Epoch);
	TestFalse(TEXT("and the prompt closes"), Fixture.Prompt->IsShowingDialog());
	Fixture.Close(Die);
	Fixture.Publish();

	const uint32 Altar = Fixture.Add(AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, TEXT("Using this altar will make you a player killer."));
	const uint32 Offer = Fixture.Add(AC_SERVER_DIALOG_KIND_YES_NO, TEXT("There will be no refund. Continue?"));
	Fixture.Publish();
	TestEqual(TEXT("the newer, the server's, shows"), Fixture.Shown(), FString(TEXT("There will be no refund. Continue?")));
	Fixture.Prompt->GetAcceptButton()->OnClicked.Broadcast();
	TestTrue(TEXT("answered"), Fixture.Sent.Num() == 2 && Fixture.Sent[1].Serial == Offer && Fixture.Sent[1].bYes);
	TestTrue(TEXT("then the client's question under it shows"), Fixture.Prompt->IsShowingQuestion() &&
		Fixture.Shown() == TEXT("Using this altar will make you a player killer."));
	// The player answered it in the client, or its owner closed it: the bridge closes it, and it leaves.
	Fixture.Close(Offer);
	Fixture.Close(Altar);
	Fixture.Publish();
	TestFalse(TEXT("a client question the client stopped showing leaves"), Fixture.Prompt->IsShowingDialog());
	TestEqual(TEXT("unanswered"), Fixture.Sent.Num(), 2);
	return true;
}

// #8689 (C17): a tall notice at Text Scale 1.5 stays bounded inside the viewport, clamps its vertical anchor so
// neither edge clips, scrolls its text, and keeps its answer buttons visible; a short notice stays unshifted with
// its scrollbar collapsed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerDialogLongNoticeBoundsTest,
	"Mattekar.UI.ServerDialog.LongNoticeScrollsInsideViewport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerDialogLongNoticeBoundsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcServerDialogTests;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.5f);

	FDialogFixture Fixture;
	UAcServerDialogWidget& Prompt = *Fixture.Prompt;
	const FVector2D ViewportSize(1067.0, 773.0);

	FString LongNotice;
	for (int32 Line = 0; Line < 40; ++Line)
	{
		if (Line > 0)
		{
			LongNotice += TEXT("\n");
		}
		LongNotice += TEXT("WMWMWMWMWMWMWMWMWMWMWM");
	}
	Prompt.ShowDialog(true, LongNotice, false);
	Prompt.ForceLayoutPrepass();
	Prompt.UpdateViewportBounds(ViewportSize);
	Prompt.ForceLayoutPrepass();

	UBorder* Plate = Prompt.GetPlate();
	UScrollBox* Scroll = Prompt.GetDialogScroll();
	UCanvasPanelSlot* PlateSlot = Plate ? Cast<UCanvasPanelSlot>(Plate->Slot) : nullptr;
	if (!TestNotNull(TEXT("plate exists"), Plate) || !TestNotNull(TEXT("scroll box exists"), Scroll) ||
		!TestNotNull(TEXT("plate slot exists"), PlateSlot))
	{
		return false;
	}
	const double PlateHeight = Plate->GetDesiredSize().Y;
	const double CenterY = ViewportSize.Y * static_cast<double>(UAcServerDialogWidget::VerticalAnchor) +
		PlateSlot->GetPosition().Y;
	const double TopY = CenterY - PlateHeight * 0.5;
	const double BottomY = CenterY + PlateHeight * 0.5;
	TestTrue(FString::Printf(TEXT("tall plate height (%.1f) fits viewport (%.1f)"), PlateHeight, ViewportSize.Y),
		PlateHeight <= ViewportSize.Y - 30.0);
	TestTrue(FString::Printf(TEXT("tall plate top (%.1f) stays inside viewport"), TopY), TopY >= 0.0);
	TestTrue(FString::Printf(TEXT("tall plate bottom (%.1f) stays inside viewport (%.1f)"), BottomY, ViewportSize.Y),
		BottomY <= ViewportSize.Y);
	TestEqual(TEXT("tall notice enables scrolling"), Scroll->GetScrollBarVisibility(), ESlateVisibility::Visible);
	TestTrue(TEXT("accept button stays visible"), Prompt.GetAcceptButton()->IsVisible());

	// Short notice: no scrollbar and no vertical anchor shift.
	Prompt.ShowDialog(true, TEXT("Welcome to Dereth!"), false);
	Prompt.ForceLayoutPrepass();
	Prompt.UpdateViewportBounds(ViewportSize);
	Prompt.ForceLayoutPrepass();
	TestEqual(TEXT("short notice hides scrollbar"), Scroll->GetScrollBarVisibility(), ESlateVisibility::Collapsed);
	TestEqual(TEXT("short notice keeps natural anchor"), PlateSlot->GetPosition().Y, 0.0, 0.5);
	return true;
}

#endif
