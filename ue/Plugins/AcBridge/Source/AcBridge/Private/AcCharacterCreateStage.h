#pragma once

#include "AcCharacterCreateGear.h"
#include "AcCharacterCreateSkills.h"
#include "AcCharacterCreateUnspent.h"
#include "AcCharacterScreenPresence.h"
#include "Containers/StaticArray.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcCharacterCreateStage.generated.h"

class UAcCharacterCreateChoices;
class UAcCharacterCreateRail;
class UAcCharacterScreenLoading;
class UAcPadRow;
class UAcUiButton;
class UAcUiButtonPrompt;
class UAcUiTabStrip;
class UBorder;
class UEditableTextBox;
class UHorizontalBox;
class UOverlay;
class UScaleBox;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetTree;

/** The creator's steps, in the client's order (AC_PREWORLD_CREATION_PAGE_COUNT). */
enum class EAcCharacterCreateStep : uint8
{
	Heritage,
	Profession,
	Skills,
	Appearance,
	Town,
	Summary,
};

/** One line of a list of facts: what it is, and its value; a heading has no value. */
struct FAcCharacterCreateFact
{
	FText Label;
	FText Value;
	bool bHeading = false;
};

/** What the creator shows besides its own controls, as the screen last worked it out. */
struct FAcCharacterCreateView
{
	EAcCharacterCreateStep Step = EAcCharacterCreateStep::Heritage;
	/** A panel with no title has no heading line. */
	FText LeftTitle;
	FText RightTitle;
	/** The game's own words for the choice: on the right, except beside the attributes, where they go under the list. */
	FText Lore;
	/** Under the attributes: what the character starts with. */
	TArray<FAcCharacterCreateGearItem> Gear;
	/** Under the words about one skill: those the character has, and in a few words what everybody has. */
	TArray<FAcCharacterCreateFact> SkillFacts;
	FText EverybodysSkills;
	/** The summary, under the name: who the character is, and what they are best at. */
	FText Who;
	FText Known;
	/** The summary's panel: the attribute points and skill credits left. */
	int32 UnspentPoints = 0;
	int32 UnspentCredits = 0;
	/** The right panel has something in it. */
	bool bRightPanel = true;
	/** Beside the name: an error, or what the player waits for. Usually empty. */
	FText Status;
	bool bStatusIsError = false;
	/** What the scene is still waiting for; empty once it stands. */
	FText OnTheWay;
};

/**
 * Character create over its scene (#9476): the steps along the top, the figure in the middle with the name under it, a
 * panel of choices at each side, and the ways out and on along the bottom. It lays out and animates the screen;
 * UAcPreWorldScreen owns what the controls do, and puts its own (the steps, the choice rows, the name, the map...) here.
 */
UCLASS()
class UAcCharacterCreateStage final : public UObject
{
	GENERATED_BODY()

public:
	/** Frame: the stack the interface sits in, over the whole view. */
	void Build(UWidgetTree& InTree, UOverlay& Frame);

	void PlaceSteps(UAcUiTabStrip& Steps);
	/** The name field, and the buttons that turn and zoom the figure, over it. */
	void PlaceName(UEditableTextBox& Name, UWidget& FigureControls);
	/** Cancel and Randomize at the left; Submit and Confirm share the primary place with the stage's own Next. */
	void PlaceActions(UAcUiButton& Cancel, UAcUiButton& Randomize, UAcUiButton& Submit, UAcUiButton& Confirm);
	/** The credits left and the screen's scrolling choice rows: at the left, or at the right for the attributes. */
	void PlaceRows(UWidget& Points, UScrollBox& Rows);
	void PlaceMap(UWidget& MapBlock);

	UAcCharacterCreateChoices& GetHeritages() const { return *Heritages; }
	UAcCharacterCreateChoices& GetProfessions() const { return *Professions; }
	UAcCharacterCreateChoices& GetTowns() const { return *Towns; }
	UAcCharacterCreateSkills& GetSkills() const { return *Skills; }
	UAcCharacterScreenLoading& GetLoading() const { return *Loading; }
	UAcCharacterCreateUnspent& GetUnspent() const { return *Unspent; }
	/** The skill the right panel is about. */
	void ShowSkill(const FText& Name, const FAcCharacterCreateSkillWords& Words);
	UAcUiTabStrip& GetGenders() const { return *Genders; }
	/** The strip's own row: what is shown or hidden, and a gamepad's one stop for it. */
	UAcPadRow& GetGenderRow() const { return *GenderRow; }
	/** The box the clothing's choice rows go in. */
	UVerticalBox& GetClothingBox() const { return *ClothingBox; }
	UAcUiButton& GetBack() const { return *Back; }
	UAcUiButton& GetNext() const { return *Next; }

	void Present(const FAcCharacterCreateView& View);
	/** The gear again, its pictures having loaded. */
	void ShowGear(const TArray<FAcCharacterCreateGearItem>& Items) { Gear->Show(Items); }
	/** Shows or hides the whole stage; it fades in when shown. bPassing: the other stage changes over with it. */
	void Show(bool bShow, bool bPassing);
	bool IsShown() const { return Presence.IsShown(); }
	FAcCharacterScreenPresence& GetPresence() { return Presence; }
	const FAcCharacterScreenPresence& GetPresence() const { return Presence; }
	/** Fits the parts to a view of ViewSize layout units. True when something moved. */
	bool Fit(const FVector2D& ViewSize);
	/** The town map's edge that fits its panel, from the last Fit. */
	float GetMapEdge() const { return MapEdge; }
	/** Where across the view the figure belongs: the middle of what the panels leave free, on its way there. */
	float GetFigureFraction() const { return FigureFraction; }
	/** The share of the view, from the top, that the line of steps takes: the figure's head stands under it. */
	float GetHeadCover() const;
	/** The share of the view, from the bottom up, that the name and what stands with it take: the figure stands over it. */
	float GetFootCover() const;
	/** ScreenPosition (absolute) is on one of the panels, not on the open scene. */
	bool IsOverPanels(const FVector2D& ScreenPosition) const;
	/** One of the stage's controls, or one of the screen's in it, holds the keyboard. */
	bool HasFocus() const;
	/** The panel that holds the keyboard: -1 the left one, 1 the right one, 0 neither. */
	int32 FindFocusedPanel() const;
	FText GetPanelTitle(bool bRight) const;
	/** Shows which trigger leads to which panel, and which of them the pad is in; bShow false: neither. */
	void ShowPadPanels(bool bShow);
	/** So does one in the parts a step moves to another place: the rows' column, the figure's buttons. */
	bool HasFocusInMovedParts() const;
	/** The name of the stage's own control that holds the keyboard; empty for none. */
	FString GetFocusedName() const;
	void Tick(float DeltaSeconds);
	/** The look the kit does not carry by itself: its scroll bars, and Rows' own. Again after a theme change. */
	void ApplyTheme(UScrollBox& Rows);

private:
	void PaintPanelEdges();
	USizeBox* BuildPanel(UOverlay& Frame, const TCHAR* Stem, bool bLeft);
	void BuildSkillFacts(UVerticalBox& Stack);
	void BuildBottom(UOverlay& Frame);
	/** The name as a field to type in, or as the summary's title, which is one too. bAgain: the theme changed. */
	void StyleName(bool bAgain);
	void ShowFacts(UVerticalBox& Box, TArray<TObjectPtr<UHorizontalBox>>& Lines,
		const TArray<FAcCharacterCreateFact>& Facts);
	UScrollBox* AddScroll(UVerticalBox& Column, FName Name, UWidget& Content);

	UPROPERTY(Transient) TObjectPtr<UWidgetTree> Tree = nullptr;
	UPROPERTY(Transient) TObjectPtr<UOverlay> Layer = nullptr;
	/** The darkening at the edges, under Layer: it stays while the interface changes over. */
	UPROPERTY(Transient) TObjectPtr<UOverlay> Shade = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> StepsColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateRail> Rail = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> LeftPanel = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> RightPanel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> LeftBorder = nullptr;
	/** Over the panel the pad is not in. */
	UPROPERTY(Transient) TObjectPtr<UBorder> LeftVeil = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> RightVeil = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> LeftTrigger = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> RightTrigger = nullptr;
	/** The right panel itself, over the gear's own and the skills'. */
	UPROPERTY(Transient) TObjectPtr<USizeBox> RightFrame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> RightBorder = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateGear> Gear = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> LeftColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> RightColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> LeftHeading = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> RightHeading = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LeftTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> RightTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> Genders = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcPadRow> GenderRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ChoiceScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> HeritageBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ProfessionBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> TownBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateChoices> Heritages = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateChoices> Professions = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateChoices> Towns = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LeftLore = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> RightLoreScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> RightLore = nullptr;
	/** The screen's credits and rows, in whichever of the two panels the step puts them. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> RowsColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ClothingScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ClothingBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateSkills> Skills = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> SkillWordsScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> SkillFactsPanel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> SkillFactsScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> SkillFactsBox = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UHorizontalBox>> SkillFactLines;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> EverybodysHeading = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> EverybodysSkills = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> MapHolder = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateUnspent> Unspent = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterScreenLoading> Loading = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> LeftActions = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> LeftActionRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> RightActions = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Back = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Next = nullptr;
	/** The buttons that take the one primary place in turn, lit from within. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiButton>> Primaries;
	/** Create, in Next's place on the last step. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> SubmitHolder = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> CentreBox = nullptr;
	/** The plate with the view's controls, as tall as the actions where it stands between them. */
	UPROPERTY(Transient) TObjectPtr<USizeBox> ViewBarRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CentreColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScaleBox> ControlsFit = nullptr;
	/** The figure's view buttons with the status, and the places they have: over the name, and on the summary under its words. */
	UPROPERTY(Transient) TObjectPtr<UBorder> ViewBar = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ViewBarAbove = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ViewBarBelow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatusText = nullptr;
	/** The screen's name field, its box, the line it stands on where it is the summary's title, and the words under it. */
	UPROPERTY(Transient) TObjectPtr<UEditableTextBox> NameField = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> NameFrame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> NameRule = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> NamePencil = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> NameShade = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> WhoText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> KnownText = nullptr;

	FAcCharacterScreenPresence Presence;
	float EdgesShown = 1.0f;
	/** The columns' own, which also follow a step's arrival; negative when the layer's last pass went over them. */
	float ColumnEdgesShown = 1.0f;
	EAcCharacterCreateStep Step = EAcCharacterCreateStep::Heritage;
	/** The steps shown since the creator opened, a bit each. */
	uint32 SeenSteps = 0;
	/** 0 to 1: the panels' arrival since the step changed. */
	float Change = 1.0f;
	/** ShowPadPanels' last, and the panel in use then. */
	bool bPadPanels = false;
	int32 PadPanel = 0;
	float FigureFraction = 0.5f;
	float WantedFigureFraction = 0.5f;
	float MapEdge = 300.0f;
	FVector2D FittedView = FVector2D::ZeroVector;
	float FittedSteps = -1.0f;
	float FittedPanelWidth = 0.0f;
	float FittedControls = -1.0f;
	EAcCharacterCreateStep FittedStep = EAcCharacterCreateStep::Summary;
	float FittedTowns = 0.0f;
	bool bFittedRight = false;
	bool bNameIsTitle = false;
	/** A title with nothing around it. */
	bool bNameIsBare = false;
	bool bNameIsFocused = false;
	bool bNameIsHovered = false;
	float NameHintSide = 0.0f;
	int32 NameSize = 0;
	/** The room a title name has, from the last Fit. */
	float NameRoom = 0.0f;
	/** The height the right side has, from the last Fit. */
	float RightRoom = 0.0f;
};
