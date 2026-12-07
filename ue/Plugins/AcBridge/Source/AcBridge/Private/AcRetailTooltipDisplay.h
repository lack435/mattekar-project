#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Styling/SlateBrush.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FSlateWindowElementList;
class IAcOriginalViewRetailWindow;
class UAcRetailUiDomain;
class UWidget;
struct FGeometry;

/**
 * Retail's tooltip display (UIElementManager::CheckTooltip and StartTooltip; re/wire/ui-tooltips.md) for a widget that
 * draws a retail window: the tooltip shows once the pointer has rested HoverDelay (0.25 s unless the element sets its
 * own), stays 10 s, follows the pointer at (+32, +32) screen pixels kept inside the viewport and takes no input; it goes
 * when the pointer leaves its owner, and a press or a drag puts it away until the pointer next moves. The owner calls
 * TrackPointer on each move, Update each frame and Paint from its own NativePaint; each repaints the owner as needed. A
 * widget on Original View's retail UI host hands its tooltip to the host (UAcRetailUiDomain::ShowTooltip), which draws
 * it over every hosted window; elsewhere Paint draws it over the widget.
 */
class FAcRetailTooltipDisplay final
{
public:
	/** The tooltip manager's rest before a tooltip shows and how long it stays, in seconds. */
	static constexpr double DefaultHoverDelay = 0.25;
	static constexpr double VisibleDuration = 10.0;
	/** Where the tooltip's corner goes from the pointer, in screen pixels. */
	static constexpr double PointerOffset = 32.0;

	/** The pointer over Widget at a screen point; while nothing shows, each move starts the rest again. */
	void TrackPointer(UWidget& Widget, const FVector2D& ScreenPosition, double Now);
	/** Hides the tooltip and forgets the pointer (it left, or a press or a drag began). */
	void Reset(UWidget& Widget);
	/**
	 * The tooltip the pointer is over: its owner (0 for none: nothing shows; a new owner starts the rest again), its text,
	 * the template window it shows in with the text element there (0: the one the template names), and its rest.
	 */
	void Update(UWidget& Widget, uint64 Owner, const FString& Text, IAcOriginalViewRetailWindow* Template,
		uint32 TextElementId, double HoverDelay, double Now);
	/** The tooltip under Window's pointer (re/wire/ui-tooltips.md); null shows none. */
	void UpdateFromWindow(UWidget& Widget, const IAcOriginalViewRetailWindow* Window, double Now);
	/** An item drag starts the destination's name immediately. An ordinary button press dismisses the name. */
	void UpdateWorld(UWidget& Widget, uint32 ObjectId, const FString& Name, IAcOriginalViewRetailWindow* Template,
		const FVector2D& ScreenPosition, bool bPointerPressed, bool bItemDrag, bool bPosed, double Now);
	void ResetWorld(UWidget& Widget);
	/**
	 * The template window for a tooltip (element RootKey of layout LayoutId) drawn from Window's art, made once and kept;
	 * null when it does not build.
	 */
	IAcOriginalViewRetailWindow* FindTemplate(const IAcOriginalViewRetailWindow& Window, uint32 LayoutId, uint32 RootKey);
	/** Hides the tooltip and forgets the kept templates (the window was replaced, maybe by one from other art). */
	void ClearTemplates(UWidget& Widget);
	/** Draws the shown tooltip over Widget at the pointer; the next free layer. */
	int32 Paint(const UWidget& Widget, const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements,
		int32 LayerId) const;

	bool IsShown() const { return bShown; }
	const FString& GetShownText() const { return ShownText; }

	/**
	 * Where a tooltip of Size goes for the pointer at Pointer: Offset past it, kept inside the viewport from
	 * ViewportMin to ViewportMax (a tooltip larger than the viewport keeps to its top-left corner). One space throughout.
	 */
	static FVector2D Place(const FVector2D& Pointer, const FVector2D& Size, const FVector2D& ViewportMin,
		const FVector2D& ViewportMax, double Offset);

private:
	void Show(UWidget& Widget, bool bShow);
	/** Hands the shown tooltip to the host the widget stands on (or takes it back), and repaints the widget. */
	void Publish(UWidget& Widget);

	TMap<TPair<uint32, uint32>, TSharedPtr<IAcOriginalViewRetailWindow>> Templates;
	TOptional<FVector2D> PointerPosition;
	TOptional<FVector2D> WorldPressedAt;
	uint64 HoveredOwner = 0;
	double HoverStarted = 0.0;
	/** The text and template the brush was drawn for. */
	FString ShownText;
	const IAcOriginalViewRetailWindow* ShownTemplate = nullptr;
	FSlateBrush Brush;
	bool bShown = false;
	/** The host drawing the tooltip for the widget; unset while the widget paints it itself. */
	TWeakObjectPtr<UAcRetailUiDomain> PublishedHost;
};
