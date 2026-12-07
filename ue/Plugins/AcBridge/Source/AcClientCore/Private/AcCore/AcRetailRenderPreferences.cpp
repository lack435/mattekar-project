#include "AcCore/AcRetailRenderPreferences.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <iterator>
#include <system_error>

static constexpr std::string_view Utf8Bom = "\xEF\xBB\xBF";
static std::atomic<uint32_t> UserPreferencesRevision{0};

static std::string_view TrimIniWhitespace(std::string_view Value)
{
	const size_t First = Value.find_first_not_of(" \t\r");
	return First == std::string_view::npos ? std::string_view{} :
		Value.substr(First, Value.find_last_not_of(" \t\r") - First + 1);
}

static bool EqualsIgnoringAsciiCase(std::string_view Left, std::string_view Right)
{
	const auto Lower = [](char Value) { return Value >= 'A' && Value <= 'Z' ? Value + ('a' - 'A') : Value; };
	return std::equal(Left.begin(), Left.end(), Right.begin(), Right.end(),
		[&Lower](char A, char B) { return Lower(A) == Lower(B); });
}

// "Render.FieldOfView" -> "Render", "FieldOfView". False without a section or a key.
static bool SplitPreferenceName(std::string_view Name, std::string_view& OutSection, std::string_view& OutKey)
{
	const size_t Dot = Name.find('.');
	if (Dot == std::string_view::npos || Dot == 0 || Dot + 1 >= Name.size())
	{
		return false;
	}
	OutSection = Name.substr(0, Dot);
	OutKey = Name.substr(Dot + 1);
	return true;
}

namespace
{
	// One line of the file: its text, and its ending as the file has it ("\r\n", "\n", or none on a last line
	// without one).
	struct FIniLine
	{
		std::string Text;
		std::string Ending;
	};

	// The file's lines, the first without its BOM.
	struct FIniLines
	{
		std::vector<FIniLine> Lines;
		bool bHasBom = false;
	};
}

// The file's lines; a missing file reads as none. False when the file exists but cannot be read whole (locked,
// unreadable, not a file), so a writer never replaces a file it could not read.
static bool ReadIniLines(const std::filesystem::path& Path, FIniLines& OutFile)
{
	OutFile = {};
	std::error_code Error;
	const std::filesystem::file_status Status = std::filesystem::status(Path, Error);
	if (Status.type() == std::filesystem::file_type::not_found)
	{
		return true;
	}
	if (Error || Status.type() != std::filesystem::file_type::regular)
	{
		return false;
	}
	const std::uintmax_t Size = std::filesystem::file_size(Path, Error);
	std::ifstream File(Path, std::ios::binary);
	if (Error || !File)
	{
		return false;
	}
	const std::string Text{std::istreambuf_iterator<char>(File), std::istreambuf_iterator<char>()};
	if (File.bad() || Text.size() != Size)
	{
		return false;
	}
	std::string_view Rest = Text;
	if (Rest.substr(0, Utf8Bom.size()) == Utf8Bom)
	{
		OutFile.bHasBom = true;
		Rest.remove_prefix(Utf8Bom.size());
	}
	while (!Rest.empty())
	{
		const size_t End = Rest.find('\n');
		std::string_view Body = Rest.substr(0, End);
		FIniLine& Line = OutFile.Lines.emplace_back();
		if (End != std::string_view::npos)
		{
			const bool bCarriageReturn = !Body.empty() && Body.back() == '\r';
			if (bCarriageReturn)
			{
				Body.remove_suffix(1);
			}
			Line.Ending = bCarriageReturn ? "\r\n" : "\n";
		}
		Line.Text = Body;
		Rest = End == std::string_view::npos ? std::string_view{} : Rest.substr(End + 1);
	}
	return true;
}

// The ending a new line takes: the file's most common one, CRLF (as retail writes) on a tie or an empty file.
static std::string FindDefaultLineEnding(const FIniLines& File)
{
	const ptrdiff_t LineFeeds = std::count_if(File.Lines.begin(), File.Lines.end(),
		[](const FIniLine& Line) { return Line.Ending == "\n"; });
	const ptrdiff_t CarriageReturns = std::count_if(File.Lines.begin(), File.Lines.end(),
		[](const FIniLine& Line) { return Line.Ending == "\r\n"; });
	return LineFeeds > CarriageReturns ? "\n" : "\r\n";
}

// Inserts Text before line Index. A line added after a last line without an ending takes that place instead, so a
// file that ended without a newline still does.
static void InsertIniLine(FIniLines& File, size_t Index, std::string Text, const std::string& DefaultEnding)
{
	FIniLine Line{std::move(Text), DefaultEnding};
	if (Index == File.Lines.size() && !File.Lines.empty() && File.Lines.back().Ending.empty())
	{
		File.Lines.back().Ending = DefaultEnding;
		Line.Ending.clear();
	}
	File.Lines.insert(File.Lines.begin() + static_cast<std::ptrdiff_t>(Index), std::move(Line));
}

// The section a header line opens ("[Render]" -> "Render"); empty for any other line.
static std::string_view FindSectionHeader(std::string_view Line)
{
	const std::string_view Entry = TrimIniWhitespace(Line);
	return Entry.size() >= 2 && Entry.front() == '[' && Entry.back() == ']'
		? TrimIniWhitespace(Entry.substr(1, Entry.size() - 2)) : std::string_view{};
}

// True when Line sets Key, with where its value sits in the line: after '=' and any spaces, up to the end of the line
// or an inline comment (a ';' after a space or tab), trailing spaces left out. A writer replaces only those bytes, so
// the key's spelling, the spacing and the comment stay.
static bool FindKeyValue(std::string_view Line, std::string_view Key, size_t& OutValueStart, size_t& OutValueLength)
{
	const size_t Separator = Line.find('=');
	if (Separator == std::string_view::npos || !EqualsIgnoringAsciiCase(TrimIniWhitespace(Line.substr(0, Separator)), Key))
	{
		return false;
	}
	size_t Start = Line.find_first_not_of(" \t", Separator + 1);
	if (Start == std::string_view::npos)
	{
		Start = Line.size();
	}
	size_t End = Line.size();
	for (size_t Index = Separator + 2; Index < Line.size(); ++Index)
	{
		if (Line[Index] == ';' && (Line[Index - 1] == ' ' || Line[Index - 1] == '\t'))
		{
			End = std::max(Index, Start);
			break;
		}
	}
	while (End > Start && (Line[End - 1] == ' ' || Line[End - 1] == '\t' || Line[End - 1] == '\r'))
	{
		--End;
	}
	OutValueStart = Start;
	OutValueLength = End - Start;
	return true;
}

std::string AcCore::ReadUserPreference(const std::filesystem::path& Path, std::string_view Name)
{
	std::string_view Section;
	std::string_view Key;
	if (!SplitPreferenceName(Name, Section, Key))
	{
		return {};
	}
	FIniLines File;
	if (!ReadIniLines(Path, File))
	{
		return {};
	}
	std::string Value;
	bool bInSection = false;
	for (const FIniLine& IniLine : File.Lines)
	{
		const std::string& Line = IniLine.Text;
		const std::string_view Header = FindSectionHeader(Line);
		if (!Header.empty())
		{
			bInSection = EqualsIgnoringAsciiCase(Header, Section);
			continue;
		}
		size_t ValueStart = 0;
		size_t ValueLength = 0;
		if (bInSection && FindKeyValue(Line, Key, ValueStart, ValueLength))
		{
			Value = Line.substr(ValueStart, ValueLength);
		}
	}
	return Value;
}

bool AcCore::WriteUserPreferences(const std::filesystem::path& Path,
	const std::vector<std::pair<std::string, std::string>>& Values)
{
	FIniLines File;
	if (!ReadIniLines(Path, File))
	{
		return false;
	}
	const std::string DefaultEnding = FindDefaultLineEnding(File);
	for (const auto& [Name, Value] : Values)
	{
		std::string_view Section;
		std::string_view Key;
		if (!SplitPreferenceName(Name, Section, Key))
		{
			return false;
		}
		const std::string Entry = std::string(Key) + "=" + Value;
		bool bInSection = false;
		bool bFoundSection = false;
		bool bFoundKey = false;
		// Where a missing key goes: after the section's last non-blank line.
		size_t InsertAt = 0;
		for (size_t Index = 0; Index < File.Lines.size(); ++Index)
		{
			const std::string_view Header = FindSectionHeader(File.Lines[Index].Text);
			if (!Header.empty())
			{
				bInSection = EqualsIgnoringAsciiCase(Header, Section);
				if (bInSection && !bFoundSection)
				{
					bFoundSection = true;
					InsertAt = Index + 1;
				}
				continue;
			}
			if (!bInSection)
			{
				continue;
			}
			size_t ValueStart = 0;
			size_t ValueLength = 0;
			std::string& Line = File.Lines[Index].Text;
			if (FindKeyValue(Line, Key, ValueStart, ValueLength))
			{
				// An empty value right before its comment ("Key= ;x") has no space left between them: keep one, or
				// the comment would read as part of the new value.
				const size_t After = ValueStart + ValueLength;
				const bool bTouchesComment = After < Line.size() && Line[After] == ';';
				Line.replace(ValueStart, ValueLength, bTouchesComment ? Value + " " : Value);
				bFoundKey = true;
			}
			if (!TrimIniWhitespace(File.Lines[Index].Text).empty())
			{
				InsertAt = Index + 1;
			}
		}
		if (bFoundKey)
		{
			continue;
		}
		if (bFoundSection)
		{
			InsertIniLine(File, InsertAt, Entry, DefaultEnding);
		}
		else
		{
			InsertIniLine(File, File.Lines.size(), "[" + std::string(Section) + "]", DefaultEnding);
			InsertIniLine(File, File.Lines.size(), Entry, DefaultEnding);
		}
	}
	std::error_code Error;
	if (Path.has_parent_path())
	{
		std::filesystem::create_directories(Path.parent_path(), Error);
	}
	std::filesystem::path Temporary = Path;
	Temporary += ".tmp";
	{
		std::ofstream Output(Temporary, std::ios::binary | std::ios::trunc);
		if (!Output)
		{
			return false;
		}
		if (File.bHasBom)
		{
			Output << Utf8Bom;
		}
		for (const FIniLine& Line : File.Lines)
		{
			Output << Line.Text << Line.Ending;
		}
		if (!Output.flush())
		{
			Output.close();
			std::filesystem::remove(Temporary, Error);
			return false;
		}
	}
	std::filesystem::rename(Temporary, Path, Error);
	if (Error)
	{
		std::filesystem::remove(Temporary, Error);
		return false;
	}
	++UserPreferencesRevision;
	return true;
}

uint32_t AcCore::GetUserPreferencesRevision()
{
	return UserPreferencesRevision.load();
}

int32_t AcCore::FindLandscapeDrawRadius(std::string_view Choice)
{
	struct FLandscapeChoice
	{
		std::string_view Name;
		int32_t Radius;
	};
	constexpr FLandscapeChoice Choices[] = {
		{"VeryLow", 3}, {"Low", 5}, {"Medium", 8},
		{"High", 11}, {"VeryHigh", 15}, {"Extreme", MaxLandscapeDrawRadius},
	};
	for (const FLandscapeChoice& Option : Choices)
	{
		if (EqualsIgnoringAsciiCase(Choice, Option.Name))
		{
			return Option.Radius;
		}
	}
	return 0;
}

int32_t AcCore::ReadSavedLandscapeDrawRadius(const std::filesystem::path& Path)
{
	const int32_t Radius = FindLandscapeDrawRadius(ReadUserPreference(Path, "Render.LandscapeDrawDistance"));
	return Radius ? Radius : DefaultLandscapeDrawRadius;
}

bool AcCore::PreferStandardObjectTextures(const std::filesystem::path& Path, bool bHiFiAvailable)
{
	return !bHiFiAvailable || !EqualsIgnoringAsciiCase(ReadUserPreference(Path, "Render.EnvironmentTextureDetail"), "VeryHigh");
}
