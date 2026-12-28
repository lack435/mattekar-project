#pragma once

#include "AcCharacterScreenPresence.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcCharacterSelectStage.generated.h"

class UAcCharacterScreenLoading;
class UAcPreWorldRosterButton;
class UAcProjectLinks;
class UAcUiButton;
class UAcUiLabelFit;
class UAcUiLevelFrame;
class UBorder;
class UOverlay;
class UScrollBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetTree;

/** What the select screen shows besides its rows, as the screen last worked it out. */
struct FAcCharacterSelectView
{
	FText ServerName;
	/** How many of the account's slots are used. */
	FText Count;
	/** The selected character's name and what is known of them. */
	FText Name;
	FText Detail;
	/** Something the player should know: an error, or what is under way. Usually empty. */
	FText Status;
	bool bHasCharacters = false;
	/** There is another character to step to. */
	bool bCanStep = false;
	/** What the scene is still waiting for; empty once it stands. */
	FText OnTheWay;
	/** On the way into or out of the world: the status alone, over the held view. */
	bool bWaiting = false;
	/** A question about the selected character stands in place of their name and Enter World. */
	bool bAsking = false;
};

/** One row's words besides the name. */
struct FAcCharacterSelectRow
{
	/** The character's level; 0 when they have no record here. */
	int32 Level = 0;
	FText Detail;
	FText When;
	bool bSelected = false;
	bool bUnavailable = false;
};

/**
 * Character select over its scene (#9476): the list on the right, the selected character's name and Enter World under
 * the figure, and the rest at the quiet edges. It lays out and animates the screen; UAcPreWorldScreen owns what the
 * controls do and puts its own (the rows, Enter World, Create...) in the containers here.
 */
UCLASS()
class UAcCharacterSelectStage final : public UObject
{
	GENERATED_BODY()

public:
	/** Frame: the stack the interface sits in, as large as the view. */
	void Build(UWidgetTree& InTree, UOverlay& Frame);

	UVerticalBox& GetListFoot() const { return *ListFoot; }
	UScrollBox& GetListScroll() const { return *ListScroll; }
	/** The bottom left column: notices, the plugin ticks, then the quiet actions. */
	UVerticalBox& GetUtilityColumn() const { return *UtilityColumn; }
	UAcCharacterScreenLoading& GetLoading() const { return *Loading; }
	/** Mattekar's website and Discord, in the lower right corner. */
	UAcProjectLinks& GetLinks() const { return *Links; }
	UAcUiButton& GetPrevious() const { return *Previous; }
	UAcUiButton& GetNext() const { return *Next; }
	/** Puts Create Character in its place: under the list, or for a player with nobody yet where Enter World stands. */
	void PlaceCreate(UAcUiButton& InCreate);
	/** Puts Enter World in its place. */
	void PlaceEnter(UAcUiButton& Enter);
	/** Where the question of FAcCharacterSelectView::bAsking goes: under the figure it is about. */
	UVerticalBox& GetQuestionSlot() const { return *QuestionSlot; }
	/** Fills Row's button for slot Slot with NameText, DetailText and the stage's own level and time. */
	void DressRow(UAcPreWorldRosterButton& Row, int32 Slot, UTextBlock& NameText, UTextBlock& DetailText);
	void PresentRow(int32 Slot, const FAcCharacterSelectRow& Row);

	void Present(const FAcCharacterSelectView& View);
	/** Shows or hides the whole stage; it fades in when shown. bPassing: the other stage changes over with it. */
	void Show(bool bShow, bool bPassing);
	bool IsShown() const { return Presence.IsShown(); }
	FAcCharacterScreenPresence& GetPresence() { return Presence; }
	const FAcCharacterScreenPresence& GetPresence() const { return Presence; }
	/** The list and the actions can be used (shown, and not on the way into the world). */
	bool AreControlsShown() const { return IsShown() && !bWaiting; }
	/** ScreenPosition is on the list's panel, or on the question's place while one is asked. */
	bool IsOverPanels(const FVector2D& ScreenPosition) const;
	/** Fits the parts to a view of ViewSize layout units. True when something moved. */
	bool Fit(const FVector2D& ViewSize);
	/** Where across the view the figure belongs: the middle of what the list leaves free. */
	float GetFigureFraction() const { return FigureFraction; }
	/** How much of the view's height the server's name takes from the top, 0 to 1: the highest hair stays under it. */
	float GetHeadCover() const;
	/** How much of the view's height the name and Enter World take from the bottom, 0 to 1. */
	float GetFootCover() const;
	/** The select centre's own bottom cover before matching server select's standing height. */
	float GetOwnFootCover() const;
	/** The view has room for the tip. */
	bool HasTipRoom() const { return bTipRoom; }
	/** Portal space clearing over the scene: the most of the interface that may show, so it never leads the figure. */
	void SetMostShown(float Share) { MostShown = Share; }
	/** bNoticeOver: a centre-screen notice is up, and the server's name makes way for it. */
	void Tick(float DeltaSeconds, bool bNoticeOver);

private:
	void BuildServerName(UOverlay& Frame);
	void BuildList(UOverlay& Frame);
	void BuildCentre(UOverlay& Frame);
	UBorder* MakeFadingRule(FName Name);
	/** Moves Create Character between its two places. */
	void PresentCreate();

	UPROPERTY(Transient) TObjectPtr<UWidgetTree> Tree = nullptr;
	UPROPERTY(Transient) TObjectPtr<UOverlay> Layer = nullptr;
	/** The darkening at the edges, under Layer: it stays while the interface changes over. */
	UPROPERTY(Transient) TObjectPtr<UOverlay> Shade = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UWidget>> Scrims;
	UPROPERTY(Transient) TObjectPtr<UWidget> ServerBlock = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ServerText = nullptr;
	UPROPERTY(Transient) TObjectPtr<class USizeBox> ListBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CountText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> QuestionShade = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ListScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ListFoot = nullptr;
	UPROPERTY(Transient) TObjectPtr<class USizeBox> CentreBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> NameRow = nullptr;
	/** Behind the name where large text lifts it over the screen's own shade; none at the usual size. */
	UPROPERTY(Transient) TObjectPtr<UWidget> NameShade = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> NameText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DetailText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterScreenLoading> Loading = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatusText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Previous = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Next = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> EnterSlot = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Create = nullptr;
	UPROPERTY(Transient) TObjectPtr<class USizeBox> CreateUnderList = nullptr;
	UPROPERTY(Transient) TObjectPtr<class USizeBox> CreateFirst = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> QuestionSlot = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> UtilityColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BuildStamp = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcProjectLinks> Links = nullptr;
	/** By row slot. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiLevelFrame>> RowLevels;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> RowTimes;

	FAcCharacterScreenPresence Presence;
	bool bWaiting = false;
	bool bAsking = false;
	/** The list has somebody in it; without it the figure and the first words stand in the middle of the view. */
	bool bHasCharacters = true;
	bool bFittedWithList = true;
	/** GetFootCover before the question: the figure stays where it was. */
	float AskedFootCover = 0.0f;
	/** 0 to 1: how far the shade under a question has come. */
	float Asked = 0.0f;
	bool bTipRoom = true;
	float FigureFraction = 0.4f;
	/** 0 to 1: the controls' arrival, and the selected character's words' since they changed. */
	float ControlsArrival = 1.0f;
	float Change = 1.0f;
	float MostShown = 1.0f;
	float EdgesShown = 1.0f;
	float ServerLight = 1.0f;
	/** How much of the shade and the edges' words shows: none on the way into the world, so nothing jumps as it opens. */
	float Dressing = 1.0f;
	float StatusArrival = 1.0f;
	FVector2D FittedView = FVector2D::ZeroVector;
	FVector2D FittedUtilities = FVector2D::ZeroVector;
	float FittedPanelWidth = 0.0f;
	float FittedLinksClearance = 0.0f;
};
