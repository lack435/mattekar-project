#pragma once

#include "AcTextStyle.h"
#include "Components/Border.h"

#include "AcUiPage.generated.h"

class UTextBlock;
class UWidget;
class UWidgetTree;

/**
 * ADR 0046 P3 kit: a vellum page, the one light surface in a dark interface (ADR 0046 section 3):
 * journal pages, contract text, and the documents that follow them. It paints its ground
 * (document.ground) in a 1 px document.rule edge and pads what it holds (one child, as a border).
 *
 * Everything on it paints from the theme's document group, never from the HUD's colours. Kit
 * fields, text areas, steppers and state blocks on it take SetSurface(Vellum). Its own words are
 * made with MakeText, which paints them by role (document.ink or document.inkMuted) through
 * AcTextStyle's role registry: a contrast toggle or a theme reload repaints them from that role,
 * never by matching the colour they were painted in. MakeRule draws a hairline across it between
 * its parts. Plated kit buttons read on it as they do on a panel; keep Ghost and Icon buttons,
 * which have no plate at rest, off it.
 *
 * The page passes the pointer through to its window (what it holds takes its own clicks).
 * Repaints itself on a High Contrast, Text Scale or theme change. Stable (ADR 0046 Contracts: its
 * reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Page (Mattekar)"))
class ACBRIDGE_API UAcUiPage : public UBorder
{
	GENERATED_BODY()

public:
	UAcUiPage(const FObjectInitializer& ObjectInitializer);

	/** The Lore role's open line spacing (MakeText), for measuring prose laid out elsewhere. */
	static constexpr float ProseLineHeightPercentage = 1.25f;

	/**
	 * Words on a page: Role's font on Surface (Text Scale included; a window's page is on the HUD
	 * surface, the pre-world's on the Shell), in ink or, bMuted, in muted ink (captions, units),
	 * wrapped unless bWrap is false. The Lore role sets prose with open line spacing; on the HUD a
	 * step larger than the HUD's own size (the prose face sets small), elsewhere at the surface's.
	 */
	static UTextBlock* MakeText(UWidgetTree& Tree, FName Name, const FText& Text,
		AcTextStyle::EAcTextRole Role = AcTextStyle::EAcTextRole::Body, bool bMuted = false, bool bWrap = true,
		AcTextStyle::EAcTextSurface Surface = AcTextStyle::EAcTextSurface::Hud);

	/** A 1 px rule across a page (document.rule), between its parts. */
	static UWidget* MakeRule(UWidgetTree& Tree, FName Name);

	//~ UWidget
	virtual void SynchronizeProperties() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Paint the ground and its edge from the current theme and contrast. */
	void ApplyTheme();

	FDelegateHandle PresentationRefreshHandle;
};
