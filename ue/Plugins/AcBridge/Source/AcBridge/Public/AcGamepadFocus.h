#pragma once

#include "AcGamepadRepeat.h"
#include "AcGamepadView.h"
#include "AcGamepadWindow.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiKitTypes.h"
#include "Layout/Margin.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

class FAcGamepadCursor;
class SWidget;
class UAcUiConfirmation;
class UGameViewportClient;
struct FAcGamepadHint;
struct FAcGamepadStopList;

/** Where a picture is looked at through a ring, in absolute pixels, and whether there is something in it. */
struct FAcGamepadRing
{
	FVector2D At{FVector2D::ZeroVector};
	bool bOnPlace = false;
	/** Its name, once the ring is at rest. */
	FText Name;
	/** FAcGamepadWindow::FView::bOnPlayer. */
	bool bOnPlayer = false;
};

/**
 * How a gamepad moves in the windows (#9506): a mark on one item or control, stepped from one to the next. The mark is
 * not Slate's keyboard focus, which stays with the game; the cursor's pointer (FAcGamepadCursor) goes along under it, so
 * what a press, a drag or a hover does is what the mouse's would. The free cursor takes over where stepping can't reach.
 */
class ACBRIDGE_API FAcGamepadFocus final
{
public:
	struct FWindow
	{
		const void* Id = nullptr;
		/** Its place is remembered under this. */
		FName Name;
		TSharedPtr<SWidget> Root;
		/** Where its frame is, in absolute pixels. */
		FBox2D Place{ForceInit};
		/** Another window opened it beside itself, as a chest does the Inventory: the mark starts in that one. */
		bool bCameAlong = false;
		FAcGamepadWindow Offer;
		/** Its close button and tab strip, which have buttons of their own. */
		TArray<TSharedPtr<SWidget>, TInlineAllocator<2>> Skipped;
		TFunction<void()> Raise;
		int32 Tab = INDEX_NONE;
		TFunction<void(int32)> StepTab;
	};
	struct FScene
	{
		/** Bottom first. */
		TArray<FWindow> Windows;
		/** The open context menu, or an open window's question: nothing else is stepped through meanwhile. */
		TSharedPtr<SWidget> Menu;
		UAcUiConfirmation* Prompt = nullptr;
		bool bPromptOnCancel = false;
		/** The cancel button ends something else before it closes a window. */
		bool bCancelsFirst = false;
		/** An item waits for a target that may stand in the world: going back to the game is how to choose it. */
		bool bAimsAtWorld = false;
		UGameViewportClient* Viewport = nullptr;
	};
	/** Asked again after each press, which may have opened or closed something. */
	using FFindScene = TFunctionRef<FScene()>;

	/**
	 * Before Follow: the question the game asks by itself now. It is over everything else that is stepped through, once the
	 * player has nothing in hand.
	 */
	void Ask(const FAcGamepadQuestion* Asked, bool bHandsFull, float DeltaSeconds);
	const FAcGamepadQuestion* GetQuestion() const { return Question.GetPtrOrNull(); }
	/** It came so lately that a press was meant for something else. */
	bool IsQuestionFresh() const { return Question && QuestionSeconds < FreshSeconds; }
	/** The cancel button's answer, while the mark is on the question; false when it is not. */
	bool DeclineQuestion() const;
	/** The cancel button, while the mark is on a row's actions: back to the row. False when it is not. */
	bool LeaveActions();
	/** A frame's facts: whether the pad has the windows at all, which are open, and whether the top one wants the cursor. */
	void Follow(FAcGamepadCursor& Cursor, TConstArrayView<const void*> OpenWindows, bool bTopUsesCursor);
	/** Window counts as newly opened: the mark goes to it. */
	void Forget(const void* Window) { KnownWindows.Remove(Window); }
	bool IsOn() const { return bOn; }
	/** The left stick is pushed far enough to step. */
	bool IsStepping(float StickDeadZone) const;
	/** Between stepping and the free cursor; nothing without a window. */
	void ToggleCursor();
	bool HasWindows() const { return !KnownWindows.IsEmpty(); }

	/** A pad button while it is on: whether it is the windows'. Acted on in Tick. */
	bool Press(const FKey& Key, bool bRepeat);
	bool Release(const FKey& Key);
	void Take(const FKey& Key) { Taken.Add(Key); }
	void NoteStick(const FKey& Key, float Value);
	bool IsCarrying() const { return Carried.IsSet(); }
	/** The carried item goes back to where it was picked up. */
	void PutBack(FAcGamepadCursor& Cursor);

	void Tick(FFindScene FindScene, FAcGamepadCursor& Cursor, float StickDeadZone, float DeltaSeconds);
	/** What the buttons do now, for the line along the screen's foot. */
	void DescribeButtons(const FScene& Scene, TArray<FAcGamepadHint>& Out) const;

	/** Where the mark is, in absolute pixels. */
	TOptional<FBox2D> GetMark() const;
	/** How far on each side it can be drawn past that, in absolute pixels, where something touches it; Reach where nothing does. */
	FMargin FindMarkRoom(const FScene& Scene, float Reach) const;
	/** Instead, on a picture looked at through a ring: that ring. */
	TOptional<FAcGamepadRing> FindRing(const FScene& Scene) const;
	/** What it is on there. */
	const void* GetMarkedWidget() const { return ShownOn; }
	/** A window, menu or question just came and is not at its final place yet: nothing is shown in it before it is. */
	bool IsArriving() const { return bOn && bArriving; }
	bool IsPressed() const { return bPressing || HoldSeconds.IsSet() || bAdding; }
	/** The place the carried item was picked up from, while it is in sight. */
	TOptional<FBox2D> GetCarriedFrom(const FScene& Scene) const;
	const void* GetMarkedWindow() const { return Mark.Window; }
	int32 GetMarkedPane() const { return Mark.Pane; }
	/** The mark is on a menu's entry, which is as wide as the menu. */
	bool IsInMenu() const { return bOn && bInMenu; }
	/** A menu or a question has the pad, over the windows. */
	bool IsInLayer() const { return bOn && Layer; }
	/** Tooltips show their full detail, as while Ctrl is held. */
	bool ShowsDetail() const { return bOn && bDetail; }

	/** How far the window's held action is, from 0 to 1. */
	float GetMainHeld() const { return MainSeconds ? FMath::Min(*MainSeconds / MainHoldSeconds, 1.0f) : 0.0f; }

	/** How long A is held on an item to pick it up. */
	static constexpr float PickUpSeconds = 0.3f;
	/** How long Y is held for what a light press must not do. */
	static constexpr float MainHoldSeconds = 0.6f;
	/** How long a question is up before it can be answered. */
	static constexpr float FreshSeconds = 0.5f;

private:
	struct FMark
	{
		TWeakPtr<SWidget> Widget;
		FBox2D Rect{ForceInit};
		/** The item on it, which the mark follows when the list is laid out anew. */
		int64 ItemId = 0;
		const void* Window = nullptr;
		int32 Pane = INDEX_NONE;
		int64 PaneKey = 0;
		/** On the window's picture. */
		bool bView = false;
		bool IsSet() const { return Rect.bIsValid; }
	};
	struct FPlace
	{
		FName Window;
		int32 Pane = INDEX_NONE;
		int64 PaneKey = 0;
		int64 ItemId = 0;
		TWeakPtr<SWidget> Widget;
		/** Only gone through on the way to another part: the window doesn't open on it. */
		bool bPassed = false;
		/** From the window's corner. */
		FVector2D At{FVector2D::ZeroVector};
	};
	struct FButton
	{
		FKey Key;
		bool bDown = false;
		/** The item under the mark as it went down. */
		int64 SeenId = 0;
	};

	static const FWindow* FindWindow(const FScene& Scene, const void* Id);
	/** The window whose action Y is: the marked one, else the topmost with one. */
	const FWindow* FindMainWindow(const FScene& Scene) const;
	const FAcGamepadWindow::FLine* FindMarkedLine(const FScene& Scene) const;
	const FAcGamepadWindow::FView* FindMarkedView(const FScene& Scene) const;
	/** The mark is on a menu entry that can't be chosen now. */
	bool IsMarkOff(const FScene& Scene) const;
	/** The mark is on one of its window's Actions. */
	bool IsOnActions(const FScene& Scene) const;
	/** The row they were about is still in the window, there or elsewhere. */
	bool IsActedRowThere(const FWindow& Window) const;
	void GoToActions(const FScene& Scene, const TSharedPtr<SWidget>& To);
	/** Tells the window which row the mark came to. */
	void TellRow(const FScene& Scene);
	/** Rows change places when one of them is changed: the marked one is kept in sight. */
	void KeepInSight(const FScene& Scene, const FWindow& Window);
	FAcGamepadStopList Gather(const FScene& Scene, const FWindow& Window) const;
	/** The open menu, or a question: what alone is stepped through while it is there. */
	TSharedPtr<SWidget> FindLayerRoot(const FScene& Scene) const;
	FAcGamepadStopList GatherLayer(const FScene& Scene) const;
	void SetMark(const FScene& Scene, const FAcGamepadStopList& Stops, int32 Index);
	bool GoToPane(const FScene& Scene, const FWindow& Window, int32 Pane);
	void OpenOn(const FScene& Scene, const FWindow& Window);
	void Remember(const FScene& Scene);
	/** Keeps the mark on what it was on, or on what took its place. */
	void KeepMark(const FScene& Scene, float DeltaSeconds);
	void KeepLayerMark(const FScene& Scene);
	bool ReplaceMark(const FScene& Scene, const FWindow& Window);
	/** What the mark is on was turned off under it: it goes to what is beside it, and from a row's actions back to the row. */
	bool LeaveOffMark(const FScene& Scene, const FWindow& Window, float DeltaSeconds);
	void ReadRect();
	void Arrive();
	/** Whether what came is laid out where it stays. */
	bool HasArrived(const FScene& Scene, float DeltaSeconds);

	void Act(const FScene& Scene, FAcGamepadCursor& Cursor, const FButton& Button);
	void Step(const FScene& Scene, FAcGamepadCursor& Cursor, const FIntPoint& Way);
	void StepPane(const FScene& Scene, int32 Way);
	void StepShoulder(const FScene& Scene, int32 Way);
	bool StepValue(const FScene& Scene, const FIntPoint& Way);
	bool StepOnView(const FScene& Scene, const FIntPoint& Way);
	void MoveOnView(const FScene& Scene, FAcGamepadCursor& Cursor, const FVector2D& Push, float DeltaSeconds);
	/** The shoulder buttons, in a window that has them go from pane to pane. */
	void StepPart(const FWindow& Window, int32 Way);
	/** SeenId: the item the mark was on, as the player saw it when the button went down. */
	void PressAccept(const FScene& Scene, FAcGamepadCursor& Cursor, int64 SeenId);
	/** After a step of the player's own. */
	void TellStepped(const FScene& Scene);
	void ReleaseAccept(FAcGamepadCursor& Cursor);
	bool PickUp(const FScene& Scene, FAcGamepadCursor& Cursor);
	/** What A went down on is still under the mark: anything that took its place was not meant. */
	bool IsOnPressed() const { return Mark.ItemId == PressedId && Mark.Window == PressedWindow; }
	void PutDown(FAcGamepadCursor& Cursor);
	/** Where on the mark the pointer rests: a carried item goes before what is there, or after it. */
	FVector2D FindAim() const;
	FAcGamepadWindow::FItemPress FindItemPress(const FScene& Scene) const;
	/** Ends what a press or a carry had begun: the item goes back, and what was held is not pressed. */
	void LetGo(FAcGamepadCursor& Cursor);
	bool IsAskingQuantity(const FScene& Scene) const;

	bool bOn = false;
	/** The player's own choice between stepping and the cursor, for as long as these windows are open. */
	TOptional<bool> CursorChosen;
	bool bTopWantsCursor = false;
	TSet<const void*> KnownWindows;
	/** The windows opened since the mark was last placed. */
	TArray<const void*> NewWindows;

	TSet<FKey> Taken;
	TArray<FButton> Queue;
	FIntPoint HeldWay{FIntPoint::ZeroValue};
	FAcGamepadRepeat Repeat;
	FAcStickDirection Stick;
	FVector2D LeftStick{FVector2D::ZeroVector};
	bool bWaitsForRest = false;
	FAcGamepadView Motion;

	FMark Mark;
	/** The window's mark under an open menu or question. */
	FMark Under;
	/** The row whose actions the mark is on. */
	TOptional<FMark> ActionsOf;
	TWeakPtr<SWidget> ToldRow;
	/** What that row showed: a list's rows are used again for what comes after. */
	FAcUiPayload ToldPayload;
	/** The form over the marked window. */
	const void* OverShown = nullptr;
	bool bMarkIsRow = false;
	bool bWasInSight = false;
	bool bScrolled = false;
	const void* Layer = nullptr;
	bool bInMenu = false;
	TOptional<FAcGamepadQuestion> Question;
	float QuestionSeconds = 0.0f;
	TArray<FPlace> Places;
	/** The window last opened, untouched since, while the one it is filled from has yet to come along. */
	const void* AwaitsSource = nullptr;
	/** Just opened, and untouched: its list may still be filling. */
	float OpenSeconds = 0.0f;
	bool bOpening = false;
	bool bPassing = false;
	int32 OpeningPane = INDEX_NONE;
	float LostSeconds = 0.0f;
	/** What the mark was on is gone, and nothing has taken its place yet: no button is for it. */
	bool bLost = false;
	/** What was seen to be on under the mark, and how long it has been off since. */
	TWeakPtr<SWidget> SeenOn;
	float OffSeconds = 0.0f;
	/** The mark has just left something off by itself: a press meant for that does nothing for this long. */
	float LeftSeconds = 0.0f;
	/** Frames until a list scrolled to the mark is laid out there. */
	int32 AwaitsLayout = 0;
	/** Where the mark was last seen laid out. */
	FBox2D Shown{ForceInit};
	const void* ShownOn = nullptr;
	/** What came last is still being laid out: where it and the mark in it were a frame ago. */
	bool bArriving = false;
	float ArrivingSeconds = 0.0f;
	FBox2D ArrivingPlace{ForceInit};
	FBox2D ArrivingMark{ForceInit};
	/** Coming back from the free cursor: the mark goes to what is nearest to it. */
	bool bFromCursor = false;
	/** Steps the held direction has made by itself, 0 for the player's own press. */
	int32 StepRepeats = 0;

	TOptional<float> HoldSeconds;
	/** What A went down on, and what it does there on its release. */
	int64 PressedId = 0;
	const void* PressedWindow = nullptr;
	FAcGamepadWindow::FItemPress Pressed;
	/** A held on what adds more of itself. */
	bool bAdding = false;
	FAcGamepadRepeat AddRepeat;
	TOptional<float> MainSeconds;
	bool bPressing = false;
	TOptional<FMark> Carried;
	bool bAimAfter = false;
	/** An item put down here is on its way. */
	float ArrivesSeconds = 0.0f;
	bool bTyping = false;
	bool bDetail = false;
};
