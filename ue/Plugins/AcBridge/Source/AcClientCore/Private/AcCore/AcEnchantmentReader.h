#pragma once

#include "AcCore/AcByteReader.h"
#include "AcCore/AcPlayerDescription.h"

namespace AcCore
{
	bool ReadEnchantment(FByteReader& Reader, FPlayerDescriptionEnchantment& OutEnchantment);
	bool ReadEnchantmentList(FByteReader& Reader, std::vector<FPlayerDescriptionEnchantment>& OutEnchantments);
}
