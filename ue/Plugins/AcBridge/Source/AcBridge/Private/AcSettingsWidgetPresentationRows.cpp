#include "AcSettingsWidget.h"
#include "AcTooltipWidget.h"

#include "AcSettingsWidgetHelpers.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcGraphicsQualityCopy.h"
#include "AcLegacyViewDomain.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsModel.h"
#include "AcTextStyle.h"
#include "AcUpscalerPolicy.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Kit/AcUiCheckBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Kit/AcUiSlider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Framework/Application/SlateApplication.h"
#include "MattekarPlayerSettings.h"

using AcTextStyle::EAcTextRole;
#include "MattekarSettingsSubsystem.h"

static FText WeatherText(EAcWeatherQuality Value)
{
	switch (Value)
	{
	case EAcWeatherQuality::Off:
		return NSLOCTEXT("MattekarSettings", "WeatherOff", "Off");
	case EAcWeatherQuality::Low:
		return NSLOCTEXT("MattekarSettings", "WeatherLow", "Low");
	case EAcWeatherQuality::High:
		return NSLOCTEXT("MattekarSettings", "WeatherHigh", "High");
	case EAcWeatherQuality::Ultra:
		return NSLOCTEXT("MattekarSettings", "WeatherUltra", "Ultra");
	default:
		return NSLOCTEXT("MattekarSettings", "WeatherDefault", "High");
	}
}

static FText NightModeText(EAcNightMode Value)
{
	return Value == EAcNightMode::Bright
		? NSLOCTEXT("MattekarSettings", "NightModeBright", "Bright")
		: NSLOCTEXT("MattekarSettings", "NightModeMoody", "Moody");
}

static FText DungeonModeText(EAcDungeonMode Value)
{
	return Value == EAcDungeonMode::Bright
		? NSLOCTEXT("MattekarSettings", "DungeonModeBright", "Bright")
		: NSLOCTEXT("MattekarSettings", "DungeonModeMoody", "Moody");
}

static FText UnfocusedModeText(EAcUnfocusedMode Value)
{
	switch (Value)
	{
	case EAcUnfocusedMode::Reduced:
		return NSLOCTEXT("MattekarSettings", "UnfocusedModeReduced", "Reduced");
	case EAcUnfocusedMode::StatusOnly:
		return NSLOCTEXT("MattekarSettings", "UnfocusedModeStatusOnly", "Status Only");
	default:
		return NSLOCTEXT("MattekarSettings", "UnfocusedModeFull", "Full");
	}
}

static FText BiomeQualityText(EAcBiomeDressingQuality Value)
{
	return Value == EAcBiomeDressingQuality::Off
		? NSLOCTEXT("MattekarSettings", "BiomeQualityOff", "Off")
		: AcSettingsWidgetPrivate::QualityText(static_cast<int32>(Value) - 1);
}

static FText AudioFidelityText(EAcAudioFidelity Value)
{
	return Value == EAcAudioFidelity::Faithful
		? NSLOCTEXT("MattekarSettings", "AudioFidelityFaithful", "Faithful")
		: NSLOCTEXT("MattekarSettings", "AudioFidelityModern", "Modern");
}

static FText RenditionText(EMattekarRendition Value)
{
	switch (Value)
	{
	case EMattekarRendition::Classic:
		return NSLOCTEXT("MattekarSettings", "RenditionClassic", "Classic");
	case EMattekarRendition::Remastered:
		return NSLOCTEXT("MattekarSettings", "RenditionRemastered", "Remastered");
	default:
		return NSLOCTEXT("MattekarSettings", "RenditionRestored", "Restored");
	}
}

static FText PresentationProfileText(EMattekarPresentationProfile Value)
{
	if (Value == EMattekarPresentationProfile::Custom)
	{
		return NSLOCTEXT("MattekarSettings", "PresentationProfileCustom", "Custom");
	}
	return RenditionText(static_cast<EMattekarRendition>(Value));
}

static int32 OverallFor(const FMattekarEngineSettingsValues& Engine,
	const FMattekarLocalSettingsValues& Local)
{
	const int32 Quality = Engine.UniformQualityLevel();
	if (Quality < 0)
	{
		return -1;
	}
	const EAcWeatherQuality Expected = Quality == 0 ? EAcWeatherQuality::Low
		: Quality == 3 ? EAcWeatherQuality::Ultra : EAcWeatherQuality::High;
	return Local.WeatherQuality == Expected &&
		Local.BiomeDressingQuality == static_cast<EAcBiomeDressingQuality>(Quality + 1) &&
		Local.WaterQuality == static_cast<EAcWaterQuality>(Quality) &&
		Local.CharacterDetail == static_cast<EAcCharacterDetail>(Quality) ? Quality : -1;
}


void UAcSettingsWidget::RefreshChoiceRows()
{
	using AcSettingsWidgetPrivate::QualityText;
	using AcSettingsWidgetPrivate::PercentText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel();
	const FMattekarLocalSettingsValues& Draft = Model->GetDraft();
	const FMattekarLocalSettingsValues& Committed = Model->GetCommitted();
	const FMattekarEngineSettingsValues& DraftEngine = Model->GetDraftEngine();
	const FMattekarEngineSettingsValues& CommittedEngine = Model->GetCommittedEngine();
	// One choice row's value and its arrows' spoken state (SetChoiceRow).
	const auto SetChoice = [this](FName Id, const FText& Label, const FText& Value, const FText& DefaultValue,
		const FText& Description, bool bChanged)
	{
		SetChoiceRow(Id, Label, Value, DefaultValue, Description, bChanged);
	};
	SetChoice(TEXT("presentation.profile"),
		NSLOCTEXT("MattekarSettings", "PresentationProfileLabel", "Presentation Profile"),
		PresentationProfileText(Draft.Renditions.DeriveProfile()),
		NSLOCTEXT("MattekarSettings", "PresentationProfileDefault", "Restored"),
		NSLOCTEXT("MattekarSettings", "PresentationProfileAccessibleDescription",
			"Sets every rendition family together; individual overrides report Custom."),
		Draft.Renditions.DeriveProfile() != Committed.Renditions.DeriveProfile());
	struct FRenditionChoice
	{
		const TCHAR* Id;
		FText Label;
		EMattekarRendition FMattekarRenditionSelection::* Field;
	};
	const FRenditionChoice RenditionChoices[] = {
		{TEXT("presentation.world_art"), NSLOCTEXT("MattekarSettings", "WorldArtRenditionLabel", "World Art"), &FMattekarRenditionSelection::WorldArt},
		{TEXT("presentation.characters"), NSLOCTEXT("MattekarSettings", "CharacterRenditionLabel", "Characters"), &FMattekarRenditionSelection::Characters},
		{TEXT("presentation.animation"), NSLOCTEXT("MattekarSettings", "AnimationRenditionLabel", "Animation"), &FMattekarRenditionSelection::Animation},
		{TEXT("presentation.effects"), NSLOCTEXT("MattekarSettings", "EffectsRenditionLabel", "Effects"), &FMattekarRenditionSelection::Effects},
		{TEXT("presentation.interface_art"), NSLOCTEXT("MattekarSettings", "InterfaceArtRenditionLabel", "Interface Art"), &FMattekarRenditionSelection::InterfaceArt},
		{TEXT("presentation.audio_sources"), NSLOCTEXT("MattekarSettings", "AudioSourcesRenditionLabel", "Audio Sources"), &FMattekarRenditionSelection::AudioSources},
		{TEXT("presentation.environment"), NSLOCTEXT("MattekarSettings", "EnvironmentRenditionLabel", "Environment"), &FMattekarRenditionSelection::Environment},
		{TEXT("presentation.water"), NSLOCTEXT("MattekarSettings", "WaterRenditionLabel", "Water"), &FMattekarRenditionSelection::Water}};
	for (const FRenditionChoice& Choice : RenditionChoices)
	{
		const EMattekarRendition DraftValue = Draft.Renditions.*Choice.Field;
		SetChoice(FName(Choice.Id), Choice.Label, RenditionText(DraftValue),
			NSLOCTEXT("MattekarSettings", "RenditionDefault", "Restored"),
			NSLOCTEXT("MattekarSettings", "RenditionAccessibleDescription",
				"Classic, Restored, or Remastered. Apply to commit."),
			DraftValue != Committed.Renditions.*Choice.Field);
	}
	const FText DisplayModeText = DraftEngine.DisplayMode == 0
		? NSLOCTEXT("MattekarSettings", "DisplayModeFullscreen", "Fullscreen")
		: DraftEngine.DisplayMode == 1
			? NSLOCTEXT("MattekarSettings", "DisplayModeBorderless", "Borderless")
			: NSLOCTEXT("MattekarSettings", "DisplayModeWindowed", "Windowed");
	SetChoice(TEXT("DisplayMode"),
		NSLOCTEXT("MattekarSettings", "DisplayModeLabel", "Display Mode"), DisplayModeText,
		NSLOCTEXT("MattekarSettings", "DisplayModeDefault", "Borderless"),
		NSLOCTEXT("MattekarSettings", "DisplayConfirmationRequired", "Changes require confirmation."),
		DraftEngine.DisplayMode != CommittedEngine.DisplayMode);
	RefreshResolutionRow(DraftEngine, CommittedEngine);
	SetChoice(TEXT("OverallQuality"),
		NSLOCTEXT("MattekarSettings", "OverallQualityLabel", "Overall Quality"),
		QualityText(Model->GetDraftOverallPreset()),
		NSLOCTEXT("MattekarSettings", "OverallQualityDefault", "High"),
		NSLOCTEXT("MattekarSettings", "OverallQualityAccessibleDescription", "Sets every owned quality group; individual changes report Custom."),
		Model->GetDraftOverallPreset() != OverallFor(CommittedEngine, Committed));
	RefreshEnvironmentAndUpscalerChoices(Draft, Committed);
	RefreshFrameGenerationRows(Draft, Committed, DraftEngine, CommittedEngine);
	SetChoice(TEXT("AudioFidelity"),
		NSLOCTEXT("MattekarSettings", "AudioFidelityLabel", "Audio Fidelity"),
		AudioFidelityText(Draft.AudioFidelity),
		NSLOCTEXT("MattekarSettings", "AudioFidelityDefault", "Modern"),
		NSLOCTEXT("MattekarSettings", "AudioFidelityAccessibleDescription",
			"Modern places sounds in the 3D world. Faithful recreates the original game's mix."),
		Draft.AudioFidelity != Committed.AudioFidelity);
	const auto WorldTooltipAnchorText = [](EAcWorldTooltipAnchor Value)
	{
		return Value == EAcWorldTooltipAnchor::AtCursor
			? NSLOCTEXT("MattekarSettings", "WorldTooltipAtCursor", "At Cursor")
			: Value == EAcWorldTooltipAnchor::Off
				? NSLOCTEXT("MattekarSettings", "WorldTooltipOff", "Off")
				: NSLOCTEXT("MattekarSettings", "WorldTooltipBottomRight", "Bottom Right");
	};
	SetChoice(TEXT("WorldTooltipAnchor"),
		NSLOCTEXT("MattekarSettings", "WorldTooltipAnchorLabel", "World Tooltip"),
		WorldTooltipAnchorText(Draft.WorldTooltipAnchor),
		NSLOCTEXT("MattekarSettings", "WorldTooltipAnchorDefault", "Bottom Right"),
		NSLOCTEXT("MattekarSettings", "WorldTooltipAnchorAccessibleDescription",
			"Bottom Right, At Cursor, or Off. Names what is under the pointer. Apply to commit."),
		Draft.WorldTooltipAnchor != Committed.WorldTooltipAnchor);
	const auto ExamineSpellDescriptionsText = [](EAcExamineSpellDescriptions Value)
	{
		return Value == EAcExamineSpellDescriptions::UnderEachSpell
			? NSLOCTEXT("MattekarSettings", "ExamineSpellDescriptionsUnderEachSpell", "Under Each Spell")
			: Value == EAcExamineSpellDescriptions::Off
				? NSLOCTEXT("MattekarSettings", "ExamineSpellDescriptionsOff", "Off")
				: NSLOCTEXT("MattekarSettings", "ExamineSpellDescriptionsAtEnd", "At the End");
	};
	SetChoice(TEXT("ExamineSpellDescriptions"),
		NSLOCTEXT("MattekarSettings", "ExamineSpellDescriptionsLabel", "Examine Spell Descriptions"),
		ExamineSpellDescriptionsText(Draft.ExamineSpellDescriptions),
		NSLOCTEXT("MattekarSettings", "ExamineSpellDescriptionsDefault", "At the End"),
		NSLOCTEXT("MattekarSettings", "ExamineSpellDescriptionsAccessibleDescription",
			"At the End, Under Each Spell, or Off. Places spell descriptions in a target's Examine details. Apply to commit."),
		Draft.ExamineSpellDescriptions != Committed.ExamineSpellDescriptions);
	const FText ChatFontSizes[] = {
		NSLOCTEXT("MattekarSettings", "ChatFontTiny", "Tiny"),
		NSLOCTEXT("MattekarSettings", "ChatFontSmall", "Small"),
		NSLOCTEXT("MattekarSettings", "ChatFontMedium", "Medium"),
		NSLOCTEXT("MattekarSettings", "ChatFontLarge", "Large"),
		NSLOCTEXT("MattekarSettings", "ChatFontExtraLarge", "XL")};
	const int32 DefaultChatFontSize = static_cast<int32>(EAcChatFontSize::Small);
	const int32 ChatFontSize = static_cast<int32>(Draft.OriginalViewChatFontSize);
	SetChoice(TEXT("OriginalViewChatFontSize"),
		NSLOCTEXT("MattekarSettings", "OriginalViewChatFontSize", "Original View Chat Font Size"),
		ChatFontSizes[ChatFontSize < UE_ARRAY_COUNT(ChatFontSizes) ? ChatFontSize : DefaultChatFontSize],
		ChatFontSizes[DefaultChatFontSize],
		NSLOCTEXT("MattekarSettings", "ChatFontSizeAccessibleDescription", "Tiny, Small, Medium, Large, or XL. Apply to commit."),
		Draft.OriginalViewChatFontSize != Committed.OriginalViewChatFontSize);
	const auto FloatingCombatTextText = [](EAcFloatingCombatText Value)
	{
		switch (Value)
		{
		case EAcFloatingCombatText::OutgoingOnly: return NSLOCTEXT("MattekarSettings", "FloatingCombatTextOutgoing", "Outgoing Only");
		case EAcFloatingCombatText::IncomingOnly: return NSLOCTEXT("MattekarSettings", "FloatingCombatTextIncoming", "Incoming Only");
		case EAcFloatingCombatText::Off: return NSLOCTEXT("MattekarSettings", "FloatingCombatTextOff", "Off");
		case EAcFloatingCombatText::Both:
		default: return NSLOCTEXT("MattekarSettings", "FloatingCombatTextBoth", "Both");
		}
	};
	SetChoice(TEXT("FloatingCombatText"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextLabel", "Floating Combat Text"),
		FloatingCombatTextText(Draft.FloatingCombatText),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextDefault", "Both"),
		NSLOCTEXT("MattekarSettings", "FloatingCombatTextAccessibleDescription",
			"Both, Outgoing Only, Incoming Only, or Off. Damage numbers over your target and over you. Apply to commit."),
		Draft.FloatingCombatText != Committed.FloatingCombatText);
	SetChoice(TEXT("CursorSize"),
		NSLOCTEXT("MattekarSettings", "CursorSizeLabel", "Cursor Size"),
		PercentText(static_cast<float>(Draft.CursorSizePercent)),
		NSLOCTEXT("MattekarSettings", "CursorSizeDefault", "100%"),
		NSLOCTEXT("MattekarSettings", "CursorSizeAccessibleDescription",
			"Scales Mattekar cursors. Original View keeps the client's native size."),
		Draft.CursorSizePercent != Committed.CursorSizePercent);
	const FText QualityDefault = NSLOCTEXT("MattekarSettings", "QualityDefault", "High");
	for (const AcGraphicsQualityCopy::FRow& Quality : AcGraphicsQualityCopy::Rows())
	{
		const int32 DraftLevel = DraftEngine.*Quality.Value;
		// A screen reader can't hover: it hears the caption and the tooltip's explanation together.
		SetChoice(Quality.Id, Quality.Label, QualityText(DraftLevel), QualityDefault,
			FText::Format(NSLOCTEXT("MattekarSettings", "QualityAccessibleDescription", "{0} {1}"),
				Quality.Description, Quality.Tooltip),
			DraftLevel != CommittedEngine.*Quality.Value);
	}
}

void UAcSettingsWidget::RefreshResolutionRow(const FMattekarEngineSettingsValues& DraftEngine,
	const FMattekarEngineSettingsValues& CommittedEngine)
{
	const FName Row(TEXT("Resolution"));
	const bool bBorderless = DraftEngine.IsBorderless();
	const FText Width = FText::AsNumber(DraftEngine.Resolution.X, &FNumberFormattingOptions::DefaultNoGrouping());
	const FText Height = FText::AsNumber(DraftEngine.Resolution.Y, &FNumberFormattingOptions::DefaultNoGrouping());
	const FText Description = AcSettingsWidgetPrivate::ResolutionDescription(bBorderless);
	SetChoiceRow(Row, NSLOCTEXT("MattekarSettings", "ResolutionLabel", "Resolution"),
		FText::Format(bBorderless
			? NSLOCTEXT("MattekarSettings", "ResolutionDesktopValue", "{0} x {1} (desktop)")
			: NSLOCTEXT("MattekarSettings", "ResolutionValue", "{0} x {1}"), Width, Height),
		NSLOCTEXT("MattekarSettings", "ResolutionDefault", "desktop resolution"), Description,
		!bBorderless && DraftEngine.Resolution != CommittedEngine.Resolution);
	SetChoiceRowEnabled(Row, !bBorderless);
	if (UTextBlock* Caption = WidgetTree ? Cast<UTextBlock>(WidgetTree->FindWidget(TEXT("ResolutionDescription"))) : nullptr)
	{
		Caption->SetText(Description);
	}
}

void UAcSettingsWidget::RefreshEnvironmentAndUpscalerChoices(
	const FMattekarLocalSettingsValues& Draft, const FMattekarLocalSettingsValues& Committed)
{
	SetChoiceRow(TEXT("NightMode"),
		NSLOCTEXT("MattekarSettings", "NightModeLabel", "Night"),
		NightModeText(Draft.NightMode),
		NSLOCTEXT("MattekarSettings", "NightModeDefault", "Moody"),
		NSLOCTEXT("MattekarSettings", "NightModeAccessibleDescription",
			"Moody keeps nights dark and moonlit. Bright keeps the world easy to see at night."),
		Draft.NightMode != Committed.NightMode);
	SetChoiceRow(TEXT("DungeonMode"),
		NSLOCTEXT("MattekarSettings", "DungeonModeLabel", "Dungeons"),
		DungeonModeText(Draft.DungeonMode),
		NSLOCTEXT("MattekarSettings", "DungeonModeDefault", "Moody"),
		NSLOCTEXT("MattekarSettings", "DungeonModeAccessibleDescription",
			"Moody keeps dungeons dark and atmospheric. Bright makes dungeons easier to see without changing the outdoors."),
		Draft.DungeonMode != Committed.DungeonMode);
	SetChoiceRow(TEXT("UnfocusedMode"),
		NSLOCTEXT("MattekarSettings", "UnfocusedModeLabel", "When Unfocused"),
		UnfocusedModeText(Draft.UnfocusedMode),
		NSLOCTEXT("MattekarSettings", "UnfocusedModeDefault", "Full"),
		NSLOCTEXT("MattekarSettings", "UnfocusedModeAccessibleDescription",
			"Full keeps normal rendering. Reduced caps frame rate to 15 FPS. Status Only pauses 3D rendering to free VRAM while keeping gameplay and Decal running."),
		Draft.UnfocusedMode != Committed.UnfocusedMode);
	SetChoiceRow(TEXT("WeatherQuality"),
		NSLOCTEXT("MattekarSettings", "WeatherEffectsLabel", "Weather Effects"),
		WeatherText(Draft.WeatherQuality),
		NSLOCTEXT("MattekarSettings", "WeatherEffectsDefault", "High"),
		NSLOCTEXT("MattekarSettings", "WeatherEffectsAccessibleDescription", "Controls Mattekar-authored atmospheric weather cost and density."),
		Draft.WeatherQuality != Committed.WeatherQuality);
	SetChoiceRow(TEXT("BiomeDressingQuality"),
		NSLOCTEXT("MattekarSettings", "BiomeDressingQualityLabel", "Biome Dressing"),
		BiomeQualityText(Draft.BiomeDressingQuality),
		NSLOCTEXT("MattekarSettings", "BiomeDressingQualityDefault", "High"),
		NSLOCTEXT("MattekarSettings", "BiomeDressingQualityAccessibleDescription",
			"Off, Low, Medium, High, or Ultra. Apply to commit."),
		Draft.BiomeDressingQuality != Committed.BiomeDressingQuality);
	SetChoiceRow(TEXT("CharacterDetail"),
		NSLOCTEXT("MattekarSettings", "CharacterDetailLabel", "Character Detail"),
		AcSettingsWidgetPrivate::QualityText(static_cast<int32>(Draft.CharacterDetail)),
		NSLOCTEXT("MattekarSettings", "CharacterDetailDefault", "High"),
		NSLOCTEXT("MattekarSettings", "CharacterDetailAccessibleDescription",
			"Low, Medium, High, or Ultra. Apply to commit."),
		Draft.CharacterDetail != Committed.CharacterDetail);
	// The value names the request AND what it resolves to on this machine, so a player who
	// picks DLSS on a GPU without it sees the fallback rather than a silent no-op.
	const EAcUpscaler Resolved = SettingsSubsystem->ResolveUpscaler(Draft.Upscaler);
	FText UpscalerValue = AcUpscalerPolicy::UpscalerDisplayName(Draft.Upscaler);
	if (Draft.Upscaler == EAcUpscaler::Auto)
	{
		UpscalerValue = FText::Format(
			NSLOCTEXT("MattekarSettings", "UpscalerAutoResolved", "Auto ({0})"),
			AcUpscalerPolicy::UpscalerDisplayName(Resolved));
	}
	else if (Resolved != Draft.Upscaler)
	{
		UpscalerValue = FText::Format(
			NSLOCTEXT("MattekarSettings", "UpscalerUnavailable", "{0} (unavailable here: {1})"),
			AcUpscalerPolicy::UpscalerDisplayName(Draft.Upscaler),
			AcUpscalerPolicy::UpscalerDisplayName(Resolved));
	}
	SetChoiceRow(TEXT("Upscaler"),
		NSLOCTEXT("MattekarSettings", "UpscalerLabel", "Upscaler"), UpscalerValue,
		NSLOCTEXT("MattekarSettings", "UpscalerDefault", "Auto"),
		NSLOCTEXT("MattekarSettings", "UpscalerAccessibleDescription",
			"Auto, DLSS, FSR, XeSS, or TSR. An unavailable choice falls back to the next. Apply to commit."),
		Draft.Upscaler != Committed.Upscaler);
}

void UAcSettingsWidget::RefreshAccessibleText()
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel();
	const FMattekarLocalSettingsValues& Draft = Model->GetDraft();
	const FMattekarLocalSettingsValues& Committed = Model->GetCommitted();
	const FMattekarEngineSettingsValues& DraftEngine = Model->GetDraftEngine();
	const FMattekarEngineSettingsValues& CommittedEngine = Model->GetCommittedEngine();
	const auto ChangedText = [this](bool bChanged)
	{
		return AcSettingsWidgetPrivate::ChangedText(
			bChanged, Presentation.bChangedMarkersSuppressed);
	};
	FNumberFormattingOptions WholeNumberFormat;
	WholeNumberFormat.MinimumFractionalDigits = 0;
	WholeNumberFormat.MaximumFractionalDigits = 0;
	FNumberFormattingOptions DecimalFormat;
	DecimalFormat.MinimumFractionalDigits = 2;
	DecimalFormat.MaximumFractionalDigits = 2;
	if (UiScaleSlider)
	{
		SetSettingsAccessibleText(UiScaleSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "UiScaleAccessible",
				"UI Scale, current {0} percent{1}, default 100 percent. Scales every Mattekar interface surface."),
			FText::AsNumber(Draft.UiScale * 100.0f, &WholeNumberFormat),
			ChangedText(!FMath::IsNearlyEqual(Draft.UiScale, Committed.UiScale))));
	}
	if (TextScaleSlider)
	{
		SetSettingsAccessibleText(TextScaleSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "TextScaleAccessible",
				"Text Scale, current {0} percent{1}, default 100 percent. Scales Mattekar text while preserving responsive layout."),
			FText::AsNumber(Draft.TextScale * 100.0f, &WholeNumberFormat),
			ChangedText(!FMath::IsNearlyEqual(Draft.TextScale, Committed.TextScale))));
	}
	if (EffectsVolumeSlider)
	{
		SetSettingsAccessibleText(EffectsVolumeSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "MasterVolumeAccessible",
				"Master Volume, current {0} percent{1}, default 100 percent. All game sound, music included."),
			FText::AsNumber(Draft.MattekarEffectsVolume * 100.0f, &WholeNumberFormat),
			ChangedText(!FMath::IsNearlyEqual(
				Draft.MattekarEffectsVolume, Committed.MattekarEffectsVolume))));
	}
	auto SetVolumeAccessible = [this, &WholeNumberFormat, &ChangedText](
		USlider* Slider, const FText& Label, float DraftValue, float CommittedValue,
		const FText& Description)
	{
		if (Slider == nullptr) { return; }
		SetSettingsAccessibleText(Slider, FText::Format(
			NSLOCTEXT("MattekarSettings", "BusVolumeAccessible",
				"{0}, current {1} percent{2}, default 100 percent. {3}"),
			Label, FText::AsNumber(DraftValue * 100.0f, &WholeNumberFormat),
			ChangedText(!FMath::IsNearlyEqual(DraftValue, CommittedValue)), Description));
	};
	SetVolumeAccessible(WorldVolumeSlider,
		NSLOCTEXT("MattekarSettings", "WorldVolumeAccessibleLabel", "World Volume"),
		Draft.WorldVolume, Committed.WorldVolume,
		NSLOCTEXT("MattekarSettings", "WorldVolumeAccessibleDescription",
			"Creatures, combat, and objects."));
	SetVolumeAccessible(AmbienceVolumeSlider,
		NSLOCTEXT("MattekarSettings", "AmbienceVolumeAccessibleLabel", "Ambience Volume"),
		Draft.AmbienceVolume, Committed.AmbienceVolume,
		NSLOCTEXT("MattekarSettings", "AmbienceVolumeAccessibleDescription",
			"Background sounds of the world."));
	SetVolumeAccessible(WeatherVolumeSlider,
		NSLOCTEXT("MattekarSettings", "WeatherVolumeAccessibleLabel", "Weather Volume"),
		Draft.WeatherVolume, Committed.WeatherVolume,
		NSLOCTEXT("MattekarSettings", "WeatherVolumeAccessibleDescription",
			"Rain, wind, and thunder."));
	SetVolumeAccessible(InterfaceVolumeSlider,
		NSLOCTEXT("MattekarSettings", "InterfaceVolumeAccessibleLabel", "Interface Volume"),
		Draft.InterfaceVolume, Committed.InterfaceVolume,
		NSLOCTEXT("MattekarSettings", "InterfaceVolumeAccessibleDescription",
			"Menu and window sounds."));
	SetVolumeAccessible(MusicVolumeSlider,
		NSLOCTEXT("MattekarSettings", "MusicVolumeAccessibleLabel", "Music Volume"),
		Draft.MusicVolume, Committed.MusicVolume,
		NSLOCTEXT("MattekarSettings", "MusicVolumeAccessibleDescription",
			"The adaptive score."));
	if (ReduceFlashesCheckBox)
	{
		SetSettingsAccessibleText(ReduceFlashesCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "ReduceFlashesAccessible",
				"Reduce Lightning Flashes, current {0}{1}, default off. Shortens and dims Mattekar lightning flashes."),
			OnOffText(Draft.bReduceLightningFlashes),
			ChangedText(Draft.bReduceLightningFlashes != Committed.bReduceLightningFlashes)));
	}
	if (FloatingCombatTextMissesCheckBox)
	{
		SetSettingsAccessibleText(FloatingCombatTextMissesCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "FloatingCombatTextMissesAccessible",
				"Show Misses, current {0}{1}, default on. Shows Evaded and Resisted over you and your target. Apply to commit."),
			OnOffText(Draft.bFloatingCombatTextMisses),
			ChangedText(Draft.bFloatingCombatTextMisses != Committed.bFloatingCombatTextMisses)));
	}
	if (ReduceEnvironmentalMotionCheckBox)
	{
		SetSettingsAccessibleText(ReduceEnvironmentalMotionCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "ReduceEnvironmentalMotionAccessible",
				"Reduce Environmental Motion, current {0}{1}, default off. Reduces looping environmental movement without changing rendition choices."),
			OnOffText(Draft.bReduceEnvironmentalMotion),
			ChangedText(Draft.bReduceEnvironmentalMotion !=
				Committed.bReduceEnvironmentalMotion)));
	}
	if (HighContrastCheckBox)
	{
		SetSettingsAccessibleText(HighContrastCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "HighContrastAccessible",
				"High-Contrast UI, current {0}{1}, default off. Uses brighter text, focus, and framing contrast."),
			OnOffText(Draft.bHighContrastUi),
			ChangedText(Draft.bHighContrastUi != Committed.bHighContrastUi)));
	}
	if (Headphones3DCheckBox)
	{
		SetSettingsAccessibleText(Headphones3DCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "Headphones3DAccessible",
				"Headphones 3D Audio, current {0}{1}, default off. 3D sound for headphones; Modern only."),
			OnOffText(Draft.bHeadphones3D),
			ChangedText(Draft.bHeadphones3D != Committed.bHeadphones3D)));
	}
	if (NormalizeEffectsCheckBox)
	{
		SetSettingsAccessibleText(NormalizeEffectsCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "NormalizeEffectsAccessible",
				"Even Out Loud Sounds, current {0}{1}, default on. Turns down the original game's loudest sound effects; not in Original View."),
			OnOffText(Draft.bNormalizeEffects),
			ChangedText(Draft.bNormalizeEffects != Committed.bNormalizeEffects)));
	}
	if (MonoDownmixCheckBox)
	{
		SetSettingsAccessibleText(MonoDownmixCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "MonoDownmixAccessible",
				"Mono Audio, current {0}{1}, default off. Folds every Mattekar audio bus to mono."),
			OnOffText(Draft.bMonoDownmix),
			ChangedText(Draft.bMonoDownmix != Committed.bMonoDownmix)));
	}
	if (ReducedDynamicsCheckBox)
	{
		SetSettingsAccessibleText(ReducedDynamicsCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "ReducedDynamicsAccessible",
				"Reduced Audio Dynamics, current {0}{1}, default off. Narrows the level difference between quiet cues and loud peaks on every bus."),
			OnOffText(Draft.bReducedDynamics),
			ChangedText(Draft.bReducedDynamics != Committed.bReducedDynamics)));
	}
	if (HighlightSlopesCheckBox)
	{
		SetSettingsAccessibleText(HighlightSlopesCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "HighlightSlopesAccessible",
				"Highlight Unclimbable Slopes, current {0}{1}, default off. Tints ground too steep to climb in red."),
			OnOffText(Draft.bHighlightUnclimbableSlopes),
			ChangedText(Draft.bHighlightUnclimbableSlopes != Committed.bHighlightUnclimbableSlopes)));
	}
	if (HighlightWaterCheckBox)
	{
		SetSettingsAccessibleText(HighlightWaterCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "HighlightWaterAccessible",
				"Highlight Impassable Water, current {0}{1}, default off. Tints open water too deep to cross in magenta."),
			OnOffText(Draft.bHighlightImpassableWater),
			ChangedText(Draft.bHighlightImpassableWater != Committed.bHighlightImpassableWater)));
	}
	if (TerrainHighlightDistanceSlider)
	{
		SetSettingsAccessibleText(TerrainHighlightDistanceSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "TerrainHighlightDistanceAccessible",
				"Terrain Highlight Distance, current {0} metres{1}, default {2} metres. Applies to slope and water highlights."),
			FText::AsNumber(Draft.TerrainHighlightDistance, &WholeNumberFormat),
			ChangedText(!FMath::IsNearlyEqual(Draft.TerrainHighlightDistance, Committed.TerrainHighlightDistance)),
			FText::AsNumber(UMattekarPlayerSettings::DefaultTerrainHighlightDistance, &WholeNumberFormat)));
	}
	if (VSyncCheckBox)
	{
		SetSettingsAccessibleText(VSyncCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "VSyncAccessible",
				"VSync, current {0}{1}, default off. Synchronizes presentation to the display refresh."),
			OnOffText(DraftEngine.bVSync),
			ChangedText(DraftEngine.bVSync != CommittedEngine.bVSync)));
	}
	if (SurfaceDetailCheckBox)
	{
		SetSettingsAccessibleText(SurfaceDetailCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "SurfaceDetailAccessible",
				"Surface Detail, current {0}{1}, default on. Enables wetness, snow, and rain response on world surfaces."),
			OnOffText(Draft.bSurfaceDetailEnabled),
			ChangedText(Draft.bSurfaceDetailEnabled != Committed.bSurfaceDetailEnabled)));
	}
	if (AutoExposureCheckBox)
	{
		SetSettingsAccessibleText(AutoExposureCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "AutoExposureAccessible",
				"Auto exposure, current {0}{1}, default on. Gradually adjusts brightness as you move between light and dark areas."),
			OnOffText(Draft.bAutoExposureEnabled),
			ChangedText(Draft.bAutoExposureEnabled != Committed.bAutoExposureEnabled)));
	}
	if (DepthOfFieldCheckBox)
	{
		SetSettingsAccessibleText(DepthOfFieldCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "DepthOfFieldAccessible",
				"Depth of field, current {0}{1}, default on. Softens the far distance behind your character, and the background in cinematic views."),
			OnOffText(Draft.bDepthOfFieldEnabled),
			ChangedText(Draft.bDepthOfFieldEnabled != Committed.bDepthOfFieldEnabled)));
	}
	if (BrightnessSlider)
	{
		SetSettingsAccessibleText(BrightnessSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "BrightnessAccessible",
				"Brightness, current {0}{1}, default 0. Brightens or darkens the whole world for your display."),
			FText::AsNumber(Draft.BrightnessEV, &DecimalFormat),
			ChangedText(!FMath::IsNearlyEqual(Draft.BrightnessEV, Committed.BrightnessEV))));
	}
	if (FrameRateSlider)
	{
		SetSettingsAccessibleText(FrameRateSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "FrameRateAccessible",
				"Frame Rate Limit, current {0}{1}. The lowest position matches your display, the highest is unlimited."),
			GetDraftFrameRateLimitText(),
			ChangedText(!FMath::IsNearlyEqual(
				DraftEngine.FrameRateLimit, CommittedEngine.FrameRateLimit))));
	}
	if (BackgroundFrameRateSlider)
	{
		SetSettingsAccessibleText(BackgroundFrameRateSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "BackgroundFrameRateAccessible",
				"Background Frame Rate Limit, current {0} frames per second{1}. Zero means off."),
			FText::AsNumber(DraftEngine.BackgroundFrameRateLimit, &WholeNumberFormat),
			ChangedText(!FMath::IsNearlyEqual(
				DraftEngine.BackgroundFrameRateLimit, CommittedEngine.BackgroundFrameRateLimit))));
	}
	if (ResolutionScaleSlider)
	{
		SetSettingsAccessibleText(ResolutionScaleSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "ResolutionScaleAccessible",
				"Resolution Scale, current {0} percent{1}."),
			FText::AsNumber(DraftEngine.ResolutionScale, &WholeNumberFormat),
			ChangedText(!FMath::IsNearlyEqual(
				DraftEngine.ResolutionScale, CommittedEngine.ResolutionScale))));
	}
	if (LookHorizontalSlider)
	{
		SetSettingsAccessibleText(LookHorizontalSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "LookHorizontalAccessible",
				"Horizontal Look Sensitivity, current {0}{1}, default 1.00."),
			FText::AsNumber(Draft.LookHorizontalSensitivity, &DecimalFormat),
			ChangedText(!FMath::IsNearlyEqual(
				Draft.LookHorizontalSensitivity, Committed.LookHorizontalSensitivity))));
	}
	if (LookVerticalSlider)
	{
		SetSettingsAccessibleText(LookVerticalSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "LookVerticalAccessible",
				"Vertical Look Sensitivity, current {0}{1}, default 1.00."),
			FText::AsNumber(Draft.LookVerticalSensitivity, &DecimalFormat),
			ChangedText(!FMath::IsNearlyEqual(
				Draft.LookVerticalSensitivity, Committed.LookVerticalSensitivity))));
	}
	if (InvertVerticalCheckBox)
	{
		SetSettingsAccessibleText(InvertVerticalCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "InvertVerticalAccessible",
				"Invert Vertical Look, current {0}{1}, default off."),
			OnOffText(Draft.bInvertVerticalLook),
			ChangedText(Draft.bInvertVerticalLook != Committed.bInvertVerticalLook)));
	}
}
