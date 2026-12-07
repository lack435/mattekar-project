#pragma once

#include "AcOriginalViewUiAppearance.h"

class UAcHousingModel;

namespace AcRetailHouse
{
	/** The World panel's read-only ownership and maintenance report (re/wire/ui-map.md). */
	TArray<FAcRetailListRow> BuildReport(const UAcHousingModel* Housing, TOptional<int32> LastLandscapePurchase,
		int64 Now);
}
