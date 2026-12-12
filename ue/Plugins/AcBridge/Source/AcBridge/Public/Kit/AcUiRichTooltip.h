#pragma once

#include "Components/Widget.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiRichTooltip.generated.h"

class SBox;
class UMaterialInterface;
class UTexture2D;
struct FSlateBrush;

/** What a line of a rich tooltip is (UAcUiRichTooltip), which decides its face and colour. */
UENUM(BlueprintType)
enum class EAcUiRichTooltipLineKind : uint8
{
	/** What the tooltip is about (an item's name): body text, a size up. */
	Title,
	/** A short line under the title (its kind, how many): muted caption text. */
	Subtitle,
	/** A small heading over the rows under it ("Compared with Fire Axe"): horn caption text. */
	Section,
	/** A label on the left and its value on the right, the value in its tone. */
	Row,
	/** A sentence that wraps (an inscription, a hint), in its tone. */
	Note,
	/** A quiet rule between groups. */
	Separator,
	/**
	 * The lines after it start another column beside the one before (each column as wide as a
	 * one-column tooltip), for content too tall to read in one; a second break starts a third, and
	 * so on. Draws nothing itself.
	 */
	ColumnBreak,
	/**
	 * A row of small glyph badges (FAcUiRichTooltipLine::Badges) in place of words, at the line's end (where a row's
	 * value sits): each its layers, every layer in its own theme colour (a portal's restrictions, #4642 follow-up).
	 */
	Badges,
};

/** One layer of a badge: a white texture the kit tints with a theme colour token's value. */
USTRUCT(BlueprintType)
struct FAcUiRichTooltipBadgeLayer
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UTexture2D> Texture = nullptr;

	/** A theme colour token (color.text, color.portal, color.negative, ...); None draws it in color.text. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FName ColorToken;

	bool operator==(const FAcUiRichTooltipBadgeLayer& Other) const
	{
		return Texture == Other.Texture && ColorToken == Other.ColorToken;
	}
};

/**
 * One badge on a Badges line: its layers drawn over each other in order, each tinted by its theme token, so a badge
 * follows the theme and High Contrast. Label says what it means: it is never drawn, but screen readers and ToText
 * read it.
 */
USTRUCT(BlueprintType)
struct FAcUiRichTooltipBadge
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TArray<FAcUiRichTooltipBadgeLayer> Layers;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FText Label;

	bool operator==(const FAcUiRichTooltipBadge& Other) const
	{
		return Layers == Other.Layers && Label.EqualTo(Other.Label);
	}
};

/** One line of a rich tooltip. */
USTRUCT(BlueprintType)
struct FAcUiRichTooltipLine
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	EAcUiRichTooltipLineKind Kind = EAcUiRichTooltipLineKind::Row;

	/** A row's label; every other kind's words. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FText Text;

	/** A row's value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FText Value;

	/** A row's value colour, or a note's. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	EAcUiTone Tone = EAcUiTone::Normal;

	/** A row's optional icon (a spell's), drawn small before its label; null draws none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UTexture2D> Icon = nullptr;

	/**
	 * A note's words to set apart in the accent colour, a key's as on an item slot (#3174: "Ctrl" in "Hold Ctrl
	 * for more detail."); every place they appear, whatever their case. Empty (the default) sets none apart.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FText Emphasis;

	/** A Badges line's badges, in order; empty on every other kind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TArray<FAcUiRichTooltipBadge> Badges;

	/**
	 * Drawn under a row's Icon (a Reversed spell's red rim, #7821), at its size times the material's Expand
	 * parameter, centred; null draws none.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TObjectPtr<UMaterialInterface> IconRim = nullptr;

	bool operator==(const FAcUiRichTooltipLine& Other) const
	{
		return Kind == Other.Kind && Tone == Other.Tone && Icon == Other.Icon && IconRim == Other.IconRim &&
			Text.EqualTo(Other.Text) &&
			Value.EqualTo(Other.Value) && Emphasis.EqualTo(Other.Emphasis) && Badges == Other.Badges;
	}
};

/**
 * What a rich tooltip shows, top to bottom (UAcUiRichTooltip; UAcTooltipWidget::ApplyRich). Build it
 * with the helpers: Content.AddTitle(Name).AddRow(Label, Value).
 */
USTRUCT(BlueprintType)
struct ACBRIDGE_API FAcUiRichTooltipContent
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TArray<FAcUiRichTooltipLine> Lines;

	/**
	 * C++ only (#2238): each column's measure before Text Scale, the width its lines wrap at and its
	 * widest; 0 (the default) is the kit's own (AcUiKitMetrics::RichTooltipMaxWidth). A builder fitting a
	 * tall tooltip to the screen narrows it so one more column fits beside the others.
	 */
	float ColumnMeasure = 0.0f;

	FAcUiRichTooltipContent& AddTitle(const FText& Text);
	FAcUiRichTooltipContent& AddSubtitle(const FText& Text);
	FAcUiRichTooltipContent& AddSection(const FText& Text);
	FAcUiRichTooltipContent& AddRow(const FText& Label, const FText& Value, EAcUiTone Tone = EAcUiTone::Normal,
		UTexture2D* Icon = nullptr, UMaterialInterface* IconRim = nullptr);
	FAcUiRichTooltipContent& AddNote(const FText& Text, EAcUiTone Tone = EAcUiTone::Muted,
		const FText& Emphasis = FText::GetEmpty());
	/** A row of glyph badges (nothing when Badges is empty). */
	FAcUiRichTooltipContent& AddBadges(const TArray<FAcUiRichTooltipBadge>& Badges);
	/** A rule, unless the content is empty or already ends in one. */
	FAcUiRichTooltipContent& AddSeparator();
	/**
	 * Start the next column, unless the content is empty or already ends in a break. A rule just
	 * before it is dropped: a column never ends in one.
	 */
	FAcUiRichTooltipContent& AddColumnBreak();

	bool IsEmpty() const { return Lines.IsEmpty(); }
	/**
	 * The words, a line each ("Label: Value" for a row, the label alone when it has no value), for
	 * tooling and plain-text readers; a column break adds none.
	 */
	FText ToText() const;

	bool operator==(const FAcUiRichTooltipContent& Other) const
	{
		return Lines == Other.Lines && ColumnMeasure == Other.ColumnMeasure;
	}
	bool operator!=(const FAcUiRichTooltipContent& Other) const { return !(*this == Other); }
};

/**
 * ADR 0046 P3 kit: a rich tooltip's body, the lines of an FAcUiRichTooltipContent laid out as a
 * title, subtitles, section headings, label-and-value rows (with an optional small icon), wrapping
 * notes and rules, each painted from the theme, in one column or, after each column break, one
 * more beside it. The shared tooltip surface shows one for a widget registered with
 * UAcTooltipWidget::ApplyRich; a window may also place one itself. It never takes a click or the
 * keyboard. Its width grows with Text Scale and wraps notes at a readable measure.
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. Stable (ADR 0046 Contracts: its
 * reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Rich Tooltip (Mattekar)"))
class ACBRIDGE_API UAcUiRichTooltip : public UWidget
{
	GENERATED_BODY()

public:
	UAcUiRichTooltip(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Rich Tooltip")
	void SetContent(const FAcUiRichTooltipContent& InContent);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Rich Tooltip")
	FAcUiRichTooltipContent GetContent() const { return Content; }

	/**
	 * C++ only (#2211): lay the lines out across the width the widget is given, for a body placed in a
	 * frame of a set width (the target frame's Details): one column fills it, values at its right edge,
	 * and the wrapping lines (a row's label too) wrap at it. Off (the default), the lines keep the tooltip's own measure.
	 */
	void SetFillsWidth(bool bInFillsWidth);

	/**
	 * C++ only (#2475 S2): while it fills its frame, the width it is laid out at, in layout units, so its lines wrap
	 * there on the paint that shows them (a HUD panel's settle pass gives it, UAcHudPanel::NativeSettleMeasure). 0
	 * (the default) leaves them to wrap at their last paint's width, a frame late. True when it changed.
	 */
	bool SetFillWidth(float Width);

	/**
	 * C++ only (#2238), for a builder fitting its content to the room it has: the layout units at the
	 * current Text Scale. The default column measure (a column's widest and the width its lines wrap
	 * at), the space between columns, and the height Line takes in a column of measure ColumnWidth: its
	 * wrapped lines in the line's own font (words wrapped as the text block wraps them) and its gaps.
	 */
	static float GetDefaultColumnWidth();
	static float GetColumnSpacing();
	static float MeasureLineHeight(const FAcUiRichTooltipLine& Line, float ColumnWidth);
	/**
	 * C++ only (#2238): Text cut at a word so a note of it wraps to at most MaxLines lines in a column of
	 * measure ColumnWidth, with "..." after it; Text itself when it already fits.
	 */
	static FText ShortenNote(const FText& Text, int32 MaxLines, float ColumnWidth);
	/**
	 * C++ only (#7751): how a row's label and value share Room (layout units, the gap between them taken out) in a
	 * body that fills its frame, given the widths each needs on one line: both fit, the label takes its width and the
	 * value the rest; else whichever fits in half takes its width and the other the rest (wrapping there); else half
	 * each. X is the label's, Y the value's; they add up to Room.
	 */
	static FVector2f SplitRowWidths(float Room, float LabelWidth, float ValueWidth);

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Lay the lines out again in the current theme, contrast and Text Scale. */
	void RebuildLines();

	UPROPERTY(EditAnywhere, Category = "Rich Tooltip", meta = (AllowPrivateAccess = "true"))
	FAcUiRichTooltipContent Content;

	TSharedPtr<SBox> MyBox;
	bool bFillsWidth = false;
	/** The width SetFillWidth gave (0: none), in whole layout units. */
	float FillWidth = 0.0f;
	/** The row icons' brushes, alive while the lines that draw them are. */
	TArray<TSharedPtr<FSlateBrush>> IconBrushes;
	FDelegateHandle PresentationRefreshHandle;
};
