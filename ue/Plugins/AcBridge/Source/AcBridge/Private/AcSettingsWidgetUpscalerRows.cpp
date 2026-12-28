// The Graphics rows ADR 0042 added beside Resolution Scale: Upscaler, Frame Generation and
// Low Latency, plus the VSync consequence of DLSS Frame Generation. Split from
// AcSettingsWidgetPresentation.cpp, which sits at the source-hygiene size ceiling.

#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcTextStyle.h"
#include "AcUpscalerPolicy.h"
#include "Components/Button.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiStepper.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

static FText LowLatencyText(EAcLowLatencyMode Value)
{
	switch (Value)
	{
	case EAcLowLatencyMode::On: return NSLOCTEXT("MattekarSettings", "LowLatencyOn", "On");
	case EAcLowLatencyMode::Boost:
		return NSLOCTEXT("MattekarSettings", "LowLatencyBoost", "On + Boost");
	default: return NSLOCTEXT("MattekarSettings", "LowLatencyOff", "Off");
	}
}

void UAcSettingsWidget::AddUpscalerRows()
{
	using AcSettingsWidgetPrivate::AddVertical;
	// ADR 0042 stage 2. The rows sit with the resolution controls they act on.
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("Upscaler"), TEXT("Upscaler"),
		NSLOCTEXT("MattekarSettings", "Upscaler", "Upscaler"),
		NSLOCTEXT("MattekarSettings", "UpscalerDescription",
			"Reconstructs the frame from the internal resolution. Auto picks the best this machine "
			"supports: DLSS, then FSR, then the engine's TSR. XeSS is Intel's and runs on most "
			"recent GPUs. Overall Quality sets the internal resolution per tier; Resolution Scale "
			"overrides it.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "UpscalerSearchWords", "NVIDIA AMD FidelityFX super resolution supersampling performance fps"));
	// ADR 0042 stage 3. The generator follows the upscaler above it; the row offers only the
	// levels this machine has and is disabled, with the reason, where none can run.
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("FrameGeneration"), TEXT("FrameGeneration"),
		NSLOCTEXT("MattekarSettings", "FrameGeneration", "Frame Generation"),
		NSLOCTEXT("MattekarSettings", "FrameGenerationDescription",
			"Presents generated frames between rendered ones: DLSS Frame Generation under DLSS, "
			"FSR frame interpolation under FSR, XeSS Frame Generation under XeSS on Intel Arc. "
			"Adds latency; Frame Rate Limit caps rendered frames, not presented ones.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "FrameGenerationSearchWords", "fps framegen framerate interpolation"));
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("LowLatency"), TEXT("LowLatency"),
		NSLOCTEXT("MattekarSettings", "LowLatency", "Low Latency"),
		NSLOCTEXT("MattekarSettings", "LowLatencyDescription",
			"NVIDIA Reflex on GeForce GPUs, Intel XeLL on Intel Arc. Shortens the render queue; "
			"Boost also holds the GPU clocks up (Reflex only). No effect on other hardware.")),
		FMargin(0.0f, 6.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "LowLatencySearchWords", "input lag delay responsive"));
}

void UAcSettingsWidget::SetChoiceRowEnabled(FName Id, bool bEnabled)
{
	const TObjectPtr<UAcUiStepper>* Found = ChoiceSteppers.Find(Id);
	UAcUiStepper* Stepper = Found != nullptr ? Found->Get() : nullptr;
	if (Stepper == nullptr)
	{
		return;
	}
	// Off: neither arrow has anywhere to go, and the name between them (the reason) reads muted.
	Stepper->SetStepsAvailable(bEnabled, bEnabled);
	if (UTextBlock* Shown = Stepper->GetChoiceBlock())
	{
		Shown->SetColorAndOpacity(FSlateColor(bEnabled ? AcTextStyle::Text() : AcTextStyle::TextMuted()));
	}
}

void UAcSettingsWidget::RefreshFrameGenerationRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed,
	const FMattekarEngineSettingsValues& DraftEngine,
	const FMattekarEngineSettingsValues& CommittedEngine)
{
	const AcUpscalerPolicy::FAvailability& Availability =
		SettingsSubsystem->GetUpscalerAvailability();
	const AcUpscalerPolicy::FResolved Resolved =
		SettingsSubsystem->ResolveDraft(Draft, DraftEngine);
	// Frame Generation: the level of the upscaler that will run, or the reason none can. A
	// stored level above what this GPU generates shows as the level it resolves to.
	FText FrameGenValue;
	bool bFrameGenEnabled = true;
	bool bFrameGenChanged = false;
	if (Resolved.Upscaler == EAcUpscaler::DLSS && Availability.bDlssFrameGenerationSupported)
	{
		FrameGenValue = AcUpscalerPolicy::DlssFrameGenerationDisplayName(Resolved.DlssFrameGeneration);
		bFrameGenChanged = Draft.DlssFrameGeneration != Committed.DlssFrameGeneration;
	}
	else if (Resolved.Upscaler == EAcUpscaler::FSR && Availability.bFsrFrameGenerationSupported)
	{
		FrameGenValue = Resolved.FsrFrameGeneration != EAcFsrFrameGeneration::Off &&
				AcUpscalerPolicy::IsFsrFrameGenerationNotRunning()
			? NSLOCTEXT("MattekarSettings", "FrameGenNotRunning", "On (not running)")
			: AcUpscalerPolicy::FsrFrameGenerationDisplayName(Resolved.FsrFrameGeneration);
		bFrameGenChanged = Draft.FsrFrameGeneration != Committed.FsrFrameGeneration;
	}
	else if (Resolved.Upscaler == EAcUpscaler::XeSS && Availability.bXessFrameGenerationSupported)
	{
		FrameGenValue = AcUpscalerPolicy::XessFrameGenerationDisplayName(Resolved.XessFrameGeneration);
		bFrameGenChanged = Draft.XessFrameGeneration != Committed.XessFrameGeneration;
	}
	else
	{
		bFrameGenEnabled = false;
		if (Resolved.Upscaler == EAcUpscaler::TSR)
		{
			FrameGenValue = NSLOCTEXT("MattekarSettings", "FrameGenRequiresVendorXe", "Requires DLSS, FSR or XeSS");
		}
		else if ((Resolved.Upscaler == EAcUpscaler::DLSS && Availability.bDlssFrameGenerationNeedsRestart) ||
			(Resolved.Upscaler == EAcUpscaler::FSR && Availability.bFsrFrameGenerationNeedsRestart) ||
			(Resolved.Upscaler == EAcUpscaler::XeSS && Availability.bXessFrameGenerationNeedsRestart))
		{
			// The other upscaler's swapchain provider was chosen at start-up from the saved Upscaler
			// (one per session); this generator runs after the game restarts with this upscaler saved.
			FrameGenValue = NSLOCTEXT("MattekarSettings", "FrameGenNeedsRestart", "Restart the game to enable");
		}
		else if (Resolved.Upscaler == EAcUpscaler::DLSS && Availability.bDlssFrameGenerationBlockedByFsrOverride)
		{
			// Developer path: the FSR swapchain override holds the provider slot for FSR on every
			// launch, so no restart enables DLSS-FG until the override is dropped.
			FrameGenValue = NSLOCTEXT("MattekarSettings", "FrameGenBlockedByFsrOverride",
				"Disabled by the FSR swapchain override");
		}
		else if (GIsEditor)
		{
			FrameGenValue = NSLOCTEXT("MattekarSettings", "FrameGenNotInEditor", "Not available in the editor");
		}
		else
		{
			FrameGenValue = NSLOCTEXT("MattekarSettings", "FrameGenUnsupported", "Not supported on this GPU");
		}
	}
	SetChoiceRow(TEXT("FrameGeneration"),
		NSLOCTEXT("MattekarSettings", "FrameGenerationLabel", "Frame Generation"), FrameGenValue,
		NSLOCTEXT("MattekarSettings", "FrameGenerationDefault", "Off"),
		NSLOCTEXT("MattekarSettings", "FrameGenerationAccessibleDescription",
			"Off, or the generated-frame levels this machine offers under the chosen upscaler. Apply to commit."),
		bFrameGenChanged);
	SetChoiceRowEnabled(TEXT("FrameGeneration"), bFrameGenEnabled);
	// Low Latency: what Reflex will actually be set to. DLSS-FG forces it on, so a stored Off
	// reads as forced rather than as the player's choice.
	FText LatencyValue = LowLatencyText(Resolved.LowLatency);
	if (Resolved.bLowLatencyForcedOn)
	{
		LatencyValue = FText::Format(
			NSLOCTEXT("MattekarSettings", "LowLatencyForced", "{0} (Forced by Frame Generation)"),
			LatencyValue);
	}
	else if (Draft.LowLatencyMode != EAcLowLatencyMode::Off && !Availability.bReflexSupported &&
		Availability.bXellSupported)
	{
		// XeLL has one mode: On + Boost runs as On.
		LatencyValue = Draft.LowLatencyMode == EAcLowLatencyMode::Boost
			? NSLOCTEXT("MattekarSettings", "LowLatencyXellBoost", "On (XeLL Has No Boost)")
			: NSLOCTEXT("MattekarSettings", "LowLatencyXellOn", "On (XeLL)");
	}
	else if (Draft.LowLatencyMode != EAcLowLatencyMode::Off && !Availability.bReflexSupported)
	{
		LatencyValue = FText::Format(
			NSLOCTEXT("MattekarSettings", "LowLatencyUnsupported", "{0} (no Reflex on this GPU)"),
			LatencyValue);
	}
	SetChoiceRow(TEXT("LowLatency"),
		NSLOCTEXT("MattekarSettings", "LowLatencyLabel", "Low Latency"), LatencyValue,
		NSLOCTEXT("MattekarSettings", "LowLatencyDefault", "On"),
		NSLOCTEXT("MattekarSettings", "LowLatencyAccessibleDescription",
			"Off, On, or On plus Boost. NVIDIA Reflex or Intel XeLL; no effect without them, forced on under DLSS or XeSS Frame Generation. Apply to commit."),
		Draft.LowLatencyMode != Committed.LowLatencyMode);
	// VSync: held off by the policy while DLSS-FG cannot present with it; the stored setting
	// is untouched and the toggle comes back when frame generation stops.
	if (VSyncCheckBox) { VSyncCheckBox->SetIsEnabled(!Resolved.bVSyncForcedOff); }
	SetToggleDisabledReason(VSyncValue, Resolved.bVSyncForcedOff,
		NSLOCTEXT("MattekarSettings", "VSyncDisabledByFrameGen", "Off (Disabled by Frame Generation)"));
	SetToggleChanged(VSyncCheckBox, DraftEngine.bVSync != CommittedEngine.bVSync);
}
