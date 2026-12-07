#pragma once

#include "AcCore/AcCoreApi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace AcCore
{
	class FDatContainer;

	inline constexpr uint32_t SpellTableDatId = 0x0E00000E;
	inline constexpr uint32_t SpellComponentTableDatId = 0x0E00000F;
	inline constexpr uint32_t SpellComponentClassesDatId = 0x27000002;
	inline constexpr uint32_t MagicSchoolClassesDatId = 0x27000003;

	using FSpellFormula = std::array<uint32_t, 8>;

	struct FSpellBase
	{
		std::string Name;
		std::string Description;
		uint32_t School = 0;
		uint32_t Icon = 0;
		uint32_t Category = 0;
		uint32_t Flags = 0;
		int32_t BaseMana = 0;
		float BaseRange = 0;
		float RangePerSkill = 0;
		int32_t Power = 0;
		float EconomyModifier = 0;
		uint32_t FormulaVersion = 0;
		float ComponentLoss = 0;
		uint32_t MetaSpellType = 0;
		uint32_t MetaSpellId = 0;
		double Duration = 0;
		float DegradeModifier = 0;
		float DegradeLimit = 0;
		double PortalLifetime = 0;
		FSpellFormula Formula{};
		uint32_t CasterEffect = 0;
		uint32_t TargetEffect = 0;
		uint32_t FizzleEffect = 0;
		double RecoveryInterval = 0;
		float RecoveryAmount = 0;
		int32_t DisplayOrder = 0;
		uint32_t NonComponentTargetType = 0;
		int32_t ManaPerTarget = 0;
	};

	struct FSpellComponent
	{
		std::string Name;
		uint32_t Category = 0;
		uint32_t Icon = 0;
		uint32_t Type = 0;
		uint32_t Gesture = 0;
		float GestureTime = 0;
		std::string Incantation;
		float DifficultyModifier = 0;
	};

	struct FSpellDat
	{
		std::map<uint32_t, FSpellBase> Spells;
		std::map<uint32_t, FSpellComponent> Components;
		std::map<uint32_t, uint32_t> ComponentClasses;
		std::map<uint32_t, uint32_t> SchoolPackClasses;
	};

	AC_CORE_API bool DecodeSpellTable(const uint8_t* Bytes, size_t Size, std::map<uint32_t, FSpellBase>& OutSpells);
	AC_CORE_API bool DecodeSpellComponentTable(
		const uint8_t* Bytes, size_t Size, std::map<uint32_t, FSpellComponent>& OutComponents);
	AC_CORE_API bool DecodeSpellClassMap(
		const uint8_t* Bytes, size_t Size, uint32_t RecordId, std::map<uint32_t, uint32_t>& OutClasses);
	bool ReadSpellDat(const FDatContainer& Portal, FSpellDat& OutDat);
}
