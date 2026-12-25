#pragma once

#include "AcHudPanel.h"
#include "AcNotificationStack.h"
#include "AcNotificationsWidget.generated.h"

class UBorder;
class UTextBlock;
class UVerticalBox;

/**
 * F6b: the centre-screen lines (retail's spew box): up to four lines near the top of the view,
 * horizontally centred, newest on top, each fading as it expires. One colour for every line (the
 * horn gold nearest retail's yellow); High Contrast puts a plate behind them. Under gvbz's ACUI
 * (#8689, standards/08_menus_and_tooltips.md "Notices") notices draw frameless in bold 17 px on a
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
	TObjectPtr<UBorder> Plate = nullptr;
	TArray<EAcNotificationSeverity> LineSeverities;
};
