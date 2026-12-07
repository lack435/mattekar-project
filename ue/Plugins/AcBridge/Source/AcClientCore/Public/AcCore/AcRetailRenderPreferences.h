#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AcCore
{
	inline constexpr int32_t MaxLandscapeDrawRadius = 25;
	/** The radius for a missing or unknown Render.LandscapeDrawDistance: retail's default, Medium. */
	inline constexpr int32_t DefaultLandscapeDrawRadius = 8;

	/** A landscape draw distance choice name (Render.LandscapeDrawDistance) to its landblock radius; 0 when unknown. */
	AC_CORE_API int32_t FindLandscapeDrawRadius(std::string_view Choice);
	AC_CORE_API int32_t ReadSavedLandscapeDrawRadius(const std::filesystem::path& Path);
	// Ordinary two-source textures use the high-detail image only at VeryHigh with HiFi available.
	AC_CORE_API bool PreferStandardObjectTextures(const std::filesystem::path& Path, bool bHiFiAvailable);

	/**
	 * Retail's client-local preferences file (UserPreferences.ini, re/wire/ui-options-chat-config.md). A preference's
	 * name is "Section.Key" ("Render.FieldOfView"); its value is the text after '=' in that section, up to an inline
	 * comment (" ; ..."), trimmed, the last line winning. Empty when the file, the section or the key is missing, or the file cannot be read.
	 */
	AC_CORE_API std::string ReadUserPreference(const std::filesystem::path& Path, std::string_view Name);
	/**
	 * Writes each "Section.Key" = value, keeping every other line as it was: an existing key's lines take the value in
	 * place of the old one's bytes only (the key's spelling, spacing and inline comment stay), a
	 * missing key joins the end of its section, a missing section is appended. Every other byte stays: comments, order,
	 * the BOM and each line's own ending (a new line takes the file's usual one, CRLF as retail writes in a new file).
	 * The file is replaced whole, through a temporary beside it. False, with the file untouched, when a name has no
	 * section, the existing file cannot be read whole (locked by a running client, say) or the write failed.
	 */
	AC_CORE_API bool WriteUserPreferences(const std::filesystem::path& Path,
		const std::vector<std::pair<std::string, std::string>>& Values);
	/** Moves on every successful WriteUserPreferences in this process, so a reader caching a value knows to read again. */
	AC_CORE_API uint32_t GetUserPreferencesRevision();
}
