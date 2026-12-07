#pragma once

#include "Blueprint/UserWidget.h"
#include "Kit/AcUiRichTooltip.h"
#include "Misc/Optional.h"
#include "AcTooltipWidget.generated.h"

class UAcUiRichTooltip;
class UBorder;
class UTextBlock;
class UWidget;
class SWidget;

/** Builds a rich tooltip's content when it is shown (UAcTooltipWidget::ApplyRich). */
DECLARE_DELEGATE_RetVal(FAcUiRichTooltipContent, FAcUiRichTooltipProvider);

/**
 * The single Mattekar tooltip surface for a world.
 *
 * Call Apply on any UMG widget instead of SetToolTipText. Sources only register their
 * copy; this viewport overlay owns hover detection, lifetime, panel construction,
 * typography, padding, wrapping, and cursor placement policy. A source whose tooltip is
 * built from live data (an item's details) registers a provider with ApplyRich instead:
 * the surface asks it for content when the source is hovered, and again a few times a
 * second while it stays shown, so data that arrives meanwhile appears.
 */
UCLASS()
class ACBRIDGE_API UAcTooltipWidget final : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Register or update Target on the world's shared tooltip. An empty value clears it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI",
		meta = (DisplayName = "Set Mattekar Tooltip"))
	static void Apply(UWidget* Target, const FText& Text);
	/**
	 * #2318: as Apply, for a short label ("Magic (P)"): the panel fits its words, with no minimum width (a plain
	 * tooltip otherwise keeps a floor, so a short line reads as a panel). An empty value clears it, as Apply's.
	 */
	static void ApplyFitToText(UWidget* Target, const FText& Text);
	/** Whether Target's plain tooltip fits its words (ApplyFitToText). */
	static bool FitsToText(const UWidget* Target);
	/**
	 * Register Target's rich tooltip (UAcUiRichTooltip), built by Provider when shown. It replaces
	 * any plain text Target registered; an unbound Provider clears Target's tooltip.
	 */
	static void ApplyRich(UWidget* Target, FAcUiRichTooltipProvider Provider);
	/**
	 * Read tooltip copy through the shared presentation, with plain-text fallback (a rich tooltip's
	 * words). bFullDetail reads a rich tooltip as it shows while Ctrl is held.
	 */
	static FText GetText(const UWidget* Target, bool bFullDetail = false);
	/** Target's rich tooltip content as it would show now; empty when Target registered none. */
	static FAcUiRichTooltipContent GetRichContent(const UWidget* Target);
	/**
	 * Whether a rich tooltip should show its full detail now: while Ctrl is held (hard-coded, as
	 * Ctrl-click's multi-select is), or while a full-detail preview is built. A provider reads it
	 * when asked; the surface asks again at once when it changes.
	 */
	static bool IsFullDetailHeld();
	/**
	 * #2238: the room a rich tooltip's body has on Source's screen, in layout units: the viewport (as
	 * the shared surface last laid itself out, else the game viewport) less the panel's padding and a
	 * margin each side, so a body no larger shows whole wherever the pointer is. A provider fitting
	 * tall content (an item's full detail) reads it when asked.
	 */
	static FVector2D GetRichTooltipRoom(const UWidget& Source);
	/** The screen a tooltip of Source's shows on, in layout units (the override, else the real one). */
	static FVector2D GetTooltipViewport(const UWidget& Source);
	/** Whether a tooltip panel of PanelSize shows whole on Source's screen, a margin kept each side. */
	static bool FitsOnScreen(const UWidget& Source, const FVector2D& PanelSize);
	/**
	 * Tooling and tests (ac_ui tooltip viewport): lay rich tooltips out for a viewport of this many
	 * layout units, as a 1280x720 screen at UI Scale 1.25 is 1536x864; unset, the real one.
	 */
	static void SetViewportOverride(const TOptional<FVector2D>& ViewportUnits);
	static TOptional<FVector2D> GetViewportOverride();
	/**
	 * ADR 0046 P3 tooling (ac_ui tooltip): Source's tooltip as the shared surface presents it, for
	 * an offscreen render. The preview shows Source's text at once, never follows a hover or the
	 * cursor, and is not added to the viewport. bFullDetail builds a rich tooltip as it shows while
	 * Ctrl is held. Null when Source registered no tooltip (Apply).
	 */
	static UAcTooltipWidget* CreatePreview(const UWidget& Source, bool bFullDetail = false);
	/**
	 * A preview's panel size at its text and the Text Scale in effect (runs a layout prepass). Its
	 * widget must be taken, and held: a user widget keeps its Slate tree only weakly.
	 */
	FVector2D MeasurePreview();

protected:
	virtual bool Initialize() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	/** The panel and its text in the widget tree (once, from Initialize). */
	void BuildPanel();
	static void ApplyPlain(UWidget* Target, const FText& Text, bool bFitToText);
	void RegisterSource(UWidget* Source, const FText& Text, bool bFitToText);
	void RegisterRichSource(UWidget* Source, FAcUiRichTooltipProvider Provider);
	/** Remember Source's built Slate widget for the hover walk (after either registration). */
	void TrackSlateSource(UWidget* Source);
	void UnregisterSource(UWidget* Source);
	bool IsRegistered(const UWidget* Source) const;
	FText GetSourceText(const UWidget* Source) const;
	UWidget* FindHoveredSource();
	/** Show Text in the plain body; bFitToText drops the minimum width. */
	void SetText(const FText& Text, bool bFitToText);
	/** Show Content in the rich body in place of the text. */
	void SetRichContent(const FAcUiRichTooltipContent& Content);
	void UpdateCursorPlacement(const FGeometry& MyGeometry);
	void UpdateLayoutForTextScale();
	UPROPERTY(Transient) TObjectPtr<UBorder> TooltipPanel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TextBlock;
	UPROPERTY(Transient) TObjectPtr<UAcUiRichTooltip> RichBody;
	FText TooltipText;
	TMap<TWeakObjectPtr<UWidget>, FText> SourceTexts;
	TMap<TWeakObjectPtr<UWidget>, FAcUiRichTooltipProvider> RichSources;
	/** The plain sources whose panel fits their words (ApplyFitToText). */
	TSet<TWeakObjectPtr<UWidget>> FitToTextSources;
	/** The plain text shown now fits its words (no minimum width). */
	bool bShowingFitToText = false;
	/** Time to the next ask of the shown rich source's provider. */
	float RichRefreshRemaining = 0.0f;
	bool bShowingRich = false;
	/** IsFullDetailHeld as of the last tick: a change asks the shown rich source again at once. */
	bool bLastFullDetail = false;
	/** Set while a full-detail preview (or its words) is built: IsFullDetailHeld reads it. */
	static bool bBuildingFullDetail;
	TMap<const SWidget*, TWeakObjectPtr<UWidget>> SlateSources;
	TArray<TWeakPtr<SWidget>> LastNegativePath;
	TWeakObjectPtr<UWidget> ActiveSource;
	float HideGraceRemaining = 0.0f;
	/** A tooling preview (CreatePreview): shown as built, never driven by the hover. */
	bool bPreview = false;
	/** The layer's size as last laid out (the viewport in layout units); zero before the first tick. */
	FVector2D LayerSize = FVector2D::ZeroVector;
	static TOptional<FVector2D> ViewportOverride;
};
