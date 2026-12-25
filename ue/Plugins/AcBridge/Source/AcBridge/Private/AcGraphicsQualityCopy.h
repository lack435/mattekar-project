#pragma once

#include "AcSettingsModel.h"
#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

/**
 * The words for Graphics' ADVANCED QUALITY rows, one per engine scalability group: built once per call (an FText
 * made at static init would miss the culture), read by the row (caption and tooltip) and by its accessible text,
 * so the two never drift. What each tier really changes lives in ue/Config/DefaultScalability.ini and the
 * engine's BaseScalability.ini; keep the tooltips true to them when either changes.
 */
namespace AcGraphicsQualityCopy
{
	struct FRow
	{
		/** The setting id and the row's name (<Id>Choice is its stepper). */
		FName Id;
		/** The group's level in the engine settings values. */
		int32 FMattekarEngineSettingsValues::* Value = nullptr;
		FText Label;
		/** The row's caption: what the group changes, in a line. */
		FText Description;
		/** The row's tooltip: what the tiers do, and what the group leaves alone. */
		FText Tooltip;
		/** Other words players use for it, for Settings' search. */
		FText SearchWords;
	};

	TArray<FRow> Rows();
}
