#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

/**
 * What installed UI mods declare about themselves (ADR 0050 section 3): each mod's own
 * `Config/Default<Name>.ini`, section `[UiMod]`, read from the plugin's config branch.
 *
 *   [UiMod]
 *   MinUiModelVersion=14
 *   +WidgetClasses=/MyMod/UI/WBP_MyPanel.WBP_MyPanel_C
 *   +ThemeOverlays=/MyMod/UI/DA_MyTheme.DA_MyTheme
 *
 * The mod widget loader and the theme overlay load merge these ahead of their explicit config
 * lists, so a player never edits an ini to install a mod.
 */
namespace AcUiModDeclarations
{
	/** One mod's `[UiMod]` section. */
	struct FDeclaration
	{
		FString ModName;
		int32 MinUiModelVersion = 0;
		TArray<FString> WidgetClasses;
		TArray<FString> ThemeOverlays;
	};

	/**
	 * The declarations of every enabled plugin the game discovered outside the shipped build:
	 * External plugins (`-PLUGIN=`) and, in a packaged game, plugins under `Mattekar/Mods/`. In
	 * the editor a `Mods/` plugin (the in-repo sample) declares nothing. Sorted by mod name.
	 */
	TArray<FDeclaration> FindInstalled();

	/**
	 * One list in merge order: each declaring mod in name order (its own list order within it),
	 * then Explicit. A mod whose MinUiModelVersion is above UiModelVersion contributes nothing
	 * and is warned about, naming What. A path listed twice is kept at its first place.
	 */
	TArray<FString> Merge(const TArray<FDeclaration>& Declarations,
		TArray<FString> FDeclaration::* List, const TArray<FString>& Explicit,
		int32 UiModelVersion, const TCHAR* What);
}
