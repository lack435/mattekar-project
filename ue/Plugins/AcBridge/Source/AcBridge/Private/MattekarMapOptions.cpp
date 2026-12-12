// The Map's options and location filters: what the player chose, saved in MattekarUser.ini (machine-wide).
#include "MattekarMapSubsystem.h"

#include "AcBridgeLog.h"
#include "AcMapModel.h"
#include "AcUiWindowManager.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

#include "Engine/GameInstance.h"
#include "Misc/ConfigCacheIni.h"

// The Map's options in MattekarUser.ini (machine-wide, the player's UI settings).
static const TCHAR* const GMapOptionsSection = TEXT("Mattekar.Map");
static const TCHAR* const GMapOptionsVersionKey = TEXT("Version");
static const TCHAR* const GMapClickZoomsInKey = TEXT("ClickZoomsIn");
static constexpr int32 GMapOptionsVersion = 1;
// Each location filter saves as Filter.<key>=True|False. A filter with no saved value (a first run, or a filter added
// after the player saved theirs) takes its default here, so a new filter needs only a row.
static const TCHAR* const GMapFilterKeyPrefix = TEXT("Filter.");
static const TCHAR* const GMapCanonicalFilter = TEXT("canonical");
static const TCHAR* const GMapUserFilter = TEXT("user");
static const TCHAR* const GMapPersonalFilter = TEXT("personal");

namespace
{
	struct FMapFilterDefault
	{
		const TCHAR* Key = nullptr;
		bool bVisible = true;
	};
}

static const FMapFilterDefault GMapFilterDefaults[] =
{
	{TEXT("city"), true},
	{TEXT("outpost"), true},
	{TEXT("portal_hub"), true},
	{TEXT("landmark"), true},
	{TEXT("dungeon"), true},
	// Player feedback: the housing settlements crowd the map, so they show only when asked for.
	{TEXT("settlement"), false},
	{TEXT("lifestone"), true},
	{TEXT("vendor"), true},
	{TEXT("region"), true},
	{GMapCanonicalFilter, true},
	{GMapUserFilter, true},
	{GMapPersonalFilter, true},
};

void UMattekarMapSubsystem::SetClickZoomEnabled(bool bEnabled)
{
	if (bClickZoomsIn == bEnabled)
	{
		return;
	}
	bClickZoomsIn = bEnabled;
	SaveOptions();
	if (Model)
	{
		Model->OnChanged.Broadcast();
	}
}

void UMattekarMapSubsystem::SaveOptions()
{
	if (IsOptionsWriteBlocked())
	{
		return;
	}
	FConfigFile* File = GetOptionsConfig();
	if (!File)
	{
		return;
	}
	File->SetString(GMapOptionsSection, GMapOptionsVersionKey, *FString::FromInt(GMapOptionsVersion));
	File->SetBool(GMapOptionsSection, GMapClickZoomsInKey, bClickZoomsIn);
	for (const FMapFilterDefault& Filter : GMapFilterDefaults)
	{
		File->SetBool(GMapOptionsSection, *(FString(GMapFilterKeyPrefix) + Filter.Key),
			IsLocationFilterOn(Filter.Key));
	}
	FString FlushError;
	if (!bUseTestOptionsConfig && !UMattekarPlayerSettings::FlushUserConfig(FlushError))
	{
		// The options still apply this session; the next change tries the save again.
		UE_LOG(LogAcUi, Warning, TEXT("Map options were not saved: %s"), *FlushError);
	}
}

bool UMattekarMapSubsystem::ApplyLocationFilter(const FString& Key, bool bVisible)
{
	bool* Flag = Key == GMapCanonicalFilter ? &bCanonicalPoisVisible
		: Key == GMapUserFilter ? &bUserPoisVisible
		: Key == GMapPersonalFilter ? &bPersonalMarkersVisible
		: nullptr;
	if (Flag)
	{
		if (*Flag == bVisible)
		{
			return false;
		}
		*Flag = bVisible;
		return true;
	}
	if (bVisible == VisiblePoiCategories.Contains(Key))
	{
		return false;
	}
	if (bVisible)
	{
		VisiblePoiCategories.Add(Key);
	}
	else
	{
		VisiblePoiCategories.Remove(Key);
	}
	return true;
}

bool UMattekarMapSubsystem::IsLocationFilterOn(const FString& Key) const
{
	return Key == GMapCanonicalFilter ? bCanonicalPoisVisible
		: Key == GMapUserFilter ? bUserPoisVisible
		: Key == GMapPersonalFilter ? bPersonalMarkersVisible
		: VisiblePoiCategories.Contains(Key);
}

void UMattekarMapSubsystem::SetOptionsConfigForTesting(FConfigFile* File)
{
	bUseTestOptionsConfig = true;
	TestOptionsConfig = File;
	LoadOptions();
	RebuildPoiFeatures();
}

FConfigFile* UMattekarMapSubsystem::GetOptionsConfig() const
{
	if (bUseTestOptionsConfig)
	{
		return TestOptionsConfig;
	}
	if (!bUserOptionsBound || !GConfig)
	{
		// Not Initialized (a test's subsystem without its own file): nothing is read or saved.
		return nullptr;
	}
	return GConfig->Find(UMattekarPlayerSettings::GetUserConfigFilename());
}

void UMattekarMapSubsystem::LoadOptions()
{
	bool bValue = true;
	const FConfigFile* File = GetOptionsConfig();
	bClickZoomsIn = !File || !File->GetBool(GMapOptionsSection, GMapClickZoomsInKey, bValue) || bValue;
	VisiblePoiCategories.Reset();
	for (const FMapFilterDefault& Filter : GMapFilterDefaults)
	{
		bool bVisible = Filter.bVisible;
		if (File)
		{
			File->GetBool(GMapOptionsSection, *(FString(GMapFilterKeyPrefix) + Filter.Key), bVisible);
		}
		ApplyLocationFilter(Filter.Key, bVisible);
	}
}

bool UMattekarMapSubsystem::IsDungeonRevealAll() const
{
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	return Settings && Settings->GetDungeonMapRevealAll();
}

void UMattekarMapSubsystem::SetDungeonRevealAll(bool bReveal)
{
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	if (!Settings || Settings->GetDungeonMapRevealAll() == bReveal)
	{
		return;
	}
	Settings->SetDungeonMapRevealAll(bReveal);
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* SettingsSubsystem = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			SettingsSubsystem->AdoptDungeonMapRevealAll(bReveal);
		}
	}
	FString Error;
	if (!IsOptionsWriteBlocked() && !bUseTestOptionsConfig && !Settings->SaveValidated(Error))
	{
		// It still applies this session; the next change tries the save again.
		UE_LOG(LogAcUi, Warning, TEXT("Reveal Whole Dungeon Maps was not saved: %s"), *Error);
	}
}

bool UMattekarMapSubsystem::IsOptionsWriteBlocked() const
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		return true;
	}
	const UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(GetWorld());
	return WindowManager && WindowManager->GetLayoutProfiles().IsSessionReadOnly();
}

void UMattekarMapSubsystem::SetPoiCategoryVisible(const FString& Category, bool bVisible)
{
	if (!ApplyLocationFilter(Category, bVisible)) return;
	SaveOptions();
	RebuildPoiFeatures();
}

bool UMattekarMapSubsystem::IsPoiCategoryVisible(const FString& Category) const
{
	return VisiblePoiCategories.Contains(Category);
}

void UMattekarMapSubsystem::SetCanonicalPoisVisible(bool bVisible)
{
	if (!ApplyLocationFilter(GMapCanonicalFilter, bVisible)) return;
	SaveOptions();
	RebuildPoiFeatures();
}

void UMattekarMapSubsystem::SetUserPoisVisible(bool bVisible)
{
	if (!ApplyLocationFilter(GMapUserFilter, bVisible)) return;
	SaveOptions();
	RebuildPoiFeatures();
}

void UMattekarMapSubsystem::SetPersonalMarkersVisible(bool bVisible)
{
	if (!ApplyLocationFilter(GMapPersonalFilter, bVisible)) return;
	SaveOptions();
	RebuildPoiFeatures();
}
