#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"

// The lighting menu's console variables (ac.LightingMenu, AcLightingMenu.cpp) as data, and its
// presets (#1965): a preset is every listed cvar the console changed, one pasteable console line
// each ("ac.ExposureEV 1.5 ; default 0"), saved under Saved/LightingTuning/.
namespace AcLightingPresets
{
	enum class ERowKind : uint8
	{
		Float,
		Check,
	};

	/** One cvar row: its name and, for a float, the slider's nominal drag span (typing is uncapped). */
	struct FRow
	{
		const TCHAR* Name = nullptr;
		ERowKind Kind = ERowKind::Float;
		float Min = 0.0f;
		float Max = 1.0f;
		float Delta = 0.01f;
	};

	/** The menu's own controls a section carries after its rows. */
	enum class ESectionExtra : uint8
	{
		None,
		MeteorButtons,
		CloudSweep,
	};

	struct FSection
	{
		const TCHAR* Title = nullptr;
		TConstArrayView<FRow> Rows;
		ESectionExtra Extra = ESectionExtra::None;
	};

	/** The cvar sections, ordered by task: exposure, sun and sky, night and moons, the Bright night
	 *  mode, fog, stars, lights and interiors, dungeons, then the test overrides. */
	TConstArrayView<FSection> Sections();

	/** Every cvar row's name, in section order. */
	TArray<FString> RowNames();

	/** A calibration aid rather than part of the look (the ac.weather.Force* family): left out of
	 *  saves unless asked for, and never touched by a load. */
	bool IsTestOverride(const FString& Name);

	/** The console set it: the menu, a load or a typed command. */
	bool IsChanged(const IConsoleVariable& Variable);

	/** What each cvar holds when the console has not set it, observed while the menu runs (a
	 *  project setting or code may differ from the constructed default). */
	class FBaselines
	{
	public:
		void Observe(TConstArrayView<FString> Names);
		/** The observed value, else the cvar's constructed default. */
		FString Get(const FString& Name) const;

	private:
		TMap<FString, FString> Values;
	};

	/** The preset text for the changed cvars among Names, one "name value ; default X" line each. */
	FString Format(TConstArrayView<FString> Names, const FBaselines& Baselines, bool bIncludeTestOverrides);

	struct FParsed
	{
		TArray<TPair<FString, FString>> Values; // name, value, in file order
		TArray<FString> Unknown;                // names not among the known rows
		int32 Malformed = 0;                    // lines with a name and no value
	};

	/** Read preset text: blank lines and lines starting with ';', '#' or "//" are skipped, and
	 *  anything after a ';' on a line is a comment. Only KnownNames are kept. */
	FParsed Parse(const FString& Text, TConstArrayView<FString> KnownNames);

	/** Reset every changed, non-test cvar among Names, then set the preset's values as the console
	 *  would. Returns how many values were set. */
	int32 Apply(const FParsed& Preset, TConstArrayView<FString> Names);

	/** Hand each changed cvar among Names back to what set it before the console (a project
	 *  setting, code, or its default). Returns how many were reset. */
	int32 ResetAll(TConstArrayView<FString> Names, bool bIncludeTestOverrides);
	void Reset(IConsoleVariable& Variable);

	/** Saved/LightingTuning, where the menu keeps presets. */
	FString PresetDirectory();
	/** A preset name made safe as a file name: letters, digits, '-', '_' and spaces; empty when
	 *  nothing usable is left. */
	FString SafePresetName(const FString& Name);
	/** The preset names in Directory, sorted. */
	TArray<FString> ListPresets(const FString& Directory);
	bool SavePreset(const FString& Directory, const FString& Name, const FString& Text);
	bool LoadPreset(const FString& Directory, const FString& Name, FString& OutText);
}
