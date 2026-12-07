#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"

#include "AcUiThemeOverlay.generated.h"

/**
 * One colour token's values in a theme overlay: a reference for each contrast variant, in the
 * theme file's grammar (`#rrggbb | #rrggbbaa | <palette-name> | <base>@<alpha>`). An empty
 * variant sets nothing, so the value beneath it (an earlier overlay, theme.json, or the
 * built-in default) stays.
 */
USTRUCT(BlueprintType)
struct ACBRIDGE_API FAcUiThemeOverlayColor
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theme")
	FString Normal;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theme")
	FString HighContrast;
};

/**
 * ADR 0046 P3: a mod's theme overlay. A mod ships one as a data asset and lists
 * its path under `ThemeOverlays` in `[/Script/AcBridge.AcUiThemeSettings]`; it reskins every
 * surface without layout work (docs/ui-mods.md "Theme overlays"). Values merge per token and
 * variant: the built-in defaults, then theme.json, then each listed overlay in order (the last
 * wins), then `ac.Ui.PanelOpacity`. A value the overlay gets wrong is rejected for that token
 * alone; a legibility shortfall it causes is a warning, not a rejection.
 */
UCLASS(BlueprintType, meta = (DisplayName = "Mattekar UI Theme Overlay"))
class ACBRIDGE_API UAcUiThemeOverlay : public UDataAsset
{
	GENERATED_BODY()

public:
	/**
	 * The theme schema version the overlay was written for (AcUiTheme::SchemaVersion). A later
	 * version loads the tokens this build knows and ignores the rest.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Theme", meta = (ClampMin = "1"))
	int32 SchemaVersion = 5;

	/** Colour tokens ("color.accent", "button.fill": the `<group>.<field>` names) to their values. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Theme")
	TMap<FName, FAcUiThemeOverlayColor> Colors;

	/**
	 * Face fields ("face.display", "face.firaSansSizeScale") to their values: a face id this build
	 * ships (each slot takes only some), or a size scale from 0.5 to 2 written as a number.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Theme")
	TMap<FName, FString> Faces;

#if WITH_EDITOR
	/** An edit to an overlay in effect repaints at once. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
