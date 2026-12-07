#include "AcUiThemeOverlay.h"
#include "AcUiThemeOverlays.h"

#include "AcBridgeLog.h"
#include "AcUiModDeclarations.h"
#include "AcUiModel.h"
#include "AcUiTheme.h"
#include "AcUiThemeSettings.h"

#include "HAL/IConsoleManager.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	/** The settings list as last loaded (held, so a merge never loads and GC never takes them). */
	TArray<TStrongObjectPtr<UAcUiThemeOverlay>> GListedOverlays;
	TArray<FString> GLoadProblems;
#if !UE_BUILD_SHIPPING
	TStrongObjectPtr<UAcUiThemeOverlay> GSessionOverlay;
#endif

	/** The overlay at Path, loading it; null, with the reason, when it is not one. */
	UAcUiThemeOverlay* LoadOverlay(const FSoftObjectPath& Path, FString& OutReason)
	{
		if (Path.IsNull())
		{
			OutReason = TEXT("empty path");
			return nullptr;
		}
		UObject* Object = Path.TryLoad();
		if (Object == nullptr)
		{
			OutReason = TEXT("did not load");
			return nullptr;
		}
		UAcUiThemeOverlay* Overlay = Cast<UAcUiThemeOverlay>(Object);
		if (Overlay == nullptr)
		{
			OutReason = FString::Printf(TEXT("is of class %s, not UAcUiThemeOverlay"), *Object->GetClass()->GetName());
		}
		return Overlay;
	}
}

#if WITH_EDITOR
void UAcUiThemeOverlay::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (AcUiThemeOverlays::Get().Contains(this))
	{
		AcUiTheme::Reload();
	}
}
#endif

namespace AcUiThemeOverlays
{
	bool AreModsEnabled()
	{
		// ac.UiMods lives with the mod widget loader (AcUiModDomain); read it by name.
		const IConsoleVariable* UiMods = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.UiMods"));
		return UiMods == nullptr || UiMods->GetInt() != 0;
	}

	void Load()
	{
		GListedOverlays.Reset();
		GLoadProblems.Reset();
		const UAcUiThemeSettings* Settings = GetDefault<UAcUiThemeSettings>();
		const TArray<FSoftObjectPath> NoPaths;
		const TArray<FSoftObjectPath>& ListedPaths = Settings != nullptr ? Settings->ThemeOverlays : NoPaths;
		if (!AreModsEnabled())
		{
			if (ListedPaths.Num() > 0)
			{
				UE_LOG(LogAcUi, Display, TEXT("Theme: ac.UiMods is 0; %d listed overlay(s) left out"),
					ListedPaths.Num());
			}
			return;
		}
		TArray<FString> Listed;
		for (const FSoftObjectPath& Path : ListedPaths)
		{
			if (Path.IsNull())
			{
				// The merge below skips empty paths; a null listed entry is still a mistake to report.
				const FString Problem = FString::Printf(TEXT("%s: empty path"), *Path.ToString());
				UE_LOG(LogAcUi, Warning, TEXT("Theme: overlay %s; left out"), *Problem);
				GLoadProblems.Add(Problem);
				continue;
			}
			Listed.Add(Path.ToString());
		}
		// Installed mods' declared overlays first (ADR 0050), then the settings list.
		const TArray<FString> Paths = AcUiModDeclarations::Merge(AcUiModDeclarations::FindInstalled(),
			&AcUiModDeclarations::FDeclaration::ThemeOverlays, Listed, UAcUiModel::UiModelVersion,
			TEXT("theme overlays"));
		for (const FString& PathString : Paths)
		{
			const FSoftObjectPath Path(PathString);
			FString Reason;
			if (UAcUiThemeOverlay* Overlay = LoadOverlay(Path, Reason))
			{
				GListedOverlays.Emplace(Overlay);
				continue;
			}
			const FString Problem = FString::Printf(TEXT("%s: %s"), *Path.ToString(), *Reason);
			UE_LOG(LogAcUi, Warning, TEXT("Theme: overlay %s; left out"), *Problem);
			GLoadProblems.Add(Problem);
		}
	}

	TArray<const UAcUiThemeOverlay*> Get()
	{
		TArray<const UAcUiThemeOverlay*> Overlays;
		for (const TStrongObjectPtr<UAcUiThemeOverlay>& Overlay : GListedOverlays)
		{
			if (Overlay.IsValid())
			{
				Overlays.Add(Overlay.Get());
			}
		}
#if !UE_BUILD_SHIPPING
		if (GSessionOverlay.IsValid())
		{
			Overlays.Add(GSessionOverlay.Get());
		}
#endif
		return Overlays;
	}

	const TArray<FString>& GetLoadProblems()
	{
		return GLoadProblems;
	}

	void Shutdown()
	{
		GListedOverlays.Empty();
		GLoadProblems.Empty();
#if !UE_BUILD_SHIPPING
		GSessionOverlay.Reset();
#endif
	}

#if !UE_BUILD_SHIPPING
	bool SetSessionOverlay(const FString& Path, FString& OutError)
	{
		OutError.Reset();
		if (Path.Equals(TEXT("none"), ESearchCase::IgnoreCase))
		{
			GSessionOverlay.Reset();
			AcUiTheme::Reload();
			return true;
		}
		FString Reason;
		UAcUiThemeOverlay* Overlay = LoadOverlay(FSoftObjectPath(Path), Reason);
		if (Overlay == nullptr)
		{
			OutError = FString::Printf(TEXT("overlay %s %s"), *Path, *Reason);
			return false;
		}
		GSessionOverlay.Reset(Overlay);
		AcUiTheme::Reload();
		return true;
	}

	FString GetSessionOverlayPath()
	{
		return GSessionOverlay.IsValid() ? GSessionOverlay->GetPathName() : FString();
	}

	void ClearSessionOverlay()
	{
		if (GSessionOverlay.IsValid())
		{
			GSessionOverlay.Reset();
			AcUiTheme::Reload();
		}
	}
#endif
}
