// Engine-free. Implements the CharacterCreate envelope in re/wire/character-creation.md.
#include "AcCore/AcCharacterCreation.h"

#include "AcPackedText.h"

#include <limits>

namespace AcCore
{
	std::vector<uint8_t> EncodeCharacterCreate(std::string_view Account, const FCharacterCreation& Choice)
	{
		std::vector<uint8_t> Bytes;
		if (Choice.Skills.size() > (std::numeric_limits<uint32_t>::max)())
		{
			return Bytes;
		}
		AppendPackedValue(Bytes, CharacterCreateMessageType);
		if (!AppendPackedText(Bytes, Account))
		{
			return {};
		}
		AppendPackedValue(Bytes, uint32_t{1}); // Result version.
		const uint32_t Appearance[] = {Choice.Heritage, Choice.Gender, static_cast<uint32_t>(Choice.Eyes),
			static_cast<uint32_t>(Choice.Nose), static_cast<uint32_t>(Choice.Mouth), static_cast<uint32_t>(Choice.HairColor),
			static_cast<uint32_t>(Choice.EyeColor), static_cast<uint32_t>(Choice.HairStyle)};
		uint32_t Checksum = 0;
		for (uint32_t Value : Appearance)
		{
			AppendPackedValue(Bytes, Value);
			Checksum += Value;
		}
		const FCreationClothing* Clothing[] = {&Choice.Headgear, &Choice.Shirt, &Choice.Trousers, &Choice.Footwear};
		for (const FCreationClothing* Piece : Clothing)
		{
			AppendPackedValue(Bytes, Piece->Style);
			AppendPackedValue(Bytes, Piece->PaletteTemplateId);
			Checksum += static_cast<uint32_t>(Piece->Style);
		}
		AppendPackedValue(Bytes, Choice.SkinShade);
		AppendPackedValue(Bytes, Choice.HairShade);
		for (const FCreationClothing* Piece : Clothing)
		{
			AppendPackedValue(Bytes, Piece->Shade);
		}
		AppendPackedValue(Bytes, Choice.Template);
		Checksum += static_cast<uint32_t>(Choice.Template);
		for (int32_t Attribute : Choice.Attributes)
		{
			AppendPackedValue(Bytes, Attribute);
			Checksum += static_cast<uint32_t>(Attribute);
		}
		AppendPackedValue(Bytes, Choice.Slot);
		AppendPackedValue(Bytes, Choice.ClassId);
		AppendPackedValue(Bytes, static_cast<uint32_t>(Choice.Skills.size()));
		for (ECreationSkill Level : Choice.Skills)
		{
			AppendPackedValue(Bytes, static_cast<uint32_t>(Level));
		}
		if (!AppendPackedText(Bytes, Choice.Name))
		{
			return {};
		}
		AppendPackedValue(Bytes, Choice.StartingArea);
		AppendPackedValue(Bytes, uint32_t{Choice.bIsAdmin});
		AppendPackedValue(Bytes, uint32_t{Choice.bIsEnvoy});
		AppendPackedValue(Bytes, Checksum);
		return Bytes;
	}
}
