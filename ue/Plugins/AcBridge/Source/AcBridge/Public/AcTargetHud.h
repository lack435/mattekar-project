#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "AcUiModel.h" // FAcUiSelection + UAcUiModel (the mod API this HUD binds to)
#include "AcHudPanel.h"
#include "Kit/AcUiRichTooltip.h"
#include "Misc/Optional.h"
#include "AcTargetHud.generated.h"

class UBorder;
class UTextBlock;
class UProgressBar;
class UButton;
class UWidget;
class UCanvasPanelSlot;
class USizeBox;
class USpacer;
class UScrollBox;
class UAcUiButton;
class UAcUiLevelFrame;
class UAcUiItemSlot;
class UImage;
class UMaterialInterface;
struct FAcUiItemArt;
class UHorizontalBox;
class UAcUiInventoryModel;
class UAcMagicModel;
struct FAcUiInventoryDetail;
struct FAcWorldNameEntry;
struct FAcUiPayload;

/**
 * ADR 0046 P4 (#2211): the target frame's decisions, pure so they are tested without a viewport
 * (Mattekar.UI.TargetHud.*). UAcTargetHudDomain and UAcTargetHudWidget apply them.
 */
namespace AcTargetHud
{
	/**
	 * The frame's leading-edge accent for the object Iid: its radar pip's accent when it is a radar contact
	 * (UAcUiModel::ContactAccentColor), else horn gold (color.accent: an inventory item, an object past the
	 * radar's range); unset when Iid is not the model's valid selection (nothing to accent).
	 */
	TOptional<FLinearColor> ResolveAccent(const UAcUiModel& Model, int64 Iid);

	/** #3173: what the Details say while the player's Examine has no answer and no appraisal of the selection is known. */
	enum class EDetailsWait : uint8
	{
		/** Not waiting: the Details show the selection's appraisal, or nothing. */
		None,
		/** The Examine was sent and its answer has not come. */
		Appraising,
		/** The answer did not come in time (the server did not answer, or the request never left). */
		NoAnswer,
	};

	/**
	 * Whether the frame's Details are open, kept for the session only (never saved). They start closed and
	 * change only by the player's Examine click for the selection shown, which opens them at once (#3173, as
	 * retail's Examine opens its panel on the click) and waits for the answer, or by their close click (#7487:
	 * the Details have no header to fold them). Open, they follow the selection: the widget examines each new
	 * target (OnExamine) until the player closes them (#7487). An appraisal never opens or closes them by itself
	 * (the Inventory's background appraisal, the world tooltip's, the answer to an Examine the player has since closed).
	 */
	struct FDetailsState
	{
		/** The selection changed to Iid: a wait for another object's answer ends. */
		void OnSelection(int64 Iid);
		/**
		 * The player clicked Examine with Iid selected, at Now (seconds): the section expands and waits for the
		 * answer. False (nothing changes) when Iid is not the selection shown. With bWaitForDispatch true (#9827),
		 * the answer timer starts only when OnDispatched reports the real wire send.
		 */
		bool OnExamine(int64 Iid, double Now, bool bWaitForDispatch = false);
		/** #9827: the paced Examine for Iid went out on the wire at SentAt; start the answer deadline from there. */
		bool OnDispatched(int64 Iid, double SentAt);
		/** An appraisal for Iid arrived. True when it answers the player's Examine (the wait ends). */
		bool OnAppraisal(int64 Iid);
		/** The time is Now: true when the answer's deadline just passed (the wait reads no answer). */
		bool OnTick(double Now);
		/** The player clicked the Details' close. */
		void OnCloseClicked() { bExpanded = false; }

		bool IsExpanded() const { return bExpanded; }
		EDetailsWait GetWait() const { return Wait; }
		bool IsAwaitingDispatch() const { return Wait == EDetailsWait::Appraising && bAwaitingDispatch; }
		int64 GetExamineIid() const { return ExamineIid; }
		double GetRequestedAtSeconds() const { return RequestedAtSeconds; }

	private:
		int64 ShownIid = 0;
		int64 ExamineIid = 0;
		double RequestedAtSeconds = 0.0;
		double AnswerDeadline = 0.0;
		EDetailsWait Wait = EDetailsWait::None;
		bool bAwaitingDispatch = false;
		bool bExpanded = false;
	};

	/**
	 * #2290: what the frame's Take offers for a ground stack of StackCount (0: not a ground stack): part of
	 * it, from 1 to all but one (the whole stack is an ordinary pickup), starting at half.
	 */
	struct FGroundTakeOffer
	{
		bool bOffered = false;
		int32 Maximum = 0;
		int32 Initial = 0;
	};
	FGroundTakeOffer MakeGroundTakeOffer(int32 StackCount);

	/** Where the Details are laid out, in layout units, for ComputeDetailsRoom. */
	struct FDetailsPlace
	{
		double Top = 0.0;
		double Left = 0.0;
		double Right = 0.0;
		/**
		 * The height on the screen the frame hangs from, which must not change with the Details' own height, or what is
		 * below them would change with it: the centre of a frame the player moved (it grows both ways from there), else
		 * the Details' top. A panel that starts under this is below the Details.
		 */
		double HangsFrom = 0.0;
		/** What the frame draws under the Details, which must fit above a panel with them. */
		double FrameBelow = 0.0;
	};
	struct FDetailsRoom
	{
		float Height = 0.0f;
		/** The Details, at that height, lie over another panel: the frame is drawn above it (AcUiZBands::HudRaised). */
		bool bOverPanel = false;
	};
	/**
	 * #7487: the height the Details may take in a viewport ViewportHeight tall whose world tooltip reserves TooltipZone.
	 * They run down to the viewport's bottom margin, or stop above the tooltip's zone only when they would cross it (they
	 * span its columns and start above it); never under a few lines (MinimumDetailsHeight), however little room is
	 * left: then they overlap what is below, the world tooltip drawing over them.
	 * #10037: they also stop above the nearest of Panels (the other shown HUD panels' frames) below them in their columns,
	 * but not under UsefulDetailsHeight: with less room than that they lie over the panel (bOverPanel).
	 */
	FDetailsRoom ComputeDetailsRoom(const FDetailsPlace& Place, double ViewportHeight, const FBox2D& TooltipZone,
		TConstArrayView<FBox2D> Panels);
	/** #7487: the least height ComputeDetailsRoom gives the Details (about seven lines at Text Scale 1.0). */
	inline constexpr float MinimumDetailsHeight = 120.0f;
	/** #10037: the least height another panel below leaves the Details (about thirteen lines at Text Scale 1.0). */
	inline constexpr float UsefulDetailsHeight = 240.0f;

	/**
	 * #6566: how a title writes its numbers. Grouped by the locale ("2,370": the target frame, and retail's
	 * examination window, which writes the count with thousands commas) or Plain, retail's toolbar "%d" ("2370").
	 */
	enum class ETitleDigits : uint8
	{
		Grouped,
		Plain,
	};

	/**
	 * #2299: the frame's title, as retail's toolbar names its selection (gmToolbarUI::HandleSelectionChanged,
	 * RVA 0xC0010: "%d %hs", the stack's count and its NAME_APPROPRIATE name, for a stack of more than one).
	 * "25 Pyreals" when the client's name for the object (QueriedName, the world-name query's) comes with a
	 * count above one; otherwise SelectionName, the selection channel's.
	 *
	 * #2301: a coin stack the player owns (OwnedCoinTotal above 0: the player's coin total) reads retail's
	 * "%d %hs (of %d)" (RVA 0x3B58B8), whatever its count: "2,370 Pyreals (of 5,120)", "1 Pyreal (of 1)",
	 * the singular SelectionName for one, QueriedName (the plural) for more; with no plural yet, as above.
	 * Digits says how both numbers are written ("2370 Pyreals (of 5120)" when Plain).
	 */
	FText MakeTitle(const FString& SelectionName, const FString& QueriedName, int32 StackCount, int64 OwnedCoinTotal,
		ETitleDigits Digits = ETitleDigits::Grouped);
	/**
	 * #2301: the frame's title for the selection Iid (SelectionName, the selection channel's) from the
	 * world-name query's Entry for it (null: none) and the player's Inventory (null: none): MakeTitle with
	 * the query's name and count, or, for a Pyreal stack the Inventory holds, its count there and the
	 * player's coin total.
	 */
	FText MakeSelectionTitle(const FString& SelectionName, const FAcWorldNameEntry* Entry,
		const UAcUiInventoryModel* Inventory, int64 Iid, ETitleDigits Digits = ETitleDigits::Grouped);
}

/**
 * The target/selection HUD (ADR 0013 P1; ADR 0046 P4, #2211): the selected object's name with a
 * leading-edge accent in its radar pip's colour (horn gold off the radar; a stack's title is its count and
 * plural name, "25 Pyreals", #2299), its health, an Examine action (#7487: a magnifier glyph before the name,
 * as retail's), a Take action for part of a stack on the ground (#2290: the Inventory opens and asks how many,
 * then takes that many into a pack), and the Details Examine opens, holding the appraisal's full detail as rich
 * tooltip lines (for an item, everything retail's examine panel shows: AcTargetAppraisalContent), with a close
 * glyph in their corner. Hidden
 * (collapsed) while nothing is validly selected. The native build is the default; a skin subclass may
 * BindWidget the named parts (NameText, HealthBar, ExamineButton, AppraisalDetailsPanel,
 * AppraisalDetailsText) and restyle them, and RebuildWidget builds the native tree only into an empty one.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcTargetHudWidget : public UAcHudPanel
{
	GENERATED_BODY()
	/** Automation tests bind the models the bridge subsystem would (Private/AcTargetHudTestAccess.h). */
	friend struct FAcTargetHudWidgetTestAccess;

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcTargetHudWidget(const FObjectInitializer& ObjectInitializer);
	//~ UUserWidget
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

	/** The leading-edge accent (UAcTargetHudDomain pushes it each frame); repaints only on a change. */
	void SetAccent(const TOptional<FLinearColor>& Accent);
	/** A gamepad is locked on to the target (#9506): the plate's corners are marked. */
	void SetLockedOn(bool bLocked);
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	/** What the Details section shows now (empty while no matching appraisal is shown). */
	const FAcUiRichTooltipContent& GetDetailsContent() const { return DetailsContent; }
	/** The level the header's framed box shows (0: none: no matching appraisal said, or not a creature). */
	int32 GetShownLevel() const;
	/** The header's framed box shows "???": the selection is a creature or player whose level is not known yet. */
	bool IsShowingUnknownLevel() const;

	/** #8701: the object the frame shows (0: none). */
	int64 GetDisplayedIid() const { return DisplayedSelection.bValid && DisplayedSelection.bHasTarget ? DisplayedSelection.SelectedIid : 0; }
	/** #8701: whether the Details show now (open, with lines): the examine preview renders only then. */
	bool IsShowingDetails() const { return AreDetailsShown(); }
	/** Opens the Details as Examine does, or folds them while they show: the disclosure tab, and a gamepad's Inspect. */
	void ToggleDetails();
	/**
	 * #10361: the player asked for an item's details (Inspect in its menu, a right-click on a vendor's goods), which the
	 * caller asks the server for: they show, opened if they were folded. The item is the selection by the next frame,
	 * but for a gamepad's target in the world, which stays the target: then the panel shows the item until EndInspect.
	 */
	void Inspect(int64 Iid, const FString& Name);
	/** The panel shows the target again, its Details open or folded as they were. */
	void EndInspect();
	/** The panel shows an item that is not the selection. */
	bool IsInspecting() const { return BeforeInspect.IsSet(); }
	/** #10037: draw the frame over the other HUD panels while its Details lie over one. Never from a paint. */
	void SyncDrawOrder();
	/**
	 * #8701: the examine preview at the Details' top (native build only): Figure, the object turning (UAcExaminePreviewDomain:
	 * a capture set straight onto the plate), or, when the model can't be shown, its icon art. HoldExaminePreviewRoom draws
	 * nothing but keeps its room, so the plate keeps its height while a model loads; ClearExaminePreview gives the room up.
	 */
	void SetExaminePreviewFigure(UMaterialInterface* Figure);
	void SetExaminePreviewIcon(const FAcUiItemArt& Art);
	void HoldExaminePreviewRoom();
	void ClearExaminePreview();
	/** #8701: what the preview shows: 0 none, 1 the figure, 2 the icon, 3 nothing in its held room (tooling and tests). */
	int32 GetExaminePreviewMode() const { return ExaminePreviewMode; }
	/** #8701: the preview's edge in layout units, which its capture is sized for. */
	static constexpr float ExaminePreviewEdge = 192.0f;

protected:
	virtual bool PaintsFromCache() const override { return true; }
	/** Build a functional default tree (target summary + Examine + appraisal) without an asset. */
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Bound to UAcUiModel::OnSelectionChanged (must be UFUNCTION for a dynamic delegate). */
	UFUNCTION()
	void HandleSelectionChanged(const FAcUiSelection& Selection);

	/** Bound to UAcUiModel::OnAppraisal. */
	UFUNCTION()
	void HandleAppraisal(const FAcUiAppraisal& Appraisal);

	/** Bound to the Examine button. */
	UFUNCTION()
	void HandleExamineClicked();

	/** Bound to the inventory model's OnDetailChanged: the selection's detail record refreshes the section. */
	UFUNCTION()
	void HandleDetailChanged(const FAcUiInventoryDetail& Detail);

	/** Bound to the Magic model: a spell's name arriving refreshes the section. */
	UFUNCTION()
	void HandleMagicChanged();

	/** #7487: folds the Details (the disclosure tab's click while they show). */
	void HandleDetailsCloseClicked();

	/** #7751: the disclosure tab opens the Details as Examine does, or folds them while they show. */
	UFUNCTION()
	void HandleDetailsToggleClicked();
	/** #7751: the disclosure tab's glyph and accessible label follow whether the Details are open. */
	void RefreshDetailsToggle();

	/** #2290: Take has the Inventory ask how many of the selected ground stack. */
	UFUNCTION()
	void HandleTakeClicked();
	/** #2290: the selected ground stack's count as the world tooltip's name query knows it (0: none). */
	int32 FindSelectedGroundStackCount() const;
	/** #2290: show Take only for a ground stack of more than one. */
	void RefreshTake();
	/** #3019: Trade asks the server to open a trade with the selected player. */
	UFUNCTION()
	void HandleTradeClicked();
	/** #3019: the selection is another player the client has in range (its nameplate roster's player bit). */
	bool IsSelectedOtherPlayer() const;
	/** #3019: show Trade only for another player, while no trade is open. */
	void RefreshTrade();
	/** #7487: the Take / Trade row takes room only while one of them is offered. */
	void RefreshActionsRow();
	/** #2299: the title (MakeTitle) from the selection and the name query's entry for it; sets it on a change. */
	void RefreshTitle();
	/** The header's level box: the known level, "???" for a creature or player still unknown, else none. */
	void RefreshLevel();

	/** #9827: whether the active native session paces outbound appraisals (Classic GDL). */
	bool IsNativeAppraisalSpaced() const;
	/** Push a selection snapshot into the widgets + panel visibility. */
	void ApplySelection(const FAcUiSelection& Selection);
	/** The last answer about the object the panel shows. */
	FAcUiAppraisal GetShownAppraisal() const;
	/** Show a matching structured appraisal, or collapse the details panel. */
	void ApplyAppraisal(const FAcUiAppraisal& Appraisal);
	void PaintAccent();
	/** #8689: update the Target frame's ACUI chrome (thin_border inset, 12px bold name, gem_xs disclosure room). */
	void ApplyChromeTheme();
	/** #8714: apply the skin's chain scroll bar to DetailsScroll (or restore defaults when leaving a skin). */
	bool ApplyScrollBarTheme();
	/**
	 * Keep the details' height within AcTargetHud::ComputeDetailsRoom (they scroll past that), from the paint that
	 * shows a change (#2475 S2, UAcHudPanel::NativeSettleMeasure).
	 */
	bool NativeSettleMeasure() override;
	/** Where the details' top and left were laid out by the last settle pass, in layout units (an Edit HUD move asks again). */
	double DetailsTop = 0.0;
	double DetailsLeft = 0.0;
	/** Whether the last settle pass kept the Details clear of the world tooltip's zone (IsWorldTooltipInCorner then). */
	bool bSettledClearOfTooltip = false;
	/** #10037: the other HUD panels' frames in the Details' columns at the last settle pass, and those columns. */
	TArray<FBox2D> SettledPanels;
	double ColumnsLeft = 0.0;
	double ColumnsRight = 0.0;
	/** #10037: whether the last settle pass laid the Details over another panel, and whether the frame is raised for it. */
	bool bDetailsOverPanel = false;
	bool bRaisedOverPanels = false;
	/** The other shown HUD panels' frames that span the Details' columns (ColumnsLeft, ColumnsRight), in layout units. */
	void GatherPanelsInColumns(TArray<FBox2D>& OutPanels) const;
	/** Ask for a settle pass when what the Details' room was measured from moved: the frame, the tooltip or a panel. */
	void CheckDetailsRoom(const FGeometry& Geometry);
	/** Whether the Details are shown now (open, with lines to show). */
	bool AreDetailsShown() const;
	/** #7487: whether the world tooltip shows in its bottom-right zone (anchored there, and world tooltips on). */
	bool IsWorldTooltipInCorner() const;
	/** The spell-icon residency the details were built at: a spell's authored icon that lands later rebuilds them. */
	uint64 DetailsSpellIconGeneration = 0;

	/** Selected object's name. BindWidgetOptional: a designer asset may supply a styled TextBlock;
	 *  otherwise RebuildWidget constructs one into this pointer. */
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> NameText;

	/** Target health fill [0,1]. BindWidgetOptional, same fallback as NameText. */
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UProgressBar> HealthBar;

	/** Opens the Details and requests a fresh appraisal for the selected iid (the native build's is a kit button, TargetExamine). */
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UButton> ExamineButton;

	/** Shown only while the Details are open with an appraisal matching the selection; the native build's is the Details plate. */
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UWidget> AppraisalDetailsPanel;

	/** A skin's appraisal text (the Details lines as plain text, FAcUiRichTooltipContent::ToText). */
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> AppraisalDetailsText;

	/** #7751 (native build only): the Details' disclosure tab at the seam above them (TargetDetailsToggle) and its box. */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> DetailsToggleButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> DetailsToggleBox = nullptr;
	/** The frame's room under its plate for the tab's hanging half while the Details fold (TargetDetailsTabRoom). */
	UPROPERTY(Transient)
	TObjectPtr<USpacer> DetailsTabRoom = nullptr;
	/** The open state the disclosure tab last drew (unset until its first). */
	TOptional<bool> bShownToggleOpen;
	/** #7487 (native build only): the Take / Trade row, collapsed while neither is offered. */
	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> ActionsRow = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> DetailsBox = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiRichTooltip> DetailsBody = nullptr;
	/** The Details' scroll box (TargetDetailsScroll): back to its top for another object (#7751). */
	UPROPERTY(Transient)
	TObjectPtr<UScrollBox> DetailsScroll = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> AccentBar = nullptr;
	/** #2290 (native build only): Take, beside Examine. */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> TakeButton = nullptr;
	/** Native build only: the level in retail's framed box at the name's end (TargetLevel); the Examine glyph balances it before the name. */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiLevelFrame> LevelFrame = nullptr;
	/** #3019 (native build only): Trade, beside Examine, for another player. */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> TradeButton = nullptr;
	/** #8701 (native build only): the examine preview's box (TargetPreviewBox), its figure (TargetPreview) and icon (TargetPreviewIcon). */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> ExaminePreviewBox = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UImage> ExaminePreviewImage = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiItemSlot> ExaminePreviewIcon = nullptr;
	int32 ExaminePreviewMode = 0;

	/** Model whose selection/appraisal delegates are bound (cached for symmetric unbinding). */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> BoundModel;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiInventoryModel> BoundInventoryModel = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMagicModel> BoundMagicModel = nullptr;

	/** Selection currently rendered; appraisal responses are iid-correlated against it. */
	FAcUiSelection DisplayedSelection;
	FAcUiRichTooltipContent DetailsContent;
	/**
	 * #7751: the object whose lines the Details last showed (0: none). Another object's start at the top, so a suit
	 * examined piece by piece shows each one's spells; the same object's refresh keeps the player's scroll.
	 */
	int64 DetailsShownIid = 0;
	TOptional<FLinearColor> AccentColor;
	bool bLockedOn = false;
	/** The Details section's session state. */
	AcTargetHud::FDetailsState DetailsState;
	/** #10361: what the panel goes back to after the item it shows now; set only while it shows one. */
	struct FBeforeInspect
	{
		FAcUiSelection Selection;
		AcTargetHud::FDetailsState Details;
	};
	TOptional<FBeforeInspect> BeforeInspect;
	/** The item's answer, which the model keeps for its selection only. */
	FAcUiAppraisal InspectedAppraisal;

	/**
	 * Guards the one-time palette registration of the bound parts. RebuildWidget can run again
	 * on a viewport Z-order transition; RegisterText appends, so re-registering the persistent
	 * NameText/AppraisalDetailsText each time would grow the style registry.
	 */
	bool bBoundPartsRegistered = false;
	/** #8714: true while DetailsScroll carries the skin's scroll bar, so leaving a skin restores its defaults. */
	bool bDetailsScrollSkinned = false;
	/** ADR 0046 P5-1: Edit HUD shows the frame as a placeholder while nothing is selected. */
	FDelegateHandle EditHudChangedHandle;
};
