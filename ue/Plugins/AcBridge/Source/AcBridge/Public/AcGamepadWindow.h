#pragma once

#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class SWidget;
class UAcUiItemSlot;
class UAcUiListRow;

/**
 * What a window tells the gamepad that steps through it (#9506, FAcGamepadFocus), beyond what its controls already say.
 * A window that says nothing is stepped through all the same.
 */
struct FAcGamepadWindow
{
	/** A part of the window the triggers go to. */
	struct FPane
	{
		TSharedPtr<SWidget> Root;
		/** What the pane shows: for another one the place in it is another, remembered on its own. */
		int64 Key = 0;
		/** Makes it the one shown, where the window shows one or another. */
		TFunction<void()> Show;
		/** Instead: it lies outside the window, and something else of the window's has the pad there. */
		TFunction<void()> Enter;
	};
	/** What the obvious button does to an item or a row. As it was when the button went down, whatever changes meanwhile. */
	struct FItemPress
	{
		FText Label;
		/** One click does it, as it opens a pack; else a double click. */
		bool bClick = false;
		/** Done after one click instead of a double click, whose meaning may have changed by then. */
		TFunction<void()> Act;
		/** Not for an item that came under the mark after the frame the player saw. */
		bool bOnlyIfSeen = false;
		/** Act alone for A and X, with no click or drag: the item must not hear of it. */
		bool bNoClick = false;
		/** Instead: adds this many, up to a round number of them; held on, the button goes on adding, faster. */
		TFunction<void(int32)> Add;
		/** What the item's right click is called, when it is not a menu. */
		FText OptionsLabel;
		/** Its menu, where it has none of its own for a right click. */
		TFunction<void()> Options;
		/** It has no menu, as a pack in the pack column. */
		bool bNoMenu = false;
		/** The window's main action while it is marked, before the window's own. */
		FText MainLabel;
		TFunction<void()> Main;
		/** Nothing else is done with it: it stays where it is and has no menu, as a chest's own icon. */
		bool bOnlyPress = false;
		/** Instead: the mark goes into the window's Actions, to this one of them or else the topmost. */
		bool bToActions = false;
		TSharedPtr<SWidget> FirstAction;
	};
	/** A row of several controls stepped to as one. */
	struct FLine
	{
		TSharedPtr<SWidget> Root;
		int64 Id = 0;
		FText Label;
		TFunction<void()> Press;
		/** Its amount goes up and down by left and right, and by tens with the shoulder buttons. */
		TFunction<void(int32)> Step;
	};
	/**
	 * A picture looked at through a ring in its middle, as a map (FAcGamepadView): the stick moves it under the ring, the
	 * triggers bring it closer and farther by its wheel, and the buttons press what is in the ring.
	 */
	struct FView
	{
		TSharedPtr<SWidget> Root;
		/** As the window opens. */
		TFunction<void()> Start;
		/** The ring goes this far over it, in absolute pixels, X right and Y down. */
		TFunction<void(const FVector2D&)> Move;
		/** FAcGamepadView::FFindPlace. */
		TFunction<TOptional<FVector2D>(const FVector2D& Way, double Least, const FVector2D& Within)> FindPlace;
		/** What a press does there now; empty while it does nothing. */
		FText PressLabel;
		/** What is in the ring, empty with nothing; and its name. */
		FString Place;
		FText PlaceName;
		/** The player's own arrow is there: the ring is wider about it, with nothing over it. */
		bool bOnPlayer = false;
		/** The picture is on its way by itself, closer or to a place. */
		bool bMoving = false;
		/** How far off that place is now, while it shows. */
		TFunction<TOptional<FVector2D>(const FString& Place)> FindKept;
		/** To the floor over it (-1) or under it (1), where it shows one of several. */
		TFunction<void(int32)> StepFloor;
	};

	/** In the order the triggers take them. */
	TArray<FPane, TInlineAllocator<4>> Panes;
	/** The pane it opens on. */
	int32 StartPane = 0;
	/** While this window is open the mark starts there instead, and goes back there from an emptied pane: what goes into this one comes from it. */
	FName OpensOn;
	/** The shoulder buttons go from pane to pane, each shown as it is come to: the triggers have something else to do. */
	bool bShouldersTakePanes = false;
	TOptional<FView> View;
	/** A form over the rest of the window: it alone is stepped through while it is there. */
	TSharedPtr<SWidget> Over;
	/** The one thing the window is there for (Loot All); unset while it can't be done. */
	FText MainLabel;
	TFunction<void()> Main;
	/** It takes something away: its button is held until a ring about it is full. */
	bool bMainHeld = false;
	/** Something else it does, by a press of the right stick; that shows the details of what is marked where this is unset. */
	FText OtherLabel;
	TFunction<void()> Other;
	/** What the shoulder buttons step (-1 or 1), when it is not the window's tabs. */
	FText ShoulderLabel;
	TFunction<void(int32)> Shoulder;
	TFunction<FItemPress(const UAcUiItemSlot&)> ItemPress;
	/** The player stepped the mark, in this window or another one open. */
	TFunction<void()> Stepped;
	TFunction<FItemPress(const UAcUiListRow&)> RowPress;
	/** The mark came to a row: a window that shows more of its selected row shows this one. */
	TFunction<void(const UAcUiListRow&)> RowMarked;
	/**
	 * The buttons that act on the selected row, where a stray press would cost something: only a press on the row goes to
	 * them, and the cancel button back to it.
	 */
	TSharedPtr<SWidget> Actions;
	FText ActionsLabel;
	/** Tells apart what one tab shows by turns (a form, then what it made): the mark starts anew on another one. */
	int32 Page = 0;
	/** What there is to read about the marked row, beside its list: the right stick scrolls that. */
	TSharedPtr<SWidget> Detail;
	/** It waits for an answer, and what it turned off meanwhile comes back: the mark stays on it. */
	bool bBusy = false;
	/** Its questions are about what can't be undone, whatever their buttons look like: they start on Cancel. */
	bool bAsksOnCancel = false;
	TArray<FLine> Lines;
};

/**
 * A question the game asks by itself, on the HUD and over every window (#9506): an invitation, the server's Yes or No, or a
 * notice to close. It goes away unanswered after a while, so the pad answers it first.
 */
struct FAcGamepadQuestion
{
	const void* Id = nullptr;
	/** The same panel's next question has another one. */
	int32 Serial = 0;
	TSharedPtr<SWidget> Root;
	/** The button of the answer that changes nothing. */
	TSharedPtr<SWidget> Safe;
	/** That answer. */
	FText DeclineLabel;
	TFunction<void()> Decline;
	/** Only to be closed. */
	bool bNotice = false;
	/** While the pad plays the game, its cancel button gives that answer, as Escape does. */
	bool bCancelDeclines = false;
};
