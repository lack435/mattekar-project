#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiThemeEvents.h"
#include "AcUiThemeFonts.h"
#include "AcBridgeLog.h"
#include "Kit/AcUiKitStyle.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Styling/CoreStyle.h"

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
	struct FStyledPanel
	{
		TWeakObjectPtr<UBorder> Widget;
		bool bRaised = false;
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
		};
		static_assert(static_cast<int32>(UE_ARRAY_COUNT(Tokens)) == static_cast<int32>(EAcPaletteRole::DocumentLink) + 1,
			"one token per palette role");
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
	 * Legacy blocks (RegisterText/MakeText) are matched by RGB against the snapshot they were
	 * painted from, so two text roles sharing an RGB there cannot be told apart: the first
	 * role in match order wins. Say so rather than repaint silently wrong, once per snapshot
	 * (both variants), not on every refresh.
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
							"legacy text blocks of either repaint as %s (use RegisterTextColor)"),
							*FirstToken.ToString(), *SecondToken.ToString(),
							bHighContrast ? TEXT("highContrast") : TEXT("normal"), *FirstToken.ToString());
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
}

namespace AcTextStyle
{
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
		if (Size <= 0)
		{
			Size = DefaultSize(Role, Surface);
		}
		// The display face is small caps, which is right for a fixed title and wrong over the
		// world: a HUD title is an arbitrary runtime name -- a creature, a player, a place --
		// and small caps would lose its real case. HUD titles and headings therefore stay on
		// the functional face; a window's own fixed title uses WindowTitle instead.
		const bool bWorldSurface = Surface == EAcTextSurface::Hud;
		const float Points = static_cast<float>(Size);
		switch (Role)
		{
		// Tracking on the display face is tuned for IM Fell's small caps (about 0.44 x-height),
		// tighter than Cinzel's caps needed: about 40 for titles and 30 for headings.
		case EAcTextRole::Title:
			return MakeFont(Points, bWorldSurface ? TEXT("Bold") : TEXT("Regular"),
				bWorldSurface ? 0 : 40, bWorldSurface ? ESlot::Functional : ESlot::Display);
		case EAcTextRole::Brand:
			return MakeFont(Points, TEXT("Regular"), 130, ESlot::Display);
		case EAcTextRole::Heading:
			return MakeFont(Points, TEXT("Bold"), bWorldSurface ? 0 : 30,
				bWorldSurface ? ESlot::Functional : ESlot::Display);
		case EAcTextRole::WindowTitle:
			return MakeFont(Points, TEXT("Regular"), 40, ESlot::Display);
		case EAcTextRole::Tab:
			return MakeFont(Points, TEXT("Regular"), 30, ESlot::Display);
		// Small caps would show the authoritative "+Re" as "+RE"; identities keep their
		// real case in the prose face.
		case EAcTextRole::Identity:
			return MakeFont(Points, TEXT("Regular"), 10, ESlot::Prose);
		case EAcTextRole::Lore:
			return MakeFont(Points, TEXT("Regular"), 0, ESlot::Prose);
		case EAcTextRole::Caption:
			return MakeFont(Points, TEXT("Regular"), 20, ESlot::Functional);
		case EAcTextRole::Button:
			return MakeFont(Points, TEXT("Medium"), 40, ESlot::Functional);
		// A badge is a stamped count or marker: bold, tight, and never on the display
		// face, whose small caps would mangle a quantity.
		case EAcTextRole::Badge:
			return MakeFont(Points, TEXT("Bold"), 0, ESlot::Functional);
		case EAcTextRole::Body:
		default:
			return MakeFont(Points, TEXT("Regular"), 0, ESlot::Functional);
		}
	}

	FSlateFontInfo Font(EAcTextRole Role, int32 Size)
	{
		return Font(Role, EAcTextSurface::Shell, Size);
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
		StyledControlFonts.RemoveAll([](const FStyledControlFont& Entry)
			{ return !Entry.Widget.IsValid(); });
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
		Block->SetAutoWrapText(
			Role == EAcTextRole::Lore || Role == EAcTextRole::Body ||
			Role == EAcTextRole::Caption);
		switch (Role)
		{
		case EAcTextRole::Title:
		case EAcTextRole::Brand:
		case EAcTextRole::Heading:
		case EAcTextRole::WindowTitle:
		case EAcTextRole::Tab:
		case EAcTextRole::Identity:
			Block->SetColorAndOpacity(FSlateColor(Accent()));
			break;
		case EAcTextRole::Caption:
			Block->SetColorAndOpacity(FSlateColor(TextMuted()));
			break;
		case EAcTextRole::Lore:
			Block->SetColorAndOpacity(FSlateColor(Lore()));
			Block->SetLineHeightPercentage(1.25f);
			break;
		default:
			Block->SetColorAndOpacity(FSlateColor(Text()));
			break;
		}
		return Block;
	}

	UTextBlock* MakeText(
		UWidgetTree* Tree, FName Name, const FText& InText, EAcTextRole Role,
		int32 Size)
	{
		return MakeText(Tree, Name, InText, Role, EAcTextSurface::Shell, Size);
	}

	UBorder* MakePanel(
		UWidgetTree* Tree, FName Name, const FLinearColor& Fill,
		const FMargin& Padding)
	{
		UBorder* Border = Tree->ConstructWidget<UBorder>(
			UBorder::StaticClass(), Name);
		StyledPanels.Add({Border, Fill.Equals(PanelRaised(), 0.0001f)});
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.OutlineSettings.Color = FSlateColor(
			FLinearColor(Accent().R, Accent().G, Accent().B, 0.30f));
		Brush.OutlineSettings.Width = 1.0f;
		Brush.OutlineSettings.CornerRadii = FVector4(3.0f, 3.0f, 3.0f, 3.0f);
		Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		Brush.TintColor = FSlateColor(Fill);
		Border->SetBrush(Brush);
		Border->SetPadding(Padding);
		return Border;
	}

	UBorder* MakeRule(UWidgetTree* Tree, FName Name)
	{
		UBorder* Rule = Tree->ConstructWidget<UBorder>(
			UBorder::StaticClass(), Name);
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
		// A registered block may carry any text role at a per-site alpha, so match on RGB
		// and preserve the block's own alpha.
		auto RemapTextColor = [&PreviousTheme, bPreviousHighContrast](UTextBlock& Block)
		{
			const FLinearColor Existing = Block.GetColorAndOpacity().GetSpecifiedColor();
			for (EAcPaletteRole Role : TextRoles)
			{
				const FLinearColor Previous = PreviousTheme.Get(PaletteToken(Role), bPreviousHighContrast);
				if (FMath::IsNearlyEqual(Existing.R, Previous.R, 0.001f) &&
					FMath::IsNearlyEqual(Existing.G, Previous.G, 0.001f) &&
					FMath::IsNearlyEqual(Existing.B, Previous.B, 0.001f))
				{
					const FLinearColor Now = Color(Role, Existing.A);
					Block.SetColorAndOpacity(FSlateColor(Now));
					return;
				}
			}
		};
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
				RemapTextColor(*Block);
			}
		}

		for (const FStyledPanel& Entry : StyledPanels)
		{
			if (UBorder* Border = Entry.Widget.Get())
			{
				FSlateBrush Brush;
				Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
				Brush.OutlineSettings.Color = FSlateColor(FLinearColor(
					Accent().R, Accent().G, Accent().B, 0.30f));
				Brush.OutlineSettings.Width = 1.0f;
				Brush.OutlineSettings.CornerRadii = FVector4(3.0f, 3.0f, 3.0f, 3.0f);
				Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
				Brush.TintColor = FSlateColor(Entry.bRaised ? PanelRaised() : Panel());
				Border->SetBrush(Brush);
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
		if (ShellFocusedButtons.Contains(Button))
		{
			AcUiKitStyle::ApplyShellFocusEdge(Style, IsHighContrast());
		}
		Button->SetStyle(Style);
	}
}
