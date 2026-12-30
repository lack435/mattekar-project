#pragma once

#include "AcCharacterScreenScrim.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "UObject/NameTypes.h"

class UAcUiButton;
class UBorder;
class UHorizontalBox;
class UOverlay;
class UPanelWidget;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetTree;

/**
 * What the character screens drawn over a scene share (#9476), select and create, so both read as one product: sizes
 * in layout units, the panel and its heading, text on the scene, the one primary action and the darkening behind text.
 * Everything else is the kit (ADR 0046).
 */
namespace AcCharacterScreenStyle
{
	/** The gap from the view's edges to anything on it. */
	inline constexpr float Margin = 40.0f;
	inline constexpr float SmallMargin = 24.0f;
	/** A side panel, and its padding. */
	inline constexpr float PanelWidth = 400.0f;
	inline constexpr float PanelMinimumWidth = 300.0f;
	inline constexpr float PanelPadding = 18.0f;
	/** Between groups, and between rows of one group. */
	inline constexpr float GroupGap = 14.0f;
	inline constexpr float RowGap = 6.0f;
	/** A tip or notice over the quiet actions. */
	inline constexpr float TipWidth = 340.0f;
	/** Between what stands over the figure and its highest hair, as a share of the view's height. */
	inline constexpr float HeadClear = 0.025f;
	/** The screen's one primary action. Its bottom sits on the margin. */
	inline constexpr float PrimaryWidth = 340.0f;
	inline constexpr float PrimaryHeight = 60.0f;
	inline constexpr int32 PrimaryLabelSize = 22;
	/** Text sizes, before the player's Text Scale. */
	inline constexpr int32 NameSize = 42;
	/** What is on its way, over the figure. */
	inline constexpr int32 LoadingSize = 30;
	inline constexpr int32 HeadingSize = 22;
	inline constexpr int32 RowNameSize = 19;
	inline constexpr int32 BodySize = 17;
	inline constexpr int32 CaptionSize = 14;
	/** The quiet facts of a row. */
	inline constexpr int32 RowFactSize = 13;
	/** A row's level, name and facts sit this far in. */
	inline constexpr float RowInset = 10.0f;
	/** How long the interface takes to come in, a changed line to settle, and the scene to show through. */
	inline constexpr float InterfaceFadeSeconds = 0.35f;
	inline constexpr float ChangeFadeSeconds = 0.18f;
	inline constexpr float SceneFadeSeconds = 0.7f;

	/** The game's own passage as these screens set it: names it writes all in capitals (The SHO) as names, one space
	 *  between sentences. */
	FString TidyWords(const FString& Passage);

	/** The margin for a view of this size, in layout units. */
	float MarginFor(const FVector2D& ViewSize);
	/** The build stamp's own margin from the view's foot, for that margin. */
	inline constexpr float StampFootFor(float Edge) { return Edge * 0.35f; }
	/** The side panel's width for a view of this size at the player's Text Scale. */
	float PanelWidthFor(const FVector2D& ViewSize);

	/** Where a screen with its list at the right and its quiet actions at the bottom left puts what is between them. */
	struct FColumns
	{
		float Edge = Margin;
		float PanelWidth = 0.0f;
		/** The middle of the name, the primary action and the figure over them, and the room they have. */
		float Centre = 0.0f;
		float CentreWidth = 0.0f;
		/** No room beside the quiet actions: the centre goes above them. */
		bool bLifted = false;
	};
	/** Select's and the server list's, so that going from one to the other moves nothing. Utilities: the quiet actions' size.
	 *  bPanel: with a panel on the right; else the middle of the view is the middle. */
	FColumns FindColumns(const FVector2D& ViewSize, const FVector2D& Utilities, bool bPanel = true);

	/** A dark panel the scene shows faintly through, in a quiet edge; solid in high contrast. The caller sets its content. */
	UBorder* MakePanel(UWidgetTree& Tree, FName Name);
	/** Apply the character-screen panel brush (dark translucent or solid High Contrast) to an existing border.
	 *  bInUse: the panel a gamepad is in, where there are two. */
	void PaintPanel(UBorder& Panel, bool bInUse = false);
	/** The panel's own ground, solid, in its shape: over a panel it makes it stand back by the border's opacity. */
	void PaintVeil(UBorder& Veil);
	/** Title on the left and Note, muted, on the right, over a thin rule. OutNote may be ignored for a fixed note. */
	UVerticalBox* MakeHeading(UWidgetTree& Tree, FName Name, const FText& Title, UTextBlock*& OutNote);
	/** Give text set straight on the scene the soft shadow it needs over bright ground. */
	void ShadeOverScene(UTextBlock& Text);
	/** Content over a soft pool of shade, for words set straight on the scene. Returns what to add. */
	UWidget* ShadeBehind(UWidgetTree& Tree, UWidget& Content, float Strength,
		EAcCharacterScreenEdge Shape = EAcCharacterScreenEdge::Around);
	/** The list's or panel's scroll: a slim dim gold thumb, and a soft fade where there is more. Again after a theme change. */
	void StyleScroll(UScrollBox& Scroll);
	/** Brings Widget into Scroll's view, clear of that fade where it has one. */
	void ScrollIntoView(UScrollBox& Scroll, UWidget& Widget, bool bAnimate = true);
	/**
	 * Button, in the primary action's size and label size, lit from within; bStill holds its glow (reduced motion; ask
	 * SetLuminous again when that changes). Returns the box to add.
	 */
	USizeBox* FramePrimary(UWidgetTree& Tree, UAcUiButton& Button);
	/** Opacity on Layer, a whole screen's. With nothing of it to show it stands outside the view: Slate draws a box's outline
	 *  at full strength whatever the opacity, and hiding the layer would drop the keyboard's focus. */
	void ShowLayer(UWidget& Layer, float Opacity);
	/** Fades the outlines of the buttons and level frames in Root with the opacity Share they are shown at, for the same
	 *  reason. InOutShown is the caller's: the share they have, 1 at first. True when it
	 *  set them. */
	bool FadeEdges(UWidget& Root, float& InOutShown, float Share);
	UAcCharacterScreenScrim* MakeScrim(UWidgetTree& Tree, FName Name, EAcCharacterScreenEdge Edge, float Strength);
	/** A layer of Frame, over all of it. */
	UOverlay* AddLayer(UWidgetTree& Tree, UOverlay& Frame, FName Name);
	/** A scrim of Height layout units along its edge of Shade. */
	UWidget* AddScrim(UWidgetTree& Tree, UOverlay& Shade, FName Name, EAcCharacterScreenEdge Edge, float Strength, float Height);
}
