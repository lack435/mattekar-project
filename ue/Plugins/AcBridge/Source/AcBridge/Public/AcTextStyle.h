#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Fonts/SlateFontInfo.h"

class UBorder;
class UButton;
class UEditableTextBox;
class UProgressBar;
class UTextBlock;
class UWidget;
class UWidgetTree;
struct FAcUiResolvedTheme;

/**
 * Pre-world chrome (ADR 0020 presentation).
 *
 * One place to decide what the character screens look like, so the screen itself stays
 * about behaviour. Mattekar's own palette and wordmark carry the branding (ADR 0007);
 * the retail-derived art the screens present comes from FAcPreWorldArt.
 *
 * Typography: each text role draws from one of the theme's three faces (AcUiTheme.h
 * `face`): the display face (IM Fell English SC) for titles, tabs, and shell headings, the
 * prose face (EB Garamond) for lore and names, and the functional face (Fira Sans, or Roboto
 * by theme) for everything else. See AcUiThemeFonts.h for how a face becomes a font.
 *
 * Every colour below resolves through the UI theme (AcUiTheme.h,
 * Content/Mattekar/UI/Theme/theme.json), in the variant the player's High Contrast setting
 * selects; the functions are shorthand for its tokens.
 */
namespace AcTextStyle
{
	/** Deep ink the whole surface sits on. Opaque: for screens with no world behind. */
	ACBRIDGE_API FLinearColor Backdrop();
	/**
	 * The backdrop hue at low alpha, for surfaces overlaid on a live world. Mattekar
	 * does not pause for its menus, so an in-world panel must never hide an approaching
	 * threat -- this dims for legibility without occluding.
	 */
	ACBRIDGE_API FLinearColor Scrim();
	/** Recessed fill one step darker than Panel, for rows, wells, and badge backdrops. */
	ACBRIDGE_API FLinearColor PanelInset();
	/** Dark red panel fill for destructive areas and unavailable slots. */
	ACBRIDGE_API FLinearColor PanelDanger();
	/** Dark green panel fill for affirmative action buttons (loot all, confirm). */
	ACBRIDGE_API FLinearColor PanelPositive();
	/** Panel fill for framed content areas. */
	ACBRIDGE_API FLinearColor Panel();
	/** Panel fill one step lighter, for nested content (lore, map). */
	ACBRIDGE_API FLinearColor PanelRaised();
	/** Horn gold used for titles, rules, and selection edges. */
	ACBRIDGE_API FLinearColor Accent();
	/** Deep saturated gold for active/selected emphasis (active tab, equipped slot). */
	ACBRIDGE_API FLinearColor AccentStrong();
	/**
	 * Plate behind an active small tab or a featured action: a horn brown in the normal
	 * variant, a bronze 3:1 against the panel in high contrast (never the selection plate).
	 */
	ACBRIDGE_API FLinearColor AccentPlate();
	/** Body text. */
	ACBRIDGE_API FLinearColor Text();
	/** Secondary/annotation text. */
	ACBRIDGE_API FLinearColor TextMuted();
	/** Lore prose body -- softer than Text, generous line height. */
	ACBRIDGE_API FLinearColor Lore();
	/** Warning and destructive-action text (orange, saturated in high contrast too). */
	ACBRIDGE_API FLinearColor Warning();
	/** Affirmative status: available, gained, in range (green). */
	ACBRIDGE_API FLinearColor Positive();
	/** Adverse status: danger, loss, out of range (red, saturated in high contrast too). */
	ACBRIDGE_API FLinearColor Negative();
	/** Informational status and cool highlights (light blue). */
	ACBRIDGE_API FLinearColor Info();
	/**
	 * Plate behind a selected row or active tab (a kit list row adds its edge): a dark
	 * horn in the normal variant, a mid-dark amber about 2:1 above the panel in high
	 * contrast, its 2 px selectionEdge carrying the 3:1.
	 */
	ACBRIDGE_API FLinearColor Selection();
	/** Vital bar fill: health (red). */
	ACBRIDGE_API FLinearColor VitalHealth();
	/** Vital bar fill: stamina (gold). */
	ACBRIDGE_API FLinearColor VitalStamina();
	/** Vital bar fill: mana (blue). */
	ACBRIDGE_API FLinearColor VitalMana();

	/**
	 * A semantic palette entry, for widgets that keep a colour on a brush or bar the
	 * text-remap path cannot reach. Register the widget (RegisterFill / RegisterBrushColor)
	 * and RefreshPresentation repaints it from its role, so high-contrast reaches every
	 * surface by construction rather than by remembering to rebuild it.
	 */
	enum class EAcPaletteRole : uint8
	{
		Backdrop,
		PanelInset,
		PanelDanger,
		PanelPositive,
		Panel,
		PanelRaised,
		Accent,
		AccentStrong,
		AccentPlate,
		Text,
		TextMuted,
		Lore,
		Warning,
		Positive,
		Negative,
		Info,
		Selection,
		VitalHealth,
		VitalStamina,
		VitalMana,
		/** The action bar's attack-power track (meter.powerTrack). */
		PowerTrack,
		/** A vellum page and what is on it (the theme's document group; UAcUiPage). */
		DocumentGround,
		DocumentInk,
		DocumentInkMuted,
		DocumentRule,
		DocumentLink,
		/**
		 * #8689: a window's own page (UAcUiPage on EAcUiSurface::Sheet: the Journal's, the Book's). The document
		 * group's vellum and ink, but under ACUI the window's dark inset and its text (IsSheetOnWindowGround).
		 */
		SheetGround,
		SheetInk,
		SheetInkMuted,
		SheetRule,
	};

	/**
	 * #8689: a window's own page (EAcUiSurface::Sheet, the Sheet roles) stands on the window's dark inset in place of
	 * vellum: under ACUI only (gvbz standards/windows/quests.md), never under Mattekar or Classic.
	 */
	ACBRIDGE_API bool IsSheetOnWindowGround();

	/** A role's colour in the given contrast variant of the current theme. */
	ACBRIDGE_API FLinearColor PaletteColor(EAcPaletteRole Role, bool bHighContrast);
	/** The current high-contrast-resolved colour for a role. */
	ACBRIDGE_API FLinearColor Color(EAcPaletteRole Role);
	/** As Color(Role), but with the caller's alpha (alpha is per-site intent, not drift). */
	ACBRIDGE_API FLinearColor Color(EAcPaletteRole Role, float Alpha);

	enum class EAcTextRole : uint8
	{
		/** Screen title. */
		Title,
		/** Mattekar wordmark. */
		Brand,
		/** Section heading inside a panel. */
		Heading,
		/**
		 * An authoritative identity the user may have to reproduce exactly, above
		 * all a character name. Never set in the caps display face: the delete
		 * guard requires the exact name, so the screen must not alter its case.
		 */
		Identity,
		/** Ordinary body copy. */
		Body,
		/** Lore prose -- generous line height, wraps. */
		Lore,
		/** Annotations, capacity, status detail. */
		Caption,
		/** Control labels on buttons. */
		Button,
		/**
		 * A small emphasised count or marker stamped onto another element -- stack
		 * quantities, slot numbers, panel handles. Caption is the shell's quiet
		 * annotation; a badge is the opposite, and the HUD is full of them.
		 */
		Badge,
		/**
		 * A window's own fixed title (never a runtime name): the display face on every
		 * surface, the HUD included.
		 */
		WindowTitle,
		/** A tab label in a window's tab strip: the display face. */
		Tab,
		/** Chat log rows: always the chat face (sans-serif even when the theme's functional face is serif). */
		Chat,
	};

	/**
	 * Which surface the text belongs to. Role carries the meaning (weight, typeface,
	 * tracking); surface carries the scale it is read at. A HUD panel is read against
	 * the world at arm's length and has to stay out of the way; a full-screen shell can
	 * breathe. Keeping them apart is what lets settings type be tuned without dragging
	 * the HUD or the character screens with it.
	 */
	enum class EAcTextSurface : uint8
	{
		/** Pre-world character screens. */
		Shell,
		/** The in-world system menu and settings panel. */
		Settings,
		/** In-world HUD panels: vitals, radar, chat, target, inventory, sheet. */
		Hud,
	};

	/**
	 * Font for a role on a surface, at the given point size (0 = the surface's default
	 * size for that role). Always routed through here rather than
	 * FCoreStyle::GetDefaultFontStyle, so that the player's Text Scale and the theme's faces
	 * reach every surface by construction instead of by remembering. The size stays a float
	 * after Text Scale and the functional face's sizeScale; a display-face role whose size
	 * after Text Scale is below 12 is set in the functional face.
	 */
	ACBRIDGE_API FSlateFontInfo Font(
		EAcTextRole Role, EAcTextSurface Surface, int32 Size = 0);
	/** Shell-surface font; the pre-world and settings default. */
	ACBRIDGE_API FSlateFontInfo Font(EAcTextRole Role, int32 Size = 0);

	/**
	 * Apply the current theme's drop shadow for Role on Surface (1,1 dark shadow when enabled by the
	 * theme's `text` group, cleared otherwise). Shell never adds a theme shadow.
	 */
	ACBRIDGE_API void ApplyTextShadow(
		UTextBlock* Block, EAcTextRole Role, EAcTextSurface Surface = EAcTextSurface::Hud);

	/**
	 * #8689: vertical nudge (layout units, +Y down) that centres Quattrocento's 0.66 em capital
	 * height inside a single-line box Slate centred on the font's full ascender+descender line box
	 * (ACUI standards/03_text.md:32, guide/05_text.md:21-27). Zero when the active theme is not
	 * set in Quattrocento, so Mattekar and Classic are completely unchanged.
	 */
	ACBRIDGE_API float CapHeightOffsetY(const FSlateFontInfo& Font);

	/**
	 * Adopt a text block the caller constructed itself, so a later Text Scale or
	 * contrast change repaints it. MakeText does this for you; HUD panels that build
	 * their own blocks call this instead.
	 */
	ACBRIDGE_API void RegisterText(
		UTextBlock* Block, EAcTextRole Role, EAcTextSurface Surface, int32 Size = 0);

	/**
	 * As RegisterText, for controls that carry a font but are not text blocks --
	 * editable text. Setting their font once at construction makes them
	 * scale-aware only until the player changes the setting, which is the moment that
	 * matters; registering keeps them in step with everything else. A text block registered
	 * here gets its font kept in step and nothing else: pair it with RegisterTextColor, so
	 * its colour follows a role rather than the legacy colour match (a vellum page's words).
	 */
	ACBRIDGE_API void RegisterControlFont(
		UWidget* Control, EAcTextRole Role, EAcTextSurface Surface, int32 Size = 0);

	/** Construct a styled text block on the given surface. */
	ACBRIDGE_API UTextBlock* MakeText(
		UWidgetTree* Tree, FName Name, const FText& InText, EAcTextRole Role,
		EAcTextSurface Surface, int32 Size = 0);
	/** Construct a styled text block on the Shell surface (the pre-world default). */
	ACBRIDGE_API UTextBlock* MakeText(
		UWidgetTree* Tree, FName Name, const FText& InText, EAcTextRole Role,
		int32 Size = 0);

	/**
	 * Framed panel: gold-hairline border over a panel fill. Returns the border, whose
	 * content the caller sets. Class: a UBorder subclass to make (UAcUiSkinPanel for a
	 * card a skin dresses as a window).
	 */
	ACBRIDGE_API UBorder* MakePanel(
		UWidgetTree* Tree, FName Name, const FLinearColor& Fill,
		const FMargin& Padding, UClass* Class = nullptr);

	/**
	 * A box that stands over open windows and waits on the player (the server's question, an invitation): the
	 * confirmation's raised plate and full accent edge, so its bounds show over a window's panel fill. A
	 * UAcUiSkinPanel, so a skin with window art draws its frame instead. Repainted on every presentation refresh.
	 */
	ACBRIDGE_API UBorder* MakeFloatingPanel(UWidgetTree* Tree, FName Name, const FMargin& Padding);

	/**
	 * A one-pixel horizontal accent rule. Class: a UBorder subclass to make (UAcUiSkinBorder for a rule a skin draws
	 * as its own piece).
	 */
	ACBRIDGE_API UBorder* MakeRule(UWidgetTree* Tree, FName Name, UClass* Class = nullptr);

	/** The pre-world's scale-and-tint focus cue, for a focusable button with no plate edge (a town marker). */
	ACBRIDGE_API void ApplyFocus(UButton* Button, bool bFocused);

	/** Apply the shared field styling to a text entry box. */
	ACBRIDGE_API void StyleTextBox(UEditableTextBox* Box);

	/** Register a full-surface backdrop for live high-contrast refresh. */
	ACBRIDGE_API void RegisterBackdrop(UBorder* Border);

	/** As RegisterBackdrop, but repainted with Scrim() instead of Backdrop(). */
	ACBRIDGE_API void RegisterScrim(UBorder* Border);

	/**
	 * Register a progress-bar fill so a live high-contrast toggle repaints it. Applies the
	 * role colour immediately and again on every RefreshPresentation.
	 */
	ACBRIDGE_API void RegisterFill(UProgressBar* Bar, EAcPaletteRole Role, float Alpha = 1.0f);

	/**
	 * Register a border whose flat brush colour tracks a palette role (SetBrushColor), so a
	 * live high-contrast toggle repaints it. Alpha is preserved as the caller's intent.
	 */
	ACBRIDGE_API void RegisterBrushColor(UBorder* Border, EAcPaletteRole Role, float Alpha = 1.0f);

	/**
	 * Register a button whose background tint (SetBackgroundColor) tracks a FIXED palette role,
	 * so a live high-contrast toggle repaints it. For buttons whose role changes with runtime
	 * state (an active-vs-idle tab), drive them from OnPresentationRefresh instead.
	 */
	ACBRIDGE_API void RegisterButtonBackground(UButton* Button, EAcPaletteRole Role, float Alpha = 1.0f);
	/**
	 * Register a text block whose colour is a palette role, so a contrast toggle or a theme
	 * reload repaints it from the role. Prefer this in new code: a RegisterText/MakeText block
	 * keeps the role it was painted in (#8845), but one its caller recoloured since is matched
	 * by its RGB against the previous theme snapshot, which cannot tell two roles apart that
	 * share a colour (ACUI high contrast's text and accentStrong). Applies the colour at once;
	 * the given alpha is kept across refreshes.
	 * The role is sticky: every refresh repaints the block with it, undoing a later direct
	 * SetColorAndOpacity. For a colour that follows runtime state (an error turning a line
	 * Negative), either call this again on each change (the newest registration wins) or
	 * paint it from OnPresentationRefresh instead, which fires after this pass.
	 */
	ACBRIDGE_API void RegisterTextColor(UTextBlock* Block, EAcPaletteRole Role, float Alpha = 1.0f);
	/**
	 * Fired at the end of RefreshPresentation. HUD panels whose colours depend on runtime
	 * state (a burden bar's danger tint, an active tab's plate) paint through direct setters
	 * the registries cannot reach, and they only repaint on their own model changes -- so a
	 * live high-contrast toggle would leave them on the old theme. They bind their existing
	 * repaint here (AddWeakLambda, so it self-invalidates with the widget) to follow a toggle.
	 */
	DECLARE_MULTICAST_DELEGATE(FAcPresentationRefreshDelegate);
	ACBRIDGE_API FAcPresentationRefreshDelegate& OnPresentationRefresh();

	/** Reapply text scale and palette to every live Mattekar-styled widget. */
	ACBRIDGE_API void RefreshPresentation(float PreviousTextScale, bool bPreviousHighContrast);
	/**
	 * As above after the theme itself changed (AcUiTheme::Apply): legacy text colours are
	 * matched against PreviousTheme, the snapshot they were painted from.
	 */
	ACBRIDGE_API void RefreshPresentation(const TSharedRef<const FAcUiResolvedTheme>& PreviousTheme,
		bool bPreviousHighContrast);
	/**
	 * A pre-world roster row: the kit's selectable list-row plate (ADR 0046 P3-29), selected or not.
	 * An unavailable row keeps its plate; the row is disabled and Slate's disabled effect dims it.
	 */
	ACBRIDGE_API void StyleRosterRow(
		UButton* Button, bool bSelected, bool bUnavailable);
	/**
	 * The pre-world's shell focus cue for a roster row (StyleRosterRow): while
	 * it holds the keyboard it draws the shell focus edge (AcUiKitStyle::ApplyShellFocusEdge) over its
	 * plate, and keeps it through a presentation refresh. BindShellFocus binds the button's own
	 * OnReceivedFocus and OnLostFocus (single-cast: the pre-world owns them on these buttons).
	 */
	ACBRIDGE_API void BindShellFocus(UButton* Button);
	ACBRIDGE_API void SetShellFocus(UButton* Button, bool bFocused);
}
