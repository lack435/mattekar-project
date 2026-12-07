#pragma once

#include "Containers/UnrealString.h"

struct FSlateBrush;

/**
 * ADR 0046 P3-30: the Mattekar emblem for the pre-world and loading screens (ADR 0007).
 *
 * The emblem ships as a plain PNG under Content/Slate/Brand/Mattekar (written by
 * tools/make_brand_assets.py), staged as UFS by the engine's Slate module rule for
 * $(ProjectDir)/Content/Slate, the same way the theme's faces ship (AcUiThemeFonts). There is no
 * texture asset: the file is read into a transient texture when a screen is built.
 */
namespace AcUiBrandImage
{
	/** Where the shipped brand images are read: <ProjectContentDir>/Slate/Brand/Mattekar. */
	FString BrandDirectory();

	/**
	 * A Size x Size brush of the emblem in Directory, on a transient texture read from its file. False,
	 * with OutBrush untouched, when the file is missing or unreadable; that is logged once, by path.
	 */
	bool MakeEmblemBrush(const FString& Directory, float Size, FSlateBrush& OutBrush);

	/**
	 * The same, of the emblem's plain white silhouette (mattekar_emblem_mono.png): the brightness
	 * calibration tints it to one grey per symbol (#1961 part 2).
	 */
	bool MakeMonoEmblemBrush(const FString& Directory, float Size, FSlateBrush& OutBrush);
}
