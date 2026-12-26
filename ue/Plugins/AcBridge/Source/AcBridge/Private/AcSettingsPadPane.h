#pragma once

#include "Internationalization/Text.h"
#include "Styling/SlateBrush.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FSlateWindowElementList;
class SWidget;
class UAcSettingsWidget;
class UWidget;
struct FGeometry;

/**
 * Settings' options by gamepad (#9506): the page as a list with one stop per option, whatever the option's row is made of.
 * While the pad is in it the page itself holds the keyboard, never a control, so an option that is off is a stop as well,
 * and the whole row is outlined. Side by side buttons are one stop, with left and right between them.
 */
class FAcSettingsPadPane final
{
public:
	/** What A and left and right do on the option the pad is on. */
	enum class EKind : uint8
	{
		/** An option that can't be changed now. */
		Unavailable,
		Slider,
		Toggle,
		Choice,
		List,
		Text,
		Button,
		Binding
	};

	explicit FAcSettingsPadPane(UAcSettingsWidget& InMenu) : Menu(InMenu) {}

	/** The pad is on an option, not on the categories or the buttons under the page. */
	bool IsEntered() const;
	bool EnterFirst();
	bool EnterLast();
	/** To the next option up (-1) or down (1); false at the list's end. */
	bool Step(int32 Way);
	/** Left (-1) or right (1): the option's value, or the button beside. */
	void Change(int32 Way, bool bRepeat);
	/** A. */
	void Press();
	EKind GetKind() const;
	/** The control A would press or left and right change; null on an option that has none. */
	UWidget* GetControl() const;
	/** A control in the page that got the keyboard (a search result, a deep link, a question) becomes the option the pad is on. */
	void Follow();
	/** The pad was put down: the keyboard goes to the option's own control. */
	void Leave();
	/** The keyboard went elsewhere in Settings: the page can't be given it until it is entered again. */
	void LetGo();
	/** The -/+ buttons beside a slider are the mouse's. */
	void ShowStepButtons(bool bShow);
	int32 Paint(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 LayerId) const;

private:
	struct FStop
	{
		/** The row with the controls, and the rows over it that name it. */
		TWeakObjectPtr<UWidget> Row;
		TArray<TWeakObjectPtr<UWidget>> Frame;
		/** The headings right over it, shown with it when it is come to. */
		TWeakObjectPtr<UWidget> Lead;
		TArray<TWeakObjectPtr<UWidget>> Controls;
		/** Which of its row's stops it is. */
		int32 Part = 0;
		/** A question's two answers, yes and no. */
		bool bAsks = false;
		/** The row has other stops, so the outline is about its own controls. */
		bool bSharesRow = false;
	};

	TArray<FStop> Gather() const;
	void GatherControls(UWidget& Widget, TArray<UWidget*>& OutControls) const;
	int32 FindCurrent(const TArray<FStop>& Stops) const;
	void GoTo(const TArray<FStop>& Stops, int32 Index, int32 InControl = 0);
	void Reveal(const FStop& Stop, bool bFirst, bool bLast) const;
	bool IsInView(const FStop& Stop) const;
	void TakeKeyboard() const;
	void Announce() const;
	TSharedPtr<SWidget> GetPage() const;

	UAcSettingsWidget& Menu;
	FStop Current;
	/** The row's name and place find it again after the page is built anew. */
	FName CurrentRow;
	int32 CurrentIndex = 0;
	int32 Control = 0;
	/** The page's scroll when the option was come to: elsewhere now, the player scrolled on. */
	float ShownAt = 0.0f;
	bool bStepButtonsHidden = false;
	/** Slate keeps a pointer to what is painted until the frame is drawn. */
	mutable FSlateBrush Outline;
};
