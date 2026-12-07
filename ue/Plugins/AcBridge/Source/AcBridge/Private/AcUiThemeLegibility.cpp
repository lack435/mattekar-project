#include "AcUiThemeLegibility.h"

#include "AcUiTheme.h"

/** Every `chat.*` token (schema version 6), kept alive for the pairs that name them. */
static const TArray<FString>& AcUiLegibilityChatTokens()
{
	static const TArray<FString> Value = []()
	{
		TArray<FString> Result;
		for (const FName Token : AcUiTheme::GetTokens())
		{
			const FString Name = Token.ToString();
			if (Name.StartsWith(TEXT("chat.")))
			{
				Result.Add(Name);
			}
		}
		return Result;
	}();
	return Value;
}

namespace
{
	/** A colour as Slate blends it: 8-bit sRGB channels composited in that space (as the tests do). */
	struct FBlended
	{
		double R = 255.0;
		double G = 255.0;
		double B = 255.0;
	};

	FBlended Over(const FBlended& Under, const FLinearColor& Top)
	{
		const FColor Packed = Top.ToFColor(true);
		const double Alpha = FMath::Clamp(static_cast<double>(Top.A), 0.0, 1.0);
		return {Packed.R * Alpha + Under.R * (1.0 - Alpha), Packed.G * Alpha + Under.G * (1.0 - Alpha),
			Packed.B * Alpha + Under.B * (1.0 - Alpha)};
	}

	double LinearChannel(double Value)
	{
		Value /= 255.0;
		return Value <= 0.04045 ? Value / 12.92 : FMath::Pow((Value + 0.055) / 1.055, 2.4);
	}

	double Luminance(const FBlended& Color)
	{
		return 0.2126 * LinearChannel(Color.R) + 0.7152 * LinearChannel(Color.G) + 0.0722 * LinearChannel(Color.B);
	}

	/** WCAG contrast ratio, 1 to 21. */
	double Contrast(const FBlended& A, const FBlended& B)
	{
		const double La = Luminance(A);
		const double Lb = Luminance(B);
		return (FMath::Max(La, Lb) + 0.05) / (FMath::Min(La, Lb) + 0.05);
	}

	constexpr double TextRule = AcUiThemeLegibility::TextRatio;
	constexpr double IndicatorRule = 3.0;
	/** The text highlight against the log it lies on: a cool plate on a warm ground, told apart by hue as much as by light. */
	constexpr double TextHighlightOnLog = 1.4;

	/**
	 * One rule: Foreground on Ground, which sits on Base (none: Ground is over white), in both
	 * variants or in high contrast only. Ground is drawn at no more than GroundAlphaCap.
	 */
	struct FPair
	{
		const TCHAR* Foreground;
		const TCHAR* Ground;
		const TCHAR* Base;
		double Needed;
		bool bHighContrastOnly;
		float GroundAlphaCap = 1.0f;
	};

	/** The lowest alpha a window draws its inset ground at under selectable rows (as the tests measure). */
	constexpr float RowGroundAlpha = 0.96f;
	constexpr float ChatGroundAlpha = AcUiThemeLegibility::ChatGroundAlpha;

	const TArray<FPair>& Pairs()
	{
		static const TArray<FPair> Value = []()
		{
			const TCHAR* const Panel = TEXT("color.panel");
			TArray<FPair> Result;
			// Text roles on the panel itself.
			for (const TCHAR* Role : {TEXT("color.accent"), TEXT("color.accentStrong"), TEXT("color.text"),
				TEXT("color.textMuted"), TEXT("color.lore"), TEXT("color.warning"), TEXT("color.positive"),
				TEXT("color.negative"), TEXT("color.info")})
			{
				Result.Add({Role, Panel, nullptr, TextRule, false});
			}
			// Body text on the plates that carry it, each over the panel.
			for (const TCHAR* Plate : {TEXT("color.panelInset"), TEXT("color.panelRaised"), TEXT("color.panelDanger"),
				TEXT("color.panelPositive"), TEXT("color.accentPlate"), TEXT("color.selection"), TEXT("button.fill"),
				TEXT("button.primaryFill"), TEXT("button.compactFill"), TEXT("button.destructiveFill"),
				TEXT("button.tabFill"), TEXT("button.tabSelectedFill"), TEXT("button.rowFill"),
				TEXT("button.rowSelectedFill")})
			{
				Result.Add({TEXT("color.text"), Plate, Panel, TextRule, false});
			}
			// Edges that carry a state or show where a control is.
			Result.Add({TEXT("color.selectionEdge"), Panel, nullptr, IndicatorRule, false});
			Result.Add({TEXT("color.selectionEdge"), TEXT("color.selection"), Panel, IndicatorRule, false});
			Result.Add({TEXT("button.edge"), Panel, nullptr, IndicatorRule, false});
			Result.Add({TEXT("button.edge"), TEXT("button.fill"), Panel, IndicatorRule, false});
			Result.Add({TEXT("button.destructiveEdge"), Panel, nullptr, IndicatorRule, false});
			Result.Add({TEXT("button.destructiveEdge"), TEXT("button.destructiveFill"), Panel, IndicatorRule, false});
			// A toggled glyph button: its horn edge (accentStrong under the pointer) on its accentPlate fill,
			// and a muted mark drawn on that plate (the Map's Follow crosshair).
			Result.Add({TEXT("color.accent"), TEXT("color.accentPlate"), Panel, IndicatorRule, false});
			Result.Add({TEXT("color.accentStrong"), TEXT("color.accentPlate"), Panel, IndicatorRule, false});
			Result.Add({TEXT("color.textMuted"), TEXT("color.accentPlate"), Panel, IndicatorRule, false});
			// Text fields: the placeholder in the field, the edge beside the panel and the field.
			Result.Add({TEXT("control.placeholder"), TEXT("control.fieldFill"), Panel, TextRule, false});
			Result.Add({TEXT("control.fieldEdge"), Panel, nullptr, IndicatorRule, false});
			Result.Add({TEXT("control.fieldEdge"), TEXT("control.fieldFill"), Panel, IndicatorRule, false});
			// Vital meters: each fill stands out from the track it fills.
			for (const TCHAR* Vital : {TEXT("meter.health"), TEXT("meter.stamina"), TEXT("meter.mana")})
			{
				Result.Add({Vital, TEXT("control.trackFill"), Panel, IndicatorRule, false});
			}
			// Check boxes: the mark stands out in the well, at rest and under the pointer.
			for (const TCHAR* Well : {TEXT("control.checkFill"), TEXT("control.checkHoverFill")})
			{
				Result.Add({TEXT("control.markEdge"), Well, Panel, IndicatorRule, false});
			}
			// Vellum pages: opaque, so nothing beneath shows. Ink reads on the page, its rule shows,
			// and a plated button stands out on it as a button.
			for (const TCHAR* Ink : {TEXT("document.ink"), TEXT("document.inkMuted"), TEXT("document.link")})
			{
				Result.Add({Ink, TEXT("document.ground"), nullptr, TextRule, false});
			}
			Result.Add({TEXT("document.rule"), TEXT("document.ground"), nullptr, IndicatorRule, false});
			for (const TCHAR* Plate : {TEXT("button.fill"), TEXT("button.compactFill"), TEXT("button.destructiveFill")})
			{
				Result.Add({Plate, TEXT("document.ground"), nullptr, IndicatorRule, false});
			}
			// Chat lines (schema version 6): each kind's colour reads on the log's ground.
			for (const FString& Chat : AcUiLegibilityChatTokens())
			{
				Result.Add({*Chat, TEXT("color.panelInset"), nullptr, TextRule, false, ChatGroundAlpha});
			}
			// Selected text in the chat log (schema version 9): the highlight stands off the log's ground, and each
			// kind's colour reads on it (3:1: selected text is read for a moment, then copied).
			Result.Add({TEXT("color.textHighlight"), TEXT("color.panelInset"), nullptr, TextHighlightOnLog, false, ChatGroundAlpha});
			for (const FString& Chat : AcUiLegibilityChatTokens())
			{
				Result.Add({*Chat, TEXT("color.textHighlight"), nullptr, IndicatorRule, false});
			}
			// Portal violet (schema version 10): a glyph's portal stands out from the panel, as an indicator does.
			Result.Add({TEXT("color.portal"), Panel, nullptr, IndicatorRule, false});
			// Lifestone blue (schema version 11): the same, for a lifestone.
			Result.Add({TEXT("color.lifestone"), Panel, nullptr, IndicatorRule, false});
			// High contrast: a plate that marks a state stands out from each ground a window uses, the
			// panel and the inset at the alpha rows draw it (the selection plate 2:1, its edge carrying
			// the rest; accentPlate has no edge, so 3:1).
			for (const TCHAR* StateGround : {Panel, TEXT("color.panelInset")})
			{
				const float Cap = FCString::Strcmp(StateGround, Panel) == 0 ? 1.0f : RowGroundAlpha;
				Result.Add({TEXT("color.selection"), StateGround, nullptr, 2.0, true, Cap});
				Result.Add({TEXT("color.accentPlate"), StateGround, nullptr, IndicatorRule, true, Cap});
			}
			return Result;
		}();
		return Value;
	}
}

namespace AcUiThemeLegibility
{
	TArray<FShortfall> Find(const FAcUiResolvedTheme& Theme)
	{
		TArray<FShortfall> Shortfalls;
		for (const bool bHighContrast : {false, true})
		{
			for (const FPair& Pair : Pairs())
			{
				if (Pair.bHighContrastOnly && !bHighContrast)
				{
					continue;
				}
				const FLinearColor* Foreground = Theme.Find(Pair.Foreground, bHighContrast);
				const FLinearColor* Ground = Theme.Find(Pair.Ground, bHighContrast);
				const FLinearColor* Base = Pair.Base != nullptr ? Theme.Find(Pair.Base, bHighContrast) : nullptr;
				if (Foreground == nullptr || Ground == nullptr || (Pair.Base != nullptr && Base == nullptr))
				{
					continue;
				}
				const FBlended Under = Base != nullptr ? Over(FBlended(), *Base) : FBlended();
				FLinearColor GroundColor = *Ground;
				GroundColor.A = FMath::Min(GroundColor.A, Pair.GroundAlphaCap);
				const FBlended Plate = Over(Under, GroundColor);
				const double Ratio = Contrast(Over(Plate, *Foreground), Plate);
				if (Ratio < Pair.Needed)
				{
					FShortfall Shortfall;
					Shortfall.Foreground = Pair.Foreground;
					Shortfall.Ground = Pair.Ground;
					Shortfall.Base = Pair.Base != nullptr ? FName(Pair.Base) : NAME_None;
					Shortfall.bHighContrast = bHighContrast;
					Shortfall.Ratio = Ratio;
					Shortfall.Needed = Pair.Needed;
					Shortfalls.Add(Shortfall);
				}
			}
		}
		return Shortfalls;
	}

	double ContrastOn(const FLinearColor& Foreground, FName GroundToken, float GroundAlphaCap,
		const FAcUiResolvedTheme& Theme, bool bHighContrast)
	{
		const FLinearColor* Ground = Theme.Find(GroundToken, bHighContrast);
		if (Ground == nullptr)
		{
			return 0.0;
		}
		FLinearColor GroundColor = *Ground;
		GroundColor.A = FMath::Min(GroundColor.A, GroundAlphaCap);
		const FBlended Plate = Over(FBlended(), GroundColor);
		return Contrast(Over(Plate, Foreground), Plate);
	}

	FString Describe(const FShortfall& Shortfall)
	{
		return FString::Printf(TEXT("%s (%s) on %s is %.2f:1 (needs %g)"), *Shortfall.Foreground.ToString(),
			Shortfall.bHighContrast ? TEXT("highContrast") : TEXT("normal"), *Shortfall.Ground.ToString(),
			Shortfall.Ratio, Shortfall.Needed);
	}
}
