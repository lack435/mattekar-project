#pragma once

#include "AcCore/AcBarberMessages.h"
#include "AcCore/AcCharacterGenerationDat.h"

namespace AcCore
{
	// Both versions of each undead player body, with or without its flame.
	AC_CORE_API bool IsUndeadPlayerSetup(uint32_t SetupId);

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

	namespace BarberField
	{
		inline constexpr uint32_t None = 0u;
		inline constexpr uint32_t HairStyle = 1u << 0;
		inline constexpr uint32_t Eyes = 1u << 1;
		inline constexpr uint32_t Nose = 1u << 2;
		inline constexpr uint32_t Mouth = 1u << 3;
		inline constexpr uint32_t SkinPalette = 1u << 4;
		inline constexpr uint32_t HairPalette = 1u << 5;
		inline constexpr uint32_t EyePalette = 1u << 6;
	}

	class FBarberCatalog final
	{
	public:
		AC_CORE_API bool Load(const FDatContainer& Portal, uint32_t Heritage, uint32_t Gender);
		AC_CORE_API FBarberChoiceCounts GetCounts() const;
		AC_CORE_API bool HasBodyOption() const;
		AC_CORE_API FBarberLook Resolve(const FBarberAppearance& Appearance, uint32_t* OutUnmatchedFields = nullptr) const;
		AC_CORE_API bool Build(const FBarberLook& Look, FBarberAppearance& OutAppearance, FBarberPreview& OutPreview,
			const FBarberAppearance* Server = nullptr, uint32_t PreservedFields = BarberField::None) const;
		// What the DAT offers no choice of (or did not match on open) stays as the server sent it, rather than being
		// overwritten by Finish.
		AC_CORE_API void KeepUnoffered(const FBarberLook& Look, const FBarberAppearance& Server, FBarberAppearance& InOutAppearance,
			uint32_t PreservedFields = BarberField::None) const;
		AC_CORE_API void ComposePalette(const FDatContainer& Portal, FBarberPreview& InOutPreview) const;
		AC_CORE_API FBarberSwatches ReadSwatches(const FDatContainer& Portal) const;

	private:
		uint32_t SetBodyOption(uint32_t SetupId, bool bBodyOption) const;

		FCreationGender Body;
		std::vector<uint32_t> SkinPalettes;
		std::vector<std::vector<uint32_t>> HairPalettes;
		uint32_t HeritageKey = 0;
		uint32_t GenderKey = 0;
		uint32_t EnvironmentSetupId = 0;
	};
}
