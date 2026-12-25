#pragma once

#include "Components/Widget.h"
#include "Kit/AcUiKitTypes.h"
#include "Styling/SlateBrush.h"

#include "AcUiLevelFrame.generated.h"

class SBorder;
class SBox;
class STextBlock;

/**
 * ADR 0046 kit: a creature's or player's level in retail's framed box (the examine panel's
 * BasicCreatureExamineUI.m_levelValueText): a muted "Level" caption over the number in horn, on the inset
 * plate in a 1 px horn edge. Regular sits in the target frame's header, Compact on the world tooltip's
 * title line, Large in the Character sheet's header. SetUnknown shows "???" in muted text (retail's unknown value) for something that has a level
 * no appraisal has given yet, so the box is there before the number arrives; a level of 0 or less collapses it.
 *
 * It shows; it takes no clicks. Repaints itself on a High Contrast, Text Scale or theme change. Name it
 * `<Window><Control>` (TargetLevel). Experimental (ADR 0046 Kit exit: its first consumers are the target
 * frame and the world tooltip).
 */
UCLASS(Experimental, meta = (DisplayName = "Level Frame (Mattekar)"))
class ACBRIDGE_API UAcUiLevelFrame final : public UWidget
{
	GENERATED_BODY()

public:
	UAcUiLevelFrame(const FObjectInitializer& ObjectInitializer);

	/** The level to show; 0 or less hides the frame. Clears the unknown state. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|LevelFrame")
	void SetLevel(int32 InLevel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|LevelFrame")
	int32 GetLevel() const { return Level; }

	/** Show the box with "???": it has a level not known yet. SetLevel replaces it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|LevelFrame")
	void SetUnknown();

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|LevelFrame")
	bool IsUnknown() const { return bUnknown; }

	/** The frame shows: a level above 0, or "???". */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|LevelFrame")
	bool IsShowingLevel() const { return Level > 0 || bUnknown; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|LevelFrame")
	void SetFrameSize(EAcUiLevelFrameSize InFrameSize);

	/** #9476: how much of its outline shows, 0 to 1, for a screen that fades in (UAcUiButton::SetEdgeShare). C++ only. */
	void SetEdgeShare(float Share);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|LevelFrame")
	EAcUiLevelFrameSize GetFrameSize() const { return FrameSize; }

	/** The muted caption over the number ("Level" until set; the Character sheet's says "Character level"). */
	void SetCaption(const FText& InCaption);

	/** #9476: what SetUnknown shows in place of "???" (a list of characters shows a dash); empty puts it back. C++ only. */
	void SetUnknownText(const FText& InUnknownText);

	/** The number as it shows (grouped by the culture). Pure. */
	static FText FormatLevel(int32 InLevel);

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Paint the plate, caption and number from the theme, contrast and Text Scale; collapse with no level. */
	void ApplyTheme();

	UPROPERTY(EditAnywhere, Category = "Level Frame", meta = (AllowPrivateAccess = "true"))
	int32 Level = 0;

	UPROPERTY(EditAnywhere, Category = "Level Frame", meta = (AllowPrivateAccess = "true"))
	bool bUnknown = false;

	UPROPERTY(EditAnywhere, Category = "Level Frame", meta = (AllowPrivateAccess = "true"))
	EAcUiLevelFrameSize FrameSize = EAcUiLevelFrameSize::Regular;

	/** Empty: "???". */
	FText UnknownText;
	/** Empty: "Level". */
	FText Caption;

	UPROPERTY(Transient)
	FSlateBrush PlateBrush;

	TSharedPtr<SBox> SizeBox;
	TSharedPtr<SBorder> Plate;
	TSharedPtr<STextBlock> CaptionBlock;
	TSharedPtr<SBox> NumberBox;
	TSharedPtr<STextBlock> NumberBlock;
	FDelegateHandle PresentationRefreshHandle;
	/** SetEdgeShare. */
	float EdgeShare = 1.0f;
};
