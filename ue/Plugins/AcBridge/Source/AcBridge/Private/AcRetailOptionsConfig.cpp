#include "AcRetailOptionsConfig.h"
#include "AcNativeRenderDegrades.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcChatRetailLayout.h"
#include "AcCore/AcRetailRenderPreferences.h"
#include "AcOriginalViewTexturePreferences.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUserPreferences.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"
#include "UObject/Package.h"

#include <string>
#include <utility>
#include <vector>

static constexpr uint32 ConfigOptionStrings = 0x23000003u;

namespace
{
	enum class EConfigRow : uint8
	{
		Header,
		Separator,
		CheckBox,
		Slider,
		CheckBoxSlider,
		Menu,
	};

	struct FConfigRow
	{
		EConfigRow Type = EConfigRow::Header;
		uint32 Label = 0;
		uint32 Tooltip = 0;
		EAcRetailConfigSetting Setting = EAcRetailConfigSetting::None;
		/** A client-local row's preference in retail's file ("Section.Key"). */
		const TCHAR* Preference = nullptr;
		/** A preference's value when the file has none: retail's default on the row's scale. */
		float RetailDefault = 0.0f;
		/** A slider's end labels, or the first of a menu's choices (an index into ConfigChoices) and their count. */
		uint32 First = 0;
		uint32 Second = 0;
		float Minimum = 0.0f;
		float Maximum = 1.0f;
	};
}

// A menu's choices are Options-table strings; a row's choice value is its index in its own slice. A preference menu
// saves the choice's name (ConfigChoiceNames, beside it).
static constexpr uint32 ConfigChoices[] = {
	// 0: Stereo, Mono.
	0x000DC1FFu, 0x0948A34Fu,
	// 2: the chat font sizes Mattekar has (EAcChatFontSize): Tiny, Small, Normal, Large, Extra Large.
	0x0264B229u, 0x0649D10Cu, 0x0C428CBCu, 0x06436FF5u, 0x04ECFAB5u,
	// 7: the chat fonts: Arial, Courier New, Palatino Linotype, Tahoma, Times New Roman.
	0x0639685Cu, 0x0AA00C77u, 0x069B0A15u, 0x04B9A851u, 0x07EDC17Eu,
	// 12: Very Low, Low, Medium, High, Very High. Draw distance also offers Extreme.
	0x0B863FA7u, 0x0FFCC627u, 0x0C4F6F7Du, 0x0FCB9B28u, 0x08622368u, 0x0BB47885u,
	// 18: texture filtering: Bilinear, Trilinear, Sharp, Anisotropic.
	0x00E75FD2u, 0x04BF7C02u, 0x0135E400u, 0x07F53AE3u,
};

static const TCHAR* const ConfigChoiceNames[] = {
	nullptr, nullptr,
	nullptr, nullptr, nullptr, nullptr, nullptr,
	TEXT("Arial"), TEXT("CourierNew"), TEXT("PalatinoLinotype"), TEXT("Tahoma"), TEXT("TimesNewRoman"),
	TEXT("VeryLow"), TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("VeryHigh"), TEXT("Extreme"),
	TEXT("Bilinear"), TEXT("Trilinear"), TEXT("Sharp"), TEXT("Anisotropic"),
};
static_assert(UE_ARRAY_COUNT(ConfigChoiceNames) == UE_ARRAY_COUNT(ConfigChoices));

using ESetting = EAcRetailConfigSetting;
static constexpr uint32 ConfigSlow = 0x0FCCF797u;
static constexpr uint32 ConfigFast = 0x0FCBBC54u;
static constexpr uint32 ConfigClose = 0x0CBF7965u;
static constexpr uint32 ConfigFar = 0x0FFCBBC2u;
static constexpr uint32 ConfigResolutionLabel = 0x0BFFE22Eu;

// The page's rows in the order the stock client's builder adds them (gmConfigUI::InitOptions), a divider before each
// heading after the first and one closing the list. Each label is the UI preference's name in the Options table. A row
// names the Mattekar setting it edits, or the retail preference it keeps.
static constexpr FConfigRow ConfigRows[] = {
	{EConfigRow::Header, 0x09FB638Eu},
	{EConfigRow::Menu, 0x0F971403u, 0x008A9B70u, ESetting::MonoAudio, nullptr, 0.0f, 0, 2},
	{EConfigRow::CheckBoxSlider, 0x05BFF694u, 0x0D5D1590u, ESetting::WorldVolume},
	{EConfigRow::CheckBoxSlider, 0x0D840AB4u, 0x01EA10F0u, ESetting::AmbienceVolume},
	{EConfigRow::CheckBoxSlider, 0x05E9C0A4u, 0x08B94480u, ESetting::InterfaceVolume},
	{EConfigRow::CheckBox, 0x019690D4u, 0x0D9A8330u, ESetting::None, TEXT("Sound.PlaySoundOnlyWhenActive"), 1.0f},
	{EConfigRow::Separator},
	{EConfigRow::Header, 0x08A8429Eu},
	{EConfigRow::Slider, 0x0EEB9E73u, 0x077D53D0u, ESetting::None, TEXT("Camera.Stiffness"), 0.45f,
		0x0FCCF124u, 0x0FCB9C74u, 0.2857f, 1.0f},
	{EConfigRow::Slider, 0x057677D4u, 0x0DD48D40u, ESetting::None, TEXT("Camera.AdjustmentSpeed"), 40.0f,
		ConfigSlow, ConfigFast, 5.0f, 80.0f},
	{EConfigRow::Slider, 0x0AAC77A7u, 0x0A792D40u, ESetting::None, TEXT("Render.FieldOfView"), 90.0f,
		0x0C3C68A7u, 0x0FCCAB55u, 10.0f, 160.0f},
	{EConfigRow::CheckBox, 0x024DE635u, 0x03973650u, ESetting::None, TEXT("Camera.AlignToSlope"), 1.0f},
	{EConfigRow::Separator},
	{EConfigRow::Header, 0x0D95A11Eu},
	{EConfigRow::Menu, ConfigResolutionLabel, 0x039C1610u, ESetting::Resolution},
	{EConfigRow::CheckBox, 0x094E330Eu, 0x01B70900u, ESetting::FullScreen},
	{EConfigRow::CheckBox, 0x0CDA2408u, 0x002E4A70u, ESetting::SyncToRefresh},
	{EConfigRow::Slider, 0x0241FA13u, 0x01B7F590u, ESetting::None, TEXT("Render.ScreenBrightness"), 0.0f,
		0x0FCBDC7Bu, 0x0BEC0234u, -1.0f, 1.0f},
	{EConfigRow::CheckBox, 0x0E8277D5u, 0x0D5BCD40u, ESetting::None, AcNativeRenderDegrades::Automatic, 0.0f},
	{EConfigRow::Slider, 0x07D70DF3u, 0x000E9CD0u, ESetting::None, AcNativeRenderDegrades::Performance, 0.0f,
		0x0CCD2444u, 0x0BD8583Cu, -1.0f, 1.0f},
	{EConfigRow::Slider, 0x026C3CF5u, 0x0F9529F0u, ESetting::None, AcNativeRenderDegrades::Distance, 50.0f,
		ConfigClose, ConfigFar, 0.0f, 100.0f},
	{EConfigRow::Separator},
	{EConfigRow::Header, 0x018580EEu},
	{EConfigRow::Menu, 0x0CDA095Cu, 0x06EE4CA0u, ESetting::None, AcOriginalView::LandscapeTextureDetailPreference, 2.0f, 12, 5},
	{EConfigRow::Menu, 0x0801AA4Cu, 0x05A3F290u, ESetting::None, AcOriginalView::EnvironmentTextureDetailPreference, 3.0f, 12, 5},
	{EConfigRow::Menu, 0x0C7C0C97u, 0x09142CF0u, ESetting::None, AcOriginalView::TextureFilteringPreference, 1.0f, 18, 4},
	{EConfigRow::Menu, 0x01E97E05u, 0x00CD7DD0u, ESetting::None, TEXT("Render.LandscapeDrawDistance"), 2.0f, 12, 6},
	{EConfigRow::CheckBox, 0x06ED6D83u, 0x08FD3EE0u, ESetting::None, AcOriginalView::BuildingDetailTexturesPreference, 1.0f},
	{EConfigRow::CheckBox, 0x0A8AF161u, 0x06DB4520u, ESetting::None, AcOriginalView::MultiPassAlphaPreference, 0.0f},
	{EConfigRow::Separator},
	{EConfigRow::Header, 0x01BAE38Eu},
	{EConfigRow::Slider, 0x0761BE79u, 0x07A5F1D0u, ESetting::LookSensitivity, nullptr, 0.0f, 0, 0, 0.01f, 1.0f},
	// #7159: Original View's own inversion, which its camera reads; Mattekar's Remastered invert stays its own setting.
	{EConfigRow::CheckBox, 0x0439DB23u, 0x02D07780u, ESetting::None, TEXT("Input.InvertMouseLookYAxis"), 0.0f},
	{EConfigRow::CheckBox, 0x00FB8B27u, 0x02DC5480u, ESetting::None, TEXT("Input.UseMouseTurning"), 0.0f},
	{EConfigRow::Separator},
	{EConfigRow::Header, 0x0F12E70Eu},
	{EConfigRow::Menu, 0x031C06D5u, 0x0DA22C50u, ESetting::None, AcChatRetail::FontFacePreference, 2.0f, 7, 5},
	{EConfigRow::Menu, 0x031D6245u, 0x04A23E10u, ESetting::ChatFontSize, nullptr, 0.0f, 2, 5},
	{EConfigRow::Separator},
};

static constexpr int32 ConfigRowCount = UE_ARRAY_COUNT(ConfigRows);

// The Mattekar settings the page's Defaults restores; the display is left as it is.
static constexpr ESetting ConfigDefaultedSettings[] = {
	ESetting::WorldVolume, ESetting::AmbienceVolume, ESetting::InterfaceVolume, ESetting::MonoAudio,
	ESetting::ChatFontSize,
};

static FName ConfigRowId(int32 Index)
{
	return FName(TEXT("ConfigRow"), Index + 1);
}

static int32 ConfigVolumeIndex(ESetting Setting)
{
	switch (Setting)
	{
	case ESetting::WorldVolume:
		return 0;
	case ESetting::AmbienceVolume:
		return 1;
	case ESetting::InterfaceVolume:
		return 2;
	default:
		return INDEX_NONE;
	}
}

// A saved preference's text on its row's scale (UserPreferences.ini: True/False, "%.2f", a choice's name); the row's
// retail default when the text is missing or not one the row knows.
static float ParseConfigPreference(const FConfigRow& Entry, const FString& Text)
{
	const FString Value = Text.TrimStartAndEnd();
	switch (Entry.Type)
	{
	case EConfigRow::CheckBox:
		if (Value.Equals(TEXT("True"), ESearchCase::IgnoreCase) || Value == TEXT("1"))
		{
			return 1.0f;
		}
		if (Value.Equals(TEXT("False"), ESearchCase::IgnoreCase) || Value == TEXT("0"))
		{
			return 0.0f;
		}
		break;
	case EConfigRow::Slider:
	{
		float Number = 0.0f;
		if (!Value.IsEmpty() && LexTryParseString(Number, *Value) && FMath::IsFinite(Number))
		{
			return FMath::Clamp(Number, Entry.Minimum, Entry.Maximum);
		}
		break;
	}
	case EConfigRow::Menu:
		for (uint32 Choice = 0; Choice < Entry.Second; ++Choice)
		{
			const TCHAR* Name = ConfigChoiceNames[Entry.First + Choice];
			if (Name && Value.Equals(Name, ESearchCase::IgnoreCase))
			{
				return static_cast<float>(Choice);
			}
		}
		break;
	default:
		break;
	}
	return Entry.RetailDefault;
}

static FString FormatConfigPreference(const FConfigRow& Entry, float Value)
{
	switch (Entry.Type)
	{
	case EConfigRow::CheckBox:
		return Value != 0.0f ? TEXT("True") : TEXT("False");
	case EConfigRow::Slider:
		return FString::Printf(TEXT("%.2f"), Value);
	case EConfigRow::Menu:
	{
		const int32 Choice = FMath::Clamp(FMath::RoundToInt32(Value), 0, static_cast<int32>(Entry.Second) - 1);
		const TCHAR* Name = ConfigChoiceNames[Entry.First + Choice];
		return Name ? FString(Name) : FString();
	}
	default:
		return FString();
	}
}

static FString ConfigPreferencesPath()
{
	return AcRetailUserPreferences::GetPath();
}

// Three anchors, so each end and the two defaults meet: retail 0.01, 0.55 and 1 are Mattekar 0.1, 1 and 3.
float AcRetailConfig::LookFromRetail(float RetailValue)
{
	const float Value = FMath::Clamp(RetailValue, 0.01f, 1.0f);
	return Value <= 0.55f ? 0.1f + (Value - 0.01f) * 0.9f / 0.54f : 1.0f + (Value - 0.55f) * 2.0f / 0.45f;
}

float AcRetailConfig::RetailFromLook(float LookSensitivity)
{
	const float Value = FMath::Clamp(LookSensitivity, 0.1f, 3.0f);
	return Value <= 1.0f ? 0.01f + (Value - 0.1f) * 0.54f / 0.9f : 0.55f + (Value - 1.0f) * 0.45f / 2.0f;
}

float AcRetailConfig::Read(const FAcRetailConfigValues& Values, EAcRetailConfigSetting Setting)
{
	const FMattekarLocalSettingsValues& Local = Values.Local;
	switch (Setting)
	{
	case ESetting::WorldVolume:
		return Local.WorldVolume;
	case ESetting::AmbienceVolume:
		return Local.AmbienceVolume;
	case ESetting::InterfaceVolume:
		return Local.InterfaceVolume;
	case ESetting::MonoAudio:
		return Local.bMonoDownmix ? 1.0f : 0.0f;
	case ESetting::ChatFontSize:
		return static_cast<float>(Local.OriginalViewChatFontSize);
	case ESetting::LookSensitivity:
		return RetailFromLook(Local.LookHorizontalSensitivity);
	case ESetting::FullScreen:
		// Retail's Full Screen is any mode that fills the display; only Windowed is not.
		return Values.Engine.DisplayMode != 2 ? 1.0f : 0.0f;
	case ESetting::SyncToRefresh:
		return Values.Engine.bVSync ? 1.0f : 0.0f;
	default:
		return 0.0f;
	}
}

void AcRetailConfig::Write(FAcRetailConfigValues& Values, EAcRetailConfigSetting Setting, float RowValue)
{
	FMattekarLocalSettingsValues& Local = Values.Local;
	switch (Setting)
	{
	case ESetting::WorldVolume:
		Local.WorldVolume = FMath::Clamp(RowValue, 0.0f, 1.0f);
		break;
	case ESetting::AmbienceVolume:
		Local.AmbienceVolume = FMath::Clamp(RowValue, 0.0f, 1.0f);
		break;
	case ESetting::InterfaceVolume:
		Local.InterfaceVolume = FMath::Clamp(RowValue, 0.0f, 1.0f);
		break;
	case ESetting::MonoAudio:
		Local.bMonoDownmix = RowValue != 0.0f;
		break;
	case ESetting::ChatFontSize:
		Local.OriginalViewChatFontSize = static_cast<EAcChatFontSize>(
			FMath::Clamp(FMath::RoundToInt32(RowValue), 0, static_cast<int32>(EAcChatFontSize::ExtraLarge)));
		break;
	case ESetting::LookSensitivity:
		// One slider for both axes, as retail's has.
		Local.LookHorizontalSensitivity = LookFromRetail(RowValue);
		Local.LookVerticalSensitivity = Local.LookHorizontalSensitivity;
		break;
	case ESetting::FullScreen:
		// Ticking it from Windowed fills the display without a mode change (Borderless); a fullscreen mode is kept.
		if (RowValue == 0.0f)
		{
			Values.Engine.SetDisplayMode(2);
		}
		else if (Values.Engine.DisplayMode == 2)
		{
			Values.Engine.SetDisplayMode(1);
		}
		break;
	case ESetting::SyncToRefresh:
		Values.Engine.bVSync = RowValue != 0.0f;
		break;
	default:
		break;
	}
}

static void PreviewConfigSettings(UMattekarSettingsSubsystem& Settings, const FAcRetailConfigValues& DesiredValues)
{
	const UAcSettingsModel* Model = Settings.GetSettingsModel();
	if (!Model)
	{
		return;
	}
	const FMattekarLocalSettingsValues& Desired = DesiredValues.Local;
	const FMattekarLocalSettingsValues& Draft = Model->GetDraft();
	// Each setter previews at once, as the Settings page's rows do.
	if (Desired.WorldVolume != Draft.WorldVolume)
	{
		Settings.SetDraftWorldVolume(Desired.WorldVolume);
	}
	if (Desired.AmbienceVolume != Draft.AmbienceVolume)
	{
		Settings.SetDraftAmbienceVolume(Desired.AmbienceVolume);
	}
	if (Desired.InterfaceVolume != Draft.InterfaceVolume)
	{
		Settings.SetDraftInterfaceVolume(Desired.InterfaceVolume);
	}
	if (Desired.bMonoDownmix != Draft.bMonoDownmix)
	{
		Settings.SetDraftMonoDownmix(Desired.bMonoDownmix);
	}
	if (Desired.LookHorizontalSensitivity != Draft.LookHorizontalSensitivity)
	{
		Settings.SetDraftLookHorizontalSensitivity(Desired.LookHorizontalSensitivity);
	}
	if (Desired.LookVerticalSensitivity != Draft.LookVerticalSensitivity)
	{
		Settings.SetDraftLookVerticalSensitivity(Desired.LookVerticalSensitivity);
	}
	if (Desired.OriginalViewChatFontSize != Draft.OriginalViewChatFontSize)
	{
		Settings.SetDraftOriginalViewChatFontSize(Desired.OriginalViewChatFontSize);
	}
	// The display waits for Apply, as the Settings page's display rows do.
	const FMattekarEngineSettingsValues& DesiredEngine = DesiredValues.Engine;
	const FMattekarEngineSettingsValues& DraftEngine = Model->GetDraftEngine();
	if (DesiredEngine.DisplayMode != DraftEngine.DisplayMode)
	{
		Settings.SetDraftDisplayMode(DesiredEngine.DisplayMode);
	}
	if (DesiredEngine.Resolution != DraftEngine.Resolution)
	{
		Settings.SetDraftResolution(DesiredEngine.Resolution);
	}
	if (DesiredEngine.bVSync != DraftEngine.bVSync)
	{
		Settings.SetDraftVSync(DesiredEngine.bVSync);
	}
}

void FAcRetailOptionsConfig::Tick(UAcBridgeSubsystem& Subsystem)
{
	UWorld* World = Subsystem.GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UMattekarSettingsSubsystem* Settings = GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	const UAcSettingsModel* Model = Settings ? Settings->GetSettingsModel() : nullptr;
	if (!Model)
	{
		ClearSession();
		return;
	}
	if (!bHasDefaults)
	{
		// Mattekar's own defaults, as Settings' Defaults reads them.
		UMattekarPlayerSettings* PlayerDefaults = NewObject<UMattekarPlayerSettings>(GetTransientPackage());
		PlayerDefaults->ResetPlayerFacingDefaults();
		Defaults = FMattekarLocalSettingsValues::FromSettings(*PlayerDefaults);
		bHasDefaults = true;
	}
	FAcRetailConfigStore SettingsStore;
	SettingsStore.ReadPreference = [](const FString& Name)
	{
		return FString(UTF8_TO_TCHAR(AcCore::ReadUserPreference(*ConfigPreferencesPath(), TCHAR_TO_UTF8(*Name)).c_str()));
	};
	SettingsStore.WritePreferences = [](const TArray<TPair<FString, FString>>& Values)
	{
		std::vector<std::pair<std::string, std::string>> Entries;
		Entries.reserve(Values.Num());
		for (const TPair<FString, FString>& Value : Values)
		{
			Entries.emplace_back(TCHAR_TO_UTF8(*Value.Key), TCHAR_TO_UTF8(*Value.Value));
		}
		const FString Path = ConfigPreferencesPath();
		if (AcCore::WriteUserPreferences(*Path, Entries))
		{
			return true;
		}
		// Locked by a running retail client, unreadable, or not writable: the file stays as it was and the edits stay
		// on the page until a later Apply succeeds.
		UE_LOG(LogAcUi, Warning, TEXT("Config: could not write %d preference(s) to %s; kept in memory."),
			Values.Num(), *Path);
		return false;
	};
	// The draft is shared with Settings: while its window is open, or a change of its waits, this page only shows.
	if (!Settings->IsSystemMenuOpen() && !Settings->IsDisplayConfirmationPending() && !Model->IsGameplayApplyPending())
	{
		const TWeakObjectPtr<UMattekarSettingsSubsystem> WeakSettings(Settings);
		SettingsStore.Preview = [WeakSettings](const FAcRetailConfigValues& Desired)
		{
			if (UMattekarSettingsSubsystem* Target = WeakSettings.Get())
			{
				PreviewConfigSettings(*Target, Desired);
			}
		};
		SettingsStore.Apply = [WeakSettings]()
		{
			UMattekarSettingsSubsystem* Target = WeakSettings.Get();
			if (!Target || !Target->ApplyDraft())
			{
				return false;
			}
			// Retail applies a display change with no keep-or-revert prompt, and Original View shows no Mattekar one.
			return !Target->IsDisplayConfirmationPending() || Target->ConfirmDisplayChanges();
		};
		SettingsStore.Cancel = [WeakSettings]()
		{
			if (UMattekarSettingsSubsystem* Target = WeakSettings.Get())
			{
				Target->CancelDraft();
			}
		};
	}
	Observe({Model->GetDraft(), Model->GetDraftEngine()}, {Model->GetCommitted(), Model->GetCommittedEngine()},
		Settings->GetAvailableResolutions(), MoveTemp(SettingsStore));
}

void FAcRetailOptionsConfig::Observe(const FAcRetailConfigValues& InDraft, const FAcRetailConfigValues& InCommitted,
	const TArray<FIntPoint>& InResolutions, FAcRetailConfigStore InStore)
{
	Draft = InDraft;
	Committed = InCommitted;
	ObservedResolutions = InResolutions;
	Store = MoveTemp(InStore);
	bHasSettings = true;
	for (const ESetting Setting : {ESetting::WorldVolume, ESetting::AmbienceVolume, ESetting::InterfaceVolume})
	{
		if (AcRetailConfig::Read(Draft, Setting) > 0.0f)
		{
			LastVolumes[ConfigVolumeIndex(Setting)] = AcRetailConfig::Read(Draft, Setting);
		}
	}
	if (!bHasPreferences)
	{
		LoadPreferences();
	}
}

void FAcRetailOptionsConfig::LoadPreferences()
{
	PreferenceSaved.Init(0.0f, ConfigRowCount);
	for (int32 Index = 0; Index < ConfigRowCount; ++Index)
	{
		const FConfigRow& Entry = ConfigRows[Index];
		if (Entry.Preference)
		{
			PreferenceSaved[Index] = ParseConfigPreference(Entry,
				Store.ReadPreference ? Store.ReadPreference(Entry.Preference) : FString());
		}
	}
	PreferenceDraft = PreferenceSaved;
	bHasPreferences = true;
}

int32 FAcRetailOptionsConfig::FindPreferenceRow(const TCHAR* Name)
{
	for (int32 Index = 0; Index < ConfigRowCount; ++Index)
	{
		if (ConfigRows[Index].Preference && FCString::Stricmp(ConfigRows[Index].Preference, Name) == 0)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

float FAcRetailOptionsConfig::ParsePreferenceValue(const TCHAR* Name, const FString& Text)
{
	const int32 Index = FindPreferenceRow(Name);
	check(Index != INDEX_NONE);
	return ParseConfigPreference(ConfigRows[Index], Text);
}

float FAcRetailOptionsConfig::GetPreferenceValue(int32 RowIndex) const
{
	return PreferenceDraft.IsValidIndex(RowIndex) ? PreferenceDraft[RowIndex] : 0.0f;
}

static AcOriginalView::FTexturePreferences ReadOriginalViewTextureRows(TFunctionRef<float(int32)> Read)
{
	using namespace AcOriginalView;
	static const int32 Landscape = FAcRetailOptionsConfig::FindPreferenceRow(LandscapeTextureDetailPreference);
	static const int32 Environment = FAcRetailOptionsConfig::FindPreferenceRow(EnvironmentTextureDetailPreference);
	static const int32 Filtering = FAcRetailOptionsConfig::FindPreferenceRow(TextureFilteringPreference);
	static const int32 BuildingDetail = FAcRetailOptionsConfig::FindPreferenceRow(BuildingDetailTexturesPreference);
	static const int32 MultiPass = FAcRetailOptionsConfig::FindPreferenceRow(MultiPassAlphaPreference);
	check(Landscape != INDEX_NONE && Environment != INDEX_NONE && Filtering != INDEX_NONE &&
		BuildingDetail != INDEX_NONE && MultiPass != INDEX_NONE);
	return {4 - FMath::RoundToInt32(Read(Landscape)), 4 - FMath::RoundToInt32(Read(Environment)),
		static_cast<AcOriginalView::ETextureFiltering>(FMath::RoundToInt32(Read(Filtering))),
		Read(BuildingDetail) != 0.0f, Read(MultiPass) != 0.0f};
}

AcOriginalView::FTexturePreferences FAcRetailOptionsConfig::ReadTexturePreferences(
	TFunctionRef<FString(const TCHAR*)> Read)
{
	return ReadOriginalViewTextureRows([&Read](int32 Index)
	{
		const FConfigRow& Entry = ConfigRows[Index];
		return ParseConfigPreference(Entry, Read(Entry.Preference));
	});
}

FDelegateHandle FAcRetailOptionsConfig::RegisterPreferencePreview(const TCHAR* Name,
	TFunction<void(const FString&)> Preview, TFunction<void()> Clear)
{
	const int32 Index = FindPreferenceRow(Name);
	if (Index == INDEX_NONE || !Preview || !Clear)
	{
		return {};
	}
	if (bHasPreferences && PreferenceDraft[Index] != PreferenceSaved[Index])
	{
		Preview(FormatConfigPreference(ConfigRows[Index], PreferenceDraft[Index]));
	}
	TSharedPtr<FPreferencePreview>& Listeners = PreferencePreviews.FindOrAdd(Index);
	if (!Listeners)
	{
		Listeners = MakeShared<FPreferencePreview>();
	}
	return Listeners->AddLambda(
		[Preview = MoveTemp(Preview), Clear = MoveTemp(Clear)](const TOptional<FString>& Value)
		{
			if (Value.IsSet())
			{
				Preview(Value.GetValue());
			}
			else
			{
				Clear();
			}
		});
}

void FAcRetailOptionsConfig::UnregisterPreferencePreview(const TCHAR* Name, FDelegateHandle Handle)
{
	if (const TSharedPtr<FPreferencePreview>* Listeners = PreferencePreviews.Find(FindPreferenceRow(Name)))
	{
		(*Listeners)->Remove(Handle);
	}
}

void FAcRetailOptionsConfig::NotifyPreferencePreview(int32 RowIndex) const
{
	if (const TSharedPtr<FPreferencePreview>* Registered = PreferencePreviews.Find(RowIndex))
	{
		const TSharedPtr<FPreferencePreview> Listeners = *Registered;
		const TOptional<FString> Value = PreferenceDraft[RowIndex] != PreferenceSaved[RowIndex]
			? TOptional<FString>(FormatConfigPreference(ConfigRows[RowIndex], PreferenceDraft[RowIndex]))
			: TOptional<FString>();
		Listeners->Broadcast(Value);
	}
}

void FAcRetailOptionsConfig::SetPreferenceDraft(int32 RowIndex, float Value)
{
	if (PreferenceDraft[RowIndex] != Value)
	{
		PreferenceDraft[RowIndex] = Value;
		NotifyPreferencePreview(RowIndex);
	}
}

void FAcRetailOptionsConfig::ResetPreferenceDraft()
{
	for (int32 Index = 0; Index < PreferenceSaved.Num(); ++Index)
	{
		SetPreferenceDraft(Index, PreferenceSaved[Index]);
	}
}

bool FAcRetailOptionsConfig::CanEdit() const
{
	return bHasSettings && Store.Preview && Store.Apply && Store.Cancel && Store.WritePreferences;
}

bool FAcRetailOptionsConfig::HasSettingChanges() const
{
	for (const FConfigRow& Entry : ConfigRows)
	{
		if (Entry.Setting != ESetting::None &&
			AcRetailConfig::Read(Draft, Entry.Setting) != AcRetailConfig::Read(Committed, Entry.Setting))
		{
			return true;
		}
	}
	// The vertical look sensitivity follows the slider but is not shown on it.
	return Draft.Local.LookVerticalSensitivity != Committed.Local.LookVerticalSensitivity ||
		!Draft.Engine.DisplayEquals(Committed.Engine);
}

bool FAcRetailOptionsConfig::HasPreferenceChanges() const
{
	return PreferenceDraft != PreferenceSaved;
}

int32 FAcRetailOptionsConfig::FindResolutionChoice(FIntPoint Resolution) const
{
	return Resolutions.IndexOfByKey(Resolution);
}

void FAcRetailOptionsConfig::BuildRows(const IAcOriginalViewRetailWindow& Window)
{
	// Retail lists the display's modes; these are the engine's, with the one in use always among them.
	Resolutions = ObservedResolutions;
	Resolutions.AddUnique(Draft.Engine.Resolution);
	Resolutions.Sort([](const FIntPoint& Left, const FIntPoint& Right)
	{
		const int64 LeftArea = static_cast<int64>(Left.X) * Left.Y;
		const int64 RightArea = static_cast<int64>(Right.X) * Right.Y;
		return LeftArea == RightArea ? Left.X < Right.X : LeftArea < RightArea;
	});
	const auto Text = [&Window](uint32 StringId) { return FText::FromString(Window.ResolveTableText(ConfigOptionStrings, StringId)); };
	for (int32 Index = 0; Index < ConfigRowCount; ++Index)
	{
		const FConfigRow& Entry = ConfigRows[Index];
		if (Entry.Type == EConfigRow::Separator)
		{
			Rows->AddSeparator();
			continue;
		}
		const FText Label = Text(Entry.Label);
		if (Entry.Type == EConfigRow::Header)
		{
			Rows->AddHeader(Label);
			continue;
		}
		const FName Id = ConfigRowId(Index);
		const ESetting Setting = Entry.Setting;
		// Every row starts ghosted; Sync enables them while the page can edit.
		FAcRetailOptionPresentation Presentation{Label, Text(Entry.Tooltip), false};
		const float Value = Setting == ESetting::Resolution ? static_cast<float>(FindResolutionChoice(Draft.Engine.Resolution))
			: Setting != ESetting::None ? AcRetailConfig::Read(Draft, Setting) : GetPreferenceValue(Index);
		FAcRetailOptionRows::FOnSliderChanged OnValue = [this, Index](float NewValue, EAcRetailOptionEdit) { EditRow(Index, NewValue); };
		switch (Entry.Type)
		{
		case EConfigRow::CheckBox:
			Rows->AddCheckBox(Id, MoveTemp(Presentation), Value != 0.0f,
				[this, Index](bool bChecked) { EditRow(Index, bChecked ? 1.0f : 0.0f); });
			break;
		case EConfigRow::Slider:
		case EConfigRow::CheckBoxSlider:
		{
			FAcRetailOptionRange Range;
			Range.Minimum = Entry.Minimum;
			Range.Maximum = Entry.Maximum;
			if (Entry.First || Entry.Second)
			{
				Range.MinimumLabel = Text(Entry.First);
				Range.MaximumLabel = Text(Entry.Second);
			}
			if (Entry.Type == EConfigRow::Slider)
			{
				Rows->AddSlider(Id, MoveTemp(Presentation), MoveTemp(Range), Value, MoveTemp(OnValue));
			}
			else
			{
				Rows->AddCheckBoxSlider(Id, MoveTemp(Presentation), Value > 0.0f, MoveTemp(Range), Value,
					[this, Setting](bool bChecked) { CheckVolume(Setting, bChecked); }, MoveTemp(OnValue));
			}
			break;
		}
		case EConfigRow::Menu:
		{
			TArray<FAcRetailOptionChoice> Choices;
			if (Setting == ESetting::Resolution)
			{
				for (int32 Choice = 0; Choice < Resolutions.Num(); ++Choice)
				{
					Choices.Add({Choice, FText::FromString(FString::Printf(TEXT("%dx%d"), Resolutions[Choice].X,
						Resolutions[Choice].Y))});
				}
			}
			else
			{
				for (uint32 Choice = 0; Choice < Entry.Second; ++Choice)
				{
					Choices.Add({static_cast<int32>(Choice), Text(ConfigChoices[Entry.First + Choice])});
				}
			}
			Rows->AddMenu(Id, MoveTemp(Presentation), MoveTemp(Choices), FMath::RoundToInt32(Value),
				[this, Index](int32 Choice) { EditRow(Index, static_cast<float>(Choice)); });
			break;
		}
		default:
			break;
		}
	}
	bRowsBuilt = true;
}

void FAcRetailOptionsConfig::Sync(IAcOriginalViewRetailWindow& Window)
{
	if (bRowsBuilt && FindResolutionChoice(Draft.Engine.Resolution) == INDEX_NONE)
	{
		// The display changed to a size the menu does not list: list the sizes again.
		ReleaseRows();
	}
	if (!bRowsBuilt)
	{
		BuildRows(Window);
	}
	const bool bEditable = CanEdit();
	for (int32 Index = 0; Index < ConfigRowCount; ++Index)
	{
		const FConfigRow& Entry = ConfigRows[Index];
		if (Entry.Type == EConfigRow::Header || Entry.Type == EConfigRow::Separator)
		{
			continue;
		}
		const FName Id = ConfigRowId(Index);
		const float Value = Entry.Setting == ESetting::Resolution
			? static_cast<float>(FindResolutionChoice(Draft.Engine.Resolution))
			: Entry.Setting != ESetting::None ? AcRetailConfig::Read(Draft, Entry.Setting) : GetPreferenceValue(Index);
		// Borderless always uses the desktop's size (#9822).
		Rows->SetEnabled(Id, bEditable && (Entry.Setting != ESetting::Resolution || !Draft.Engine.IsBorderless()));
		switch (Entry.Type)
		{
		case EConfigRow::CheckBox:
			Rows->SetChecked(Id, Value != 0.0f);
			break;
		case EConfigRow::CheckBoxSlider:
			Rows->SetChecked(Id, Value > 0.0f);
			[[fallthrough]];
		case EConfigRow::Slider:
			if (!Rows->IsSliderHeld())
			{
				Rows->SetValue(Id, Value);
			}
			break;
		case EConfigRow::Menu:
			Rows->SetMenuValue(Id, FMath::RoundToInt32(Value));
			break;
		default:
			break;
		}
	}
	Rows->Present(Window, AcOptionsConfig::List);
	const bool bHasChanges = HasSettingChanges() || HasPreferenceChanges();
	Window.SetChildGhosted(AcOptionsConfig::Page, AcOptionsConfig::Apply, !bEditable || !bHasChanges);
	Window.SetChildGhosted(AcOptionsConfig::Page, AcOptionsConfig::Reset, !bEditable || !bHasChanges);
	Window.SetChildGhosted(AcOptionsConfig::Page, AcOptionsConfig::Defaults, !bEditable);
}

void FAcRetailOptionsConfig::Edit(EAcRetailConfigSetting Setting, float RowValue)
{
	if (!CanEdit() || Setting == ESetting::None)
	{
		return;
	}
	FAcRetailConfigValues Desired = Draft;
	if (Setting == ESetting::Resolution)
	{
		const int32 Choice = FMath::RoundToInt32(RowValue);
		if (!Resolutions.IsValidIndex(Choice) || !Desired.Engine.SetResolution(Resolutions[Choice]))
		{
			return;
		}
	}
	else
	{
		AcRetailConfig::Write(Desired, Setting, RowValue);
	}
	Draft = Desired;
	const int32 Volume = ConfigVolumeIndex(Setting);
	if (Volume != INDEX_NONE && RowValue > 0.0f)
	{
		LastVolumes[Volume] = RowValue;
	}
	Store.Preview(Desired);
}

void FAcRetailOptionsConfig::EditRow(int32 RowIndex, float RowValue)
{
	if (RowIndex < 0 || RowIndex >= ConfigRowCount)
	{
		return;
	}
	const FConfigRow& Entry = ConfigRows[RowIndex];
	if (Entry.Setting != ESetting::None)
	{
		Edit(Entry.Setting, RowValue);
		return;
	}
	if (!CanEdit() || !Entry.Preference || !PreferenceDraft.IsValidIndex(RowIndex))
	{
		return;
	}
	// Parsed back from its saved form, so the page holds what Apply will write.
	SetPreferenceDraft(RowIndex, ParseConfigPreference(Entry, FormatConfigPreference(Entry, RowValue)));
}

void FAcRetailOptionsConfig::CheckVolume(EAcRetailConfigSetting Setting, bool bChecked)
{
	const int32 Volume = ConfigVolumeIndex(Setting);
	if (Volume == INDEX_NONE)
	{
		return;
	}
	// The check box is the volume above 0: clearing it mutes, ticking it brings the last level back.
	float Restored = LastVolumes[Volume];
	if (Restored <= 0.0f)
	{
		const float Default = AcRetailConfig::Read({Defaults, {}}, Setting);
		Restored = Default > 0.0f ? Default : 1.0f;
	}
	Edit(Setting, bChecked ? Restored : 0.0f);
}

void FAcRetailOptionsConfig::HandleButton(uint32 ElementId)
{
	if (!CanEdit())
	{
		return;
	}
	switch (ElementId)
	{
	case AcOptionsConfig::Apply:
	{
		if (HasPreferenceChanges())
		{
			TArray<TPair<FString, FString>> Changed;
			TArray<int32, TInlineAllocator<8>> ChangedRows;
			for (int32 Index = 0; Index < ConfigRowCount; ++Index)
			{
				if (ConfigRows[Index].Preference && PreferenceDraft[Index] != PreferenceSaved[Index])
				{
					Changed.Emplace(ConfigRows[Index].Preference, FormatConfigPreference(ConfigRows[Index], PreferenceDraft[Index]));
					ChangedRows.Add(Index);
				}
			}
			if (Store.WritePreferences(Changed))
			{
				PreferenceSaved = PreferenceDraft;
				for (const int32 Index : ChangedRows)
				{
					NotifyPreferencePreview(Index);
				}
			}
		}
		if (HasSettingChanges())
		{
			Store.Apply();
		}
		break;
	}
	case AcOptionsConfig::Reset:
		ResetPreferenceDraft();
		if (HasSettingChanges())
		{
			Store.Cancel();
		}
		break;
	case AcOptionsConfig::Defaults:
	{
		// Mattekar's defaults for its settings and retail's for its preferences; the display stays as it is.
		FAcRetailConfigValues Desired = Draft;
		const FAcRetailConfigValues DefaultValues{Defaults, Draft.Engine};
		for (const ESetting Setting : ConfigDefaultedSettings)
		{
			AcRetailConfig::Write(Desired, Setting, AcRetailConfig::Read(DefaultValues, Setting));
		}
		Desired.Local.LookHorizontalSensitivity = Defaults.LookHorizontalSensitivity;
		Desired.Local.LookVerticalSensitivity = Defaults.LookVerticalSensitivity;
		Draft = Desired;
		Store.Preview(Desired);
		for (int32 Index = 0; Index < ConfigRowCount; ++Index)
		{
			if (ConfigRows[Index].Preference)
			{
				SetPreferenceDraft(Index, ConfigRows[Index].RetailDefault);
			}
		}
		break;
	}
	default:
		break;
	}
}

bool FAcRetailOptionsConfig::ApplyMouseTurningPreset(bool& bOutChanged)
{
	bOutChanged = false;
	if (!CanEdit() || !bHasPreferences)
	{
		return false;
	}

	const TPair<const TCHAR*, float> Preset[] = {
		{TEXT("Camera.Stiffness"), 0.95f},
		{TEXT("Camera.AdjustmentSpeed"), 50.0f},
		{TEXT("Camera.AlignToSlope"), 0.0f},
		{TEXT("Input.UseMouseTurning"), 1.0f},
		{TEXT("Input.InvertMouseLookYAxis"), 1.0f},
	};
	TArray<float> DesiredPreferences = PreferenceSaved;
	TArray<TPair<FString, FString>> Preferences;
	TArray<TPair<FString, FString>> PreviousPreferences;
	for (const TPair<const TCHAR*, float>& Value : Preset)
	{
		const int32 RowIndex = FindPreferenceRow(Value.Key);
		if (DesiredPreferences[RowIndex] != Value.Value)
		{
			const FConfigRow& Row = ConfigRows[RowIndex];
			PreviousPreferences.Emplace(Value.Key, FormatConfigPreference(Row, DesiredPreferences[RowIndex]));
			Preferences.Emplace(Value.Key, FormatConfigPreference(Row, Value.Value));
			DesiredPreferences[RowIndex] = Value.Value;
		}
	}
	if (!Preferences.IsEmpty() && !Store.WritePreferences(Preferences))
	{
		return false;
	}

	FAcRetailConfigValues Desired = Committed;
	AcRetailConfig::Write(Desired, ESetting::LookSensitivity, 0.70f);
	const bool bControlsChanged = Desired.Local.LookHorizontalSensitivity != Committed.Local.LookHorizontalSensitivity ||
		Desired.Local.LookVerticalSensitivity != Committed.Local.LookVerticalSensitivity;
	if (bControlsChanged)
	{
		Store.Preview(Desired);
		if (!Store.Apply())
		{
			Store.Cancel();
			if (!PreviousPreferences.IsEmpty() && !Store.WritePreferences(PreviousPreferences))
			{
				LoadPreferences();
			}
			return false;
		}
		Draft = Desired;
		Committed = Desired;
	}
	PreferenceSaved = MoveTemp(DesiredPreferences);
	PreferenceDraft = PreferenceSaved;
	bOutChanged = bControlsChanged || !Preferences.IsEmpty();
	return true;
}

void FAcRetailOptionsConfig::Leave()
{
	Rows->CloseMenu();
	Rows->EndSlider(true);
	if (CanEdit() && HasSettingChanges())
	{
		Store.Cancel();
	}
	// The next visit reads the file again: the stock client may have saved it since.
	ResetPreferenceDraft();
	bHasPreferences = false;
}

void FAcRetailOptionsConfig::ReleaseRows()
{
	Rows->Reset();
	bRowsBuilt = false;
}

void FAcRetailOptionsConfig::ClearSession()
{
	ResetPreferenceDraft();
	Store = {};
	bHasSettings = false;
	bHasPreferences = false;
}
