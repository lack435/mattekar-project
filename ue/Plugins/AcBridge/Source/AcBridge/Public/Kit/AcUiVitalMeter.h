#pragma once

#include "Components/ProgressBar.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiVitalMeter.generated.h"

/**
 * ADR 0046 P3 kit: a thin meter for one vital (health, stamina or mana) of someone the window
 * lists, such as a fellow. It paints itself from the theme: the vital's meter colour (meter.health,
 * meter.stamina, meter.mana) filling a dark track (control.trackFill) in a 1 px edge
 * (control.fieldEdge), so an empty meter still shows where it is. It takes no clicks.
 *
 * SetValues gives it the vital's current and maximum; it shows their share, and nothing while the
 * maximum is unknown (0). Repaints itself on a High Contrast or theme change. Name it by its slot
 * (SocialFellowHealth0).
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Vital Meter (Mattekar)"))
class ACBRIDGE_API UAcUiVitalMeter : public UProgressBar
{
	GENERATED_BODY()

public:
	UAcUiVitalMeter(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Vital Meter")
	void SetVital(EAcUiVital InVital);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Vital Meter")
	EAcUiVital GetVital() const { return Vital; }

	/** Show Current of Maximum: their share, clamped to the meter (none while Maximum is 0). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Vital Meter")
	void SetValues(int32 InCurrent, int32 InMaximum);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Vital Meter")
	int32 GetCurrent() const { return Current; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Vital Meter")
	int32 GetMaximum() const { return Maximum; }

	/** The share the meter fills, 0 to 1, from its values. Pure. */
	static float ShareOf(int32 InCurrent, int32 InMaximum);

	//~ UWidget
	virtual void SynchronizeProperties() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Paint the track, edge and fill from the theme and contrast setting, for the meter's vital. */
	void ApplyTheme();

	UPROPERTY(EditAnywhere, Category = "Vital Meter", meta = (AllowPrivateAccess = "true"))
	EAcUiVital Vital = EAcUiVital::Health;

	UPROPERTY(EditAnywhere, Category = "Vital Meter", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
	int32 Current = 0;

	UPROPERTY(EditAnywhere, Category = "Vital Meter", meta = (AllowPrivateAccess = "true", ClampMin = "0"))
	int32 Maximum = 0;

	FDelegateHandle PresentationRefreshHandle;
};
