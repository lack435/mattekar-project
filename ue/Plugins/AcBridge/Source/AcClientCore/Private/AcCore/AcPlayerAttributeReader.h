#pragma once

namespace AcCore
{
	class FByteReader;
	struct FPlayerDescriptionAttribute;
	struct FPlayerDescriptionVital;
	struct FPlayerDescriptionSkill;

	bool ReadPlayerAttribute(FByteReader& Reader, FPlayerDescriptionAttribute& OutAttribute);
	bool ReadPlayerVital(FByteReader& Reader, FPlayerDescriptionVital& OutVital);
	bool ReadPlayerSkill(FByteReader& Reader, FPlayerDescriptionSkill& OutSkill);
}
