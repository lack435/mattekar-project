#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class FConfigFile;

/**
 * What installed UI mods declare about themselves (ADR 0050 section 3): each mod's own
 * `Config/Default<Name>.ini`, section `[UiMod]`, read from the plugin's config branch.
 *
 *   [UiMod]
 *   MinUiModelVersion=14
 *   +WidgetClasses=/MyMod/UI/WBP_MyPanel.WBP_MyPanel_C
 *   +ThemeOverlays=/MyMod/UI/DA_MyTheme.DA_MyTheme
 *   +LogicClasses=/MyMod/BP_MyLogic.BP_MyLogic_C
 *   +Hotkeys=(Id="Toggle",Name="Start or Stop",Key="Ctrl+B")
 *
 * The mod loader and the theme overlay load merge these ahead of their explicit config
 * lists, so a player never edits an ini to install a mod.
 */
namespace AcUiModDeclarations
{
	/** The most logic classes, and the most hotkeys, one mod may declare; the rest are left out with a warning. */
	inline constexpr int32 MaxPerMod = 16;

	/** One declared hotkey (#10577), as written: AcUiModActions checks it. */
	struct FHotkey
	{
		FString Id;
		FString Name;
		/** The suggested key, "Ctrl+Shift+B"; empty for none. */
		FString Key;
	};

	/** One mod's `[UiMod]` section. */
	struct FDeclaration
	{
		FString ModName;
		/** The plugin's FriendlyName. */
		FString DisplayName;
		int32 MinUiModelVersion = 0;
		TArray<FString> WidgetClasses;
		TArray<FString> ThemeOverlays;
		TArray<FString> LogicClasses;
		TArray<FHotkey> Hotkeys;
	};

	/**
	 * The declarations of every enabled plugin the game discovered outside the shipped build:
	 * External plugins (`-PLUGIN=`) and, in a packaged game, plugins under `Mattekar/Mods/`. In
	 * the editor a `Mods/` plugin (the in-repo sample) declares nothing unless the developer lists it:
	 * `[/Script/AcBridge.AcUiModDomain] +DeveloperMods=<plugin>` in the Game config. Sorted by mod name.
	 */
	TArray<FDeclaration> FindInstalled();

	/** One mod's section out of its config; both lists held to MaxPerMod. */
	FDeclaration Read(const FString& ModName, const FConfigFile& Config);

	/**
	 * One list in merge order: each declaring mod in name order (its own list order within it),
	 * then Explicit. A mod whose MinUiModelVersion is above UiModelVersion contributes nothing
	 * and is warned about, naming What. A path listed twice is kept at its first place.
	 */
	TArray<FString> Merge(const TArray<FDeclaration>& Declarations,
		TArray<FString> FDeclaration::* List, const TArray<FString>& Explicit,
		int32 UiModelVersion, const TCHAR* What);
}
