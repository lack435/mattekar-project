#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>

namespace AcCore
{
	struct FUiLayoutDat;

	/** The words of a string table's row (row id, table id); none when the DATs have no such row. */
	using FHeritageWords = std::function<std::optional<std::u16string>(uint32_t, uint32_t)>;

	/**
	 * The heritages a server's own DATs withhold: their buttons on the heritage page have neither words nor a picture,
	 * so its players see nothing there. Dark Destiny blanks its ten later heritages so, and its server refuses to
	 * create them. A button that is missing or can't be read withholds nothing.
	 */
	AC_CORE_API std::set<uint32_t> FindWithheldHeritages(const FUiLayoutDat& Page, const FHeritageWords& FindWords);
	/** The same, from the DATs in Directory. */
	AC_CORE_API std::set<uint32_t> ReadWithheldHeritages(const std::filesystem::path& Directory);
}
