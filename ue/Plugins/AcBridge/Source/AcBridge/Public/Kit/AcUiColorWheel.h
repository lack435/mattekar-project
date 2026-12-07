#pragma once

#include "Components/Widget.h"
#include "Delegates/Delegate.h"
#include "Math/Color.h"

#include "AcUiColorWheel.generated.h"

class SAcUiColorWheel;
class UAcUiColorWheel;

/** The wheel's colour changed (an opaque sRGB colour); bCommitted once the press that changed it ends. */
DECLARE_MULTICAST_DELEGATE_ThreeParams(FAcUiColorWheelEvent, UAcUiColorWheel&, const FColor&, bool);

/**
 * ADR 0046 P3-27c kit: a colour wheel. A disc of hue (around it) and saturation (out from its centre),
 * drawn from the engine's colour-wheel picture darkened to the value, and beside it a strip of value,
 * full at the top. A left press on the disc or the strip picks the colour under the pointer and keeps
 * following it while held: the colour changes as it moves (OnColorChanged, not committed) and is
 * committed when the button is released (or the capture is lost). The pointer is never hidden, scaled
 * or moved. The selector is a 2 px color.text ring with a 1 px slot.keyline ring inside it; the
 * disc and the strip have a control.fieldEdge hairline.
 *
 * It takes no keyboard focus: a window pairs it with a kit text field for "#rrggbb" (the keyboard's
 * and tooling's way in). Repaints itself on a High Contrast or theme change. The colour is opaque sRGB;
 * its HSV mapping is pure (HsvFromColor, ColorFromHsv, DiscOffsetFromHsv, HsvFromDiscOffset).
 *
 * Experimental (mod-facing, may still change: it has one consumer, Chat Settings; ADR 0046 Kit exit).
 */
UCLASS(Experimental, meta = (DisplayName = "Color Wheel (Mattekar)"))
class ACBRIDGE_API UAcUiColorWheel : public UWidget
{
	GENERATED_BODY()

public:
	UAcUiColorWheel(const FObjectInitializer& ObjectInitializer);

	/** Show Color (its alpha ignored). A grey or black keeps the hue (and a black the saturation) shown. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Color Wheel")
	void SetColor(FColor InColor);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Color Wheel")
	FColor GetColor() const { return Color; }

	/** Hue in degrees (R), saturation (G) and value (B) as the wheel shows them. */
	FLinearColor GetHsv() const { return Hsv; }

	/** The colour moved under the pointer (bCommitted false) or the press ended (true). */
	FAcUiColorWheelEvent& OnColorChanged() { return ColorChanged; }

	/** Pure: Color's hue (degrees, 0 to 360), saturation and value (0 to 1), in sRGB. */
	static FLinearColor HsvFromColor(const FColor& InColor);
	/** Pure: the opaque sRGB colour of Hsv, each channel rounded. */
	static FColor ColorFromHsv(const FLinearColor& InHsv);
	/** Pure: where Hsv sits on the disc, from its centre, as a fraction of its radius (x right, y down). */
	static FVector2D DiscOffsetFromHsv(const FLinearColor& InHsv);
	/** Pure: the hue and saturation at Offset on the disc (outside it: its edge), with Value. */
	static FLinearColor HsvFromDiscOffset(const FVector2D& Offset, float Value);

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	friend struct FAcUiColorWheelTestAccess;

	/** Paint the chrome from the current theme and contrast setting. */
	void ApplyTheme();
	void HandleWheelChanged(const FLinearColor& InHsv, bool bCommitted);

	UPROPERTY(EditAnywhere, Category = "Color Wheel", meta = (AllowPrivateAccess = "true"))
	FColor Color = FColor::White;

	FLinearColor Hsv = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
	TSharedPtr<SAcUiColorWheel> MyWheel;
	FAcUiColorWheelEvent ColorChanged;
	FDelegateHandle PresentationRefreshHandle;
};
