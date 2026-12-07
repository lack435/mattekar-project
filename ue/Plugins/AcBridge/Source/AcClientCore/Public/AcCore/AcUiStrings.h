#pragma once

#include "AcCore/AcCoreApi.h"
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Retail's localized UI strings (re/wire/ui-strings.md): string tables in the player's
// language DAT, the token hash that names their rows and variables, and the enum maps that
// name the tables.
namespace AcCore
{
	// The id of a string or variable token, as retail hashes its names.
	AC_CORE_API uint32_t HashUiStringToken(std::string_view Token);

	// One row: literal pieces interleaved with the values of the listed variables.
	struct FUiStringRow
	{
		uint32_t Id = 0;
		// A nonzero table sends the lookup to that table and the same row id.
		uint32_t RedirectTable = 0;
		std::vector<std::u16string> Pieces;
		std::vector<uint32_t> Variables;
	};

	class FUiStringTable final
	{
	public:
		// Reads a 0x23 string table record; a malformed one fails and leaves OutTable empty.
		AC_CORE_API static bool Decode(const uint8_t* Bytes, size_t Size, FUiStringTable& OutTable);
		AC_CORE_API const FUiStringRow* FindRow(uint32_t RowId) const;
		uint32_t GetId() const { return Id; }

	private:
		uint32_t Id = 0;
		std::map<uint32_t, FUiStringRow> Rows;
	};

	// Renders a row as retail's plain GetString does: the pieces with each listed variable's
	// value between them (a missing value adds nothing). Resolves count choices, cuts at the first
	// remaining unescaped '[', and decodes backslash escapes (including a line break for backslash-n).
	AC_CORE_API std::u16string RenderUiString(const FUiStringRow& Row,
		const std::map<uint32_t, std::u16string>& Values = {});

	// A 0x25 enum-to-id map: client enums to data ids.
	class FUiEnumIdMap final
	{
	public:
		AC_CORE_API static bool Decode(const uint8_t* Bytes, size_t Size, FUiEnumIdMap& OutMap);
		// The data id for an enum, or 0 when the map has none.
		AC_CORE_API uint32_t FindId(uint32_t Enum) const;

	private:
		std::map<uint32_t, uint32_t> Ids;
	};
}
