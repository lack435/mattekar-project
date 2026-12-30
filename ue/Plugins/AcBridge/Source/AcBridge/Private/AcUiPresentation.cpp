#include "AcUiPresentation.h"

#include "AcSettingsModel.h"
#include "AcTextStyle.h"
#include "AcUiTheme.h"
#include "MattekarPlayerSettings.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Engine/UserInterfaceSettings.h"
#include "Misc/AutomationTest.h"

namespace
{
	TOptional<bool> GHighContrastOverride;
	TOptional<float> GTextScaleOverride;
	TOptional<float> GUiScaleOverride;
	TOptional<EAcUiStyle> GUiStyleOverride;
	/** The developer's theme while a run of automation tests is held on the default (HoldThemeForTest). */
	TOptional<EAcUiStyle> GTestHeldStyle;
	/** The release a test's end asks for, which the next test's start takes back. */
	FTSTicker::FDelegateHandle TestThemeReleaseHandle;
	/** Longer than the gap between two tests of a run. */
	constexpr float TestThemeReleaseSeconds = 2.0f;
	/** The UI Scale in effect when the running automation test started. */
	float GUiScaleBeforeTest = 1.0f;
	FDelegateHandle TestStartHandle;
	FDelegateHandle TestEndHandle;
	/** The UI Scale in effect before the override, which its end puts back. */
	float GUiScaleBeforeOverride = 1.0f;

	/** End the UI Scale override, putting back the scale in effect before it. */
	void EndUiScaleOverride()
	{
		if (GUiScaleOverride.IsSet())
		{
			GUiScaleOverride.Reset();
			GetMutableDefault<UUserInterfaceSettings>()->ApplicationScale = GUiScaleBeforeOverride;
		}
	}
}

namespace AcUiPresentation
{
	bool IsHighContrast()
	{
		return GHighContrastOverride.IsSet() ? GHighContrastOverride.GetValue()
			: UMattekarPlayerSettings::Get()->GetHighContrastUi();
	}

	float GetTextScale()
	{
		return GTextScaleOverride.IsSet() ? GTextScaleOverride.GetValue()
			: UMattekarPlayerSettings::Get()->GetTextScale();
	}

	EAcUiStyle GetUiStyle()
	{
		if (const TOptional<EAcUiStyle> Forced = AcUiTheme::GetForcedStyle())
		{
			return Forced.GetValue();
		}
		return GUiStyleOverride.IsSet() ? GUiStyleOverride.GetValue() : UMattekarPlayerSettings::Get()->GetUiStyle();
	}

	FSnapshot Capture()
	{
		FSnapshot Snapshot;
		Snapshot.TextScale = GetTextScale();
		Snapshot.bHighContrast = IsHighContrast();
		Snapshot.Style = static_cast<uint8>(GetUiStyle());
		Snapshot.Ground = static_cast<uint8>(AcUiTheme::GetGround());
		return Snapshot;
	}

	void RefreshIfChanged(const FSnapshot& Previous)
	{
		const FSnapshot Now = Capture();
		// The ground matters only to the theme that has grounds.
		const bool bGroundChanged = Previous.Ground != Now.Ground && Now.Style == static_cast<uint8>(EAcUiStyle::Acui);
		if (Previous.Style != Now.Style || bGroundChanged)
		{
			// A theme change loads the new theme's colours and repaints from what was on screen; the contrast and
			// Text Scale repaint below then has nothing left to change but the scale.
			AcUiTheme::Reload();
		}
		if (!FMath::IsNearlyEqual(Previous.TextScale, Now.TextScale) ||
			Previous.bHighContrast != Now.bHighContrast)
		{
			AcTextStyle::RefreshPresentation(Previous.TextScale, Previous.bHighContrast);
		}
	}

	void SetHighContrastOverride(TOptional<bool> Value)
	{
		const FSnapshot Previous = Capture();
		GHighContrastOverride = Value;
		RefreshIfChanged(Previous);
	}

	void SetTextScaleOverride(TOptional<float> Value)
	{
		const FSnapshot Previous = Capture();
		GTextScaleOverride.Reset();
		if (Value.IsSet())
		{
			GTextScaleOverride = FMath::Clamp(Value.GetValue(), FMattekarLocalSettingsValues::MinTextScale,
				FMattekarLocalSettingsValues::MaxTextScale);
		}
		RefreshIfChanged(Previous);
	}

	void SetUiStyleOverride(TOptional<EAcUiStyle> Value)
	{
		const FSnapshot Previous = Capture();
		GUiStyleOverride = Value;
		RefreshIfChanged(Previous);
	}

	TOptional<EAcUiStyle> GetUiStyleOverride()
	{
		return GUiStyleOverride;
	}

	TOptional<bool> GetHighContrastOverride()
	{
		return GHighContrastOverride;
	}

	TOptional<float> GetTextScaleOverride()
	{
		return GTextScaleOverride;
	}

	float GetUiScale()
	{
		return GetDefault<UUserInterfaceSettings>()->ApplicationScale;
	}

	void SetUiScaleOverride(TOptional<float> Value)
	{
		if (!Value.IsSet())
		{
			EndUiScaleOverride();
			return;
		}
		UUserInterfaceSettings* Settings = GetMutableDefault<UUserInterfaceSettings>();
		if (!GUiScaleOverride.IsSet())
		{
			GUiScaleBeforeOverride = Settings->ApplicationScale;
		}
		GUiScaleOverride = FMath::Clamp(Value.GetValue(), FMattekarLocalSettingsValues::MinUiScale,
			FMattekarLocalSettingsValues::MaxUiScale);
		// In memory only (never SaveConfig): the game layer reads it on its next layout.
		Settings->ApplicationScale = GUiScaleOverride.GetValue();
	}

	TOptional<float> GetUiScaleOverride()
	{
		return GUiScaleOverride;
	}

	void ClearSessionOverride()
	{
		ApplyPlayerSettings([]() {});
	}

	void ApplyPlayerSettings(TFunctionRef<void()> Apply)
	{
		const FSnapshot Previous = Capture();
		GHighContrastOverride.Reset();
		GTextScaleOverride.Reset();
		GUiStyleOverride.Reset();
		// The scale in effect before the override; a Settings apply then writes the player's own.
		EndUiScaleOverride();
		Apply();
		RefreshIfChanged(Previous);
	}

	void HoldThemeForTest()
	{
#if WITH_DEV_AUTOMATION_TESTS
		FTSTicker::RemoveTicker(TestThemeReleaseHandle);
		TestThemeReleaseHandle.Reset();
		UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
		if (!GTestHeldStyle.IsSet())
		{
			GTestHeldStyle = Settings->GetUiStyle();
		}
		if (Settings->GetUiStyle() != EAcUiStyle::Mattekar)
		{
			const FSnapshot Previous = Capture();
			// In memory only: the saved file keeps the developer's theme.
			Settings->SetUiStyle(EAcUiStyle::Mattekar);
			RefreshIfChanged(Previous);
		}
#endif
	}

	void ReleaseTestThemeHold()
	{
#if WITH_DEV_AUTOMATION_TESTS
		FTSTicker::RemoveTicker(TestThemeReleaseHandle);
		TestThemeReleaseHandle.Reset();
		if (!GTestHeldStyle.IsSet())
		{
			return;
		}
		const FSnapshot Previous = Capture();
		UMattekarPlayerSettings::Get()->SetUiStyle(GTestHeldStyle.GetValue());
		GTestHeldStyle.Reset();
		if (!IsEngineExitRequested())
		{
			RefreshIfChanged(Previous);
		}
#endif
	}

	void InstallTestThemeHold()
	{
#if WITH_DEV_AUTOMATION_TESTS
		FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
		// The UI tests assert the shipped theme's colours and the default layout; a developer who chose Classic must
		// not fail them.
		// A test that previews a theme or saves one sets its own over this; a Settings apply inside a test keeps it.
		// A test that starts play applies the developer's saved UI Scale to the whole process, and the end of play leaves
		// it there, so the next tests would lay out at that scale (#9577).
		TestStartHandle = Framework.OnTestStartEvent.AddLambda([](FAutomationTestBase*)
		{
			GUiScaleBeforeTest = GetUiScale();
			HoldThemeForTest();
		});
		TestEndHandle = Framework.OnTestEndEvent.AddLambda([](FAutomationTestBase*)
		{
			GetMutableDefault<UUserInterfaceSettings>()->ApplicationScale = GUiScaleBeforeTest;
			// Not at once: a theme switch repaints every widget alive, and two per test made a full run on a developer's
			// Classic theme take half as long again.
			FTSTicker::RemoveTicker(TestThemeReleaseHandle);
			TestThemeReleaseHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				ReleaseTestThemeHold();
				return false;
			}), TestThemeReleaseSeconds);
		});
#endif
	}

	void UninstallTestThemeHold()
	{
#if WITH_DEV_AUTOMATION_TESTS
		FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
		Framework.OnTestStartEvent.Remove(TestStartHandle);
		Framework.OnTestEndEvent.Remove(TestEndHandle);
		FTSTicker::RemoveTicker(TestThemeReleaseHandle);
		TestThemeReleaseHandle.Reset();
#endif
	}
}
