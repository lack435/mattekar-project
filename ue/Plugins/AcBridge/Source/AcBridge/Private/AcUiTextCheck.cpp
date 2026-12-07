#include "AcUiTextCheck.h"

#include "Kit/AcUiContextMenu.h"
#include "Components/Border.h"
#include "AcHudPanel.h"
#include "AcUiPanelRegistry.h"

#include "Blueprint/UserWidget.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Internationalization/Regex.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Clipping.h"
#include "Layout/Geometry.h"
#include "Layout/SlateRect.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/Optional.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	/** One row of the rule table: a rule id and the ICU pattern it flags. */
	struct FAcUiTextRuleRow
	{
		const TCHAR* Rule = nullptr;
		const TCHAR* Pattern = nullptr;
		/** Reported, not yet a leak: see FAcUiTextFinding::bAdvisory. */
		bool bAdvisory = false;
	};

	struct FAcUiCompiledTextRule
	{
		FName Rule = NAME_None;
		TOptional<FRegexPattern> Pattern;
		bool bAdvisory = false;
	};

	/** Where a Slate walk writes its runs, and whether it had to stop early. */
	struct FAcUiTextWalk
	{
		FVector2D ViewportOrigin = FVector2D::ZeroVector;
		TArray<FAcUiTextRun>* Runs = nullptr;
		bool bTruncated = false;
		bool bFull = false;
	};
}

/**
 * Developer text a player should never read. Tunable data: add, drop, or tighten rows
 * freely. The panel_id rule is not a pattern; FindLeaks checks it against the registry.
 */
static const FAcUiTextRuleRow GAcUiTextRules[] = {
	// Object ids, type flags, and addresses printed raw ("Item type: 0x00000010").
	{TEXT("hex_id"), TEXT("\\b0x[0-9A-Fa-f]{4,}\\b")},
	// An unformatted printf spec. No space flag, so "50% chance" passes.
	{TEXT("printf_placeholder"), TEXT("%(\\d+\\$)?[-+#0]*\\d*(\\.\\d+)?(ll|l|h|z)?[sdiuxXfeEgcp]")},
	// An unformatted FText argument ("{0} items").
	{TEXT("ftext_placeholder"), TEXT("\\{[0-9A-Za-z_]+\\}")},
	// A template slot left in ("marker <iid>").
	{TEXT("angle_placeholder"), TEXT("<[a-z_]+>")},
	// Dotted lowercase keys (ui.inventory); two-letter segments keep "e.g." out, and a retail keymap's file name
	// (acclient.keymap, the player's own, #3700) is not one.
	{TEXT("internal_key"), TEXT("\\b[a-z][a-z0-9_]+(\\.[a-z][a-z0-9_]+)+\\b(?<!\\.keymap)")},
	// SCREAMING_SNAKE with at least one underscore (AC_INVENTORY_OPERATION_ACCEPTED).
	{TEXT("internal_key"), TEXT("\\b[A-Z][A-Z0-9]*(_[A-Z0-9]+)+\\b")},
	// snake_case with two or more segments.
	{TEXT("internal_key"), TEXT("\\b[a-z][a-z0-9]*(_[a-z0-9]+)+\\b")},
	// A C++ enum qualifier (EAcSomething::).
	{TEXT("internal_key"), TEXT("\\bE[A-Z]\\w+::")},
	// Protocol counters and ids read out with their number ("request 42", "marker 1234567").
	{TEXT("internal_counter"), TEXT("(?i)\\b(request|marker|iid|gid|wcid|seq|generation)\\s+#?[0-9]+")},
	// Roadmap and work-in-progress notes ("Read-only in P1.").
	{TEXT("dev_phase"), TEXT("(?i)\\b(P[0-9]+[a-z]?|ADR ?[0-9]{3,4}|TODO|FIXME|placeholder|not implemented|read-only in)\\b")},
	// ADR 0046 P3, reported until each window's UX pass asserts them: the words of the code and
	// the protocol ("Rejected by the native client", "Dispatch failed validation").
	{TEXT("jargon"), TEXT("(?i)\\b(native client|retail client|authoritative|dispatch(ed|ing)?|snapshot|failed validation)\\b"), true},
	// Protocol ids read out ("Contract #12", "UST 3").
	{TEXT("jargon"), TEXT("(?i)(\\bcontract\\s*#\\s*[0-9]+|\\bust\\s+[0-9]+\\b)"), true},
	// A word of four or more capitals, which is not sentence case (ADR 0046 section 9). A valid
	// Roman numeral (VIII, XVIII) passes; a word of those letters that is not one (CIVIL) does
	// not. The lookbehind makes the numeral take at least one letter, since every part of it is
	// optional. The display face's small caps are drawn from mixed-case text, so they never match.
	{TEXT("all_caps"), TEXT("\\b(?!(?:M{0,4}(?:CM|CD|D?C{0,3})(?:XC|XL|L?X{0,3})(?:IX|IV|V?I{0,3}))(?<=[MDCLXVI])\\b)[A-Z]{4,}\\b"), true},
};

static const FName GAcUiPanelIdRule(TEXT("panel_id"));

static const TArray<FAcUiCompiledTextRule>& GetCompiledUiTextRules()
{
	static const TArray<FAcUiCompiledTextRule> Compiled = []()
	{
		TArray<FAcUiCompiledTextRule> Rules;
		for (const FAcUiTextRuleRow& Row : GAcUiTextRules)
		{
			FAcUiCompiledTextRule& Rule = Rules.AddDefaulted_GetRef();
			Rule.Rule = FName(Row.Rule);
			Rule.Pattern.Emplace(FString(Row.Pattern));
			Rule.bAdvisory = Row.bAdvisory;
		}
		return Rules;
	}();
	return Compiled;
}

/**
 * The run is exactly a registry id that reads as an identifier (a CamelCase compound or a
 * dotted id). A plain word such as "Chat" or "Magic" is also a fine title, so it passes.
 */
static bool IsUiPanelIdLeak(const FString& Trimmed)
{
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		const FString Id = Descriptor.Id.ToString();
		if (!Trimmed.Equals(Id, ESearchCase::CaseSensitive))
		{
			continue;
		}
		if (Id.Contains(TEXT(".")))
		{
			return true;
		}
		for (int32 Index = 1; Index < Id.Len(); ++Index)
		{
			if (FChar::IsUpper(Id[Index]))
			{
				return true;
			}
		}
		return false;
	}
	return false;
}

void AcUiTextCheck::FindLeaks(const FString& Run, TArray<FAcUiTextFinding>& OutFindings)
{
	OutFindings.Reset();
	for (const FAcUiCompiledTextRule& Rule : GetCompiledUiTextRules())
	{
		FRegexMatcher Matcher(Rule.Pattern.GetValue(), Run);
		while (Matcher.FindNext())
		{
			const int32 Begin = Matcher.GetMatchBeginning();
			FAcUiTextFinding& Finding = OutFindings.AddDefaulted_GetRef();
			Finding.Rule = Rule.Rule;
			Finding.Match = Run.Mid(Begin, Matcher.GetMatchEnding() - Begin);
			Finding.bAdvisory = Rule.bAdvisory;
		}
	}
	const FString Trimmed = Run.TrimStartAndEnd();
	if (IsUiPanelIdLeak(Trimmed))
	{
		FAcUiTextFinding& Finding = OutFindings.AddDefaulted_GetRef();
		Finding.Rule = GAcUiPanelIdRule;
		Finding.Match = Trimmed;
	}
}

static void AddUiTextRun(FAcUiTextWalk& Walk, const FString& Text, FName WidgetType,
	const FIntRect& RectPx, int32 OverflowPx = 0, bool bElided = false)
{
	if (Text.TrimStartAndEnd().IsEmpty())
	{
		return;
	}
	if (Walk.Runs->Num() >= AcUiTextCheck::MaxRunsPerPanel)
	{
		Walk.bTruncated = true;
		Walk.bFull = true;
		return;
	}
	FAcUiTextRun& Run = Walk.Runs->AddDefaulted_GetRef();
	// Findings come from the whole text, so clipping the report never hides a leak.
	AcUiTextCheck::FindLeaks(Text, Run.Findings);
	Run.bTruncated = Text.Len() > AcUiTextCheck::MaxRunChars;
	Run.Text = Run.bTruncated ? Text.Left(AcUiTextCheck::MaxRunChars) : Text;
	Run.WidgetType = WidgetType;
	Run.RectPx = RectPx;
	Run.OverflowPx = OverflowPx;
	Run.bElided = bElided;
	Walk.bTruncated |= Run.bTruncated;
}

/** The text block ends in an ellipsis by design (a kit list cell, AcUiTextCheck::ElidingTextTag). */
static bool IsUiElidingText(const SWidget& Widget)
{
	for (const TSharedRef<FTagMetaData>& Tag : Widget.GetAllMetaData<FTagMetaData>())
	{
		if (Tag->Tag == FName(AcUiTextCheck::ElidingTextTag))
		{
			return true;
		}
	}
	return false;
}

static void WalkUiTextTree(SWidget& Widget, const FGeometry& Geometry, const FSlateRect& Clip,
	FAcUiTextWalk& Walk)
{
	if (Walk.bFull || !Widget.GetVisibility().IsVisible())
	{
		return;
	}
	const FVector2D Position(Geometry.GetAbsolutePosition());
	const FVector2D Size(Geometry.GetAbsoluteSize());
	if (Size.X <= 0.0 || Size.Y <= 0.0)
	{
		return;
	}
	bool bOnScreen = false;
	const FSlateRect Shown = FSlateRect(Position, Position + Size).IntersectionWith(Clip, bOnScreen);
	FSlateRect ChildClip = Clip;
	const EWidgetClipping Clipping = Widget.GetClipping();
	if (Clipping == EWidgetClipping::ClipToBounds || Clipping == EWidgetClipping::ClipToBoundsAlways)
	{
		if (!bOnScreen)
		{
			// A clipping widget scrolled or pushed out of its parent's bounds shows nothing.
			return;
		}
		ChildClip = Shown;
	}
	const FName Type = Widget.GetType();
	const FIntRect RectPx = AcUiPanels::AbsoluteToViewportPx(Walk.ViewportOrigin, Position, Size);
	if (Type == STextBlock::StaticWidgetClass().GetWidgetType())
	{
		if (bOnScreen)
		{
			// Slate arranges a child no wider than its slot, so text wider than its box is cut
			// off (or runs under its neighbour). Text that wraps asks for its box's width, so
			// it passes; a word too long to wrap does not. Text built to end in an ellipsis
			// there is shortened on purpose: elided, not cut off.
			const double Shortfall = Widget.GetDesiredSize().X - Geometry.GetLocalSize().X;
			const bool bShort = Shortfall > 1.0;
			const bool bElided = bShort && IsUiElidingText(Widget);
			const int32 OverflowPx = bShort && !bElided ? FMath::RoundToInt(Shortfall * Geometry.Scale) : 0;
			AddUiTextRun(Walk, static_cast<STextBlock&>(Widget).GetText().ToString(), Type, RectPx, OverflowPx,
				bElided);
		}
		return;
	}
	// Editable text: only the designer's hint is scanned, never what was typed.
	if (Type == SEditableText::StaticWidgetClass().GetWidgetType())
	{
		if (bOnScreen)
		{
			AddUiTextRun(Walk, static_cast<SEditableText&>(Widget).GetHintText().ToString(),
				TEXT("SEditableText.Hint"), RectPx);
		}
		return;
	}
	if (Type == SMultiLineEditableText::StaticWidgetClass().GetWidgetType())
	{
		if (bOnScreen)
		{
			AddUiTextRun(Walk, static_cast<SMultiLineEditableText&>(Widget).GetHintText().ToString(),
				TEXT("SMultiLineEditableText.Hint"), RectPx);
		}
		return;
	}
	// A scroll panel culls off-screen children before Paint updates their cached geometry.
	// Arrange from the parent's current geometry instead: an old on-screen rect must not
	// make a now-hidden row appear visible, or compare its new font against its old width.
	FArrangedChildren Children(EVisibility::Visible);
	Widget.ArrangeChildren(Geometry, Children);
	for (int32 Index = 0; Index < Children.Num() && !Walk.bFull; ++Index)
	{
		const FArrangedWidget& Child = Children[Index];
		WalkUiTextTree(Child.Widget.Get(), Child.Geometry, ChildClip, Walk);
	}
}

/** The id label UAcHudPanel::NativePaint draws over fallback chrome: 18 units tall, >= 80 wide. */
static FIntRect GetPaintedIdLabelRectPx(const FAcUiPanelState& State)
{
	const FIntPoint FrameSize = State.RectPx.Size();
	const double UnitsWidth = State.RectUnits.GetSize().X;
	const double Scale = UnitsWidth > 0.0 ? FrameSize.X / UnitsWidth : 1.0;
	const FIntPoint LabelSize(FMath::Max(FrameSize.X, FMath::RoundToInt(80.0 * Scale)),
		FMath::RoundToInt(18.0 * Scale));
	return FIntRect(State.RectPx.Min, State.RectPx.Min + LabelSize);
}

void AcUiTextCheck::CollectVisibleRuns(const UUserWidget& Surface, const FAcUiPanelState& State,
	TArray<FAcUiTextRun>& OutRuns, bool& bOutTruncated)
{
	OutRuns.Reset();
	bOutTruncated = false;
	FAcUiTextWalk Walk;
	Walk.Runs = &OutRuns;
	if (UWorld* World = Surface.GetWorld())
	{
		AcUiPanels::GetViewportOriginAbsolute(*World, Walk.ViewportOrigin);
	}
	if (const UAcHudPanel* Panel = Cast<UAcHudPanel>(&Surface))
	{
		if (State.bHasRect && Panel->GetHudPanelDiagnostics().bPaintsNameStrip)
		{
			AddUiTextRun(Walk, AcUiPanels::GetDisplayName(Panel->GetHudPanelId()).ToString(), TEXT("NativePaint.NameStrip"),
				GetPaintedIdLabelRectPx(State));
		}
	}
	if (const TSharedPtr<SWidget> Root = Surface.GetCachedWidget())
	{
		// Unclipped at the top: only the tree's own clipping widgets hide text.
		constexpr float Unbounded = 1.0e7f;
		WalkUiTextTree(*Root, Root->GetTickSpaceGeometry(),
			FSlateRect(-Unbounded, -Unbounded, Unbounded, Unbounded), Walk);
	}
	// The surface's open kit menu shows above it, outside its tree's Slate: its text is the window's too.
	const UAcUiContextMenu* Menu = UAcUiContextMenu::GetOpenMenu();
	const UBorder* MenuPlate = Menu != nullptr && Menu->GetTypedOuter<UUserWidget>() == &Surface ? Menu->GetPlate() : nullptr;
	if (const TSharedPtr<SWidget> MenuRoot = MenuPlate != nullptr ? MenuPlate->GetCachedWidget() : nullptr)
	{
		constexpr float Unbounded = 1.0e7f;
		WalkUiTextTree(*MenuRoot, MenuRoot->GetTickSpaceGeometry(),
			FSlateRect(-Unbounded, -Unbounded, Unbounded, Unbounded), Walk);
	}
	bOutTruncated = Walk.bTruncated;
}

void AcUiTextCheck::CollectSlateRuns(SWidget& Root, const FVector2D& ViewportOrigin,
	TArray<FAcUiTextRun>& OutRuns, bool& bOutTruncated)
{
	FAcUiTextWalk Walk;
	Walk.Runs = &OutRuns;
	Walk.ViewportOrigin = ViewportOrigin;
	Walk.bFull = OutRuns.Num() >= MaxRunsPerPanel;
	constexpr float Unbounded = 1.0e7f;
	WalkUiTextTree(Root, Root.GetTickSpaceGeometry(),
		FSlateRect(-Unbounded, -Unbounded, Unbounded, Unbounded), Walk);
	bOutTruncated = Walk.bTruncated || Walk.bFull;
}

TSharedRef<FJsonObject> AcUiTextCheck::RunToJson(const FAcUiTextRun& Run)
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("text"), Run.Text);
	Json->SetStringField(TEXT("widget"), Run.WidgetType.ToString());
	const FIntPoint Size = Run.RectPx.Size();
	TArray<TSharedPtr<FJsonValue>> Rect;
	for (const int32 Value : {Run.RectPx.Min.X, Run.RectPx.Min.Y, Size.X, Size.Y})
	{
		Rect.Add(MakeShared<FJsonValueNumber>(Value));
	}
	Json->SetArrayField(TEXT("rect_px"), Rect);
	if (Run.bTruncated)
	{
		Json->SetBoolField(TEXT("truncated"), true);
	}
	if (Run.OverflowPx > 0)
	{
		Json->SetNumberField(TEXT("overflow_px"), Run.OverflowPx);
	}
	if (Run.bElided)
	{
		Json->SetBoolField(TEXT("elided"), true);
	}
	TArray<TSharedPtr<FJsonValue>> Findings;
	for (const FAcUiTextFinding& Finding : Run.Findings)
	{
		const TSharedRef<FJsonObject> FindingJson = MakeShared<FJsonObject>();
		FindingJson->SetStringField(TEXT("rule"), Finding.Rule.ToString());
		FindingJson->SetStringField(TEXT("match"), Finding.Match);
		FindingJson->SetBoolField(TEXT("advisory"), Finding.bAdvisory);
		Findings.Add(MakeShared<FJsonValueObject>(FindingJson));
	}
	Json->SetArrayField(TEXT("findings"), Findings);
	return Json;
}
