#pragma once

#include "CoreTypes.h"

enum class EAcStoredDomain : uint8
{
	Inventory,
	Character,
	Fellowship,
	Social,
	Friends,
	Vendor,
	Trade,
	Housing,
	Books,
	Contracts,
	Titles,
	Magic,
	SpellBars,
	Allegiance,
	Settings,
	Count
};

namespace AcDomainSources
{
	void ApplyLaunchOptions();
	void Unregister();
	bool UsesCore(EAcStoredDomain Domain);
}
