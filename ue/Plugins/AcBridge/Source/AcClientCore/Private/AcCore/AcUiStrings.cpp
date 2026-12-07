#include "AcCore/AcUiStrings.h"

#include "AcDatReader.h"
#include <string_view>
#include <utility>

namespace AcCore
{
	static constexpr uint8_t MaximumBucketIndex = 22;

	uint32_t HashUiStringToken(std::string_view Token)
	{
		uint32_t Hash = 0;
		for (const char Character : Token)
		{
			// Each byte is added sign-extended.
			Hash = (Hash << 4) + static_cast<uint32_t>(static_cast<int32_t>(static_cast<signed char>(Character)));
			if (Hash & 0xF0000000u)
			{
				Hash = (((Hash & 0xF0000000u) >> 24) ^ Hash) & 0x0FFFFFFFu;
			}
		}
		return Hash == 0xFFFFFFFFu ? 0xFFFFFFFEu : Hash;
	}

	static size_t ReadHashCount(FDatReader& Reader, size_t MinimumEntrySize)
	{
		if (Reader.U8() > MaximumBucketIndex)
		{
			Reader.Count(0xFFFFFFFFu, 1);
			return 0;
		}
		return Reader.Count(Reader.PackedCount(), MinimumEntrySize);
	}

	static std::u16string ReadWideString(FDatReader& Reader)
	{
		const size_t Units = Reader.Count(Reader.PackedCount(), 2);
		std::u16string Text;
		Text.reserve(Units);
		for (size_t Index = 0; Index < Units && Reader.IsValid(); ++Index)
		{
			Text.push_back(static_cast<char16_t>(Reader.U16()));
		}
		return Text;
	}

	bool FUiStringTable::Decode(const uint8_t* Bytes, size_t Size, FUiStringTable& OutTable)
	{
		OutTable = {};
		FDatReader Reader(Bytes, Size);
		FUiStringTable Table;
		Table.Id = Reader.U32();
		Reader.U32(); // Version.
		const size_t Count = ReadHashCount(Reader, 13);
		for (size_t Index = 0; Index < Count && Reader.IsValid(); ++Index)
		{
			FUiStringRow Row;
			Row.Id = Reader.U32();
			Row.RedirectTable = Reader.U32();
			const size_t Pieces = Reader.Count(1);
			for (size_t Piece = 0; Piece < Pieces && Reader.IsValid(); ++Piece)
			{
				Row.Pieces.push_back(ReadWideString(Reader));
			}
			const size_t Variables = Reader.Count(4);
			for (size_t Variable = 0; Variable < Variables && Reader.IsValid(); ++Variable)
			{
				Row.Variables.push_back(Reader.U32());
			}
			const uint8_t HasNames = Reader.U8();
			if (HasNames > 1)
			{
				return false;
			}
			if (HasNames)
			{
				const size_t Names = Reader.Count(1);
				for (size_t Name = 0; Name < Names && Reader.IsValid(); ++Name)
				{
					ReadWideString(Reader);
				}
			}
			if (!Table.Rows.emplace(Row.Id, std::move(Row)).second)
			{
				return false;
			}
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutTable = std::move(Table);
		return true;
	}

	const FUiStringRow* FUiStringTable::FindRow(uint32_t RowId) const
	{
		const auto Found = Rows.find(RowId);
		return Found == Rows.end() ? nullptr : &Found->second;
	}

	static void AppendCountChoices(std::u16string& Composed, std::u16string_view Piece, bool bSingular)
	{
		constexpr std::u16string_view Separator = u"[1]|";
		if (Piece.find(u'{') == std::u16string_view::npos)
		{
			Composed += Piece;
			return;
		}
		for (size_t Index = 0; Index < Piece.size(); ++Index)
		{
			if (Piece[Index] == u'\\' && Index + 1 < Piece.size())
			{
				Composed += Piece.substr(Index, 2);
				++Index;
				continue;
			}
			if (Piece[Index] == u'{')
			{
				const size_t End = Piece.find_first_of(u"{}", Index + 1);
				if (End != std::u16string_view::npos && Piece[End] == u'}')
				{
					const std::u16string_view Choice = Piece.substr(Index + 1, End - Index - 1);
					const size_t Split = Choice.find(Separator);
					if (Split != std::u16string_view::npos && Choice.find(u'\\') == std::u16string_view::npos)
					{
						Composed += bSingular ? Choice.substr(0, Split) : Choice.substr(Split + Separator.size());
						Index = End;
						continue;
					}
				}
			}
			Composed.push_back(Piece[Index]);
		}
	}

	std::u16string RenderUiString(const FUiStringRow& Row, const std::map<uint32_t, std::u16string>& Values)
	{
		std::u16string Composed;
		bool bSingular = false;
		for (size_t Index = 0; Index < Row.Pieces.size(); ++Index)
		{
			AppendCountChoices(Composed, Row.Pieces[Index], bSingular);
			bSingular = false;
			if (Index < Row.Variables.size())
			{
				const auto Value = Values.find(Row.Variables[Index]);
				if (Value != Values.end())
				{
					Composed += Value->second;
					bSingular = Value->second == u"1";
				}
			}
		}
		// Retail's render trims excess spaces unless the row asks to keep them (StringTableMetaLanguage_RenderString,
		// re/wire/ui-strings.md): leading spaces and tabs go, and each run keeps only its first character, so an empty
		// value between two spaces leaves one (#7400).
		// The marker is a meta-language directive and draws nothing.
		constexpr std::u16string_view KeepSpaces = u"{{keepspaces}}";
		bool bKeepSpaces = false;
		for (size_t Found = Composed.find(KeepSpaces); Found != std::u16string::npos; Found = Composed.find(KeepSpaces, Found))
		{
			Composed.erase(Found, KeepSpaces.size());
			bKeepSpaces = true;
		}
		if (!bKeepSpaces)
		{
			std::u16string Trimmed;
			bool bInRun = true;
			for (const char16_t Unit : Composed)
			{
				const bool bSpace = Unit == u' ' || Unit == u'\t';
				if (!bSpace || !bInRun)
				{
					Trimmed.push_back(Unit);
				}
				bInRun = bSpace;
			}
			Composed = std::move(Trimmed);
		}
		// The meta-letter cut at the first unescaped '['. Text rows also use an escaped newline.
		std::u16string Text;
		for (size_t Index = 0; Index < Composed.size(); ++Index)
		{
			const char16_t Unit = Composed[Index];
			if (Unit == u'\\' && Index + 1 < Composed.size())
			{
				const char16_t Escaped = Composed[++Index];
				Text.push_back(Escaped == u'n' ? u'\n' : Escaped);
			}
			else if (Unit == u'[')
			{
				break;
			}
			else
			{
				Text.push_back(Unit);
			}
		}
		return Text;
	}

	bool FUiEnumIdMap::Decode(const uint8_t* Bytes, size_t Size, FUiEnumIdMap& OutMap)
	{
		OutMap = {};
		FDatReader Reader(Bytes, Size);
		FUiEnumIdMap Map;
		Reader.U32(); // Object id.
		for (unsigned Half = 0; Half < 2 && Reader.IsValid(); ++Half)
		{
			const size_t Ids = ReadHashCount(Reader, 8);
			for (size_t Index = 0; Index < Ids && Reader.IsValid(); ++Index)
			{
				const uint32_t Enum = Reader.U32();
				const uint32_t Id = Reader.U32();
				// The client half comes first; the internal half only names server-side enums.
				if (Half == 0)
				{
					Map.Ids[Enum] = Id;
				}
			}
			const size_t Names = ReadHashCount(Reader, 5);
			for (size_t Index = 0; Index < Names && Reader.IsValid(); ++Index)
			{
				Reader.U32();
				Reader.Skip(Reader.Count(Reader.PackedCount(), 1));
			}
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutMap = std::move(Map);
		return true;
	}

	uint32_t FUiEnumIdMap::FindId(uint32_t Enum) const
	{
		const auto Found = Ids.find(Enum);
		return Found == Ids.end() ? 0 : Found->second;
	}
}
