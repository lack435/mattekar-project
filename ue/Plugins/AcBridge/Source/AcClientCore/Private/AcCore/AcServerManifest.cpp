#include "AcCore/AcServerRecords.h"

#include <algorithm>
#include <string_view>
#include <unordered_set>

namespace AcCore
{
	// An iteration set is spelled out one by one in the overlay, so a wild number must not get that far.
	static constexpr uint64_t MaximumIteration = 100000;
	static constexpr uint32_t FirstBookkeepingId = 0xFFFF0000u;
	static constexpr size_t MaximumWorldNameBytes = 64;
	// Each different mask is one look at every id of the player's DATs.
	static constexpr size_t MaximumDeletionMasks = 64;

	static std::vector<std::string_view> SplitWords(std::string_view Line)
	{
		std::vector<std::string_view> Words;
		while (!Line.empty())
		{
			const size_t End = std::min(Line.find(' '), Line.size());
			if (End > 0)
			{
				Words.push_back(Line.substr(0, End));
			}
			Line.remove_prefix(std::min(End + 1, Line.size()));
		}
		return Words;
	}

	static bool ParseHexDigit(char Character, uint8_t& OutValue)
	{
		if (Character >= '0' && Character <= '9')
		{
			OutValue = static_cast<uint8_t>(Character - '0');
			return true;
		}
		const char Lower = static_cast<char>(Character | 0x20);
		if (Lower >= 'a' && Lower <= 'f')
		{
			OutValue = static_cast<uint8_t>(Lower - 'a' + 10);
			return true;
		}
		return false;
	}

	static bool ParseHex32(std::string_view Text, uint32_t& OutValue)
	{
		OutValue = 0;
		if (Text.size() != 8)
		{
			return false;
		}
		for (const char Character : Text)
		{
			uint8_t Digit = 0;
			if (!ParseHexDigit(Character, Digit))
			{
				return false;
			}
			OutValue = (OutValue << 4u) | Digit;
		}
		return true;
	}

	static bool ParseDigest(std::string_view Text, FSha256Digest& OutDigest)
	{
		if (Text.size() != OutDigest.size() * 2)
		{
			return false;
		}
		for (size_t Index = 0; Index < OutDigest.size(); ++Index)
		{
			uint8_t High = 0;
			uint8_t Low = 0;
			if (!ParseHexDigit(Text[Index * 2], High) || !ParseHexDigit(Text[Index * 2 + 1], Low))
			{
				return false;
			}
			OutDigest[Index] = static_cast<uint8_t>((High << 4u) | Low);
		}
		return true;
	}

	static bool ParseNumber(std::string_view Text, uint64_t Maximum, uint64_t& OutValue)
	{
		OutValue = 0;
		if (Text.empty() || Text.size() > 18)
		{
			return false;
		}
		for (const char Character : Text)
		{
			if (Character < '0' || Character > '9')
			{
				return false;
			}
			OutValue = OutValue * 10 + static_cast<uint64_t>(Character - '0');
		}
		return OutValue <= Maximum;
	}

	static EServerRecordDat ParseDat(std::string_view Name)
	{
		return Name == "portal" ? EServerRecordDat::Portal :
			Name == "cell" ? EServerRecordDat::Cell :
			Name == "language" ? EServerRecordDat::Language : EServerRecordDat::Unused;
	}

	static bool ParseRecord(const std::vector<std::string_view>& Words, uint32_t Id, FServerRecord& OutRecord)
	{
		uint64_t Version = 0;
		uint64_t Iteration = 0;
		uint64_t Size = 0;
		if (Words.size() != 5 || !ParseNumber(Words[1], 0xFFFFu, Version) ||
			!ParseNumber(Words[2], MaximumIteration, Iteration) ||
			!ParseNumber(Words[3], MaximumServerRecordBytes, Size) || Size == 0 ||
			!ParseDigest(Words[4], OutRecord.Digest))
		{
			return false;
		}
		OutRecord.Id = Id;
		OutRecord.Version = static_cast<uint16_t>(Version);
		OutRecord.Iteration = static_cast<uint32_t>(Iteration);
		OutRecord.Size = static_cast<uint32_t>(Size);
		return true;
	}

	// RELEASE <portal>-<cell>-<language>
	static void ParseRelease(std::string_view Text, std::array<uint32_t, DatOverlayFileCount>& OutIterations)
	{
		std::array<uint32_t, DatOverlayFileCount> Iterations{};
		for (size_t Index = 0; Index < Iterations.size(); ++Index)
		{
			const bool bLast = Index + 1 == Iterations.size();
			const size_t End = bLast ? Text.size() : Text.find('-');
			uint64_t Value = 0;
			if (End == std::string_view::npos || !ParseNumber(Text.substr(0, End), MaximumIteration, Value))
			{
				return;
			}
			Iterations[Index] = static_cast<uint32_t>(Value);
			Text.remove_prefix(bLast ? End : End + 1);
		}
		OutIterations = Iterations;
	}

	static bool DecodeManifest(std::string_view Text, FServerManifest& Out, std::string& OutError)
	{
		EServerRecordDat Dat = EServerRecordDat::Unstated;
		std::unordered_set<uint32_t> Ids;
		std::unordered_set<uint32_t> Masks;
		uint64_t ServedBytes = 0;
		size_t DeletionLines = 0;
		size_t LineNumber = 0;
		const auto Fail = [&LineNumber, &OutError](const char* Reason)
		{
			OutError = "line " + std::to_string(LineNumber) + ": " + Reason;
			return false;
		};
		while (!Text.empty())
		{
			++LineNumber;
			const size_t Break = Text.find('\n');
			if (Break == std::string_view::npos)
			{
				return Fail("the manifest is cut off");
			}
			std::string_view Line = Text.substr(0, Break);
			Text.remove_prefix(Break + 1);
			if (!Line.empty() && Line.back() == '\r')
			{
				Line.remove_suffix(1);
			}
			if (LineNumber == 1)
			{
				if (Line != "AC-OVERLAY 1")
				{
					return Fail("not a version 1 manifest");
				}
				continue;
			}
			const std::vector<std::string_view> Words = SplitWords(Line);
			if (Words.empty())
			{
				continue;
			}
			uint32_t Id = 0;
			if (ParseHex32(Words[0], Id))
			{
				FServerRecord Record;
				if (!ParseRecord(Words, Id, Record))
				{
					return Fail("a record line that cannot be used");
				}
				if (!Ids.insert(Id).second)
				{
					return Fail("a record listed twice");
				}
				if (Out.Records.size() == MaximumServerRecords)
				{
					return Fail("too many records");
				}
				Record.Dat = Id >= FirstBookkeepingId ? EServerRecordDat::Unused : Dat;
				Record.BundleOffset = ServedBytes;
				ServedBytes += Record.Size + ServerRecordHeaderSize;
				if (ServedBytes > MaximumServerRecordSetBytes)
				{
					return Fail("the records are too large together");
				}
				Out.Records.push_back(Record);
			}
			else if (Words[0] == "END")
			{
				uint64_t Count = 0;
				if (Words.size() != 2 || !ParseNumber(Words[1], MaximumServerRecords, Count) || Count != Out.Records.size())
				{
					return Fail("the record count is wrong");
				}
				if (!Text.empty())
				{
					return Fail("something follows the end");
				}
				Out.bHasBundle = Out.bHasBundle && Out.BundleSize == ServedBytes;
				return true;
			}
			else if (Words[0] == "DAT" && Words.size() == 2)
			{
				Dat = ParseDat(Words[1]);
			}
			else if (Words[0] == "DEL")
			{
				// "A client uses at most 16,384 DEL lines", the protocol says: those after them do nothing on any client.
				if (++DeletionLines > MaximumServerDeletions)
				{
					continue;
				}
				FServerDeletion Deletion;
				Deletion.Dat = Dat;
				uint32_t Mask = 0;
				if (Words.size() < 2 || Words.size() > 3 || !ParseHex32(Words[1], Deletion.Id) ||
					(Words.size() == 3 && !ParseHex32(Words[2], Mask)))
				{
					return Fail("a deletion that cannot be used");
				}
				Deletion.Mask = Mask ? Mask : 0xFFFFFFFFu;
				// Ids from FFFF0000 up describe the DAT files themselves: a deletion that reaches them is ignored.
				const bool bReachesBookkeeping = ((Deletion.Id ^ FirstBookkeepingId) & Deletion.Mask & FirstBookkeepingId) == 0;
				if (!bReachesBookkeeping && Dat != EServerRecordDat::Unused)
				{
					Out.Deletions.push_back(Deletion);
					Masks.insert(Deletion.Mask);
					if (Masks.size() > MaximumDeletionMasks)
					{
						return Fail("too many different deletion masks");
					}
				}
			}
			else if (Words[0] == "ALL" && Words.size() == 3)
			{
				Out.bHasBundle = ParseNumber(Words[1], MaximumServerRecordSetBytes, Out.BundleSize) &&
					ParseDigest(Words[2], Out.BundleDigest);
			}
			else if (Words[0] == "RELEASE" && Words.size() >= 2)
			{
				ParseRelease(Words[1], Out.ReleaseIterations);
			}
			else if (Words[0] == "WORLD" && Line.size() > 6)
			{
				const std::string_view Name = Line.substr(6);
				if (Name.size() <= MaximumWorldNameBytes && std::none_of(Name.begin(), Name.end(),
					[](char Character) { return static_cast<unsigned char>(Character) < 0x20u || Character == 0x7F; }))
				{
					Out.WorldName = Name;
				}
			}
		}
		return Fail("the manifest is cut off");
	}

	bool DecodeServerManifest(const uint8_t* Bytes, size_t Size, FServerManifest& OutManifest, std::string& OutError)
	{
		OutManifest = {};
		OutError.clear();
		if (!Bytes || Size > MaximumServerManifestBytes)
		{
			OutError = Bytes ? "the manifest is too large" : "the manifest is empty";
			return false;
		}
		if (!DecodeManifest(std::string_view(reinterpret_cast<const char*>(Bytes), Size), OutManifest, OutError))
		{
			OutManifest = {};
			return false;
		}
		OutManifest.Digest = ComputeSha256(Bytes, Size);
		return true;
	}
}
