#pragma once

#include "AcHudPanel.h"
#include "Kit/AcUiRichTooltip.h"
#include "Math/Box2D.h"
#include "Misc/Optional.h"
#include "MattekarPlayerSettings.h"
#include "AcWorldTooltipWidget.generated.h"

class UAcUiLevelFrame;
class UBorder;
class UCanvasPanelSlot;
class USizeBox;

/**
 * #2209 (ADR 0046 P4, WT-1): the world tooltip, the name of what is under the pointer, WoW-style. A
 * plate holding the kit's rich tooltip lines (UAcUiRichTooltip), with a thin accent down its leading
 * edge in the object's radar pip colour. It is a HUD element (panel id WorldTooltip) that takes no part
 * in the HUD layout: every frame it places itself (AcWorldTooltipPlacement) on its zone, pivoted at its
 * bottom-right corner so it grows up above the menu bar, or beside the pointer. It takes no focus and
 * passes every pointer through (HitTestInvisible, no pointer blocker), so a shown tooltip under the
 * pointer never makes the HUD hide it (UAcWorldTooltipDomain owns when it shows).
 */
UCLASS()
class ACBRIDGE_API UAcWorldTooltipWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcWorldTooltipWidget(const FObjectInitializer& ObjectInitializer);

	/**
	 * Show Content (collapsed when it is empty), with an accent colour or none, placed for Anchor, and Level
	 * in retail's framed box on the title line (0: no box, or "???" while bLevelExpected). The pointer is read
	 * each frame for At Cursor, unless CursorUnits gives it (a tooling pose).
	 */
	void Show(const FAcUiRichTooltipContent& Content, const TOptional<FLinearColor>& Accent,
		EAcWorldTooltipAnchor Anchor, const TOptional<FVector2D>& CursorUnits, int32 Level = 0,
		bool bLevelExpected = false);
	/** The level its framed box shows (0: none, or "???"). */
	int32 GetShownLevel() const;
	/** Its framed box shows "???": a level not known yet. */
	bool IsShowingUnknownLevel() const;
	void Hide();
	bool IsShowing() const { return bShowing; }
	/** What it shows now (empty while hidden). */
	const FAcUiRichTooltipContent& GetContent() const { return Content; }
	/** The plate's rect on the viewport in layout units, from its last placement; false while hidden. */
	bool GetPlacedRect(FBox2D& OutRect) const;

	virtual bool TakesHudLayout() const override { return false; }
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	void PaintPlate();
	/** Size and place the plate for the anchor on this frame's viewport (layout units). */
	void UpdatePlacement(const FGeometry& MyGeometry);
	/** Give the body Content, its lines' measure narrowed to fit inside the plate (BodyMeasure). */
	void ApplyBodyContent();

	UPROPERTY(Transient)
	TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiLevelFrame> LevelFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> Plate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> AccentBar = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiRichTooltip> Body = nullptr;

	FAcUiRichTooltipContent Content;
	TOptional<FLinearColor> AccentColor;
	EAcWorldTooltipAnchor Anchor = EAcWorldTooltipAnchor::BottomRight;
	TOptional<FVector2D> PosedCursorUnits;
	FBox2D PlacedRect = FBox2D(ForceInit);
	/** The widest the lines may wrap at inside the plate, in unscaled layout units (0 until first placed). */
	float BodyMeasure = 0.0f;
	bool bShowing = false;
	bool bHasPlacedRect = false;
};
