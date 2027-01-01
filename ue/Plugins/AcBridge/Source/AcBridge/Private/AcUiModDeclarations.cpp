#include "AcUiModDeclarations.h"

#include "AcBridgeLog.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"

static const TCHAR* const UiModSection = TEXT("UiMod");

/** Whether the game discovered Plugin outside the shipped build (ADR 0050 section 3). */
static bool IsInstalledMod(const IPlugin& Plugin)
{
	if (Plugin.GetType() == EPluginType::External)
	{
		return true;
	}
#if WITH_EDITOR
	// The editor's Mods/ plugins are the in-repo authoring copies: a developer lists the ones to run
	// as installed, so PIE does not always show the sample.
	TArray<FString> DeveloperMods;
	GConfig->GetArray(TEXT("/Script/AcBridge.AcUiModDomain"), TEXT("DeveloperMods"), DeveloperMods, GGameIni);
	return Plugin.GetType() == EPluginType::Mod && DeveloperMods.Contains(Plugin.GetName());
#else
	return Plugin.GetType() == EPluginType::Mod;
#endif
}

namespace AcUiModDeclarations
{
	TArray<FDeclaration> FindInstalled()
	{
		TArray<FDeclaration> Declarations;
		if (GConfig == nullptr)
		{
			return Declarations;
		}
		for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent())
		{
			if (!IsInstalledMod(*Plugin))
			{
				continue;
			}
			// The engine reads a plugin's own Config/Default<Name>.ini into a branch named for it.
			const FConfigFile* Config = GConfig->FindConfigFileWithBaseName(FName(*Plugin->GetName()));
			if (Config == nullptr)
			{
				continue;
			}
			FDeclaration Declaration = Read(Plugin->GetName(), *Config);
			Declaration.DisplayName = Plugin->GetFriendlyName();
			if (Declaration.WidgetClasses.Num() > 0 || Declaration.ThemeOverlays.Num() > 0 ||
				Declaration.LogicClasses.Num() > 0 || Declaration.Hotkeys.Num() > 0)
			{
				Declarations.Add(MoveTemp(Declaration));
			}
		}
		Declarations.Sort([](const FDeclaration& Left, const FDeclaration& Right)
		{
			return Left.ModName.Compare(Right.ModName, ESearchCase::IgnoreCase) < 0;
		});
		return Declarations;
	}

	FDeclaration Read(const FString& ModName, const FConfigFile& Config)
	{
		FDeclaration Declaration;
		Declaration.ModName = ModName;
		Declaration.DisplayName = ModName;
		Config.GetInt(UiModSection, TEXT("MinUiModelVersion"), Declaration.MinUiModelVersion);
		Config.GetArray(UiModSection, TEXT("WidgetClasses"), Declaration.WidgetClasses);
		Config.GetArray(UiModSection, TEXT("ThemeOverlays"), Declaration.ThemeOverlays);
		Config.GetArray(UiModSection, TEXT("LogicClasses"), Declaration.LogicClasses);
		TArray<FString> Hotkeys;
		Config.GetArray(UiModSection, TEXT("Hotkeys"), Hotkeys);
		const auto Bound = [&ModName](TArray<FString>& List, const TCHAR* What)
		{
			if (List.Num() > MaxPerMod)
			{
				UE_LOG(LogAcUi, Warning, TEXT("UI mod %s declares %d %s; only the first %d are used"),
					*ModName, List.Num(), What, MaxPerMod);
				List.SetNum(MaxPerMod);
			}
		};
		Bound(Declaration.LogicClasses, TEXT("logic classes"));
		Bound(Hotkeys, TEXT("hotkeys"));
		for (const FString& Line : Hotkeys)
		{
			FHotkey& Hotkey = Declaration.Hotkeys.AddDefaulted_GetRef();
			FParse::Value(*Line, TEXT("Id="), Hotkey.Id);
			FParse::Value(*Line, TEXT("Name="), Hotkey.Name);
			FParse::Value(*Line, TEXT("Key="), Hotkey.Key);
		}
		return Declaration;
	}

	TArray<FString> Merge(const TArray<FDeclaration>& Declarations,
		TArray<FString> FDeclaration::* List, const TArray<FString>& Explicit,
		int32 UiModelVersion, const TCHAR* What)
	{
		TArray<FString> Merged;
		auto AddOnce = [&Merged](const FString& Path)
		{
			const bool bListed = Merged.ContainsByPredicate([&Path](const FString& Existing)
			{
				return Existing.Equals(Path, ESearchCase::IgnoreCase);
			});
			if (!Path.IsEmpty() && !bListed)
			{
				Merged.Add(Path);
			}
		};
		for (const FDeclaration& Declaration : Declarations)
		{
			const TArray<FString>& Paths = Declaration.*List;
			if (Paths.Num() == 0)
			{
				continue;
			}
			if (Declaration.MinUiModelVersion > UiModelVersion)
			{
				UE_LOG(LogAcUi, Warning,
					TEXT("UI mod %s needs UI model v%d (this build has v%d); its %s are left out"),
					*Declaration.ModName, Declaration.MinUiModelVersion, UiModelVersion, What);
				continue;
			}
			for (const FString& Path : Paths)
			{
				AddOnce(Path);
			}
		}
		for (const FString& Path : Explicit)
		{
			AddOnce(Path);
		}
		return Merged;
	}
}
