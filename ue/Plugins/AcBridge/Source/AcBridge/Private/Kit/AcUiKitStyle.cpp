#include "Kit/AcUiKitStyle.h"

#include "AcTextStyle.h"
#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiSkinScrollBar.h"

#include "Brushes/SlateImageBrush.h"
#include "Components/ScrollBox.h"
#include "Misc/Paths.h"

// Named, not anonymous: a unity build puts this file beside others with helpers of these names.
namespace AcUiKitStyleDetail
{
	FLinearColor ScaleRgb(const FLinearColor& Color, float Scale)
	{
		return FLinearColor(Color.R * Scale, Color.G * Scale, Color.B * Scale, Color.A);
	}

	FLinearColor WithAlpha(const FLinearColor& Color, float Alpha)
	{
		return FLinearColor(Color.R, Color.G, Color.B, FMath::Clamp(Alpha, 0.0f, 1.0f));
	}

	/** A rounded plate in Fill with an EdgeWidth outline in Edge; nothing at all when both are clear. */
	FSlateBrush MakePlate(const FLinearColor& Fill, const FLinearColor& Edge,
		float EdgeWidth = AcUiKitMetrics::ButtonEdgeWidth, float Radius = AcUiKitMetrics::ButtonRadius)
	{
		FSlateBrush Brush;
		if (Fill.A <= 0.0f && Edge.A <= 0.0f)
		{
			Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
			return Brush;
		}
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.TintColor = FSlateColor(Fill);
		Brush.OutlineSettings.Color = FSlateColor(Edge);
		Brush.OutlineSettings.Width = Edge.A > 0.0f ? EdgeWidth : 0.0f;
		Brush.OutlineSettings.CornerRadii = FVector4(Radius, Radius, Radius, Radius);
		Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		return Brush;
	}

	/** A check box's box: a square plate Size units across, its radius and EdgeWidth scaled from the Regular box's. */
	FSlateBrush MakeCheckBoxPlate(const FLinearColor& Fill, const FLinearColor& Edge, float EdgeWidth, float Size)
	{
		const float Scale = Size / AcUiKitMetrics::CheckBoxSize;
		FSlateBrush Brush = MakePlate(Fill, Edge, EdgeWidth * Scale, AcUiKitMetrics::CheckBoxRadius * Scale);
		Brush.ImageSize = FVector2D(Size, Size);
		return Brush;
	}

	FSlateBrush MakeNoPlate()
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
		return Brush;
	}
}

namespace AcUiKitStyle
{
	using AcTextStyle::EAcPaletteRole;
	using AcUiKitStyleDetail::MakePlate;
	using AcUiKitStyleDetail::ScaleRgb;
	using AcUiKitStyleDetail::WithAlpha;

	static FButtonPaint ResolveButtonPaint(EAcUiButtonRole Role, bool bHighContrast, bool bToggled);

	FButtonPaint ResolveButton(EAcUiButtonRole Role, bool bHighContrast, bool bToggled)
	{
		FButtonPaint Paint = ResolveButtonPaint(Role, bHighContrast, bToggled);
		Paint.bToggled = bToggled;
		return Paint;
	}

	static FButtonPaint ResolveButtonPaint(EAcUiButtonRole Role, bool bHighContrast, bool bToggled)
	{
		if (Role == EAcUiButtonRole::Swatch)
		{
			// The colour is the button's content; the plate shows only as the ring around it. At rest the
			// button.edge hairline, the raised plate under the pointer; the colour chosen (toggled) sits in a
			// solid horn ring (color.accent, 3:1 beside the panel), strengthening under the pointer.
			const auto Palette = [bHighContrast](EAcPaletteRole InRole)
			{
				return AcTextStyle::PaletteColor(InRole, bHighContrast);
			};
			FButtonPaint Paint;
			Paint.Label = Palette(EAcPaletteRole::Text);
			Paint.LabelHovered = Paint.Label;
			Paint.LabelDisabled = Palette(EAcPaletteRole::TextMuted);
			Paint.Edge = AcUiTheme::Get().Get(TEXT("button.edge"), bHighContrast);
			if (bToggled)
			{
				Paint.Fill = Palette(EAcPaletteRole::Accent);
				Paint.HoverFill = Paint.Fill;
				Paint.PressedFill = ScaleRgb(Paint.Fill, AcUiKitMetrics::PressedFillScale);
				Paint.Edge = Palette(EAcPaletteRole::Accent);
				Paint.HoverEdge = Palette(EAcPaletteRole::AccentStrong);
			}
			else
			{
				const FLinearColor Raised = Palette(EAcPaletteRole::PanelRaised);
				Paint.HoverFill = Raised;
				Paint.PressedFill = ScaleRgb(Raised, AcUiKitMetrics::GhostPressedScale);
				Paint.HoverEdge = WithAlpha(Paint.Edge, Paint.Edge.A * AcUiKitMetrics::HoverEdgeScale);
			}
			Paint.DisabledEdge = WithAlpha(Paint.Edge, Paint.Edge.A * AcUiKitMetrics::DisabledEdgeScale);
			return Paint;
		}
		if (bToggled && (Role == EAcUiButtonRole::Icon || Role == EAcUiButtonRole::Compact))
		{
			// The active-toggle plate (color.accentPlate marks an active toggle) with a horn edge, which
			// carries the 3:1 where the plate alone is too close to the panel; the glyph in body text.
			// Brightening the plate under the pointer would drop the glyph under 4.5:1, so the plate
			// stays and the edge strengthens; pressed darkens it as the plated roles do. Disabled is
			// the role's own paint: an unavailable control shows no state.
			FButtonPaint Paint = ResolveButtonPaint(Role, bHighContrast, false);
			const auto Palette = [bHighContrast](EAcPaletteRole InRole)
			{
				return AcTextStyle::PaletteColor(InRole, bHighContrast);
			};
			Paint.Fill = Palette(EAcPaletteRole::AccentPlate);
			Paint.HoverFill = Paint.Fill;
			Paint.PressedFill = ScaleRgb(Paint.Fill, AcUiKitMetrics::PressedFillScale);
			Paint.Edge = Palette(EAcPaletteRole::Accent);
			Paint.HoverEdge = Palette(EAcPaletteRole::AccentStrong);
			Paint.Label = Palette(EAcPaletteRole::Text);
			Paint.LabelHovered = Paint.Label;
			return Paint;
		}
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		const auto Token = [&Theme, bHighContrast](const TCHAR* Name) { return Theme.Get(Name, bHighContrast); };
		const auto Palette = [bHighContrast](EAcPaletteRole InRole)
		{
			return AcTextStyle::PaletteColor(InRole, bHighContrast);
		};
		FButtonPaint Paint;
		Paint.Label = Palette(EAcPaletteRole::Text);
		Paint.LabelHovered = Paint.Label;
		// #8689: ACUI skinned controls skip Slate's DisabledEffect double-dim and paint ink_disabled (#7D7A73) directly.
		static const FName AcuiSkinName(TEXT("acui"));
		Paint.LabelDisabled = !bHighContrast && AcUiTheme::Get().Skin == AcuiSkinName &&
			AcUiKitSkin::HasFamily(TEXT("button_red"))
			? FLinearColor::FromSRGBColor(FColor(0x7D, 0x7A, 0x73))
			: Palette(EAcPaletteRole::TextMuted);
		if (Role == EAcUiButtonRole::Ghost || Role == EAcUiButtonRole::Icon)
		{
			// No plate at rest; the raised plate under the pointer, a step darker while pressed.
			// The Icon role is the frame's close control: a muted glyph that lifts to body text
			// under the pointer, and never red (closing a window is not dangerous).
			const FLinearColor Raised = Palette(EAcPaletteRole::PanelRaised);
			Paint.HoverFill = Raised;
			Paint.PressedFill = ScaleRgb(Raised, AcUiKitMetrics::GhostPressedScale);
			if (Role == EAcUiButtonRole::Icon)
			{
				Paint.Label = Palette(EAcPaletteRole::TextMuted);
				if (AcUiTheme::GetStyle() == EAcUiStyle::Classic)
				{
					// #7687 Classic: the close control sits in the black title box, where the raised plate read as a
					// grey square. No plate: the glyph lifts to the gold under the pointer, as retail's controls light.
					Paint.HoverFill = FLinearColor::Transparent;
					Paint.PressedFill = FLinearColor::Transparent;
					Paint.LabelHovered = Palette(EAcPaletteRole::AccentStrong);
				}
			}
			return Paint;
		}
		// The plated roles: a hovered plate brightens and its outline strengthens, a pressed one
		// darkens, and a disabled one is the disabled fill with a faint outline and a muted label.
		switch (Role)
		{
		case EAcUiButtonRole::Primary:
			Paint.Fill = Token(TEXT("button.primaryFill"));
			Paint.Edge = WithAlpha(Palette(EAcPaletteRole::Accent), 0.75f);
			break;
		case EAcUiButtonRole::Compact:
			Paint.Fill = Token(TEXT("button.compactFill"));
			Paint.Edge = Token(TEXT("button.edge"));
			break;
		case EAcUiButtonRole::Destructive:
			Paint.Fill = Token(TEXT("button.destructiveFill"));
			Paint.Edge = Token(TEXT("button.destructiveEdge"));
			break;
		case EAcUiButtonRole::Secondary:
		default:
			Paint.Fill = Token(TEXT("button.fill"));
			Paint.Edge = Token(TEXT("button.edge"));
			break;
		}
		Paint.HoverFill = ScaleRgb(Paint.Fill, AcUiKitMetrics::HoverFillScale);
		Paint.PressedFill = ScaleRgb(Paint.Fill, AcUiKitMetrics::PressedFillScale);
		Paint.DisabledFill = Token(TEXT("button.disabledFill"));
		Paint.HoverEdge = WithAlpha(Paint.Edge, Paint.Edge.A * AcUiKitMetrics::HoverEdgeScale);
		Paint.DisabledEdge = WithAlpha(Paint.Edge, Paint.Edge.A * AcUiKitMetrics::DisabledEdgeScale);
		return Paint;
	}

	FButtonStyle MakeButtonStyle(const FButtonPaint& Paint, EAcUiButtonRole Role)
	{
		FButtonStyle Style;
		Style.SetNormal(MakePlate(Paint.Fill, Paint.Edge));
		Style.SetHovered(MakePlate(Paint.HoverFill, Paint.HoverEdge));
		Style.SetPressed(MakePlate(Paint.PressedFill, Paint.HoverEdge));
		Style.SetDisabled(MakePlate(Paint.DisabledFill, Paint.DisabledEdge));
		Style.SetNormalForeground(FSlateColor(Paint.Label));
		Style.SetHoveredForeground(FSlateColor(Paint.LabelHovered));
		Style.SetPressedForeground(FSlateColor(Paint.LabelHovered));
		Style.SetDisabledForeground(FSlateColor(Paint.LabelDisabled));
		// #7636 Classic: a plated role draws on retail's bar button (the red bar when destructive); an active toggle
		// shows it pressed.
		const bool bPlated = Role == EAcUiButtonRole::Primary || Role == EAcUiButtonRole::Secondary ||
			Role == EAcUiButtonRole::Compact || Role == EAcUiButtonRole::Destructive;
		const bool bDestructive = Role == EAcUiButtonRole::Destructive;
		using AcUiClassicArt::EControlState;
		if (const FSlateBrush* Bar = bPlated ? AcUiClassicArt::FindBarButton(EControlState::Normal, bDestructive) : nullptr)
		{
			const FSlateBrush* Pressed = AcUiClassicArt::FindBarButton(EControlState::Pressed, bDestructive);
			const FSlateBrush* Disabled = AcUiClassicArt::FindBarButton(EControlState::Disabled, bDestructive);
			const FSlateBrush& Rest = Paint.bToggled && Pressed ? *Pressed : *Bar;
			Style.SetNormal(Rest);
			Style.SetHovered(Rest);
			Style.SetPressed(Pressed ? *Pressed : *Bar);
			Style.SetDisabled(Disabled ? *Disabled : *Bar);
			// Its label lifts to the gold with the plate.
			const FSlateColor Lit(AcTextStyle::PaletteColor(EAcPaletteRole::AccentStrong, AcUiPresentation::IsHighContrast()));
			Style.SetHoveredForeground(Lit);
			Style.SetPressedForeground(Lit);
		}
		using namespace AcUiKitMetrics;
		const float ThemePadX = AcUiTheme::Get().Refs.Size.ButtonPaddingX;
		const bool bPlatedWord = Role == EAcUiButtonRole::Primary || Role == EAcUiButtonRole::Secondary ||
			Role == EAcUiButtonRole::Destructive;
		const float WordPadX = bPlatedWord && ThemePadX > 0.0f ? ThemePadX : ButtonPaddingX;
		const FMargin Padding = Role == EAcUiButtonRole::Swatch
			? FMargin(SwatchInset)
			: Role == EAcUiButtonRole::Icon
			? FMargin(IconPaddingX, IconPaddingTop, IconPaddingX, IconPaddingBottom)
			: Role == EAcUiButtonRole::Compact
			? FMargin(CompactPaddingX, CompactPaddingTop, CompactPaddingX, CompactPaddingBottom)
			: FMargin(WordPadX, ButtonPaddingY);
		Style.SetNormalPadding(Padding);
		Style.SetPressedPadding(Padding);
		return Style;
	}

	float ButtonGap()
	{
		const float ThemeGap = AcUiTheme::Get().Refs.Size.ButtonGap;
		return ThemeGap > 0.0f ? ThemeGap : AcUiKitMetrics::ConfirmationButtonGap;
	}

	float ButtonTextGap()
	{
		const float ThemeGap = AcUiTheme::Get().Refs.Size.ButtonTextGap;
		return ThemeGap > 0.0f ? ThemeGap : AcUiKitMetrics::ConfirmationButtonGap;
	}

	float FooterBottomExtra()
	{
		// ACUI sets size.questionPaddingY (16); Mattekar and Classic leave it 0 so their layout stays pixel-identical.
		return AcUiTheme::Get().Refs.Size.QuestionPaddingY > 0.0f ? 10.0f : 0.0f;
	}

	bool ApplyClassicTitleBarControl(FButtonStyle& Style, bool bToggled, bool bHighContrast)
	{
		using AcUiClassicArt::EControlState;
		const FSlateBrush* Bar = AcUiClassicArt::FindBarButton(EControlState::Normal, false);
		if (!Bar)
		{
			return false;
		}
		const FSlateBrush* Pressed = AcUiClassicArt::FindBarButton(EControlState::Pressed, false);
		const FSlateBrush* Disabled = AcUiClassicArt::FindBarButton(EControlState::Disabled, false);
		const FSlateBrush& Held = Pressed ? *Pressed : *Bar;
		const FSlateBrush& Rest = bToggled ? Held : *Bar;
		Style.SetNormal(Rest);
		Style.SetHovered(Rest);
		Style.SetPressed(Held);
		Style.SetDisabled(Disabled ? *Disabled : *Bar);
		const FSlateColor Label(AcTextStyle::PaletteColor(bToggled ? EAcPaletteRole::Accent : EAcPaletteRole::Text, bHighContrast));
		const FSlateColor Lit(AcTextStyle::PaletteColor(EAcPaletteRole::AccentStrong, bHighContrast));
		Style.SetNormalForeground(Label);
		Style.SetHoveredForeground(Lit);
		Style.SetPressedForeground(Lit);
		Style.SetDisabledForeground(FSlateColor(AcTextStyle::PaletteColor(EAcPaletteRole::TextMuted, bHighContrast)));
		Style.SetNormalPadding(FMargin(0.0f));
		Style.SetPressedPadding(FMargin(0.0f));
		return true;
	}

	FLinearColor ToneColor(EAcUiTone Tone, bool bHighContrast)
	{
		switch (Tone)
		{
		case EAcUiTone::Muted: return AcTextStyle::PaletteColor(EAcPaletteRole::TextMuted, bHighContrast);
		case EAcUiTone::Positive: return AcTextStyle::PaletteColor(EAcPaletteRole::Positive, bHighContrast);
		case EAcUiTone::Warning: return AcTextStyle::PaletteColor(EAcPaletteRole::Warning, bHighContrast);
		case EAcUiTone::Negative: return AcTextStyle::PaletteColor(EAcPaletteRole::Negative, bHighContrast);
		case EAcUiTone::Accent: return AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		case EAcUiTone::Normal:
		default: return AcTextStyle::PaletteColor(EAcPaletteRole::Text, bHighContrast);
		}
	}

	EAcUiSurface ResolveSurface(EAcUiSurface Surface)
	{
		if (Surface != EAcUiSurface::Sheet)
		{
			return Surface;
		}
		return AcTextStyle::IsSheetOnWindowGround() ? EAcUiSurface::Panel : EAcUiSurface::Vellum;
	}

	FTextFieldPaint ResolveTextField(bool bHighContrast, EAcUiSurface Surface)
	{
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		FTextFieldPaint Paint;
		if (ResolveSurface(Surface) == EAcUiSurface::Vellum)
		{
			const auto Document = [bHighContrast](EAcPaletteRole Role) { return AcTextStyle::PaletteColor(Role, bHighContrast); };
			const FLinearColor Ground = Document(EAcPaletteRole::DocumentGround);
			Paint.Text = Document(EAcPaletteRole::DocumentInk);
			Paint.Fill = FMath::Lerp(Ground, Paint.Text, AcUiKitMetrics::VellumWellInkMix);
			Paint.Fill.A = 1.0f;
			Paint.Edge = Document(EAcPaletteRole::DocumentRule);
			Paint.FocusEdge = Document(EAcPaletteRole::DocumentLink);
			Paint.HoverEdge = FMath::Lerp(Paint.Edge, Paint.FocusEdge, AcUiKitMetrics::FieldHoverEdgeMix);
			Paint.Placeholder = Document(EAcPaletteRole::DocumentInkMuted);
			Paint.TextSelection = FMath::Lerp(Ground, Paint.Edge, AcUiKitMetrics::VellumSelectionRuleMix);
			Paint.TextSelection.A = 1.0f;
			return Paint;
		}
		Paint.Fill = Theme.Get(TEXT("control.fieldFill"), bHighContrast);
		Paint.Edge = Theme.Get(TEXT("control.fieldEdge"), bHighContrast);
		Paint.FocusEdge = AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		Paint.HoverEdge = FMath::Lerp(Paint.Edge, Paint.FocusEdge, AcUiKitMetrics::FieldHoverEdgeMix);
		Paint.Text = AcTextStyle::PaletteColor(EAcPaletteRole::Text, bHighContrast);
		Paint.Placeholder = Theme.Get(TEXT("control.placeholder"), bHighContrast);
		// Selected text shows on color.textHighlight on every theme, as Chat's does (#8689: ACUI's is #6DD1FF at 35%,
		// 02_colors.md:14); color.selection, a list row's plate, barely differs from the field's fill.
		Paint.TextSelection = Theme.Get(TEXT("color.textHighlight"), bHighContrast);
		return Paint;
	}

	FEditableTextBoxStyle MakeTextFieldStyle(const FTextFieldPaint& Paint, const FSlateFontInfo& Font)
	{
		FEditableTextBoxStyle Style;
		Style.SetBackgroundImageNormal(MakePlate(Paint.Fill, Paint.Edge, AcUiKitMetrics::FieldEdgeWidth));
		Style.SetBackgroundImageHovered(MakePlate(Paint.Fill, Paint.HoverEdge, AcUiKitMetrics::FieldEdgeWidth));
		Style.SetBackgroundImageFocused(MakePlate(Paint.Fill, Paint.FocusEdge, AcUiKitMetrics::FieldFocusEdgeWidth));
		Style.SetBackgroundImageReadOnly(MakePlate(Paint.Fill,
			WithAlpha(Paint.Edge, Paint.Edge.A * AcUiKitMetrics::DisabledEdgeScale), AcUiKitMetrics::FieldEdgeWidth));
		Style.SetTextStyle(FTextBlockStyle()
			.SetFont(Font)
			.SetColorAndOpacity(FSlateColor(Paint.Text))
			.SetSelectedBackgroundColor(FSlateColor(Paint.TextSelection)));
		// The brushes carry the colours; nothing tints them again.
		Style.SetBackgroundColor(FSlateColor(FLinearColor::White));
		Style.SetForegroundColor(FSlateColor(Paint.Text));
		Style.SetFocusedForegroundColor(FSlateColor(Paint.Text));
		Style.SetReadOnlyForegroundColor(FSlateColor(Paint.Text));
		Style.SetPadding(FMargin(AcUiKitMetrics::FieldPaddingX, AcUiKitMetrics::FieldPaddingY));
		return Style;
	}

	FSegmentPaint ResolveSegments(bool bHighContrast)
	{
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		const auto Palette = [bHighContrast](EAcPaletteRole InRole)
		{
			return AcTextStyle::PaletteColor(InRole, bHighContrast);
		};
		FSegmentPaint Paint;
		Paint.Track = Theme.Get(TEXT("button.tabFill"), bHighContrast);
		Paint.TrackEdge = Theme.Get(TEXT("button.edge"), bHighContrast);
		Paint.Label = Palette(EAcPaletteRole::TextMuted);
		Paint.HoverFill = Palette(EAcPaletteRole::PanelRaised);
		Paint.SelectedFill = Palette(EAcPaletteRole::Selection);
		Paint.SelectedEdge = Theme.Get(TEXT("color.selectionEdge"), bHighContrast);
		Paint.SelectedLabel = Palette(EAcPaletteRole::Text);
		Paint.DisabledFill = Theme.Get(TEXT("button.disabledFill"), bHighContrast);
		Paint.DisabledEdge = WithAlpha(Paint.TrackEdge, Paint.TrackEdge.A * AcUiKitMetrics::DisabledEdgeScale);
		Paint.DisabledLabel = Palette(EAcPaletteRole::TextMuted);
		if (AcUiClassicArt::FindBarButton(AcUiClassicArt::EControlState::Normal, false))
		{
			// #7687 Classic: on retail's bar buttons a held-down bar alone barely shows the choice; its label turns
			// gold, as an open tab's does, and the rest read as buttons' labels.
			Paint.Label = Palette(EAcPaletteRole::Text);
			Paint.SelectedLabel = Palette(EAcPaletteRole::AccentStrong);
		}
		return Paint;
	}

	FSlateBrush MakeSegmentDisabledPlate(const FSegmentPaint& Paint)
	{
		if (const FSlateBrush* Disabled = AcUiClassicArt::FindBarButton(AcUiClassicArt::EControlState::Disabled, false))
		{
			return *Disabled;
		}
		return MakePlate(Paint.DisabledFill, Paint.DisabledEdge);
	}

	FSlateBrush MakeSegmentTrack(const FSegmentPaint& Paint)
	{
		// #7687 Classic: the segments are retail's bar buttons, which need no track.
		return AcUiClassicArt::FindBarButton(AcUiClassicArt::EControlState::Normal, false)
			? AcUiKitStyleDetail::MakeNoPlate() : MakePlate(Paint.Track, Paint.TrackEdge);
	}

	FButtonStyle MakeSegmentStyle(const FSegmentPaint& Paint, bool bSelected)
	{
		FButtonStyle Style;
		if (bSelected)
		{
			// The selected segment keeps its plate under the pointer: a click there changes nothing.
			const FSlateBrush Selected = MakePlate(Paint.SelectedFill, Paint.SelectedEdge,
				AcUiKitMetrics::SelectedEdgeWidth);
			Style.SetNormal(Selected);
			Style.SetHovered(Selected);
			Style.SetPressed(Selected);
		}
		else
		{
			Style.SetNormal(MakePlate(FLinearColor::Transparent, FLinearColor::Transparent));
			Style.SetHovered(MakePlate(Paint.HoverFill, FLinearColor::Transparent));
			Style.SetPressed(MakePlate(ScaleRgb(Paint.HoverFill, AcUiKitMetrics::GhostPressedScale),
				FLinearColor::Transparent));
		}
		Style.SetDisabled(MakePlate(FLinearColor::Transparent, FLinearColor::Transparent));
		using AcUiClassicArt::EControlState;
		const FSlateBrush* Bar = AcUiClassicArt::FindBarButton(EControlState::Normal, false);
		if (Bar)
		{
			// #7687 Classic: a segment is a choice, not a page, so it is retail's bar button rather than its tab: the
			// chosen one held down, as a toggled button is, the rest at rest.
			const FSlateBrush* Pressed = AcUiClassicArt::FindBarButton(EControlState::Pressed, false);
			const FSlateBrush& Rest = bSelected && Pressed ? *Pressed : *Bar;
			Style.SetNormal(Rest);
			Style.SetHovered(Rest);
			Style.SetPressed(Pressed ? *Pressed : *Bar);
			Style.SetDisabled(Rest);
		}
		// On the bar's art the label keeps clear of its gold border, as a button's does.
		static constexpr float ClassicBorderX = 4.0f;
		static constexpr float ClassicBorderY = 2.0f;
		const FMargin Padding(AcUiKitMetrics::SegmentPaddingX + (Bar ? ClassicBorderX : 0.0f),
			AcUiKitMetrics::SegmentPaddingY + (Bar ? ClassicBorderY : 0.0f));
		Style.SetNormalPadding(Padding);
		Style.SetPressedPadding(Padding);
		return Style;
	}

	FListRowPaint ResolveListRow(bool bSelected, bool bHighContrast)
	{
		using namespace AcUiKitMetrics;
		const FLinearColor Muted = AcTextStyle::PaletteColor(EAcPaletteRole::TextMuted, bHighContrast);
		FListRowPaint Paint;
		Paint.Fill = AcTextStyle::PaletteColor(bSelected ? EAcPaletteRole::Selection : EAcPaletteRole::PanelRaised,
			bHighContrast);
		Paint.Edge = bSelected ? AcUiTheme::Get().Get(TEXT("color.selectionEdge"), bHighContrast)
			: WithAlpha(Muted, ListRowEdgeAlpha);
		Paint.HoverEdge = bSelected ? AcTextStyle::PaletteColor(EAcPaletteRole::Text, bHighContrast)
			: WithAlpha(Muted, ListRowHoverEdgeAlpha);
		Paint.PressedEdge = bSelected ? Paint.Edge : WithAlpha(Muted, ListRowPressedEdgeAlpha);
		// In high contrast a selected plate holds still under the pointer and while pressed.
		const bool bPlateHolds = bSelected && bHighContrast;
		Paint.HoverFill = ScaleRgb(Paint.Fill, bPlateHolds ? 1.0f : ListRowHoverScale);
		Paint.PressedFill = ScaleRgb(Paint.Fill, bPlateHolds ? 1.0f : ListRowPressedScale);
		Paint.EdgeWidth = bSelected ? SelectedEdgeWidth : ListRowEdgeWidth;
		Paint.bSelected = bSelected;
		return Paint;
	}

	void ApplyListRowPlates(const FListRowPaint& Paint, FButtonStyle& Style)
	{
		const float Radius = AcUiKitMetrics::ListRowRadius;
		if (const FSlateBrush* Selected = Paint.bSelected ? AcUiClassicArt::FindSelectedRow() : nullptr)
		{
			// #7636 Classic: retail's selected-row art.
			Style.SetNormal(*Selected);
			Style.SetHovered(*Selected);
			Style.SetPressed(*Selected);
			return;
		}
		if (!Paint.bSelected && AcUiClassicArt::FindSelectedRow())
		{
			// Retail's rows lie on the page with no plate; the pointer still finds one.
			Style.SetNormal(AcUiKitStyleDetail::MakeNoPlate());
			Style.SetHovered(MakePlate(Paint.HoverFill, Paint.HoverEdge, Paint.EdgeWidth, Radius));
			Style.SetPressed(MakePlate(Paint.PressedFill, Paint.PressedEdge, Paint.EdgeWidth, Radius));
			return;
		}
		Style.SetNormal(MakePlate(Paint.Fill, Paint.Edge, Paint.EdgeWidth, Radius));
		Style.SetHovered(MakePlate(Paint.HoverFill, Paint.HoverEdge, Paint.EdgeWidth, Radius));
		Style.SetPressed(MakePlate(Paint.PressedFill, Paint.PressedEdge, Paint.EdgeWidth, Radius));
	}

	FButtonStyle MakeListRowStyle(const FListRowPaint& Paint)
	{
		FButtonStyle Style;
		ApplyListRowPlates(Paint, Style);
		// A disabled row keeps its plate; Slate's disabled effect dims it.
		Style.SetDisabled(Style.Normal);
		const FMargin Padding(AcUiKitMetrics::ListRowPaddingX, AcUiKitMetrics::ListRowPaddingY);
		Style.SetNormalPadding(Padding);
		Style.SetPressedPadding(Padding);
		return Style;
	}

	FLinearColor ListHeaderLabel(bool bHighContrast)
	{
		return AcTextStyle::PaletteColor(EAcPaletteRole::TextMuted, bHighContrast);
	}

	FLinearColor ListHeaderRule(bool bHighContrast)
	{
		if (AcUiTheme::GetStyle() == EAcUiStyle::Acui)
		{
			return AcUiTheme::Get().Get(TEXT("control.fieldEdge"), bHighContrast);
		}
		return WithAlpha(AcTextStyle::PaletteColor(EAcPaletteRole::TextMuted, bHighContrast),
			AcUiKitMetrics::ListHeaderRuleAlpha);
	}

	FCheckBoxPaint ResolveCheckBox(bool bHighContrast)
	{
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		const FLinearColor Accent = AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		FCheckBoxPaint Paint;
		Paint.BoxFill = Theme.Get(TEXT("control.checkFill"), bHighContrast);
		Paint.BoxEdge = WithAlpha(Accent, AcUiKitMetrics::CheckBoxEdgeAlpha);
		Paint.BoxHoverFill = Theme.Get(TEXT("control.checkHoverFill"), bHighContrast);
		Paint.BoxHoverEdge = Accent;
		Paint.Mark = Theme.Get(TEXT("control.markEdge"), bHighContrast);
		Paint.Label = AcTextStyle::PaletteColor(EAcPaletteRole::Text, bHighContrast);
		return Paint;
	}

	float CheckBoxBoxSize(EAcUiCheckBoxSize Size)
	{
		if (const AcUiSkin::FPiece* Piece = AcUiSkin::Find(AcUiKitSkin::CheckFamily(EAcUiCheckBoxLook::Check)))
		{
			const FVector2D Box = Piece->GetBoxSize();
			if (Box.Y > 0.0)
			{
				return FMath::RoundToFloat(static_cast<float>(Box.Y));
			}
		}
		return Size == EAcUiCheckBoxSize::Large ? AcUiKitMetrics::CheckBoxLargeSize : AcUiKitMetrics::CheckBoxSize;
	}

	FVector2D CheckBoxBoxExtent(EAcUiCheckBoxSize Size, EAcUiCheckBoxLook Look)
	{
		if (const AcUiSkin::FPiece* Piece = AcUiSkin::Find(AcUiKitSkin::CheckFamily(Look)))
		{
			// #8689: under a skinned theme (ACUI), size check/radio (20x20) and toggle (40x22) from the piece's own box.
			const FVector2D Box = Piece->GetBoxSize();
			if (Box.X > 0.0 && Box.Y > 0.0)
			{
				return FVector2D(FMath::RoundToFloat(static_cast<float>(Box.X)),
					FMath::RoundToFloat(static_cast<float>(Box.Y)));
			}
		}
		const float Side = CheckBoxBoxSize(Size);
		return FVector2D(Look == EAcUiCheckBoxLook::Toggle ? FMath::RoundToFloat(Side * AcUiKitMetrics::ToggleWidthShare)
			: Side, Side);
	}

	FCheckBoxStyle MakeCheckBoxStyle(const FCheckBoxPaint& Paint, EAcUiCheckBoxSize BoxSize, EAcUiCheckBoxLook Look)
	{
		using namespace AcUiKitMetrics;
		using AcUiKitStyleDetail::MakeCheckBoxPlate;
		const float Side = CheckBoxBoxSize(BoxSize);
		const auto MakeBox = [&Paint, Side, BoxSize, Look](const FLinearColor& Fill, const FLinearColor& Edge, float EdgeWidth)
		{
			if (Look == EAcUiCheckBoxLook::Check)
			{
				return MakeCheckBoxPlate(Fill, Edge, EdgeWidth, Side);
			}
			// #8689: a radio's round box, a toggle's pill-shaped track.
			FSlateBrush Round = MakePlate(Fill, Edge, EdgeWidth * Side / CheckBoxSize, Side * 0.5f);
			Round.ImageSize = CheckBoxBoxExtent(BoxSize, Look);
			return Round;
		};
		const FSlateBrush Box = MakeBox(Paint.BoxFill, Paint.BoxEdge, CheckBoxEdgeWidth);
		const FSlateBrush BoxHovered = MakeBox(Paint.BoxHoverFill, Paint.BoxHoverEdge, CheckBoxHoverEdgeWidth);
		// The engine's white check glyph (the one its own Slate styles draw), tinted; nothing
		// over the box while unchecked. Both are the box's size, so the box stays that size and
		// the mark scales with it. A radio's dot and a toggle's knob are painted over the box instead
		// (MakeCheckBoxMark).
		const FVector2D Size = CheckBoxBoxExtent(BoxSize, Look);
		FSlateBrush None = AcUiKitStyleDetail::MakeNoPlate();
		None.ImageSize = Size;
		const FSlateBrush Mark = Look == EAcUiCheckBoxLook::Check
			? FSlateBrush(FSlateImageBrush(FPaths::EngineContentDir() / TEXT("Slate/Common/Check.png"), Size,
				FSlateColor(Paint.Mark)))
			: None;
		FCheckBoxStyle Style;
		Style.SetCheckBoxType(ESlateCheckBoxType::CheckBox);
		Style.SetBackgroundImage(Box);
		Style.SetBackgroundHoveredImage(BoxHovered);
		Style.SetBackgroundPressedImage(BoxHovered);
		Style.SetUncheckedImage(None);
		Style.SetUncheckedHoveredImage(None);
		Style.SetUncheckedPressedImage(None);
		Style.SetCheckedImage(Mark);
		Style.SetCheckedHoveredImage(Mark);
		Style.SetCheckedPressedImage(Mark);
		// Nothing sets a mixed state; were one set, it reads as unchecked.
		Style.SetUndeterminedImage(None);
		Style.SetUndeterminedHoveredImage(None);
		Style.SetUndeterminedPressedImage(None);
		// The mark is drawn in the foreground colour times its own: keep that white.
		const FSlateColor White(FLinearColor::White);
		Style.SetForegroundColor(White);
		Style.SetHoveredForegroundColor(White);
		Style.SetPressedForegroundColor(White);
		Style.SetCheckedForegroundColor(White);
		Style.SetCheckedHoveredForegroundColor(White);
		Style.SetCheckedPressedForegroundColor(White);
		Style.SetUndeterminedForegroundColor(White);
		Style.SetPadding(FMargin(CheckBoxLabelGap, 0.0f, 0.0f, 0.0f));
		// Classic's gems are round: a check box or a radio, never a toggle's track.
		const FSlateBrush* Unchecked = Look != EAcUiCheckBoxLook::Toggle ? AcUiClassicArt::FindCheckBox(false) : nullptr;
		const FSlateBrush* Checked = Look != EAcUiCheckBoxLook::Toggle ? AcUiClassicArt::FindCheckBox(true) : nullptr;
		if (Unchecked && Checked)
		{
			// #7636 Classic: retail's own boxes, each the whole box, at the kit box's size.
			FSlateBrush Off = *Unchecked;
			FSlateBrush On = *Checked;
			Off.ImageSize = Size;
			On.ImageSize = Size;
			// No kit box behind the gem: the check box rings it from outside instead (MakeClassicCheckRing).
			Style.SetBackgroundImage(None);
			Style.SetBackgroundHoveredImage(None);
			Style.SetBackgroundPressedImage(None);
			Style.SetUncheckedImage(Off);
			Style.SetUncheckedHoveredImage(Off);
			Style.SetUncheckedPressedImage(On);
			Style.SetCheckedImage(On);
			Style.SetCheckedHoveredImage(On);
			Style.SetCheckedPressedImage(Off);
			Style.SetUndeterminedImage(Off);
			Style.SetUndeterminedHoveredImage(Off);
			Style.SetUndeterminedPressedImage(Off);
		}
		if (AcUiKitSkin::HasFamily(AcUiKitSkin::CheckFamily(Look)))
		{
			// #8689: the skin's piece draws the whole box in each state (SAcUiCheckBox); the style keeps its size only.
			Style.SetBackgroundImage(None);
			Style.SetBackgroundHoveredImage(None);
			Style.SetBackgroundPressedImage(None);
			Style.SetUncheckedImage(None);
			Style.SetUncheckedHoveredImage(None);
			Style.SetUncheckedPressedImage(None);
			Style.SetCheckedImage(None);
			Style.SetCheckedHoveredImage(None);
			Style.SetCheckedPressedImage(None);
			Style.SetUndeterminedImage(None);
			Style.SetUndeterminedHoveredImage(None);
			Style.SetUndeterminedPressedImage(None);
		}
		return Style;
	}

	TOptional<FCheckBoxMark> MakeCheckBoxMark(const FCheckBoxPaint& Paint, EAcUiCheckBoxLook Look)
	{
		if (Look == EAcUiCheckBoxLook::Check || AcUiKitSkin::HasFamily(AcUiKitSkin::CheckFamily(Look)))
		{
			return {};
		}
		if (Look == EAcUiCheckBoxLook::Radio && AcUiClassicArt::FindCheckBox(false) && AcUiClassicArt::FindCheckBox(true))
		{
			// Classic's gem shows the choice itself.
			return {};
		}
		FCheckBoxMark Mark;
		Mark.Look = Look;
		// A circle, white, tinted On or Off as it is painted.
		Mark.Dot = MakePlate(FLinearColor::White, FLinearColor::Transparent, 0.0f, 0.0f);
		Mark.Dot.OutlineSettings.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;
		Mark.On = Look == EAcUiCheckBoxLook::Radio ? Paint.Mark : Paint.BoxHoverEdge;
		Mark.Off = Paint.BoxEdge;
		return Mark;
	}

	FSliderPaint ResolveSlider(bool bHighContrast)
	{
		using namespace AcUiKitMetrics;
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		const FLinearColor Accent = AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		FSliderPaint Paint;
		Paint.Track = Theme.Get(TEXT("control.trackFill"), bHighContrast);
		Paint.TrackEdge = WithAlpha(Accent, SliderTrackEdgeAlpha);
		Paint.TrackHover = ScaleRgb(Paint.Track, SliderTrackHoverScale);
		Paint.TrackHoverEdge = WithAlpha(Accent, SliderTrackHoverEdgeAlpha);
		Paint.TrackDisabled = Theme.Get(TEXT("control.trackDisabledFill"), bHighContrast);
		Paint.TrackDisabledEdge = WithAlpha(Accent, SliderTrackDisabledEdgeAlpha);
		Paint.Thumb = Accent;
		Paint.ThumbHover = ScaleRgb(Accent, SliderThumbHoverScale);
		Paint.ThumbEdge = Theme.Get(TEXT("control.markEdge"), bHighContrast);
		Paint.ThumbDisabled = AcTextStyle::PaletteColor(EAcPaletteRole::TextMuted, bHighContrast);
		return Paint;
	}

	FSliderStyle MakeSliderStyle(const FSliderPaint& Paint)
	{
		using namespace AcUiKitMetrics;
		const auto Sized = [](FSlateBrush Brush, float Width, float Height)
		{
			Brush.ImageSize = FVector2D(Width, Height);
			return Brush;
		};
		const auto Track = [&Sized](const FLinearColor& Fill, const FLinearColor& Edge)
		{
			return Sized(MakePlate(Fill, Edge, SliderEdgeWidth, SliderTrackRadius), SliderTrackBrushSize,
				SliderTrackBrushSize);
		};
		float ThumbWidth = SliderThumbWidth;
		float ThumbHeight = SliderThumbHeight;
		float HoverWidth = SliderThumbWidth + SliderThumbHoverGrowth;
		float HoverHeight = SliderThumbHeight + SliderThumbHoverGrowth;
		if (AcUiSkin::Find(TEXT("slider_track")))
		{
			if (const AcUiSkin::FPiece* Handle = AcUiSkin::Find(TEXT("slider_handle"),
				AcUiKitSkin::HeldState(AcUiKitSkin::EInteraction::Ready)))
			{
				// #8689: ACUI slider_handle is 14x22 and does not resize on hover (hover adds glow overhang only).
				const FVector2D Box = Handle->GetBoxSize();
				if (Box.X > 0.0 && Box.Y > 0.0)
				{
					ThumbWidth = FMath::RoundToFloat(static_cast<float>(Box.X));
					ThumbHeight = FMath::RoundToFloat(static_cast<float>(Box.Y));
					HoverWidth = ThumbWidth;
					HoverHeight = ThumbHeight;
				}
			}
		}
		FSliderStyle Style;
		Style.SetNormalBarImage(Track(Paint.Track, Paint.TrackEdge));
		Style.SetHoveredBarImage(Track(Paint.TrackHover, Paint.TrackHoverEdge));
		Style.SetDisabledBarImage(Track(Paint.TrackDisabled, Paint.TrackDisabledEdge));
		Style.SetNormalThumbImage(Sized(MakePlate(Paint.Thumb, Paint.ThumbEdge, SliderEdgeWidth, SliderThumbRadius),
			ThumbWidth, ThumbHeight));
		Style.SetHoveredThumbImage(Sized(MakePlate(Paint.ThumbHover, Paint.ThumbEdge, SliderEdgeWidth,
			SliderThumbRadius), HoverWidth, HoverHeight));
		Style.SetDisabledThumbImage(Sized(MakePlate(Paint.ThumbDisabled, FLinearColor::Transparent, 0.0f,
			SliderThumbRadius), ThumbWidth, ThumbHeight));
		Style.SetBarThickness(SliderTrackThickness);
		return Style;
	}

	/**
	 * #8689: the skin's standard upright scroll bar (ACUI's gold thumb in its blue track), its glow cut away since a scroll
	 * bar's style cannot draw outside its slot; a lying bar keeps the kit's thumb (the style has one thumb for both). False,
	 * with Style untouched, without the pieces.
	 */
	static bool ApplySkinScrollBar(FScrollBarStyle& Style)
	{
		using AcUiKitSkin::EInteraction;
		using AcUiKitSkin::HeldState;
		using AcUiKitSkin::MakeBoxedBrush;
		const AcUiSkin::FPiece* Track = AcUiSkin::Find(TEXT("scroll_track"));
		const AcUiSkin::FPiece* Thumb = AcUiSkin::Find(TEXT("scroll_thumb"), HeldState(EInteraction::Ready));
		if (!Track || !Thumb)
		{
			return false;
		}
		const auto ThumbIn = [](const TCHAR* Family, EInteraction Interaction, const AcUiSkin::FPiece& Fallback)
		{
			const AcUiSkin::FPiece* Piece = AcUiSkin::Find(Family, HeldState(Interaction));
			return MakeBoxedBrush(Piece ? *Piece : Fallback);
		};
		Style.SetVerticalBackgroundImage(MakeBoxedBrush(*Track));
		Style.SetNormalThumbImage(MakeBoxedBrush(*Thumb));
		Style.SetHoveredThumbImage(ThumbIn(TEXT("scroll_thumb"), EInteraction::Hover, *Thumb));
		Style.SetDraggedThumbImage(ThumbIn(TEXT("scroll_thumb"), EInteraction::Pressed, *Thumb));
		Style.SetThickness(static_cast<float>(Track->GetBoxSize().X));
		return true;
	}

	FScrollBarStyle MakeScrollBarStyle(bool bHighContrast, EAcUiSurface InSurface)
	{
		const EAcUiSurface Surface = ResolveSurface(InSurface);
		const bool bVellum = Surface == EAcUiSurface::Vellum;
		const FLinearColor Muted = AcTextStyle::PaletteColor(bVellum ? EAcPaletteRole::DocumentInkMuted
			: EAcPaletteRole::TextMuted, bHighContrast);
		const float Radius = AcUiKitMetrics::ListScrollBarThickness * 0.5f;
		// No size either: the bar's end slots are images, which take their brush's size even when
		// it draws nothing, and the default 32 would widen a text area's bar to 32 units.
		FSlateBrush None = AcUiKitStyleDetail::MakeNoPlate();
		None.ImageSize = FVector2D::ZeroVector;
		const auto Thumb = [Radius](const FLinearColor& Fill)
		{
			return MakePlate(Fill, FLinearColor::Transparent, 0.0f, Radius);
		};
		FScrollBarStyle Style;
		Style.SetVerticalBackgroundImage(None);
		Style.SetHorizontalBackgroundImage(None);
		Style.SetVerticalTopSlotImage(None);
		Style.SetVerticalBottomSlotImage(None);
		Style.SetHorizontalTopSlotImage(None);
		Style.SetHorizontalBottomSlotImage(None);
		Style.SetNormalThumbImage(Thumb(WithAlpha(Muted, AcUiKitMetrics::ListRowEdgeAlpha)));
		Style.SetHoveredThumbImage(Thumb(Muted));
		Style.SetDraggedThumbImage(Thumb(AcTextStyle::PaletteColor(bVellum ? EAcPaletteRole::DocumentLink
			: EAcPaletteRole::Accent, bHighContrast)));
		Style.SetThickness(AcUiKitMetrics::ListScrollBarThickness);
		if (!bVellum && ApplySkinScrollBar(Style))
		{
			return Style;
		}
		using AcUiClassicArt::EControlState;
		const FSlateBrush* Track = bVellum ? nullptr : AcUiClassicArt::FindScrollTrack();
		const FSlateBrush* ThumbArt = Track ? AcUiClassicArt::FindScrollThumb(EControlState::Normal) : nullptr;
		if (ThumbArt)
		{
			// #7636 Classic: retail's vertical bar (VScrollbar_16), its own width; a horizontal bar keeps the kit's.
			const FSlateBrush* Hovered = AcUiClassicArt::FindScrollThumb(EControlState::Hovered);
			const FSlateBrush* Dragged = AcUiClassicArt::FindScrollThumb(EControlState::Pressed);
			Style.SetVerticalBackgroundImage(*Track);
			Style.SetNormalThumbImage(*ThumbArt);
			Style.SetHoveredThumbImage(Hovered ? *Hovered : *ThumbArt);
			Style.SetDraggedThumbImage(Dragged ? *Dragged : *ThumbArt);
			Style.SetThickness(ScrollBarThickness(Surface));
		}
		return Style;
	}

	float ScrollBarThickness(EAcUiSurface InSurface)
	{
		const EAcUiSurface Surface = ResolveSurface(InSurface);
		if (const AcUiSkin::FPiece* Track = Surface == EAcUiSurface::Panel ? AcUiSkin::Find(TEXT("scroll_track")) : nullptr;
			Track && AcUiSkin::Find(TEXT("scroll_thumb")))
		{
			// #8689: the skin's bar keeps its own width (ACUI's 14).
			return static_cast<float>(Track->GetBoxSize().X);
		}
		const FSlateBrush* Thumb = Surface == EAcUiSurface::Panel
			? AcUiClassicArt::FindScrollThumb(AcUiClassicArt::EControlState::Normal) : nullptr;
		return Thumb && AcUiClassicArt::FindScrollTrack() ? static_cast<float>(Thumb->ImageSize.X)
			: AcUiKitMetrics::ListScrollBarThickness;
	}

	void ApplyScrollBar(UScrollBox& ScrollBox, bool bHighContrast, EAcUiSurface Surface, EAcUiScrollLook Look)
	{
		if (ResolveSurface(Surface) == EAcUiSurface::Panel && ApplyScrollBarSkin(ScrollBox, Look))
		{
			return;
		}
		AcUiSkinScrollBar::Unwatch(ScrollBox);
		ScrollBox.SetWidgetBarStyle(MakeScrollBarStyle(bHighContrast, Surface));
		ScrollBox.SetScrollbarThickness(FVector2D(ScrollBarThickness(Surface)));
	}

	FScrollBarStyle MakeSkinScrollBarNoDrawStyle()
	{
		const float Thickness = ScrollBarThickness(EAcUiSurface::Panel);
		const FSlateBrush None = AcUiKitSkin::MakeNoDrawBrush();
		FScrollBarStyle Style;
		Style.SetVerticalBackgroundImage(None);
		Style.SetHorizontalBackgroundImage(None);
		Style.SetVerticalTopSlotImage(None);
		Style.SetVerticalBottomSlotImage(None);
		Style.SetHorizontalTopSlotImage(None);
		Style.SetHorizontalBottomSlotImage(None);
		Style.SetNormalThumbImage(None);
		Style.SetHoveredThumbImage(None);
		Style.SetDraggedThumbImage(None);
		Style.SetThickness(Thickness);
		return Style;
	}

	bool ApplyScrollBarSkin(UScrollBox& ScrollBox, EAcUiScrollLook Look)
	{
		if (!AcUiSkinScrollBar::HasPieces(Look))
		{
			AcUiSkinScrollBar::Unwatch(ScrollBox);
			return false;
		}
		const FScrollBarStyle Style = MakeSkinScrollBarNoDrawStyle();
		ScrollBox.SetWidgetBarStyle(Style);
		ScrollBox.SetScrollbarThickness(FVector2D(Style.Thickness));
		AcUiSkinScrollBar::Watch(ScrollBox, Look);
		return true;
	}

	FStateBlockPaint ResolveStateBlock(EAcUiStateKind Kind, bool bHighContrast, EAcUiSurface Surface)
	{
		const auto Palette = [bHighContrast](EAcPaletteRole Role) { return AcTextStyle::PaletteColor(Role, bHighContrast); };
		FStateBlockPaint Paint;
		if (ResolveSurface(Surface) == EAcUiSurface::Vellum)
		{
			Paint.Detail = Palette(EAcPaletteRole::DocumentInkMuted);
			switch (Kind)
			{
			case EAcUiStateKind::Loading:
				Paint.Title = Paint.Detail;
				Paint.Rule = Paint.Detail;
				break;
			case EAcUiStateKind::Unavailable:
			case EAcUiStateKind::Error:
				Paint.Title = Palette(EAcPaletteRole::DocumentLink);
				Paint.Rule = Paint.Title;
				break;
			case EAcUiStateKind::Empty:
			default:
				Paint.Title = Palette(EAcPaletteRole::DocumentInk);
				Paint.Rule = Palette(EAcPaletteRole::DocumentRule);
				break;
			}
			return Paint;
		}
		Paint.Detail = Palette(EAcPaletteRole::TextMuted);
		switch (Kind)
		{
		case EAcUiStateKind::Loading:
			Paint.Title = Palette(EAcPaletteRole::TextMuted);
			Paint.Rule = Paint.Title;
			break;
		case EAcUiStateKind::Unavailable:
			Paint.Title = Palette(EAcPaletteRole::Warning);
			Paint.Rule = Paint.Title;
			break;
		case EAcUiStateKind::Error:
			Paint.Title = Palette(EAcPaletteRole::Negative);
			Paint.Rule = Paint.Title;
			break;
		case EAcUiStateKind::Empty:
		default:
			// Nothing is wrong: a body-text title under a quiet horn rule.
			Paint.Title = Palette(EAcPaletteRole::Text);
			Paint.Rule = WithAlpha(Palette(EAcPaletteRole::Accent), 0.7f);
			break;
		}
		return Paint;
	}

	FLevelFramePaint ResolveLevelFrame(bool bHighContrast)
	{
		FLevelFramePaint Paint;
		Paint.Plate = AcTextStyle::PaletteColor(EAcPaletteRole::PanelInset, bHighContrast);
		Paint.Edge = AcUiTheme::GetStyle() == EAcUiStyle::Acui
			? AcUiTheme::Get().Get(TEXT("control.fieldEdge"), bHighContrast)
			: AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		Paint.Caption = AcTextStyle::PaletteColor(EAcPaletteRole::TextMuted, bHighContrast);
		Paint.Number = AcTextStyle::PaletteColor(EAcPaletteRole::AccentStrong, bHighContrast);
		return Paint;
	}

	void FadeEdge(FSlateBrush& Plate, float Share)
	{
		const FLinearColor Edge = Plate.OutlineSettings.Color.GetSpecifiedColor();
		Plate.OutlineSettings.Color = FSlateColor(FLinearColor(Edge.R, Edge.G, Edge.B, Edge.A * Share));
	}

	FSlateBrush MakeLevelFramePlate(const FLevelFramePaint& Paint)
	{
		return MakePlate(Paint.Plate, Paint.Edge, AcUiKitMetrics::LevelFrameEdgeWidth, 0.0f);
	}

	FConfirmationPaint ResolveConfirmation(bool bHighContrast)
	{
		FConfirmationPaint Paint;
		Paint.Plate = AcTextStyle::PaletteColor(EAcPaletteRole::PanelRaised, bHighContrast);
		Paint.Edge = AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		Paint.Question = AcTextStyle::PaletteColor(EAcPaletteRole::Text, bHighContrast);
		return Paint;
	}

	FSlateBrush MakeConfirmationPlate(const FConfirmationPaint& Paint)
	{
		return MakePlate(Paint.Plate, Paint.Edge);
	}

	FSectionPaint ResolveSection(bool bHighContrast)
	{
		FSectionPaint Paint;
		Paint.Glyph = AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		Paint.Title = AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		Paint.Count = AcTextStyle::PaletteColor(EAcPaletteRole::TextMuted, bHighContrast);
		Paint.Rule = AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast);
		Paint.Rule.A *= AcUiKitMetrics::SectionRuleAlpha;
		return Paint;
	}

	FComboBoxStyle MakeDropdownStyle(const FComboBoxStyle& Base, bool bHighContrast,
		FName FaceFamily, FName ListFamily)
	{
		const FButtonPaint Button = ResolveButton(EAcUiButtonRole::Secondary, bHighContrast);
		FComboBoxStyle Style = Base;
		FComboButtonStyle& Combo = Style.ComboButtonStyle;
		// The box's own padding is the dropdown's content padding, not a button's.
		FButtonStyle Plates = MakeButtonStyle(Button, EAcUiButtonRole::Secondary);
		Plates.SetNormalPadding(FMargin(0.0f));
		Plates.SetPressedPadding(FMargin(0.0f));
		Combo.SetButtonStyle(Plates);
		Combo.DownArrowImage.TintColor = FSlateColor(Button.Label);
		// Base is the dropdown's current style: a refresh after a skinned theme must draw the arrow again (every
		// engine combo arrow is an image brush).
		Combo.DownArrowImage.DrawAs = ESlateBrushDrawType::Image;
		const FLinearColor Raised = AcTextStyle::PaletteColor(EAcPaletteRole::PanelRaised, bHighContrast);
		Combo.SetMenuBorderBrush(MakePlate(Raised, Button.Edge));
		Combo.SetMenuBorderPadding(FMargin(AcUiKitMetrics::DropdownMenuPadding));
		const FName EffectiveFace = FaceFamily.IsNone() ? DropdownFaceFamily : FaceFamily;
		const FName EffectiveList = ListFamily.IsNone() ? DropdownListFamily : ListFamily;
		if (AcUiKitSkin::HasFamily(EffectiveFace))
		{
			// #8689: UAcUiDropdown paints the skin's face, its arrow drawn in, at the skin's density with its glow, over
			// the box (a style slot cannot); the plates and the token arrow draw nothing, and the arrow keeps its room.
			const FSlateBrush None = AcUiKitSkin::MakeNoDrawBrush();
			Plates.SetNormal(None);
			Plates.SetHovered(None);
			Plates.SetPressed(None);
			Plates.SetDisabled(None);
			Combo.SetButtonStyle(Plates);
			Combo.DownArrowImage.DrawAs = ESlateBrushDrawType::NoDrawType;
			if (AcUiSkin::Find(EffectiveList))
			{
				// #8714: UAcUiDropdown paints the list frame at the skin's density with its glow over the open list's border;
				// the border's brush draws nothing, and DropdownMenuPadding (2 units) insets rows clear of the gold rim.
				Combo.SetMenuBorderBrush(None);
				Combo.SetMenuBorderPadding(FMargin(AcUiKitMetrics::DropdownMenuPadding));
			}
		}
		return Style;
	}

	FTableRowStyle MakeDropdownRowStyle(const FTableRowStyle& Base, bool bHighContrast, FName RowFamily)
	{
		const FListRowPaint Row = ResolveListRow(false, bHighContrast);
		const FListRowPaint Chosen = ResolveListRow(true, bHighContrast);
		const float Radius = AcUiKitMetrics::ListRowRadius;
		const FSlateBrush Rest = MakePlate(Row.Fill, FLinearColor::Transparent, 0.0f, Radius);
		const FSlateBrush Hover = MakePlate(Row.HoverFill, Row.HoverEdge, Row.EdgeWidth, Radius);
		const FSlateBrush Selected = MakePlate(Chosen.Fill, Chosen.Edge, Chosen.EdgeWidth, Radius);
		const FSlateBrush SelectedHover = MakePlate(Chosen.HoverFill, Chosen.HoverEdge, Chosen.EdgeWidth, Radius);
		const FSlateColor Text(AcTextStyle::PaletteColor(EAcPaletteRole::Text, bHighContrast));
		FTableRowStyle Style = Base;
		const FName EffectiveRow = RowFamily.IsNone() ? DropdownRowFamily : RowFamily;
		const AcUiSkin::FPiece* SkinRest = AcUiSkin::Find(EffectiveRow, TEXT("ready"));
		const AcUiSkin::FPiece* SkinHover = AcUiSkin::Find(EffectiveRow, TEXT("hover"));
		const AcUiSkin::FPiece* SkinSelected = AcUiSkin::Find(EffectiveRow, TEXT("selected"));
		if (SkinRest && SkinHover && SkinSelected)
		{
			// #8689: UAcUiDropdown paints the skin's rows at the skin's density (a style slot draws a nine-slice's edges
			// at one texel a unit); the row brushes draw nothing. Selected row text is ACUI gold (#F6EAB3).
			const FSlateBrush None = AcUiKitSkin::MakeNoDrawBrush();
			const FSlateColor SelectedText(AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast));
			Style.SetEvenRowBackgroundBrush(None).SetOddRowBackgroundBrush(None)
				.SetEvenRowBackgroundHoveredBrush(None).SetOddRowBackgroundHoveredBrush(None)
				.SetActiveBrush(None).SetInactiveBrush(None)
				.SetActiveHoveredBrush(None).SetInactiveHoveredBrush(None)
				.SetActiveHighlightedBrush(None).SetInactiveHighlightedBrush(None)
				.SetTextColor(Text).SetSelectedTextColor(SelectedText);
			return Style;
		}
		Style.SetEvenRowBackgroundBrush(Rest).SetOddRowBackgroundBrush(Rest)
			.SetEvenRowBackgroundHoveredBrush(Hover).SetOddRowBackgroundHoveredBrush(Hover)
			.SetActiveBrush(Selected).SetInactiveBrush(Selected)
			.SetActiveHoveredBrush(SelectedHover).SetInactiveHoveredBrush(SelectedHover)
			.SetActiveHighlightedBrush(Selected).SetInactiveHighlightedBrush(Selected)
			.SetTextColor(Text).SetSelectedTextColor(Text);
		return Style;
	}

	FPagePaint ResolvePage(bool bHighContrast, EAcUiSurface Surface)
	{
		const bool bSheet = Surface == EAcUiSurface::Sheet;
		FPagePaint Paint;
		Paint.Ground = AcTextStyle::PaletteColor(bSheet ? EAcPaletteRole::SheetGround : EAcPaletteRole::DocumentGround,
			bHighContrast);
		Paint.Edge = AcTextStyle::PaletteColor(bSheet ? EAcPaletteRole::SheetRule : EAcPaletteRole::DocumentRule,
			bHighContrast);
		return Paint;
	}

	FSlateBrush MakePagePlate(const FPagePaint& Paint)
	{
		return MakePlate(Paint.Ground, Paint.Edge, AcUiKitMetrics::PageEdgeWidth, AcUiKitMetrics::PageRadius);
	}

	FVitalMeterPaint ResolveVitalMeter(EAcUiVital Vital, bool bHighContrast)
	{
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		FVitalMeterPaint Paint;
		Paint.Fill = Theme.Get(Vital == EAcUiVital::Stamina ? TEXT("meter.stamina")
			: Vital == EAcUiVital::Mana ? TEXT("meter.mana") : TEXT("meter.health"), bHighContrast);
		Paint.Track = Theme.Get(TEXT("control.trackFill"), bHighContrast);
		Paint.Edge = Theme.Get(TEXT("control.fieldEdge"), bHighContrast);
		return Paint;
	}

	FProgressBarStyle MakeVitalMeterStyle(const FVitalMeterPaint& Paint)
	{
		using namespace AcUiKitMetrics;
		FSlateBrush Track = MakePlate(Paint.Track, Paint.Edge, VitalMeterEdgeWidth, VitalMeterRadius);
		Track.ImageSize = FVector2D(VitalMeterHeight, VitalMeterHeight);
		FSlateBrush Fill = MakePlate(Paint.Fill, FLinearColor::Transparent, 0.0f, VitalMeterRadius);
		Fill.ImageSize = Track.ImageSize;
		FProgressBarStyle Style;
		Style.SetBackgroundImage(Track);
		Style.SetFillImage(Fill);
		Style.SetMarqueeImage(Fill);
		Style.SetEnableFillAnimation(false);
		return Style;
	}

	FProgressBarStyle MakeProgressStyle(float Height, bool bHighContrast)
	{
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		FSlateBrush Track = MakePlate(Theme.Get(TEXT("control.trackFill"), bHighContrast),
			Theme.Get(TEXT("control.fieldEdge"), bHighContrast), 1.0f, Height * 0.5f);
		Track.ImageSize = FVector2D(Height, Height);
		FSlateBrush Fill = MakePlate(Theme.Get(TEXT("color.accent"), bHighContrast), FLinearColor::Transparent, 0.0f,
			Height * 0.5f);
		Fill.ImageSize = Track.ImageSize;
		FProgressBarStyle Style;
		Style.SetBackgroundImage(Track);
		Style.SetFillImage(Fill);
		Style.SetMarqueeImage(Fill);
		Style.SetEnableFillAnimation(false);
		return Style;
	}

	FItemSlotPaint ResolveItemSlotPaint(const FItemSlotState& State, bool bHighContrast)
	{
		const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
		const auto Token = [&Theme, bHighContrast](const TCHAR* Name) { return Theme.Get(Name, bHighContrast); };
		FItemSlotPaint Paint;
		Paint.Keyline = Token(TEXT("slot.keyline"));
		Paint.Count = Token(TEXT("color.text"));
		Paint.Star = Token(TEXT("color.accent"));
		Paint.Padlock = Token(TEXT("color.text"));
		Paint.KeyLabel = Token(TEXT("color.accent"));
		const FLinearColor Inset = Token(TEXT("color.panelInset"));
		Paint.CooldownScrim = WithAlpha(Inset, AcUiKitMetrics::ItemSlotCooldownScrimAlpha);
		Paint.CooldownText = Token(TEXT("color.text"));
		Paint.StagedMark = Token(TEXT("color.positive"));
		Paint.Throbber = Token(TEXT("color.text"));
		const FLinearColor Gold = Token(TEXT("color.selectionEdge"));
		if (State.bEmpty)
		{
			Paint.Well = Token(TEXT("color.panelInset"));
			Paint.WellEdge = Token(TEXT("slot.emptyEdge"));
			if (State.bLocked)
			{
				// A place not open to items: the well dimmed, a padlock on it.
				Paint.Well = WithAlpha(Paint.Well, Paint.Well.A * AcUiKitMetrics::ItemSlotLockedAlpha);
				Paint.WellEdge = WithAlpha(Paint.WellEdge, Paint.WellEdge.A * AcUiKitMetrics::ItemSlotLockedAlpha);
				Paint.LockGlyph = Token(TEXT("color.textMuted"));
			}
		}
		else if (State.bPending)
		{
			// The request's own item: faded, and the pointer does not lift it.
			Paint.ArtAlpha = AcUiKitMetrics::ItemSlotPendingArtAlpha;
		}
		else if (State.bHovered)
		{
			Paint.Wash = Token(TEXT("slot.hoverWash"));
		}
		if (!State.bEmpty && State.bDimmed)
		{
			// Not for the task at hand (another material while salvaging): faded as a pending item is, but
			// the pointer still reaches it (hover, click, drag).
			Paint.ArtAlpha = FMath::Min(Paint.ArtAlpha, AcUiKitMetrics::ItemSlotDimmedArtAlpha);
		}
		// One ring, the strongest state's: a drag's verdict, then the selection, then an open container.
		const auto SetRing = [&Paint](const FLinearColor& Color, float Width, bool bKeyline)
		{
			Paint.Ring = Color;
			Paint.RingWidth = Width;
			Paint.RingKeyline = bKeyline ? Paint.Keyline : FLinearColor::Transparent;
		};
		// Verdict art (retail's ring, arrow or slash) is the verdict: the kit's marks step aside, but High
		// Contrast keeps the verdict's ring under it.
		const bool bArtVerdict = State.bDropArt && (State.Drop == EAcUiItemSlotDrop::Accept ||
			State.Drop == EAcUiItemSlotDrop::Into || State.Drop == EAcUiItemSlotDrop::Reject);
		if (bArtVerdict)
		{
			// Nothing tints the item under the art (the pointer is over the target, so no hover wash).
			Paint.Wash = FLinearColor::Transparent;
			if (bHighContrast)
			{
				SetRing(State.Drop == EAcUiItemSlotDrop::Reject ? Token(TEXT("color.negative")) : Gold,
					AcUiKitMetrics::SelectedEdgeWidth, true);
			}
		}
		else
		{
			switch (State.Drop)
			{
			case EAcUiItemSlotDrop::Reject:
				Paint.Wash = Token(TEXT("slot.rejectScrim"));
				SetRing(Token(TEXT("color.negative")), AcUiKitMetrics::SelectedEdgeWidth, true);
				break;
			case EAcUiItemSlotDrop::Accept:
			case EAcUiItemSlotDrop::Into:
				Paint.Wash = Token(TEXT("slot.acceptWash"));
				SetRing(Gold, AcUiKitMetrics::SelectedEdgeWidth, true);
				Paint.bIntoArrow = State.Drop == EAcUiItemSlotDrop::Into;
				break;
			case EAcUiItemSlotDrop::Legal:
				SetRing(Gold, AcUiKitMetrics::ItemSlotLegalRingWidth, false);
				break;
			case EAcUiItemSlotDrop::InsertBefore:
			case EAcUiItemSlotDrop::InsertAfter:
				Paint.InsertBar = Token(TEXT("color.accent"));
				Paint.bInsertAfter = State.Drop == EAcUiItemSlotDrop::InsertAfter;
				break;
			default:
				break;
			}
		}
		if (Paint.RingWidth <= 0.0f && State.bSelected)
		{
			SetRing(Gold, AcUiKitMetrics::SelectedEdgeWidth, true);
		}
		else if (Paint.RingWidth <= 0.0f && State.bLocked && !State.bEmpty)
		{
			// An item in a place not open to it (a sigil slot locked again): a warning ring.
			SetRing(Token(TEXT("color.warning")), AcUiKitMetrics::SelectedEdgeWidth, true);
		}
		else if (Paint.RingWidth <= 0.0f && State.bOpen)
		{
			SetRing(Gold, AcUiKitMetrics::SelectedEdgeWidth, false);
		}
		if (State.Check == EAcUiItemSlotCheck::Hollow)
		{
			Paint.CheckFill = WithAlpha(Paint.Keyline, AcUiKitMetrics::ItemSlotHollowCheckAlpha);
			Paint.CheckRim = Gold;
		}
		else if (State.Check == EAcUiItemSlotCheck::Checked)
		{
			Paint.CheckFill = Gold;
			Paint.CheckRim = Paint.Keyline;
			Paint.CheckTick = Paint.Keyline;
		}
		return Paint;
	}

	FLinearColor ShellFocusEdge(bool bHighContrast)
	{
		return AcTextStyle::PaletteColor(EAcPaletteRole::Text, bHighContrast);
	}

	void ApplyShellFocusEdge(FButtonStyle& Style, bool bHighContrast)
	{
		const FLinearColor Edge = ShellFocusEdge(bHighContrast);
		const auto EdgeOf = [&Edge](const FSlateBrush& Plate)
		{
			FSlateBrush Brush = Plate;
			if (Brush.DrawAs != ESlateBrushDrawType::RoundedBox)
			{
				// No plate at rest (Ghost) or a flat one: a rounded plate keeps its fill, clear when none.
				Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
				if (Plate.DrawAs == ESlateBrushDrawType::NoDrawType)
				{
					Brush.TintColor = FSlateColor(FLinearColor::Transparent);
				}
				Brush.OutlineSettings.CornerRadii = FVector4(AcUiKitMetrics::ButtonRadius, AcUiKitMetrics::ButtonRadius,
					AcUiKitMetrics::ButtonRadius, AcUiKitMetrics::ButtonRadius);
				Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
			}
			Brush.OutlineSettings.Color = FSlateColor(Edge);
			Brush.OutlineSettings.Width = AcUiKitMetrics::ShellFocusEdgeWidth;
			return Brush;
		};
		Style.SetNormal(EdgeOf(Style.Normal));
		Style.SetHovered(EdgeOf(Style.Hovered));
		Style.SetPressed(EdgeOf(Style.Pressed));
	}

	TOptional<FSlateBrush> MakeClassicCheckRing(const FCheckBoxPaint& Paint, EAcUiCheckBoxSize BoxSize, bool bHovered)
	{
		using namespace AcUiKitMetrics;
		// Only where MakeCheckBoxStyle draws retail's gems, which takes both.
		if (!AcUiClassicArt::FindCheckBox(false) || !AcUiClassicArt::FindCheckBox(true))
		{
			return {};
		}
		FLinearColor Edge = Paint.BoxHoverEdge;
		if (!bHovered)
		{
			Edge.A *= ClassicCheckRingAlpha;
		}
		const float Outer = CheckBoxBoxSize(BoxSize) + 2.0f * ClassicCheckRingOutset;
		return MakePlate(FLinearColor::Transparent, Edge, CheckBoxEdgeWidth, Outer * 0.5f);
	}

	FSlateBrush MakeShellFocusOutline(bool bHighContrast)
	{
		return MakePlate(FLinearColor::Transparent, ShellFocusEdge(bHighContrast), AcUiKitMetrics::ShellFocusEdgeWidth,
			AcUiKitMetrics::ShellFocusOutsetRadius);
	}

	FSlateBrush MakeShellFocusPlate(bool bHighContrast)
	{
		if (const FSlateBrush* const Selected = AcUiClassicArt::FindSelectedRow())
		{
			return *Selected;
		}
		return MakePlate(ResolveListRow(true, bHighContrast).Fill, FLinearColor::Transparent, 0.0f,
			AcUiKitMetrics::ShellFocusOutsetRadius);
	}

	FSlateBrush MakeQuietChoice(bool bHighContrast)
	{
		const FListRowPaint Selected = ResolveListRow(true, bHighContrast);
		constexpr float Strength = 0.45f;
		// Over the other rows' plate, where they have one.
		const FLinearColor Idle = ResolveListRow(false, bHighContrast).Fill;
		const bool bBare = AcUiClassicArt::FindSelectedRow() != nullptr;
		return MakePlate(bBare ? WithAlpha(Selected.Fill, Strength) : FMath::Lerp(Idle, Selected.Fill, Strength),
			WithAlpha(Selected.Edge, 0.6f), AcUiKitMetrics::ListRowEdgeWidth,
			AcUiKitMetrics::ListRowRadius);
	}
}
