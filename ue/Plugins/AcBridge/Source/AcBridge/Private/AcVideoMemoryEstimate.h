#pragma once

#include "AcVideoMemory.h"
#include "Containers/Map.h"
#include "Math/IntPoint.h"
#include "UObject/NameTypes.h"

struct FMattekarEngineSettingsValues;

/** How a settings draft's video memory sits against the budget (#4679). The meter warns; it never caps. */
enum class EAcVideoMemoryBand : uint8
{
	/** Below 80% of the budget. */
	Comfortable,
	/** 80 to 90%: teleports and busy towns may stutter. */
	Tight,
	/** Above 90%: likely to stutter badly or remove the graphics device. */
	Over,
	/** No reading of the budget (not Windows, or before the renderer chose its GPU). */
	Unknown,
};

struct FAcVideoMemoryEstimate
{
	uint64 Bytes = 0;
	uint64 BudgetBytes = 0;
	/** From the model alone (not in the world, where the live reading would be): a typical world is assumed. */
	bool bApproximate = false;
	EAcVideoMemoryBand Band = EAcVideoMemoryBand::Unknown;
};

/**
 * The fitted video memory cost of what the graphics settings change (#4679), from DefaultScalability.ini
 * [Mattekar.VideoMemory], measured with ac.VideoMemory.Calibrate in a packaged build. Only the difference between two
 * sets of settings is modelled; the world itself comes from the live reading.
 */
struct FAcVideoMemoryModel
{
	/** Per quality group (ViewDistance, Shadow, ...): its cost at levels 0 to 3 over level 0, in MB. */
	TMap<FName, TArray<double, TInlineAllocator<4>>> GroupMegabytes;
	/** Per internal (rendered) pixel and per output pixel, in bytes. */
	double InternalPixelBytes = 0.0;
	double OutputPixelBytes = 0.0;
	/** A typical world's usage with every group at level 0 and no screen, in MB: the estimate before the world loads. */
	double WorldBaselineMegabytes = 0.0;

	/** The model the project's DefaultScalability.ini carries. */
	static const FAcVideoMemoryModel& Get();
	/** A model from Section of Ini (tests). */
	static FAcVideoMemoryModel Load(const FString& Section, const FString& Ini);
	/** What Settings cost over every group at level 0 and no screen, in MB. */
	double CostMegabytes(const FMattekarEngineSettingsValues& Settings) const;
};

namespace AcVideoMemory
{
	/** The band of Bytes against BudgetBytes. */
	EAcVideoMemoryBand BandFor(uint64 Bytes, uint64 BudgetBytes);
	/**
	 * What Draft would use: in the world, the live usage less the model's cost of the settings in force (Committed) plus
	 * Draft's; before it, the model's world baseline plus Draft's cost, marked approximate.
	 */
	FAcVideoMemoryEstimate Estimate(const FAcVideoMemoryModel& Model, const FAcVideoMemoryReading& Live, bool bInWorld,
		const FMattekarEngineSettingsValues& Committed, const FMattekarEngineSettingsValues& Draft);
}
