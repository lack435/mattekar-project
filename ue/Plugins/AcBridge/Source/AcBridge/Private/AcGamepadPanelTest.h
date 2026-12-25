#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadCursor.h"
#include "AcGamepadFocus.h"
#include "AcGamepadStops.h"
#include "AcGamepadTestPointer.h"
#include "AcGamepadWindow.h"
#include "AcHudLayoutTestViewport.h"
#include "AcHudPanel.h"
#include "AcShellGamepad.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Framework/Application/SlateApplication.h"

/** A gamepad stepping through one window (#9506), painted in a test's viewport: it needs a renderer. */
struct FAcGamepadPanelTest
{
	FHudLayoutTestViewport& Viewport;
	UAcHudPanel& Panel;
	/** Names of the window's questions. */
	TArray<FName> Prompts;
	const FIntPoint Size{1920, 1080};
	FAcGamepadCursor Cursor;
	FAcGamepadFocus Focus;
	TSharedRef<FAcTestPointerRecorder> Sent = MakeShared<FAcTestPointerRecorder>(Cursor);

	FAcGamepadPanelTest(FHudLayoutTestViewport& InViewport, UAcHudPanel& InPanel, TArray<FName> InPrompts)
		: Viewport(InViewport), Panel(InPanel), Prompts(MoveTemp(InPrompts))
	{
		Cursor.SetInterfaceForTest(FBox2D(FVector2D::ZeroVector, FVector2D(Size)));
		FSlateApplication::Get().RegisterInputPreProcessor(Sent, 0);
		Cursor.Follow(true, true, {&Panel});
		Focus.Follow(Cursor, {&Panel}, false);
		Frames(4);
	}
	~FAcGamepadPanelTest()
	{
		Cursor.Dismiss();
		FSlateApplication::Get().UnregisterInputPreProcessor(Sent);
	}
	FAcGamepadPanelTest(const FAcGamepadPanelTest&) = delete;
	FAcGamepadPanelTest& operator=(const FAcGamepadPanelTest&) = delete;

	FAcGamepadFocus::FScene Scene() const
	{
		FAcGamepadFocus::FScene Out;
		FAcGamepadFocus::FWindow& Window = Out.Windows.AddDefaulted_GetRef();
		UAcUiTabStrip* const Tabs = Panel.GetWindowFrame()->GetTabStrip();
		Window.Id = &Panel;
		Window.Name = Panel.GetHudPanelId();
		Window.Root = Panel.GetCachedWidget();
		Window.Skipped = {Panel.GetWindowFrame()->GetCloseButton()->GetCachedWidget(), Tabs->GetCachedWidget()};
		Window.Tab = Tabs->GetSelectedIndex();
		Window.StepTab = [Tabs](int32 Way) { Tabs->SelectTab((Tabs->GetSelectedIndex() + Way + Tabs->GetTabCount()) % Tabs->GetTabCount()); };
		Panel.DescribeForGamepad(Window.Offer);
		for (const FName& Name : Prompts)
		{
			UAcUiConfirmation* Prompt = Cast<UAcUiConfirmation>(Panel.WidgetTree->FindWidget(Name));
			Out.Prompt = Prompt && Prompt->IsPending() ? Prompt : Out.Prompt;
		}
		Out.bPromptOnCancel = Window.Offer.bAsksOnCancel;
		return Out;
	}
	void Frames(int32 Count)
	{
		for (int32 Each = 0; Each < Count; ++Each)
		{
			PaintHudLayoutTestViewport(Viewport, Size);
			FAcGamepadQuestion Question;
			Question.Id = &Panel;
			Focus.Ask(Panel.DescribeGamepadQuestion(Question) ? &Question : nullptr, Cursor.IsPressed(), 0.016f);
			Focus.Tick([this]() { return Scene(); }, Cursor, 0.2f, 0.016f);
		}
	}
	void Press(const FKey& Key)
	{
		Focus.Press(Key, false);
		Frames(1);
		Focus.Release(Key);
		Frames(2);
	}
	/** The name of the row, button or field the mark is on. */
	FString On() const
	{
		FString Name;
		Panel.WidgetTree->ForEachWidget([this, &Name](UWidget* Widget)
		{
			const bool bStop = Widget->IsA<UAcUiButton>() || Widget->IsA<UAcUiListRow>() || Widget->IsA<UAcUiTextField>();
			if (bStop && Widget->IsVisible() && IsOn(Widget->GetCachedWidget()))
			{
				Name = Widget->GetName();
			}
		});
		return Name;
	}
	bool IsOn(const TSharedPtr<SWidget>& Widget) const
	{
		const TOptional<FBox2D> Mark = Focus.GetMark();
		return Widget && Mark && AcGamepadStops::IsShownUnder(Widget, *Panel.GetCachedWidget()) &&
			AcGamepadStops::FindRect(Widget->GetTickSpaceGeometry()).IsInside(Mark->GetCenter());
	}
	/** A press of A on Button: Sent keeps the click from Slate, so it is passed on here. */
	bool Click(UAcUiButton* Button)
	{
		Sent->Take();
		const bool bOnIt = Button && IsOn(Button->GetCachedWidget());
		Press(EKeys::Gamepad_FaceButton_Bottom);
		if (!bOnIt || Sent->Take() != TEXT("down up"))
		{
			return false;
		}
		Button->OnClicked.Broadcast();
		// Past the moment a new question takes no answer.
		Frames(60);
		return true;
	}
	bool Click(const TCHAR* Name) { return Click(Cast<UAcUiButton>(Panel.WidgetTree->FindWidget(FName(Name)))); }
	/** What the button line says Key does; empty when it isn't in it. */
	FString Says(const FKey& Key) const
	{
		TArray<FAcGamepadHint> Hints;
		Focus.DescribeButtons(Scene(), Hints);
		const FAcGamepadHint* Hint = Hints.FindByPredicate([&Key](const FAcGamepadHint& Each) { return Each.Key == Key; });
		return Hint ? Hint->Label.ToString() : FString();
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
