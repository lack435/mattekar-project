#pragma once

#include "AcDomain.h"
#include "AcGamepadFocus.h"
#include "Math/Box2D.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "UObject/WeakObjectPtr.h"

#include "AcGamepadCursorDomain.generated.h"

class SAcGamepadCursor;
class SViewport;
class UAcActionBarDomain;
class UAcGamepadUseHintDomain;
class UAcSelectionIndicatorDomain;
class UAcBridgeSubsystem;
class UAcHudPanel;
class UGameViewportClient;

/**
 * #9506: runs what a gamepad moves in the windows (the mark, FAcGamepadFocus, and the free cursor, FAcGamepadCursor,
 * both the input source's) and draws it. They come and go with the windows the window manager has open. Nothing exists
 * while ac.Gamepad is off.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadCursorDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

private:
	/** The window the tab buttons act on: the one under the cursor, else the top one. */
	static const UAcHudPanel* FindWindow(TConstArrayView<UAcHudPanel*> Stack, const FVector2D& Position);
	static FAcGamepadFocus::FScene FindScene(UWorld& World);
	/** The free cursor's frame: with its window as that opens, and by the stick. */
	void MoveCursor(TConstArrayView<UAcHudPanel*> Stack, const FBox2D& View, float DeltaSeconds);
	/** What just came has no final place yet for the mark or the free cursor to go to. */
	bool IsAwaitingPlace(const FAcGamepadFocus& Focus) const;
	void DescribeCursorButtons(const UAcHudPanel* Window, TArray<FAcGamepadHint>& Out) const;
	/** Tells the marked window which of its panes the mark is in, and the last one that it left. */
	void FollowPane(TConstArrayView<UAcHudPanel*> Stack);
	void Show(TConstArrayView<UAcHudPanel*> Stack, float DeltaSeconds);
	/** Which buttons answer the question that shows while the pad plays the game; none with none. */
	void DescribeQuestionButtons(TArray<FAcGamepadHint>& Out) const;
	/** What the buttons do while an item waits for its target and the pad plays the game; none without one. True when the
	 *  first is the use button, with what it does to the selection. */
	bool DescribeAimButtons(TArray<FAcGamepadHint>& Out) const;
	/** Where the use button's prompt goes at the selection, in absolute pixels; false where it stays in the line at the foot. */
	bool FindAimPrompt(FVector2D& OutUnder) const;
	/** In the magic stance: the selected spell and where it is on the bar, with the buttons that move on and cast it. */
	void DescribeSpellButtons(TArray<FAcGamepadHint>& Out) const;
	/** #10023: the use button, with what it would use. */
	void DescribeUseButton(TArray<FAcGamepadHint>& Out) const;
	/** #10119: the use button held with another player targeted. */
	void DescribePlayerButtons(TArray<FAcGamepadHint>& Out) const;
	/** While the pad's attack button is held: what chooses the attack's height and power, and what they are. */
	void DescribeAttackButtons(TArray<FAcGamepadHint>& Out) const;
	/** These windows draw nothing for now, and every other one shows again. */
	void LookPast(TConstArrayView<UAcHudPanel*> Windows);
	/** Where along the screen's foot the line goes, clear of what stands there; false before the first layout. */
	bool FindFoot(FVector2D& OutFoot, FVector2D& OutFree) const;
	void PlaceOverlay(UGameViewportClient& Viewport);
	void Hide();
	void RemoveOverlay();
	void Close();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcActionBarDomain> ActionBar = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcGamepadUseHintDomain> UseHint = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSelectionIndicatorDomain> Markers = nullptr;

	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SAcGamepadCursor> Overlay;
	/** The top window the cursor was last put on, where it lay last frame, where that put the cursor, and until when
	 * the cursor goes with it. */
	TWeakObjectPtr<const UAcHudPanel> TopWindow;
	FBox2D TopWindowRect{ForceInit};
	bool bWasOn = false;
	/** The player took the pad from the game to answer a question: it goes back after. */
	bool bCameForQuestion = false;
	TOptional<FVector2D> PlacedAt;
	double FollowsWindowUntil = 0.0;
	double ShowsCursorFrom = 0.0;
	TWeakObjectPtr<UAcHudPanel> PaneWindow;
	int32 Pane = INDEX_NONE;
	TArray<TWeakObjectPtr<UAcHudPanel>> LookedPast;
};
