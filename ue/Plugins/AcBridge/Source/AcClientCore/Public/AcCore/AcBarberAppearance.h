#pragma once

#include "AcCore/AcBarberMessages.h"
#include "AcCore/AcCharacterGenerationDat.h"

namespace AcCore
{
	struct FBarberLook
	{
		uint32_t HairStyle = 0;
		uint32_t Eyes = 0;
		uint32_t Nose = 0;
		uint32_t Mouth = 0;
		uint32_t HairColor = 0;
		uint32_t EyeColor = 0;
		double SkinShade = 0;
		double HairShade = 0;
		bool bBodyOption = false;
	};

	struct FBarberChoiceCounts
	{
		uint32_t HairStyle = 0;
		uint32_t Eyes = 0;
		uint32_t Nose = 0;
		uint32_t Mouth = 0;
		uint32_t HairColor = 0;
		uint32_t EyeColor = 0;
	};

	struct FBarberPreview
	{
		FObjDesc Parts;
		std::vector<uint32_t> PaletteColors;
	};
	// Single colours sampled by the barber UI, in the same order as the catalog.
	struct FBarberSwatches
	{
		std::vector<uint32_t> Hair;
		std::vector<uint32_t> Eyes;
		uint32_t Skin = 0;
		uint32_t EnvironmentSetupId = 0;
	};

	class FBarberCatalog final
	{
	public:
		AC_CORE_API bool Load(const FDatContainer& Portal, uint32_t Heritage, uint32_t Gender);
		AC_CORE_API FBarberChoiceCounts GetCounts() const;
		AC_CORE_API bool HasBodyOption() const;
		AC_CORE_API FBarberLook Resolve(const FBarberAppearance& Appearance) const;
		AC_CORE_API bool Build(const FBarberLook& Look, FBarberAppearance& OutAppearance, FBarberPreview& OutPreview) const;
		AC_CORE_API void ComposePalette(const FDatContainer& Portal, FBarberPreview& InOutPreview) const;
		AC_CORE_API FBarberSwatches ReadSwatches(const FDatContainer& Portal) const;

	private:
		FCreationGender Body;
		std::vector<uint32_t> SkinPalettes;
		std::vector<std::vector<uint32_t>> HairPalettes;
		uint32_t HeritageKey = 0;
		uint32_t GenderKey = 0;
		uint32_t EnvironmentSetupId = 0;
	};
}
