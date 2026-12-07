#include "AcUiModDeclarations.h"

#include "AcBridgeLog.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"

static const TCHAR* const UiModSection = TEXT("UiMod");

/** Whether the game discovered Plugin outside the shipped build (ADR 0050 section 3). */
static bool IsInstalledMod(const IPlugin& Plugin)
{
	if (Plugin.GetType() == EPluginType::External)
	{
		return true;
	}
#if WITH_EDITOR
	// The editor's Mods/ plugins are the in-repo authoring copies: developers list them
	// explicitly, so PIE does not always show the sample.
	return false;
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
			FDeclaration Declaration;
			Declaration.ModName = Plugin->GetName();
			Config->GetInt(UiModSection, TEXT("MinUiModelVersion"), Declaration.MinUiModelVersion);
			Config->GetArray(UiModSection, TEXT("WidgetClasses"), Declaration.WidgetClasses);
			Config->GetArray(UiModSection, TEXT("ThemeOverlays"), Declaration.ThemeOverlays);
			if (Declaration.WidgetClasses.Num() > 0 || Declaration.ThemeOverlays.Num() > 0)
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
