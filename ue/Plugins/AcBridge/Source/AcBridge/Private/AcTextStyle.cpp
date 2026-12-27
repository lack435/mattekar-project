#include "AcTextStyle.h"

#include "AcCharacterScreenStyle.h"
#include "AcPreWorldRosterButton.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiTheme.h"
#include "AcUiThemeEvents.h"
#include "AcUiThemeFonts.h"
#include "AcBridgeLog.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinPanel.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "UObject/ObjectKey.h"

namespace
{
	using AcTextStyle::EAcTextRole;
	using AcTextStyle::EAcTextSurface;

	struct FStyledText
	{
		TWeakObjectPtr<UTextBlock> Widget;
		EAcTextRole Role = EAcTextRole::Body;
		EAcTextSurface Surface = EAcTextSurface::Shell;
		int32 Size = 0;
	};
	struct FStyledRosterButton
	{
		TWeakObjectPtr<UButton> Widget;
		bool bSelected = false;
		bool bUnavailable = false;
	};
	/** What a panel is repainted with: a panel fill (plain or raised) with a hairline, or MakeFloatingPanel's plate. */
	enum class EPanelLook : uint8
	{
		Plain,
		Raised,
		Floating
	};
	struct FStyledPanel
	{
		TWeakObjectPtr<UBorder> Widget;
		EPanelLook Look = EPanelLook::Plain;
	};

	using AcTextStyle::EAcPaletteRole;
	struct FStyledFill
	{
		TWeakObjectPtr<UProgressBar> Widget;
		EAcPaletteRole Role = EAcPaletteRole::Accent;
		float Alpha = 1.0f;
	};
	struct FStyledBrushColor
	{
		TWeakObjectPtr<UBorder> Widget;
		EAcPaletteRole Role = EAcPaletteRole::Panel;
		float Alpha = 1.0f;
	};
	struct FStyledButtonBg
	{
		TWeakObjectPtr<UButton> Widget;
		EAcPaletteRole Role = EAcPaletteRole::PanelRaised;
		float Alpha = 1.0f;
	};

	struct FStyledControlFont
	{
		TWeakObjectPtr<UWidget> Widget;
		EAcTextRole Role = EAcTextRole::Body;
		EAcTextSurface Surface = EAcTextSurface::Shell;
		int32 Size = 0;
	};

	TArray<FStyledText> StyledTexts;
	TArray<FStyledControlFont> StyledControlFonts;
	/** Registry sweep bookkeeping; see RegisterText. */
	constexpr int32 StyledTextPruneFloor = 256;
	int32 StyledTextPruneThreshold = StyledTextPruneFloor;
	TArray<FStyledRosterButton> StyledRosterButtons;
	/** Buttons that hold the keyboard now and draw the shell focus edge (SetShellFocus). */
	TSet<TWeakObjectPtr<UButton>> ShellFocusedButtons;
	TArray<FStyledPanel> StyledPanels;
	TArray<TWeakObjectPtr<UBorder>> StyledRules;
	TArray<TWeakObjectPtr<UBorder>> StyledBackdrops;
	TArray<TWeakObjectPtr<UBorder>> StyledScrims;
	TArray<TWeakObjectPtr<UEditableTextBox>> StyledTextBoxes;
	TArray<FStyledFill> StyledFills;
	TArray<FStyledBrushColor> StyledBrushColors;
	TArray<FStyledButtonBg> StyledButtonBgs;
	struct FStyledTextColor
	{
		TWeakObjectPtr<UTextBlock> Widget;
		EAcPaletteRole Role = EAcPaletteRole::Text;
		float Alpha = 1.0f;
	};
	TArray<FStyledTextColor> StyledTextColors;

	/**
	 * #8845: the palette role a legacy (MakeText/RegisterText) block was last painted in, and the colour painted,
	 * one per block. A refresh keeps the role while the block still shows that colour, so two roles that share an
	 * RGB in one theme (ACUI high contrast's text and accentStrong) cannot swap a block's role; only a block whose
	 * caller repainted it since falls back to matching its RGB.
	 */
	struct FTextPaletteIdentity
	{
		EAcPaletteRole Role = EAcPaletteRole::Text;
		FLinearColor Painted{FLinearColor::White};
	};
	TMap<TObjectKey<UTextBlock>, FTextPaletteIdentity> TextPaletteIdentities;

	void PruneTextPaletteIdentities()
	{
		for (auto It = TextPaletteIdentities.CreateIterator(); It; ++It)
		{
			if (!It->Key.ResolveObjectPtr())
			{
				It.RemoveCurrent();
			}
		}
	}

	bool SameRgb(const FLinearColor& First, const FLinearColor& Second)
	{
		return FMath::IsNearlyEqual(First.R, Second.R, 0.001f) && FMath::IsNearlyEqual(First.G, Second.G, 0.001f) &&
			FMath::IsNearlyEqual(First.B, Second.B, 0.001f);
	}
	/** Sweep bookkeeping for the role registries (fill, brush, button, text); see TrackRoleEntry. */
	constexpr int32 RolePruneFloor = 256;
	int32 StyledFillPruneThreshold = RolePruneFloor;
	int32 StyledBrushColorPruneThreshold = RolePruneFloor;
	int32 StyledButtonBgPruneThreshold = RolePruneFloor;
	int32 StyledTextColorPruneThreshold = RolePruneFloor;

	/**
	 * Append-never-scan registration for the fill/brush/button-background/text-colour registries,
	 * matching TrackText. These used to FindByPredicate over the whole array on every
	 * call, so a bulk widget rebuild was quadratic in everything ever registered --
	 * and the arrays were only ever compacted inside RefreshPresentation, which most
	 * sessions never trigger.
	 *
	 * Appending keeps last-write-wins: RefreshPresentation walks in order, so the
	 * newest entry for a widget is applied last, exactly as the old overwrite did.
	 * The sweep drops dead weak entries AND collapses live duplicates to the newest,
	 * because a pooled widget re-registers every time it is re-applied and the weak
	 * pointer stays valid the whole time.
	 */
	template <typename EntryType>
	void TrackRoleEntry(TArray<EntryType>& Registry, int32& PruneThreshold, EntryType&& Entry)
	{
		Registry.Add(MoveTemp(Entry));
		if (Registry.Num() < PruneThreshold)
		{
			return;
		}
		// Walk backwards marking the newest surviving entry per widget, then compact
		// forward. RemoveAtSwap would be wrong here: it moves an already-kept newer
		// entry earlier in the array and silently breaks the last-write-wins ordering
		// RefreshPresentation depends on.
		TSet<const void*> Seen;
		Seen.Reserve(Registry.Num());
		TBitArray<> Keep(false, Registry.Num());
		for (int32 Index = Registry.Num() - 1; Index >= 0; --Index)
		{
			const void* Key = Registry[Index].Widget.Get();
			if (Key == nullptr)
			{
				continue;
			}
			bool bAlreadySeen = false;
			Seen.Add(Key, &bAlreadySeen);
			Keep[Index] = !bAlreadySeen;
		}
		int32 Write = 0;
		for (int32 Read = 0; Read < Registry.Num(); ++Read)
		{
			if (Keep[Read])
			{
				if (Write != Read)
				{
					Registry[Write] = MoveTemp(Registry[Read]);
				}
				++Write;
			}
		}
		Registry.SetNum(Write, EAllowShrinking::No);
		PruneThreshold = FMath::Max(RolePruneFloor, Registry.Num() * 2);
	}

	/**
	 * The theme token behind each palette role (AcUiTheme.h). Indexed by the enum, so the
	 * order matches EAcPaletteRole; the defaults mirror test resolves every role through here.
	 */
	FName PaletteToken(EAcPaletteRole Role)
	{
		static const FName Tokens[] = {
			TEXT("color.backdrop"), TEXT("color.panelInset"), TEXT("color.panelDanger"),
			TEXT("color.panelPositive"), TEXT("color.panel"), TEXT("color.panelRaised"),
			TEXT("color.accent"), TEXT("color.accentStrong"), TEXT("color.accentPlate"),
			TEXT("color.text"), TEXT("color.textMuted"), TEXT("color.lore"), TEXT("color.warning"),
			TEXT("color.positive"), TEXT("color.negative"), TEXT("color.info"),
			TEXT("color.selection"), TEXT("meter.health"), TEXT("meter.stamina"), TEXT("meter.mana"),
			TEXT("meter.powerTrack"), TEXT("document.ground"), TEXT("document.ink"), TEXT("document.inkMuted"),
			TEXT("document.rule"), TEXT("document.link"),
			TEXT("document.ground"), TEXT("document.ink"), TEXT("document.inkMuted"), TEXT("document.rule"),
		};
		static_assert(static_cast<int32>(UE_ARRAY_COUNT(Tokens)) == static_cast<int32>(EAcPaletteRole::SheetRule) + 1,
			"one token per palette role");
		// A window's own page under ACUI: the window's inset and its text, as a field's (the book text area is input).
		static const FName WindowTokens[] = {
			TEXT("color.panelInset"), TEXT("color.text"), TEXT("color.textMuted"), TEXT("control.fieldEdge"),
		};
		const int32 SheetIndex = static_cast<int32>(Role) - static_cast<int32>(EAcPaletteRole::SheetGround);
		if (SheetIndex >= 0 && AcTextStyle::IsSheetOnWindowGround())
		{
			return WindowTokens[SheetIndex];
		}
		return Tokens[static_cast<int32>(Role)];
	}

	/** The text-capable palette roles, in the order a legacy block's RGB is matched to them. */
	const EAcPaletteRole TextRoles[] = {
		EAcPaletteRole::Accent, EAcPaletteRole::AccentStrong, EAcPaletteRole::Text,
		EAcPaletteRole::TextMuted, EAcPaletteRole::Lore, EAcPaletteRole::Warning,
		EAcPaletteRole::Positive, EAcPaletteRole::Negative, EAcPaletteRole::Info,
	};

	/** The snapshot WarnSharedTextColours last checked. */
	TWeakPtr<const FAcUiResolvedTheme> SharedTextColoursChecked;

	/**
	 * A legacy block (RegisterText/MakeText) keeps the role it was painted in (TextPaletteIdentities), but one its
	 * caller recoloured since is matched by RGB against the snapshot it was painted from, and two text roles sharing
	 * an RGB there cannot be told apart (its recorded role, else Text, else the first in match order wins). Say so,
	 * once per snapshot (both variants), not on every refresh.
	 */
	void WarnSharedTextColours(const TSharedRef<const FAcUiResolvedTheme>& Theme)
	{
		if (SharedTextColoursChecked.HasSameObject(&Theme.Get()))
		{
			return;
		}
		SharedTextColoursChecked = Theme;
		const int32 NumTextRoles = static_cast<int32>(UE_ARRAY_COUNT(TextRoles));
		for (const bool bHighContrast : {false, true})
		{
			for (int32 First = 0; First < NumTextRoles; ++First)
			{
				for (int32 Second = First + 1; Second < NumTextRoles; ++Second)
				{
					const FName FirstToken = PaletteToken(TextRoles[First]);
					const FName SecondToken = PaletteToken(TextRoles[Second]);
					if (Theme->Get(FirstToken, bHighContrast).Equals(Theme->Get(SecondToken, bHighContrast), 0.001f))
					{
						UE_LOG(LogAcUi, Warning, TEXT("Theme: text roles %s and %s share a colour (%s); "
							"a legacy text block its caller recoloured to it may repaint as the other (use RegisterTextColor)"),
							*FirstToken.ToString(), *SecondToken.ToString(),
							bHighContrast ? TEXT("highContrast") : TEXT("normal"));
					}
				}
			}
		}
	}

	bool IsHighContrast()
	{
		return AcUiPresentation::IsHighContrast();
	}

	/** A theme colour for the player's current contrast setting. */
	FLinearColor Themed(FName Token)
	{
		return AcUiTheme::Get().Get(Token, IsHighContrast());
	}

	using AcUiThemeFonts::ESlot;

	/**
	 * A role's font from the theme's faces. RobotoStyle names the weight entry the face is
	 * asked for ("Regular", "Medium", "Bold"); a face with one entry (IM Fell SC, EB Garamond)
	 * resolves its only entry whatever is asked, so hierarchy there comes from size, colour,
	 * and tracking.
	 */
	FSlateFontInfo MakeFont(float Size, const TCHAR* RobotoStyle, int32 LetterSpacing, ESlot Slot)
	{
		return AcUiThemeFonts::MakeFont(Slot, Size, FName(RobotoStyle), LetterSpacing);
	}

	const FAcUiThemeTextRole* FindThemeTextRole(const FAcUiThemeText& Text, EAcTextRole Role)
	{
		switch (Role)
		{
		case EAcTextRole::Title:       return &Text.Title;
		case EAcTextRole::Heading:     return &Text.Heading;
		case EAcTextRole::Body:        return &Text.Body;
		case EAcTextRole::Caption:     return &Text.Caption;
		case EAcTextRole::Button:      return &Text.Button;
		case EAcTextRole::Badge:       return &Text.Badge;
		case EAcTextRole::WindowTitle: return &Text.WindowTitle;
		case EAcTextRole::Tab:         return &Text.Tab;
		default:                       return nullptr;
		}
	}

	bool CanRoleCarryThemeShadow(EAcTextRole Role)
	{
		return Role == EAcTextRole::Title || Role == EAcTextRole::WindowTitle ||
			Role == EAcTextRole::Tab || Role == EAcTextRole::Button;
	}
}

namespace AcTextStyle
{
	bool IsSheetOnWindowGround()
	{
		return AcUiPresentation::GetUiStyle() == EAcUiStyle::Acui;
	}

	FLinearColor PaletteColor(EAcPaletteRole Role, bool bHighContrast)
	{
		return AcUiTheme::Get().Get(PaletteToken(Role), bHighContrast);
	}

	FLinearColor Backdrop() { return Color(EAcPaletteRole::Backdrop); }
	FLinearColor Scrim() { return Themed(TEXT("color.scrim")); }
	FLinearColor Panel() { return Color(EAcPaletteRole::Panel); }
	FLinearColor PanelRaised() { return Color(EAcPaletteRole::PanelRaised); }
	FLinearColor Accent() { return Color(EAcPaletteRole::Accent); }
	FLinearColor Text() { return Color(EAcPaletteRole::Text); }
	FLinearColor TextMuted() { return Color(EAcPaletteRole::TextMuted); }
	FLinearColor PanelInset() { return Color(EAcPaletteRole::PanelInset); }
	FLinearColor PanelDanger() { return Color(EAcPaletteRole::PanelDanger); }
	FLinearColor PanelPositive() { return Color(EAcPaletteRole::PanelPositive); }
	FLinearColor AccentStrong() { return Color(EAcPaletteRole::AccentStrong); }
	FLinearColor AccentPlate() { return Color(EAcPaletteRole::AccentPlate); }
	FLinearColor Lore() { return Color(EAcPaletteRole::Lore); }
	FLinearColor Warning() { return Color(EAcPaletteRole::Warning); }
	FLinearColor Positive() { return Color(EAcPaletteRole::Positive); }
	FLinearColor Negative() { return Color(EAcPaletteRole::Negative); }
	FLinearColor Info() { return Color(EAcPaletteRole::Info); }
	FLinearColor Selection() { return Color(EAcPaletteRole::Selection); }
	FLinearColor VitalHealth() { return Color(EAcPaletteRole::VitalHealth); }
	FLinearColor VitalStamina() { return Color(EAcPaletteRole::VitalStamina); }
	FLinearColor VitalMana() { return Color(EAcPaletteRole::VitalMana); }

	FLinearColor Color(EAcPaletteRole Role)
	{
		return PaletteColor(Role, IsHighContrast());
	}

	FLinearColor Color(EAcPaletteRole Role, float Alpha)
	{
		FLinearColor Result = Color(Role);
		Result.A = Alpha;
		return Result;
	}

	/**
	 * Per-surface point sizes. The three columns are read at three distances. Shell fills
	 * the screen at the character-select remove; the HUD sits over the world at arm's
	 * length and is deliberately the smallest. Settings is read at desk distance in a
	 * bounded windowed panel, so it lands between the two rather than borrowing Shell's
	 * full-screen scale -- borrowing it was #427's "console-scaled" symptom, where a
	 * 19-point heading and 16-point body were the main reason the panel needed so much
	 * room. The HUD column reproduces the HUD's previous hand-written sizes, so this table
	 * changes nothing there at Text Scale 1.0.
	 */
	struct FRoleSizes { int32 Shell; int32 Settings; int32 Hud; };

	FRoleSizes SizesForRole(EAcTextRole Role)
	{
		switch (Role)
		{
		case EAcTextRole::Title:    return {30, 20, 16};
		case EAcTextRole::Brand:    return {50, 26, 16};
		case EAcTextRole::Heading:  return {19, 15, 13};
		case EAcTextRole::Identity: return {20, 14, 12};
		case EAcTextRole::Lore:     return {17, 13, 11};
		case EAcTextRole::Caption:  return {14, 11,  9};
		case EAcTextRole::Button:   return {16, 13, 10};
		case EAcTextRole::Badge:    return {12, 11, 10};
		// Display-face roles: HUD sizes sit at or above the floor at Text Scale 1 (Tab at 13
		// rather than 12, which would sit exactly on it).
		case EAcTextRole::WindowTitle: return {20, 20, 16};
		case EAcTextRole::Tab:         return {16, 14, 13};
		case EAcTextRole::Chat:        return {16, 13, 12};
		case EAcTextRole::Body:
		default:                    return {16, 13, 11};
		}
	}

	int32 DefaultSize(EAcTextRole Role, EAcTextSurface Surface)
	{
		const FRoleSizes Sizes = SizesForRole(Role);
		switch (Surface)
		{
		case EAcTextSurface::Settings: return Sizes.Settings;
		case EAcTextSurface::Hud:      return Sizes.Hud;
		case EAcTextSurface::Shell:
		default:                       return Sizes.Shell;
		}
	}

	FSlateFontInfo Font(EAcTextRole Role, EAcTextSurface Surface, int32 Size)
	{
		const FAcUiThemeTextRole* Override = Surface != EAcTextSurface::Shell
			? FindThemeTextRole(AcUiTheme::Get().Refs.Text, Role) : nullptr;
		float Points = 0.0f;
		if (Size > 0)
		{
			Points = static_cast<float>(Size);
		}
		else if (Override && Override->Size > 0.0f)
		{
			Points = Override->Size;
		}
		else
		{
			Points = static_cast<float>(DefaultSize(Role, Surface));
		}
		// The display face is small caps, which is right for a fixed title and wrong over the
		// world: a HUD title is an arbitrary runtime name -- a creature, a player, a place --
		// and small caps would lose its real case. HUD titles and headings therefore stay on
		// the functional face; a window's own fixed title uses WindowTitle instead.
		const bool bWorldSurface = Surface == EAcTextSurface::Hud;
		const TCHAR* Weight = TEXT("Regular");
		int32 LetterSpacing = 0;
		ESlot Slot = ESlot::Functional;
		switch (Role)
		{
		// Tracking on the display face is tuned for IM Fell's small caps (about 0.44 x-height),
		// tighter than Cinzel's caps needed: about 40 for titles and 30 for headings.
		case EAcTextRole::Title:
			Weight = bWorldSurface ? TEXT("Bold") : TEXT("Regular");
			LetterSpacing = bWorldSurface ? 0 : 40;
			Slot = bWorldSurface ? ESlot::Functional : ESlot::Display;
			break;
		case EAcTextRole::Brand:
			Weight = TEXT("Regular");
			LetterSpacing = 130;
			Slot = ESlot::Display;
			break;
		case EAcTextRole::Heading:
			Weight = TEXT("Bold");
			LetterSpacing = bWorldSurface ? 0 : 30;
			Slot = bWorldSurface ? ESlot::Functional : ESlot::Display;
			break;
		case EAcTextRole::WindowTitle:
			Weight = TEXT("Regular");
			LetterSpacing = 40;
			Slot = ESlot::Display;
			break;
		case EAcTextRole::Tab:
			Weight = TEXT("Regular");
			LetterSpacing = 30;
			Slot = ESlot::Display;
			break;
		// Small caps would show the authoritative "+Re" as "+RE"; identities keep their
		// real case in the prose face.
		case EAcTextRole::Identity:
			Weight = TEXT("Regular");
			LetterSpacing = 10;
			Slot = ESlot::Prose;
			break;
		case EAcTextRole::Lore:
			Weight = TEXT("Regular");
			LetterSpacing = 0;
			Slot = ESlot::Prose;
			break;
		case EAcTextRole::Caption:
			Weight = TEXT("Regular");
			LetterSpacing = 20;
			Slot = ESlot::Functional;
			break;
		case EAcTextRole::Button:
			Weight = TEXT("Medium");
			LetterSpacing = 40;
			Slot = ESlot::Functional;
			break;
		// A badge is a stamped count or marker: bold, tight, and never on the display
		// face, whose small caps would mangle a quantity.
		case EAcTextRole::Badge:
			Weight = TEXT("Bold");
			LetterSpacing = 0;
			Slot = ESlot::Functional;
			break;
		case EAcTextRole::Chat:
			Weight = TEXT("Regular");
			LetterSpacing = 0;
			Slot = ESlot::Chat;
			break;
		case EAcTextRole::Body:
		default:
			Weight = TEXT("Regular");
			LetterSpacing = 0;
			Slot = ESlot::Functional;
			break;
		}
		if (Override)
		{
			if (!Override->Weight.IsEmpty())
			{
				Weight = *Override->Weight;
			}
			if (Override->LetterSpacing >= 0)
			{
				LetterSpacing = Override->LetterSpacing;
			}
		}
		return MakeFont(Points, Weight, LetterSpacing, Slot);
	}

	FSlateFontInfo Font(EAcTextRole Role, int32 Size)
	{
		return Font(Role, EAcTextSurface::Shell, Size);
	}

	void ApplyTextShadow(UTextBlock* Block, EAcTextRole Role, EAcTextSurface Surface)
	{
		if (!Block)
		{
			return;
		}
		const FAcUiThemeTextRole* Override = Surface != EAcTextSurface::Shell
			? FindThemeTextRole(AcUiTheme::Get().Refs.Text, Role) : nullptr;
		if (Override && Override->bShadow)
		{
			Block->SetShadowOffset(FVector2D(1.0f, 1.0f));
			Block->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
		}
		else
		{
			// Preserve UTextBlock's default (1, 1) shadow offset with transparent colour so themes without
			// drop shadows (Mattekar, Classic) keep exact UTextBlock desired-size parity.
			Block->SetShadowColorAndOpacity(FLinearColor::Transparent);
		}
	}

	float CapHeightOffsetY(const FSlateFontInfo& Font)
	{
		if (!AcUiTheme::Get().Refs.Face.Functional.Equals(TEXT("quattrocento"), ESearchCase::IgnoreCase))
		{
			return 0.0f;
		}
		// Quattrocento's capitals are 0.66 em high (ACUI standards/03_text.md:32); Slate sizes fonts at 96 DPI (4/3 px/pt).
		constexpr float CapHeightEm = 0.66f;
		constexpr float PointsToPixels = 96.0f / 72.0f;
		const float EmPx = FMath::Max(1.0f, Font.Size * PointsToPixels);
		const float CapHeight = CapHeightEm * EmPx;
		if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
		{
			const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			const float MaxHeight = static_cast<float>(Measure->GetMaxCharacterHeight(Font, 1.0f));
			// GetBaseline is the negative offset from the bottom of MaxHeight to the baseline (-descender).
			const float Baseline = static_cast<float>(Measure->GetBaseline(Font, 1.0f));
			if (MaxHeight > 0.0f)
			{
				const float BaselineFromTop = MaxHeight + Baseline;
				const float CapMid = BaselineFromTop - 0.5f * CapHeight;
				return 0.5f * MaxHeight - CapMid;
			}
		}
		// Headless fallback from Quattrocento's TTF metrics (ascender 0.848, descender -0.260, cap 0.660 -> +0.036 em).
		return 0.036f * EmPx;
	}

	/**
	 * The single door into StyledTexts, so no caller can append behind the sweep's back.
	 * Append, never scan: chat builds a block per message and the inventory and
	 * character sheet rebuild rows wholesale, so a de-dup scan per insert made a bulk
	 * rebuild quadratic in everything ever registered. Dead weak entries are swept on a
	 * threshold that tracks the live population, so a steady state of N blocks cannot
	 * sweep on every insert.
	 */
	void TrackText(
		UTextBlock* Block, EAcTextRole Role, EAcTextSurface Surface, int32 Size)
	{
		StyledTexts.Add({Block, Role, Surface, Size});
		if (StyledTexts.Num() >= StyledTextPruneThreshold)
		{
			StyledTexts.RemoveAll([](const FStyledText& Entry)
				{ return !Entry.Widget.IsValid(); });
			StyledTextPruneThreshold = FMath::Max(
				StyledTextPruneFloor, StyledTexts.Num() * 2);
			PruneTextPaletteIdentities();
		}
	}

	/** Apply a role font to whichever control type this is; shared by register and refresh. */
	void ApplyControlFont(
		UWidget* Control, EAcTextRole Role, EAcTextSurface Surface, int32 Size)
	{
		const FSlateFontInfo Resolved = Font(Role, Surface, Size);
		if (UTextBlock* Block = Cast<UTextBlock>(Control))
		{
			// A block whose colour is registered by role (RegisterTextColor): its font alone.
			Block->SetFont(Resolved);
			return;
		}
		if (UEditableTextBox* Box = Cast<UEditableTextBox>(Control))
		{
			FEditableTextBoxStyle Style = Box->GetWidgetStyle();
			Style.TextStyle.SetFont(Resolved);
			Box->SetWidgetStyle(Style);
			// UEditableTextBox::SetWidgetStyle hands Slate the ARGUMENT's address
			// (EditableTextBox.cpp: SetStyle(&InStyle)), so the Slate box would keep a
			// pointer to this local and read freed stack on its next font sync -- the
			// SEditableText::SynchronizeTextStyle crash on a live contrast toggle or theme
			// reload. Point it back at the widget's own copy.
			Box->SetWidgetStyle(Box->GetWidgetStyle());
		}
	}

	void RegisterControlFont(
		UWidget* Control, EAcTextRole Role, EAcTextSurface Surface, int32 Size)
	{
		if (Control == nullptr)
		{
			return;
		}
		StyledControlFonts.RemoveAll([Control](const FStyledControlFont& Entry)
			{ return !Entry.Widget.IsValid() || Entry.Widget.Get() == Control; });
		StyledControlFonts.Add({Control, Role, Surface, Size});
		ApplyControlFont(Control, Role, Surface, Size);
	}

	void RegisterText(
		UTextBlock* Block, EAcTextRole Role, EAcTextSurface Surface, int32 Size)
	{
		if (Block == nullptr)
		{
			return;
		}
		TrackText(Block, Role, Surface, Size);
		Block->SetFont(Font(Role, Surface, Size));
		if (Surface != EAcTextSurface::Shell && CanRoleCarryThemeShadow(Role))
		{
			ApplyTextShadow(Block, Role, Surface);
		}
	}

	UTextBlock* MakeText(
		UWidgetTree* Tree, FName Name, const FText& InText, EAcTextRole Role,
		EAcTextSurface Surface, int32 Size)
	{
		UTextBlock* Block = Tree->ConstructWidget<UTextBlock>(
			UTextBlock::StaticClass(), Name);
		TrackText(Block, Role, Surface, Size);
		Block->SetText(InText);
		Block->SetFont(Font(Role, Surface, Size));
		if (Surface != EAcTextSurface::Shell && CanRoleCarryThemeShadow(Role))
		{
			ApplyTextShadow(Block, Role, Surface);
		}
		Block->SetAutoWrapText(
			Role == EAcTextRole::Lore || Role == EAcTextRole::Body ||
			Role == EAcTextRole::Caption);
		EAcPaletteRole PaletteRole = EAcPaletteRole::Text;
		switch (Role)
		{
		case EAcTextRole::Title:
		case EAcTextRole::Brand:
		case EAcTextRole::Heading:
		case EAcTextRole::WindowTitle:
		case EAcTextRole::Tab:
		case EAcTextRole::Identity:
			PaletteRole = EAcPaletteRole::Accent;
			break;
		case EAcTextRole::Caption:
			PaletteRole = EAcPaletteRole::TextMuted;
			break;
		case EAcTextRole::Lore:
			PaletteRole = EAcPaletteRole::Lore;
			Block->SetLineHeightPercentage(1.25f);
			break;
		default:
			break;
		}
		const FLinearColor Painted = Color(PaletteRole);
		Block->SetColorAndOpacity(FSlateColor(Painted));
		TextPaletteIdentities.Add(TObjectKey<UTextBlock>(Block), FTextPaletteIdentity{PaletteRole, Painted});
		return Block;
	}

	UTextBlock* MakeText(
		UWidgetTree* Tree, FName Name, const FText& InText, EAcTextRole Role,
		int32 Size)
	{
		return MakeText(Tree, Name, InText, Role, EAcTextSurface::Shell, Size);
	}

	static FSlateBrush MakePanelBrush(const FLinearColor& Fill)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.OutlineSettings.Color = FSlateColor(
			FLinearColor(Accent().R, Accent().G, Accent().B, 0.30f));
		Brush.OutlineSettings.Width = 1.0f;
		Brush.OutlineSettings.CornerRadii = FVector4(3.0f, 3.0f, 3.0f, 3.0f);
		Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		Brush.TintColor = FSlateColor(Fill);
		return Brush;
	}

	static FSlateBrush MakeFloatingPanelBrush()
	{
		return AcUiKitStyle::MakeConfirmationPlate(AcUiKitStyle::ResolveConfirmation(IsHighContrast()));
	}

	UBorder* MakePanel(
		UWidgetTree* Tree, FName Name, const FLinearColor& Fill,
		const FMargin& Padding, UClass* Class)
	{
		UBorder* Border = Tree->ConstructWidget<UBorder>(
			Class ? Class : UBorder::StaticClass(), Name);
		StyledPanels.Add({Border, Fill.Equals(PanelRaised(), 0.0001f) ? EPanelLook::Raised : EPanelLook::Plain});
		Border->SetBrush(MakePanelBrush(Fill));
		Border->SetPadding(Padding);
		return Border;
	}

	UBorder* MakeFloatingPanel(UWidgetTree* Tree, FName Name, const FMargin& Padding)
	{
		UBorder* Border = Tree->ConstructWidget<UAcUiSkinPanel>(UAcUiSkinPanel::StaticClass(), Name);
		StyledPanels.Add({Border, EPanelLook::Floating});
		Border->SetBrush(MakeFloatingPanelBrush());
		Border->SetPadding(Padding);
		return Border;
	}

	UBorder* MakeRule(UWidgetTree* Tree, FName Name, UClass* Class)
	{
		UBorder* Rule = Tree->ConstructWidget<UBorder>(
			Class ? Class : UBorder::StaticClass(), Name);
		StyledRules.Add(Rule);
		Rule->SetBrushColor(
			FLinearColor(Accent().R, Accent().G, Accent().B, 0.45f));
		USizeBox* Height = Tree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass());
		Height->SetHeightOverride(1.0f);
		Rule->SetContent(Height);
		return Rule;
	}

	void BindShellFocus(UButton* Button)
	{
		if (Button == nullptr)
		{
			return;
		}
		const TWeakObjectPtr<UButton> WeakButton(Button);
		Button->OnReceivedFocus.BindLambda([WeakButton]() { SetShellFocus(WeakButton.Get(), true); });
		Button->OnLostFocus.BindLambda([WeakButton]() { SetShellFocus(WeakButton.Get(), false); });
	}

	void SetShellFocus(UButton* Button, bool bFocused)
	{
		if (Button == nullptr)
		{
			return;
		}
		const bool bWasFocused = ShellFocusedButtons.Contains(Button);
		if (bWasFocused == bFocused)
		{
			return;
		}
		if (bFocused)
		{
			ShellFocusedButtons.Add(Button);
		}
		else
		{
			ShellFocusedButtons.Remove(Button);
		}
		// Repaint from what the row was last styled as.
		if (const FStyledRosterButton* Row = StyledRosterButtons.FindByPredicate(
			[Button](const FStyledRosterButton& Entry) { return Entry.Widget.Get() == Button; }))
		{
			StyleRosterRow(Button, Row->bSelected, Row->bUnavailable);
		}
	}

	void ApplyFocus(UButton* Button, bool bFocused)
	{
		if (Button == nullptr)
		{
			return;
		}
		Button->SetRenderTransformPivot(FVector2D(0.5f, 0.5f));
		Button->SetRenderScale(bFocused ? FVector2D(1.035f, 1.035f) : FVector2D(1.0f, 1.0f));
		Button->SetColorAndOpacity(bFocused
			? Themed(TEXT("button.focusTint"))
			: FLinearColor::White);
	}

	void StyleTextBox(UEditableTextBox* Box)
	{
		if (Box == nullptr)
		{
			return;
		}
		StyledTextBoxes.AddUnique(Box);
		FSlateBrush Background;
		Background.DrawAs = ESlateBrushDrawType::RoundedBox;
		Background.TintColor = FSlateColor(
			Themed(TEXT("control.fieldFill")));
		Background.OutlineSettings.Color = FSlateColor(
			FLinearColor(Accent().R, Accent().G, Accent().B, 0.45f));
		Background.OutlineSettings.Width = 1.0f;
		Background.OutlineSettings.CornerRadii = FVector4(3.0f, 3.0f, 3.0f, 3.0f);
		Background.OutlineSettings.RoundingType =
			ESlateBrushRoundingType::FixedRadius;

		FEditableTextBoxStyle Style = Box->WidgetStyle;
		Style.SetBackgroundImageNormal(Background);
		Style.SetBackgroundImageHovered(Background);
		Style.SetBackgroundImageFocused(Background);
		Style.SetBackgroundImageReadOnly(Background);
		Style.SetTextStyle(FTextBlockStyle()
			.SetFont(Font(EAcTextRole::Body))
			.SetColorAndOpacity(FSlateColor(Text()))
			.SetSelectedBackgroundColor(FSlateColor(Accent())));
		Style.SetPadding(FMargin(10.0f, 7.0f));
		Box->WidgetStyle = Style;
		Box->SetForegroundColor(Text());
	}

	void RegisterBackdrop(UBorder* Border)
	{
		if (Border != nullptr)
		{
			StyledBackdrops.AddUnique(Border);
		}
	}

	void RegisterScrim(UBorder* Border)
	{
		if (Border != nullptr)
		{
			StyledScrims.AddUnique(Border);
		}
	}

	void RegisterFill(UProgressBar* Bar, EAcPaletteRole Role, float Alpha)
	{
		if (Bar == nullptr)
		{
			return;
		}
		TrackRoleEntry(StyledFills, StyledFillPruneThreshold, FStyledFill{Bar, Role, Alpha});
		Bar->SetFillColorAndOpacity(Color(Role, Alpha));
	}

	void RegisterBrushColor(UBorder* Border, EAcPaletteRole Role, float Alpha)
	{
		if (Border == nullptr)
		{
			return;
		}
		TrackRoleEntry(StyledBrushColors, StyledBrushColorPruneThreshold,
			FStyledBrushColor{Border, Role, Alpha});
		Border->SetBrushColor(Color(Role, Alpha));
	}

	void RegisterButtonBackground(UButton* Button, EAcPaletteRole Role, float Alpha)
	{
		if (Button == nullptr)
		{
			return;
		}
		TrackRoleEntry(StyledButtonBgs, StyledButtonBgPruneThreshold,
			FStyledButtonBg{Button, Role, Alpha});
		Button->SetBackgroundColor(Color(Role, Alpha));
	}

	FAcPresentationRefreshDelegate GPresentationRefresh;
	FAcPresentationRefreshDelegate& OnPresentationRefresh() { return GPresentationRefresh; }

	void RegisterTextColor(UTextBlock* Block, EAcPaletteRole Role, float Alpha)
	{
		if (Block == nullptr)
		{
			return;
		}
		TrackRoleEntry(StyledTextColors, StyledTextColorPruneThreshold,
			FStyledTextColor{Block, Role, Alpha});
		Block->SetColorAndOpacity(FSlateColor(Color(Role, Alpha)));
	}

	void RefreshPresentation(float PreviousTextScale, bool bPreviousHighContrast)
	{
		(void)PreviousTextScale;
		// The theme did not change: the current snapshot is also the previous one.
		RefreshPresentation(AcUiTheme::GetShared(), bPreviousHighContrast);
	}

	void RefreshPresentation(const TSharedRef<const FAcUiResolvedTheme>& PreviousThemeRef,
		bool bPreviousHighContrast)
	{
		StyledTexts.RemoveAll([](const FStyledText& Entry) { return !Entry.Widget.IsValid(); });
		StyledTextPruneThreshold = FMath::Max(
			StyledTextPruneFloor, StyledTexts.Num() * 2);
		StyledRosterButtons.RemoveAll([](const FStyledRosterButton& Entry) { return !Entry.Widget.IsValid(); });
		for (auto It = ShellFocusedButtons.CreateIterator(); It; ++It)
		{
			if (!It->IsValid())
			{
				It.RemoveCurrent();
			}
		}
		StyledPanels.RemoveAll([](const FStyledPanel& Entry) { return !Entry.Widget.IsValid(); });
		StyledRules.RemoveAll([](const TWeakObjectPtr<UBorder>& Entry) { return !Entry.IsValid(); });
		StyledBackdrops.RemoveAll([](const TWeakObjectPtr<UBorder>& Entry) { return !Entry.IsValid(); });
		StyledScrims.RemoveAll([](const TWeakObjectPtr<UBorder>& Entry) { return !Entry.IsValid(); });
		StyledTextBoxes.RemoveAll([](const TWeakObjectPtr<UEditableTextBox>& Entry) { return !Entry.IsValid(); });
		StyledFills.RemoveAll([](const FStyledFill& Entry) { return !Entry.Widget.IsValid(); });
		StyledBrushColors.RemoveAll([](const FStyledBrushColor& Entry) { return !Entry.Widget.IsValid(); });
		StyledButtonBgs.RemoveAll([](const FStyledButtonBg& Entry) { return !Entry.Widget.IsValid(); });
		StyledTextColors.RemoveAll([](const FStyledTextColor& Entry) { return !Entry.Widget.IsValid(); });

		WarnSharedTextColours(PreviousThemeRef);
		const FAcUiResolvedTheme& PreviousTheme = *PreviousThemeRef;
		PruneTextPaletteIdentities();
		// A legacy block may carry any text role at a per-site alpha: keep the block's own alpha. Its role is the
		// one it was painted in while it still shows that colour (#8845); a block its caller recoloured since is
		// matched by RGB against the snapshot it was painted from, preferring its recorded role, then Text (the
		// common case), when roles share that RGB. A colour no role had is a custom tint and stays.
		auto RemapTextColor = [&PreviousTheme, bPreviousHighContrast](UTextBlock& Block)
		{
			const FLinearColor Existing = Block.GetColorAndOpacity().GetSpecifiedColor();
			FTextPaletteIdentity* Identity = TextPaletteIdentities.Find(TObjectKey<UTextBlock>(&Block));
			TOptional<EAcPaletteRole> Resolved;
			if (Identity && SameRgb(Existing, Identity->Painted))
			{
				Resolved = Identity->Role;
			}
			else
			{
				TArray<EAcPaletteRole, TInlineAllocator<4>> Candidates;
				for (EAcPaletteRole Role : TextRoles)
				{
					if (SameRgb(Existing, PreviousTheme.Get(PaletteToken(Role), bPreviousHighContrast)))
					{
						Candidates.Add(Role);
					}
				}
				if (Candidates.IsEmpty())
				{
					return;
				}
				if (Identity && Candidates.Contains(Identity->Role))
				{
					Resolved = Identity->Role;
				}
				else if (Candidates.Contains(EAcPaletteRole::Text))
				{
					Resolved = EAcPaletteRole::Text;
				}
				else
				{
					Resolved = Candidates[0];
				}
			}
			const FLinearColor Now = Color(Resolved.GetValue(), Existing.A);
			Block.SetColorAndOpacity(FSlateColor(Now));
			TextPaletteIdentities.Add(TObjectKey<UTextBlock>(&Block), FTextPaletteIdentity{Resolved.GetValue(), Now});
		};
		// Role-registered text (RegisterTextColor) is painted from its role below; never guess it.
		TSet<const UTextBlock*> RoleRegisteredTexts;
		for (const FStyledTextColor& Entry : StyledTextColors)
		{
			RoleRegisteredTexts.Add(Entry.Widget.Get());
		}
		// A block re-registered (a pooled row) has several entries: repaint its colour once.
		TSet<const UTextBlock*> RecolouredTexts;
		StyledControlFonts.RemoveAll([](const FStyledControlFont& Entry)
			{ return !Entry.Widget.IsValid(); });
		for (const FStyledControlFont& Entry : StyledControlFonts)
		{
			ApplyControlFont(
				Entry.Widget.Get(), Entry.Role, Entry.Surface, Entry.Size);
		}
		for (const FStyledText& Entry : StyledTexts)
		{
			if (UTextBlock* Block = Entry.Widget.Get())
			{
				Block->SetFont(Font(Entry.Role, Entry.Surface, Entry.Size));
				if (Entry.Surface != EAcTextSurface::Shell && CanRoleCarryThemeShadow(Entry.Role))
				{
					ApplyTextShadow(Block, Entry.Role, Entry.Surface);
				}
				bool bAlreadyRecoloured = false;
				RecolouredTexts.Add(Block, &bAlreadyRecoloured);
				if (!bAlreadyRecoloured && !RoleRegisteredTexts.Contains(Block))
				{
					RemapTextColor(*Block);
				}
			}
		}

		for (const FStyledPanel& Entry : StyledPanels)
		{
			if (UBorder* Border = Entry.Widget.Get())
			{
				Border->SetBrush(Entry.Look == EPanelLook::Floating ? MakeFloatingPanelBrush()
					: MakePanelBrush(Entry.Look == EPanelLook::Raised ? PanelRaised() : Panel()));
			}
		}
		for (const TWeakObjectPtr<UBorder>& Entry : StyledRules)
		{
			if (UBorder* Rule = Entry.Get())
			{
				Rule->SetBrushColor(FLinearColor(
					Accent().R, Accent().G, Accent().B, 0.45f));
			}
		}
		for (const TWeakObjectPtr<UBorder>& Entry : StyledBackdrops)
		{
			if (UBorder* Border = Entry.Get())
			{
				Border->SetBrushColor(Backdrop());
			}
		}
		for (const TWeakObjectPtr<UBorder>& Entry : StyledScrims)
		{
			if (UBorder* Border = Entry.Get())
			{
				Border->SetBrushColor(Scrim());
			}
		}

		const TArray<FStyledRosterButton> RosterButtons = StyledRosterButtons;
		for (const FStyledRosterButton& Entry : RosterButtons)
		{
			StyleRosterRow(Entry.Widget.Get(), Entry.bSelected, Entry.bUnavailable);
		}
		const TArray<TWeakObjectPtr<UEditableTextBox>> TextBoxes = StyledTextBoxes;
		for (const TWeakObjectPtr<UEditableTextBox>& Entry : TextBoxes)
		{
			StyleTextBox(Entry.Get());
		}
		for (const FStyledFill& Entry : StyledFills)
		{
			if (UProgressBar* Bar = Entry.Widget.Get())
			{
				Bar->SetFillColorAndOpacity(Color(Entry.Role, Entry.Alpha));
			}
		}
		for (const FStyledBrushColor& Entry : StyledBrushColors)
		{
			if (UBorder* Border = Entry.Widget.Get())
			{
				Border->SetBrushColor(Color(Entry.Role, Entry.Alpha));
			}
		}
		for (const FStyledButtonBg& Entry : StyledButtonBgs)
		{
			if (UButton* Button = Entry.Widget.Get())
			{
				Button->SetBackgroundColor(Color(Entry.Role, Entry.Alpha));
			}
		}
		// Role-registered text last, so it wins over any RGB match above.
		for (const FStyledTextColor& Entry : StyledTextColors)
		{
			if (UTextBlock* Block = Entry.Widget.Get())
			{
				Block->SetColorAndOpacity(FSlateColor(Color(Entry.Role, Entry.Alpha)));
			}
		}
		// Let state-driven HUD panels repaint their direct-set colours for the new contrast.
		GPresentationRefresh.Broadcast();
		// Then mod panels (and anything else that painted from the theme itself) re-read it.
		if (UAcUiThemeEvents* Events = UAcUiThemeEvents::Get())
		{
			Events->NotifyThemeChanged();
		}
	}

	void StyleRosterRow(UButton* Button, bool bSelected, bool bUnavailable)
	{
		if (Button == nullptr)
		{
			return;
		}
		if (FStyledRosterButton* Existing = StyledRosterButtons.FindByPredicate(
			[Button](const FStyledRosterButton& Entry) { return Entry.Widget.Get() == Button; }))
		{
			Existing->bSelected = bSelected;
			Existing->bUnavailable = bUnavailable;
		}
		else
		{
			StyledRosterButtons.Add({Button, bSelected, bUnavailable});
		}
		// The kit's selectable plate; an unavailable row keeps it (the row is disabled, Slate dims it).
		FButtonStyle Style = AcUiKitStyle::MakeListRowStyle(AcUiKitStyle::ResolveListRow(bSelected, IsHighContrast()));
		const FMargin RowPadding(14.0f, 10.0f);
		Style.SetNormalPadding(RowPadding);
		Style.SetPressedPadding(RowPadding);
		const bool bFocused = ShellFocusedButtons.Contains(Button);
		UAcPreWorldRosterButton* RosterButton = Cast<UAcPreWorldRosterButton>(Button);
		static const FName RowFamily(TEXT("row"));
		const bool bSkinRow = RosterButton != nullptr
			&& AcUiSkin::Find(RowFamily, TEXT("ready")) != nullptr
			&& AcUiSkin::Find(RowFamily, TEXT("hover")) != nullptr
			&& AcUiSkin::Find(RowFamily, TEXT("held")) != nullptr
			&& AcUiSkin::Find(RowFamily, TEXT("selected")) != nullptr;
		const bool bQuiet = RosterButton && RosterButton->IsPaintedQuiet();
		if (bQuiet)
		{
			const FMargin QuietPadding(AcCharacterScreenStyle::RowInset, 10.0f);
			Style.SetNormalPadding(QuietPadding);
			Style.SetPressedPadding(QuietPadding);
		}
		if (bSkinRow || bQuiet)
		{
			// #9476: a quiet row paints its own light and focus edge.
			// #8689: ACUI roster rows draw `row` pieces and map shell focus to hover rather than a white focus box.
			const FSlateBrush NoPlate = AcUiKitSkin::MakeNoDrawBrush();
			Style.SetNormal(NoPlate);
			Style.SetHovered(NoPlate);
			Style.SetPressed(NoPlate);
			Style.SetDisabled(NoPlate);
		}
		else if (bFocused)
		{
			AcUiKitStyle::ApplyShellFocusEdge(Style, IsHighContrast());
		}
		Button->SetStyle(Style);
		if (RosterButton != nullptr)
		{
			RosterButton->SetSkinRowState(bSkinRow, bSelected, bUnavailable, bFocused);
		}
	}
}
