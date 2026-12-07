#include "AcCore/AcRetailRenderPreferences.h"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#ifdef _WIN32
#include <share.h>
#endif

int main(int, char* Arguments[])
{
	const std::filesystem::path Path = std::filesystem::path(Arguments[0]).parent_path() / "render-preferences.ini";
	std::filesystem::remove(Path);
	assert(AcCore::ReadSavedLandscapeDrawRadius(Path) == 8);
	assert(AcCore::PreferStandardObjectTextures(Path, true));

	{
		std::ofstream Output(Path, std::ios::binary);
		Output << "\xEF\xBB\xBF[render]\r\n  LandscapeDrawDistance = vErYlOw \r\n"
			"  EnvironmentTextureDetail = vErYhIgH \r\nLandscapeTextureDetail=VeryLow\r\n"
			"[Other]\r\nLandscapeDrawDistance=Extreme\r\nEnvironmentTextureDetail=Low\r\n";
	}
	assert(AcCore::ReadSavedLandscapeDrawRadius(Path) == 3);
	assert(!AcCore::PreferStandardObjectTextures(Path, true));
	assert(AcCore::PreferStandardObjectTextures(Path, false));

	{
		std::ofstream Output(Path);
		Output << "[Render]\nLandscapeDrawDistance=Unknown\n"
			"EnvironmentTextureDetail=High\nLandscapeTextureDetail=VeryHigh\n";
	}
	assert(AcCore::ReadSavedLandscapeDrawRadius(Path) == 8);
	assert(AcCore::PreferStandardObjectTextures(Path, true));

	// Writing keeps every other line and section, replaces a key in place (the last of duplicates wins on read, so
	// every duplicate takes the value), joins a missing key to the end of its section and appends a missing section.
	{
		std::ofstream Output(Path, std::ios::binary);
		Output << "\xEF\xBB\xBF[Render]\r\nFieldOfView=90.00\r\nfieldofview=80.00\r\nTextureFiltering=Anisotropic\r\n"
			"\r\n[Sound]\r\nSoundVolume=1.00\r\n";
	}
	assert(AcCore::WriteUserPreferences(Path, {{"Render.FieldOfView", "70.00"}, {"Render.MultiPassAlpha", "True"},
		{"Camera.Stiffness", "0.45"}, {"Sound.SoundVolume", "0.50"}}));
	{
		std::ifstream Input(Path, std::ios::binary);
		const std::string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
		assert(Text == "\xEF\xBB\xBF[Render]\r\nFieldOfView=70.00\r\nfieldofview=70.00\r\nTextureFiltering=Anisotropic\r\n"
			"MultiPassAlpha=True\r\n\r\n[Sound]\r\nSoundVolume=0.50\r\n[Camera]\r\nStiffness=0.45\r\n");
	}
	assert(AcCore::ReadUserPreference(Path, "render.fieldofview") == "70.00");
	assert(AcCore::ReadUserPreference(Path, "Camera.Stiffness") == "0.45");
	assert(AcCore::ReadUserPreference(Path, "Camera.AlignToSlope").empty());
	assert(AcCore::ReadUserPreference(Path, "NoSection").empty());
	assert(!AcCore::WriteUserPreferences(Path, {{"NoSection", "1"}}));
	assert(AcCore::FindLandscapeDrawRadius("Extreme") == AcCore::MaxLandscapeDrawRadius);
	assert(AcCore::FindLandscapeDrawRadius("Nearby") == 0);
	std::filesystem::remove(Path);

	// Editing one key changes only its value's bytes: the key's spacing and inline comment, comment lines, unknown keys,
	// mixed line endings, the BOM and a missing final newline all come back byte for byte, and a read leaves the inline
	// comment out. A key added after that last line keeps it unterminated.
	{
		const std::string Before = "\xEF\xBB\xBF; Asheron's Call preferences\r\n[Render]\r\n  FieldOfView = 90.00 ; wide\n"
			"Unknown=keep me\r\n\r\n[Sound]\nSoundVolume=1.00";
		{
			std::ofstream Output(Path, std::ios::binary);
			Output << Before;
		}
		assert(AcCore::WriteUserPreferences(Path, {{"Render.FieldOfView", "70.00"}}));
		{
			std::ifstream Input(Path, std::ios::binary);
			const std::string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
			assert(Text == "\xEF\xBB\xBF; Asheron's Call preferences\r\n[Render]\r\n  FieldOfView = 70.00 ; wide\n"
				"Unknown=keep me\r\n\r\n[Sound]\nSoundVolume=1.00");
		}
		assert(AcCore::ReadUserPreference(Path, "Render.FieldOfView") == "70.00");
		assert(AcCore::ReadUserPreference(Path, "Render.Unknown") == "keep me");

		// Value-span edges: an empty value before its comment keeps the comment apart; a ';' with no space before it is
		// part of the value; an empty value takes the new one.
		{
			std::ofstream Output(Path, std::ios::binary);
			Output << "[Render]\r\nFieldOfView= ;x\r\nTextureFiltering=a;b\r\nMultiPassAlpha=\r\n";
		}
		assert(AcCore::ReadUserPreference(Path, "Render.FieldOfView").empty());
		assert(AcCore::ReadUserPreference(Path, "Render.TextureFiltering") == "a;b");
		assert(AcCore::WriteUserPreferences(Path, {{"Render.FieldOfView", "70.00"}, {"Render.TextureFiltering", "Sharp"},
			{"Render.MultiPassAlpha", "True"}}));
		{
			std::ifstream Input(Path, std::ios::binary);
			const std::string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
			assert(Text == "[Render]\r\nFieldOfView= 70.00 ;x\r\nTextureFiltering=Sharp\r\nMultiPassAlpha=True\r\n");
		}
		assert(AcCore::ReadUserPreference(Path, "Render.FieldOfView") == "70.00");
		{
			std::ofstream Output(Path, std::ios::binary);
			Output << Before;
		}
		assert(AcCore::WriteUserPreferences(Path, {{"Render.FieldOfView", "70.00"}}));
		assert(AcCore::WriteUserPreferences(Path, {{"Sound.MonoAudio", "True"}}));
		{
			std::ifstream Input(Path, std::ios::binary);
			const std::string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
			assert(Text == "\xEF\xBB\xBF; Asheron's Call preferences\r\n[Render]\r\n  FieldOfView = 70.00 ; wide\n"
				"Unknown=keep me\r\n\r\n[Sound]\nSoundVolume=1.00\r\nMonoAudio=True");
		}
	}

	// A file that exists but cannot be read is never replaced: the write is refused before anything is written, and
	// reads come back empty. A path naming a directory cannot be read either.
	{
		const std::string Before = "[Render]\r\nLandscapeDrawDistance=Low\r\n";
		{
			std::ofstream Output(Path, std::ios::binary);
			Output << Before;
		}
		std::filesystem::path Temporary = Path;
		Temporary += ".tmp";
#ifdef _WIN32
		{
			// What a running retail client holding the file open without sharing looks like.
			FILE* Lock = _wfsopen(Path.c_str(), L"rb", _SH_DENYRW);
			assert(Lock);
			const uint32_t LockedRevision = AcCore::GetUserPreferencesRevision();
			assert(!AcCore::WriteUserPreferences(Path, {{"Render.LandscapeDrawDistance", "Extreme"}}));
			assert(AcCore::GetUserPreferencesRevision() == LockedRevision);
			assert(!std::filesystem::exists(Temporary));
			assert(AcCore::ReadUserPreference(Path, "Render.LandscapeDrawDistance").empty());
			fclose(Lock);
		}
		{
			std::ifstream Input(Path, std::ios::binary);
			const std::string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
			assert(Text == Before);
		}
#endif
		std::filesystem::remove(Path);
		std::filesystem::create_directory(Path);
		assert(!AcCore::WriteUserPreferences(Path, {{"Render.LandscapeDrawDistance", "Extreme"}}));
		assert(std::filesystem::is_directory(Path));
		assert(!std::filesystem::exists(Temporary));
		std::filesystem::remove(Path);
	}

	// A missing file is created, and a write moves the revision; a refused one does not.
	const uint32_t Revision = AcCore::GetUserPreferencesRevision();
	assert(!AcCore::WriteUserPreferences(Path, {{"NoSection", "1"}}));
	assert(AcCore::GetUserPreferencesRevision() == Revision);
	assert(AcCore::WriteUserPreferences(Path, {{"Render.LandscapeDrawDistance", "High"}}));
	assert(AcCore::GetUserPreferencesRevision() != Revision);
	assert(AcCore::ReadSavedLandscapeDrawRadius(Path) == 11);
	std::filesystem::remove(Path);
}
