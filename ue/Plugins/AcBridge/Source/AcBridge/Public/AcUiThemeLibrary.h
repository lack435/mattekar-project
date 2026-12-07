#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "AcUiThemeLibrary.generated.h"

/**
 * The UI theme for Blueprint and UI mods (docs/ui-mods.md "Theme colours"). Tokens are the theme
 * file's own "<group>.<field>" names ("color.panel", "meter.health"), so there is one
 * contract; the schema is additive only. Gate on GetThemeSchemaVersion before relying on a
 * token newer than version 1.
 */
UCLASS(meta = (DisplayName = "Mattekar UI Theme"))
class ACBRIDGE_API UAcUiThemeLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * A theme colour in the variant the player's High Contrast setting selects. Returns
	 * Fallback, and logs once, for a token this build does not have.
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Theme", meta = (Keywords = "colour color palette"))
	static FLinearColor GetThemeColor(FName Token, FLinearColor Fallback);

	/**
	 * The font a first-party text role uses on a surface, from the theme's faces, at the
	 * player's Text Scale (Size 0: the role's size on that surface). Role is one of Title,
	 * Brand, Heading, Identity, Body, Lore, Caption, Button, Badge, WindowTitle, Tab; Surface
	 * is Shell, Settings, or Hud. An unknown name logs once and uses Body or Hud. Read it again
	 * when the panel is rebuilt: a Text Scale change or theme reload does not reach it.
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Theme", meta = (Keywords = "font typeface text"))
	static FSlateFontInfo GetThemeFont(FName Role, FName Surface, int32 Size = 0);

	/** The theme schema version this build reads (AcUiTheme::SchemaVersion). */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Theme")
	static int32 GetThemeSchemaVersion();
};
