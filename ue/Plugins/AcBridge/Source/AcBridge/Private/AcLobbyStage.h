#pragma once

#include "AcLobbyStatus.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcLobbyStage.generated.h"

class UAcProjectLinks;
class UBorder;
class UHorizontalBox;
class UOverlay;
class USizeBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetTree;

/** What the server list leaves the view for. */
enum class EAcLobbyStageLook : uint8
{
	/** The place alone, the game's name over it: nobody was played here yet. */
	Place,
	/** The character last played stands in it. */
	Character,
};

/**
 * The server list over the last character's place (#9476), laid out as character select is so that going on to it moves
 * little: the saved servers in the panel where the characters will be, the chosen server's name over Play where the
 * character's name and Enter World will be, the quiet things at the bottom left. The other pages take one panel over
 * the darkened place. It lays out and animates; UAcLobbyScreen owns every control and puts them in the containers here.
 */
UCLASS()
class UAcLobbyStage final : public UObject
{
	GENERATED_BODY()

public:
	void Build(UWidgetTree& InTree, UOverlay& Frame);

	UVerticalBox& GetTabsSlot() const { return *TabsSlot; }
	/** Over the place when nobody stands in it: the emblem, then what is added here. */
	UVerticalBox& GetTitleColumn() const { return *TitleColumn; }
	UVerticalBox& GetListColumn() const { return *ListColumn; }
	UVerticalBox& GetCentreColumn() const { return *CentreColumn; }
	UVerticalBox& GetUtilityColumn() const { return *UtilityColumn; }
	/** The panel the pages other than Play share. */
	UBorder& GetPagesPanel() const { return *PagesPanel; }
	/** Puts the server's own line and the status block in one place in Column; the caller keeps their words and colours. */
	void PlaceLine(UVerticalBox& Column, UTextBlock& InServer, UWidget& InStatusBlock, UTextBlock& InStatusHeadline);
	/** The status again under the pages' panel, where the centre column does not show. */
	UTextBlock& GetPagesStatus() const { return *PagesStatus; }

	/** Unset while it is not known who was played last: neither title shows yet. */
	void SetLook(TOptional<EAcLobbyStageLook> InLook) { Look = InLook; }
	/** Play's parts, or the panel of another page. bHasServers: there is a list to show. */
	void ShowPlay(bool bPlay, bool bHasServers);
	/** What the lobby has to say, shown in the server line's place; quiet news gives way to that line after a while. */
	void PresentStatus(const FAcLobbyStatusMessage& InStatus, bool bInQuiet);
	/** Available width of the centre column in layout units (for status line measurement). */
	float GetCentreWidth() const { return CentreWidth; }
	/** Height cap for a long scrolling status panel so it never pushes the server name over the figure. */
	float GetStatusScrollMaxHeight() const { return StatusScrollMaxHeight; }
	/** Current visible opacity of the status block (0 to 1). */
	float GetStatusOpacity() const;
	/** How much of the plain dark stage covers the scene, 0 to 1. */
	void SetGround(float Opacity);
	/** How far a place has come up behind the large title, 0 to 1: a soft shade under the title comes with it. */
	void SetPlaceShare(float Share);
	void Fit(const FVector2D& ViewSize);
	void Tick(float DeltaSeconds);
	/** Fades the whole of it out; true once it is gone. */
	bool TickLeaving(float DeltaSeconds);
	/** 1, down to 0 as it leaves. */
	float GetPresence() const;

	/** ScreenPosition is on the servers' panel, another page's, or the status where it has a panel of its own. */
	bool IsOverPanels(const FVector2D& ScreenPosition, bool bStatusHasPanel) const;
	float GetFigureFraction() const { return FigureFraction; }
	float GetHeadCover() const;
	float GetFootCover() const { return FootCover; }

private:
	void PlaceParts(const FVector2D& ViewSize);
	friend struct FAcLobbySceneTestAccess;

	void BuildCorner();
	void PaintCorner();

	UPROPERTY(Transient) TObjectPtr<UWidgetTree> Tree = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> DarkStage = nullptr;
	/** The shade under the large title. */
	UPROPERTY(Transient) TObjectPtr<UWidget> TitleBack = nullptr;
	UPROPERTY(Transient) TObjectPtr<UOverlay> Layer = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> Dim = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> TabsSlot = nullptr;
	/** The game's name, small, at the top left. */
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> Corner = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CornerWords = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CornerKicker = nullptr;
	/** The game's name, large, over the place. */
	UPROPERTY(Transient) TObjectPtr<UWidget> Title = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> TitleWidth = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> TitleColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> ListBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ListColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> CentreBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> CentreFit = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CentreColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ServerLine = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> StatusBlock = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatusLine = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> UtilityColumn = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PagesBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> PagesPanel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PagesStatus = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BuildStamp = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcProjectLinks> Links = nullptr;

	TOptional<EAcLobbyStageLook> Look;
	FAcLobbyStatusMessage Status;
	bool bStatusQuiet = false;
	bool bPlayShown = true;
	/** The tabs leave the corner room for at least the emblem. */
	bool bCornerFits = true;
	/** 0 to 1: the stage's arrival, Play's parts' since they came back, and how far the place is dimmed for a page. */
	float Arrival = 0.0f;
	bool bFitted = false;
	float PlayArrival = 1.0f;
	float PageShade = 0.0f;
	float TitleLight = 0.0f;
	float CornerLight = 0.0f;
	float StatusLight = 0.0f;
	float StatusAge = 0.0f;
	float Leaving = 0.0f;
	FVector2D FittedView = FVector2D::ZeroVector;
	float CentreWidth = 480.0f;
	float StatusScrollMaxHeight = 200.0f;
	float FigureFraction = 0.4f;
	float FootCover = 0.3f;
};
