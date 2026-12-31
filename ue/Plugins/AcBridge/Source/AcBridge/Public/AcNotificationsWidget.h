#pragma once

#include "AcHudPanel.h"
#include "AcNotificationStack.h"
#include "Layout/SlateRect.h"
#include "AcNotificationsWidget.generated.h"

class UAcUiSkinBorder;
class USizeBox;
class UTextBlock;
class UVerticalBox;

/**
 * F6b: the centre-screen lines (retail's spew box): up to four lines near the top of the view,
 * horizontally centred, newest on top, each fading as it expires. One colour for every line (the
 * horn gold nearest retail's yellow); High Contrast, or a window, panel or menu they lie over, puts a
 * plate behind them. Under gvbz's ACUI (#8689, standards/08_menus_and_tooltips.md "Notices") notices draw frameless in bold 17 px on a
 * 24-unit line with outline and shadow so they stay readable over bright ground. It takes no part
 * in the HUD layout, takes no focus and passes every pointer through (HitTestInvisible), and
 * follows the HUD's visibility.
 */
UCLASS()
class ACBRIDGE_API UAcNotificationsWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcNotificationsWidget(const FObjectInitializer& ObjectInitializer);

	/** Newest first; collapses the widget when there is nothing to show. */
	void ShowLines(const TArray<FAcNotificationLine>& Lines);

	/** #8689: true when the active theme uses gvbz's ACUI frameless notice typography (bold 17 / 24). */
	static bool IsAcuiStyled();

	/** #10470: the frames of the shown windows of Stack that are laid out, in layout units. */
	static void GatherWindows(const TArray<UAcHudPanel*>& Stack, TArray<FBox2D>& OutWindows);
	/**
	 * #10470: a solid plate behind the lines while they lie over one of Behind (what is shown under them, in layout
	 * units), so its text is not read through theirs. View is the screen in layout units. The text does not move.
	 */
	void PlateOver(const TArray<FBox2D>& Behind, const FVector2D& View);
	/** Rect (absolute) in layout units, as last laid out. */
	FBox2D ToLayoutUnits(const FSlateRect& Rect) const;

	virtual bool TakesHudLayout() const override { return false; }
	virtual bool ComesInWithWorld() const override { return false; }

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	void PaintPlate();
	void PaintLineColors();

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> LineBlocks;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiSkinBorder> Plate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> Frame = nullptr;
	TArray<EAcNotificationSeverity> LineSeverities;
	/** They lie over a window, a HUD panel or an open menu (PlateOver). */
	bool bOverPanel = false;
};
