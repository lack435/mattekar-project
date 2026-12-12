#include "AcChatLineText.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatTestFixture.h"
#include "AcUiCommandPointer.h"

#include "Components/EditableTextBox.h"
#include "Components/ScrollBox.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

// ADR 0046 P3-27c: a selection in Chat's log. A left drag across the lines selects from the pressed character to
// the one under the pointer, across lines; a click selects nothing; a drag from a speaker's name selects rather
// than starting a tell; the selection keeps to its text as lines arrive, goes with a tab change, and the log's
// menu copies it. Each line's highlight and hit test come from a layout built as the line block's own.

namespace AcChatSelectionTests
{
	using AcChatDragTests::FDragFixture;

	FAcUiChatMessage Speech(const TCHAR* Sender, const TCHAR* Text)
	{
		FAcUiChatMessage Message;
		Message.SenderName = Sender;
		Message.Text = Text;
		Message.ChatType = 0x02;
		return Message;
	}

	FPointerEvent Left(const FVector2D& At, bool bHeld)
	{
		TSet<FKey> Pressed;
		if (bHeld)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, At, At, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	}

	/** A left press at From, a move to To, and the release there, as Slate routes them to the window. */
	void Drag(UAcChatWidget& Chat, const FVector2D& From, const FVector2D& To)
	{
		Chat.NativeOnMouseButtonDown(Chat.GetCachedGeometry(), Left(From, true));
		Chat.NativeOnMouseMove(Chat.GetCachedGeometry(), Left(To, true));
		Chat.NativeOnMouseButtonUp(Chat.GetCachedGeometry(), Left(To, false));
	}

	int32 FindShown(const UAcChatWidget& Chat, const FString& Prefix)
	{
		for (int32 Index = 0; Index < Chat.GetShownLineCount(); ++Index)
		{
			FString Text;
			FLinearColor Color;
			if (Chat.GetShownLine(Index, Text, Color) && Text.StartsWith(Prefix))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	UAcChatLineText* LineBlock(const UAcChatWidget& Chat, int32 Index)
	{
		return Cast<UAcChatLineText>(Chat.FindLogLine(FString::Printf(TEXT("ChatLogLine%d"), Index)));
	}

	/** A point Fraction of the way along the text of the line Index's first row, half way down it. */
	FVector2D OnLine(const UAcChatWidget& Chat, int32 Index, double Fraction)
	{
		FGeometry Geometry;
		UAcChatLineText* Line = Cast<UAcChatLineText>(Chat.FindLogLine(FString::Printf(TEXT("ChatLogLine%d"), Index)));
		if (!Line || !Chat.GetLineGeometry(Index, Geometry))
		{
			return FVector2D::ZeroVector;
		}
		// The row's text runs as far as a whole-line selection's first rectangle (the block is as wide as the log).
		int32 Begin = 0;
		int32 End = 0;
		Line->GetSelectionRange(Begin, End);
		Line->SetSelectionRange(0, Line->GetText().ToString().Len());
		TArray<FSlateRect> Rects;
		Line->GetSelectionRects(Geometry, Rects);
		Line->SetSelectionRange(Begin, End);
		if (Rects.IsEmpty())
		{
			return FVector2D::ZeroVector;
		}
		const FSlateRect& Row = Rects[0];
		return FVector2D(Geometry.LocalToAbsolute(FVector2D(Row.Left + (Row.Right - Row.Left) * Fraction, (Row.Top + Row.Bottom) * 0.5)));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSelectionDragTest,
	"Mattekar.UI.Chat.Selection.Drag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSelectionDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSelectionTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat selection checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	FString Copied;
	Chat->SetClipboardForTesting([&Copied](const FString& Text) { Copied = Text; });
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"), TEXT("Well met, traveler.")));
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Bo"), TEXT("Over here.")));
	Fixture.Settle(Chat);
	const int32 AnnIndex = FindShown(*Chat, TEXT("[Ann]: "));
	const int32 BoIndex = FindShown(*Chat, TEXT("[Bo]: "));
	UAcChatLineText* AnnLine = LineBlock(*Chat, AnnIndex);
	UAcChatLineText* BoLine = LineBlock(*Chat, BoIndex);
	UScrollBox* Log = Cast<UScrollBox>(Chat->WidgetTree->FindWidget(TEXT("ChatScroll")));
	if (!TestTrue(TEXT("both lines and the log"), AnnLine != nullptr && BoLine != nullptr && Log != nullptr && BoIndex == AnnIndex + 1))
	{
		return false;
	}
	const FString AnnText = AnnLine->GetText().ToString();
	const FString BoText = BoLine->GetText().ToString();
	const FGeometry& LogGeometry = Log->GetCachedGeometry();
	const FVector2D BelowLines(LogGeometry.LocalToAbsolute(FVector2D(LogGeometry.GetLocalSize().X * 0.5,
		LogGeometry.GetLocalSize().Y - 2.0)));

	// Midway along Ann's words, down past the last line: her line's rest, then Bo's whole line.
	const FVector2D OnAnnWords = OnLine(*Chat, AnnIndex, 0.6);
	FGeometry AnnGeometry;
	Chat->GetLineGeometry(AnnIndex, AnnGeometry);
	const int32 Start = AnnLine->FindCharacterAt(AnnGeometry, OnAnnWords);
	TestTrue(TEXT("the press lands inside her line"), Start > 0 && Start < AnnText.Len());
	Drag(*Chat, OnAnnWords, BelowLines);
	TestTrue(TEXT("a drag selects"), Chat->HasLogSelection());
	TestEqual(TEXT("from the pressed character, across lines"), Chat->GetLogSelectionText(),
		AnnText.Mid(Start) + TEXT("\n") + BoText);
	int32 Begin = 0;
	int32 End = 0;
	AnnLine->GetSelectionRange(Begin, End);
	TestTrue(TEXT("her line shows its selected part"), Begin == Start && End == AnnText.Len());
	BoLine->GetSelectionRange(Begin, End);
	TestTrue(TEXT("his line shows all of it"), Begin == 0 && End == BoText.Len());
	TArray<FSlateRect> Rects;
	AnnLine->GetSelectionRects(AnnGeometry, Rects);
	TestTrue(TEXT("and draws it"), Rects.Num() == 1 && Rects[0].GetSize().X > 0.0);

	// A line arriving leaves the selection on its text; the log's menu copies it.
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Cy"), TEXT("Late arrival.")));
	Fixture.Settle(Chat);
	TestEqual(TEXT("a new line leaves the selection on its text"), Chat->GetLogSelectionText(),
		AnnText.Mid(Start) + TEXT("\n") + BoText);
	UAcUiContextMenu* LogMenu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatLogMenu")));
	if (!TestNotNull(TEXT("the log's menu"), LogMenu))
	{
		return false;
	}
	Chat->OpenLogMenu(BelowLines);
	const FAcUiMenuItem* CopySelection = LogMenu->GetItems().FindByPredicate([](const FAcUiMenuItem& Item)
	{
		return Item.Payload.Key == FName(TEXT("CopySelection"));
	});
	TestTrue(TEXT("the log's menu offers Copy selection first"), CopySelection != nullptr && CopySelection == &LogMenu->GetItems()[0]);
	if (CopySelection)
	{
		LogMenu->OnItemChosen().Broadcast(*LogMenu, CopySelection->Payload);
	}
	TestEqual(TEXT("which copies the selected text"), Copied, AnnText.Mid(Start) + TEXT("\n") + BoText);
	LogMenu->Close();

	// Backwards: from below the lines up to the same point, the same text.
	Drag(*Chat, BelowLines, OnLine(*Chat, AnnIndex, 0.6));
	const FString CyText = LineBlock(*Chat, FindShown(*Chat, TEXT("[Cy]: ")))->GetText().ToString();
	TestEqual(TEXT("a drag upward selects the same way"), Chat->GetLogSelectionText(),
		AnnText.Mid(Start) + TEXT("\n") + BoText + TEXT("\n") + CyText);

	// Only a line break, from the end of Ann's line to the start of Bo's: it copies as one, and shows as a mark at the
	// end of her line (the review's f1: a copyable selection must never be invisible).
	Drag(*Chat, OnLine(*Chat, AnnIndex, 1.0), OnLine(*Chat, BoIndex, 0.0));
	TestEqual(TEXT("a line break alone copies as one"), Chat->GetLogSelectionText(), FString(TEXT("\n")));
	FGeometry AnnNow;
	TArray<FSlateRect> BreakRects;
	if (TestTrue(TEXT("her line is laid out"), Chat->GetLineGeometry(AnnIndex, AnnNow)))
	{
		AnnLine->GetSelectionRects(AnnNow, BreakRects);
		TestTrue(TEXT("and shows as a mark at her line's end"), BreakRects.Num() == 1 && BreakRects[0].GetSize().X > 0.0 &&
			BreakRects[0].Right <= AnnNow.GetLocalSize().X + 0.5);
	}

	// A click (no drag) selects nothing, and ends the selection there was.
	const FVector2D OnBo = OnLine(*Chat, BoIndex, 0.8);
	Chat->NativeOnMouseButtonDown(Chat->GetCachedGeometry(), Left(OnBo, true));
	Chat->NativeOnMouseButtonUp(Chat->GetCachedGeometry(), Left(OnBo, false));
	TestFalse(TEXT("a click ends the selection and makes none"), Chat->HasLogSelection());
	AnnLine->GetSelectionRange(Begin, End);
	TestEqual(TEXT("and its highlight goes"), End - Begin, 0);

	// A drag from a speaker's name selects and starts no tell.
	FVector2D OnAnnName = FVector2D::ZeroVector;
	if (TestTrue(TEXT("Ann's name"), Chat->GetSpeakerPressPoint(*AnnLine, OnAnnName)))
	{
		Drag(*Chat, OnAnnName, OnLine(*Chat, AnnIndex, 0.9));
		const UEditableTextBox* Entry = Cast<UEditableTextBox>(Chat->WidgetTree->FindWidget(TEXT("ChatEntry")));
		TestTrue(TEXT("a drag from a name selects part of her line"), Chat->HasLogSelection() &&
			AnnText.Contains(Chat->GetLogSelectionText()));
		TestTrue(TEXT("and starts no tell"), Entry != nullptr && Entry->GetText().IsEmpty());
	}

	// #7805: timestamps shown or hidden move the tab's text, so a selection on it ends (its offsets named the old text).
	Drag(*Chat, OnLine(*Chat, AnnIndex, 0.2), OnLine(*Chat, AnnIndex, 0.9));
	TestTrue(TEXT("a selection before the toggle"), Chat->HasLogSelection());
	Fixture.Domain->SetTabShowsTimestamps(Chat->GetShownTabId(), true);
	TestFalse(TEXT("showing timestamps ends it"), Chat->HasLogSelection());
	Fixture.Domain->SetTabShowsTimestamps(Chat->GetShownTabId(), false);
	Drag(*Chat, OnLine(*Chat, AnnIndex, 0.2), OnLine(*Chat, AnnIndex, 0.9));
	FString PushMessage;
	TestTrue(TEXT("a profile push"), Fixture.Manager->RunLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault, 0u,
		PushMessage));
	TestFalse(TEXT("ends one too"), Chat->HasLogSelection());
	Fixture.Settle(Chat);

	// Another tab shows other lines: the selection goes.
	const FString Before = Chat->GetShownTabId();
	Fixture.Domain->SelectTab(AcChatTabs::CombatTabId);
	Fixture.Settle(Chat);
	if (TestNotEqual(TEXT("the Combat tab is on view"), Chat->GetShownTabId(), Before))
	{
		TestFalse(TEXT("a tab change ends the selection"), Chat->HasLogSelection());
	}
	return true;
}

// The line's layout is its block's: a long line wraps to the rows its block shows, the highlight covers them from
// its top to its bottom, and the hit test runs from 0 at its start to its length at its end.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSelectionLineLayoutTest,
	"Mattekar.UI.Chat.Selection.LineLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSelectionLineLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSelectionTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat line layout checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"),
		TEXT("This is a long line that runs on well past the width of the chat log, so that it has to wrap onto ")
		TEXT("several rows before it ends, and every row of it can be selected.")));
	Fixture.Settle(Chat);
	const int32 Index = FindShown(*Chat, TEXT("[Ann]: "));
	UAcChatLineText* Line = LineBlock(*Chat, Index);
	FGeometry Geometry;
	if (!TestTrue(TEXT("the long line is laid out"), Line != nullptr && Chat->GetLineGeometry(Index, Geometry)))
	{
		return false;
	}
	const int32 Length = Line->GetText().ToString().Len();
	Line->SetSelectionRange(0, Length);
	TArray<FSlateRect> Rects;
	Line->GetSelectionRects(Geometry, Rects);
	const double Height = Geometry.GetLocalSize().Y;
	AddInfo(FString::Printf(TEXT("block %.2f x %.2f (scale %.3f, wrap at %.2f); %d rows, first top %.2f, last bottom %.2f"),
		Geometry.GetLocalSize().X, Height, Geometry.Scale, Line->GetWrapTextAt(), Rects.Num(), Rects.IsEmpty() ? 0.0 : Rects[0].Top,
		Rects.IsEmpty() ? 0.0 : Rects.Last().Bottom));
	if (!TestTrue(TEXT("it wraps: one rectangle per row"), Rects.Num() >= 2))
	{
		return false;
	}
	TestTrue(TEXT("from the block's top"), FMath::IsNearlyEqual(Rects[0].Top, 0.0, 1.0));
	TestTrue(TEXT("to its bottom (the block's own rows)"), FMath::IsNearlyEqual(Rects.Last().Bottom, Height, 1.0));
	TestTrue(TEXT("each row under the last"), Rects[1].Top >= Rects[0].Bottom - 0.5);
	TestEqual(TEXT("its start is offset 0"), Line->FindCharacterAt(Geometry, Geometry.LocalToAbsolute(FVector2D(0.5, 2.0))), 0);
	TestEqual(TEXT("past its end is its length"),
		Line->FindCharacterAt(Geometry, Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize().X - 0.5, Height - 1.0))), Length);
	const int32 SecondRow = Line->FindCharacterAt(Geometry,
		Geometry.LocalToAbsolute(FVector2D(Rects[1].Left + 0.5, (Rects[1].Top + Rects[1].Bottom) * 0.5)));
	TestTrue(TEXT("the second row starts inside the line"), SecondRow > 0 && SecondRow < Length);
	Line->SetSelectionRange(0, 0);
	return true;
}

// ac_ui's reach (ADR 0046 tooling): a widget drag on a chat log line is a selection drag, pressed at the line's text
// start and held by the window; while the HUD layout is unlocked (the press is the panel's drag) it is refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSelectionToolingTest,
	"Mattekar.UI.Chat.Selection.Tooling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSelectionToolingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSelectionTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat selection tooling checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Ann"), TEXT("Well met, traveler.")));
	Fixture.Model->OnChatMessage.Broadcast(Speech(TEXT("Bo"), TEXT("Over here.")));
	Fixture.Settle(Chat);
	AcUiPointer::FRequest Request;
	Request.bDrag = true;
	Request.Handle = AcUiPointer::EHandle::Widget;
	Request.WidgetName = FString::Printf(TEXT("ChatLogLine%d"), FindShown(*Chat, TEXT("[Ann]: ")));
	Request.DeltaUnits = FVector2D(60.0, 20.0);
	AcUiPointer::FPlan Plan;
	TestNull(TEXT("ac_ui plans a drag on a log line"), AcUiPointer::PlanRequest(*Chat, Request, Plan));
	TestTrue(TEXT("held by the window, from the press to the release"), Plan.Captor.IsValid() &&
		Plan.Captor == Chat->GetCachedWidget() && Plan.Points.Num() >= 2);
	FVector2D Press = FVector2D::ZeroVector;
	TestTrue(TEXT("pressed at the line's text start"), Plan.Points.Num() > 0 &&
		Chat->GetLogSelectPressPoint(*LineBlock(*Chat, FindShown(*Chat, TEXT("[Ann]: "))), Press) && Plan.Points[0].Equals(Press));

	IConsoleVariable* Unlocked = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
	if (TestNotNull(TEXT("the unlock diagnostic"), Unlocked))
	{
		const int32 Prior = Unlocked->GetInt();
		const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(Unlocked->GetFlags() & ECVF_SetByMask);
		Unlocked->Set(1, SetBy);
		AcUiPointer::FPlan Refused;
		const TCHAR* Refusal = AcUiPointer::PlanRequest(*Chat, Request, Refused);
		Unlocked->Set(Prior, SetBy);
		TestEqual(TEXT("an unlocked HUD layout refuses it"), FString(Refusal ? Refusal : TEXT("")),
			FString(TEXT("widget_drag_unsafe_target")));
	}
	return true;
}

#endif
