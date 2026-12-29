#include "AcCore/AcDatOverlay.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcDatInflate.h"
#include "AcDatOverlayFile.h"
#include "AcDatOverlayIndex.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <system_error>

namespace AcCore
{
	// An overlay file is an 8-byte header (magic, version) and then records appended in arrival order: u8 kind,
	// u32 id, u32 iteration, u8 compressed, u32 size and size payload bytes. The last record for an id wins; an
	// applied-iteration record carries no id. A load stops at the first record that does not fit and cuts the file
	// there, so a crash mid-write loses only that record.
	static constexpr uint32_t OverlayMagic = 0x4F444B4Du; // "MKDO"
	static constexpr uint32_t OverlayVersion = 1;
	static constexpr uint64_t OverlayHeaderSize = 8;
	static constexpr size_t RecordHeaderSize = DatOverlayRecordHeaderSize;
	static constexpr uint8_t RecordStored = static_cast<uint8_t>(EDatOverlayRecordKind::Stored);
	static constexpr uint8_t RecordPurged = static_cast<uint8_t>(EDatOverlayRecordKind::Purged);
	static constexpr uint8_t RecordIterationApplied = static_cast<uint8_t>(EDatOverlayRecordKind::IterationApplied);
	static constexpr uint32_t MaximumBaseIterations = 100000;
	static constexpr size_t MaximumWorldRequests = 128;
	static constexpr size_t WorldRequestsPerPump = 16;
	static constexpr size_t MaximumWorldRecordBytes = 4 * 1024 * 1024;
	static constexpr size_t CellOverlayIndex = static_cast<size_t>(EDatOverlayFile::Cell);

	namespace
	{
		enum class EWorldRequestStage : uint8_t { Queued, Sent };

		struct FOverlayFile
		{
			std::filesystem::path Path;
			std::ofstream Writer;
			uint64_t Length = 0;
			bool bWritable = false;
			std::map<uint32_t, FDatOverlayRecord> Records;
			std::set<uint32_t> AppliedIterations;
			// The installed DAT's iteration set, ascending; bHasBase is false when the DAT or its record is missing.
			std::vector<uint32_t> BaseIterations;
			bool bHasBase = false;
		};

		struct FOverlayRegistry
		{
			std::mutex Mutex;
			bool bActive = false;
			std::array<FOverlayFile, DatOverlayFileCount> Files;
			std::array<uint64_t, DatOverlayFileCount> Generation{};
			std::array<uint64_t, DatOverlayFileCount> ActivationGeneration{};
			std::array<std::vector<std::pair<uint64_t, uint32_t>>, DatOverlayFileCount> Changes;
			bool bWorldRequestsEnabled = false;
			std::map<uint32_t, EWorldRequestStage> WorldRequests;
			std::set<uint32_t> FailedWorldRequests;
		};
	}

	static FOverlayRegistry& GetRegistry()
	{
		static FOverlayRegistry Registry;
		return Registry;
	}

	static const char* const OverlayFileNames[DatOverlayFileCount] = {
		"client_portal.ovl", "client_cell_1.ovl", "client_local_English.ovl"};
	static const char* const DatFileNames[DatOverlayFileCount] = {
		"client_portal.dat", "client_cell_1.dat", "client_local_English.dat"};
	// High dword: the DAT file type; low dword: its subset (re/wire/login-messages.md).
	static constexpr uint64_t DatFileStamps[DatOverlayFileCount] = {
		(1ull << 32u) | 0u, (2ull << 32u) | 1u, (3ull << 32u) | 1u};

	static size_t ToIndex(EDatOverlayFile File)
	{
		return static_cast<size_t>(File);
	}

	static std::string ToLower(std::string Text)
	{
		std::transform(Text.begin(), Text.end(), Text.begin(),
			[](char Character) { return static_cast<char>(std::tolower(static_cast<unsigned char>(Character))); });
		return Text;
	}

	static void PutU32(uint8_t* Bytes, uint32_t Value)
	{
		for (size_t Byte = 0; Byte < 4; ++Byte)
		{
			Bytes[Byte] = static_cast<uint8_t>(Value >> (8 * Byte));
		}
	}

	const char* GetDatOverlayFileName(EDatOverlayFile File)
	{
		return ToIndex(File) < DatOverlayFileCount ? OverlayFileNames[ToIndex(File)] : "";
	}

	std::array<uint8_t, DatOverlayRecordHeaderSize> EncodeDatOverlayRecordHeader(EDatOverlayRecordKind Kind, uint32_t Id,
		uint32_t Iteration, bool bCompressed, uint32_t Size)
	{
		std::array<uint8_t, DatOverlayRecordHeaderSize> Header{};
		Header[0] = static_cast<uint8_t>(Kind);
		PutU32(Header.data() + 1, Id);
		PutU32(Header.data() + 5, Iteration);
		Header[9] = static_cast<uint8_t>(bCompressed ? 1u : 0u);
		PutU32(Header.data() + 10, Size);
		return Header;
	}

	static bool WriteOverlayHeader(const std::filesystem::path& Path)
	{
		std::array<uint8_t, OverlayHeaderSize> Header{};
		PutU32(Header.data(), OverlayMagic);
		PutU32(Header.data() + 4, OverlayVersion);
		std::ofstream Output(Path, std::ios::binary | std::ios::trunc);
		Output.write(reinterpret_cast<const char*>(Header.data()), static_cast<std::streamsize>(Header.size()));
		Output.close();
		return static_cast<bool>(Output);
	}

	// Index every whole record, seeking over payloads; returns the end of the last whole record (0 for a missing,
	// empty or foreign file).
	static uint64_t ScanOverlayFile(const std::filesystem::path& Path, FOverlayFile& OutFile)
	{
		std::ifstream Input(Path, std::ios::binary | std::ios::ate);
		const std::streamoff End = Input.tellg();
		if (End < static_cast<std::streamoff>(OverlayHeaderSize))
		{
			return 0;
		}
		const uint64_t Length = static_cast<uint64_t>(End);
		std::array<uint8_t, OverlayHeaderSize> Header{};
		Input.seekg(0);
		if (!Input.read(reinterpret_cast<char*>(Header.data()), static_cast<std::streamsize>(Header.size())))
		{
			return 0;
		}
		FByteReader HeaderReader(Header.data(), Header.size());
		uint32_t Magic = 0;
		uint32_t Version = 0;
		HeaderReader.ReadU32(Magic);
		HeaderReader.ReadU32(Version);
		if (Magic != OverlayMagic || Version != OverlayVersion)
		{
			return 0;
		}
		uint64_t Good = OverlayHeaderSize;
		std::array<uint8_t, RecordHeaderSize> Record{};
		while (Length - Good >= RecordHeaderSize)
		{
			Input.seekg(static_cast<std::streamoff>(Good));
			if (!Input.read(reinterpret_cast<char*>(Record.data()), static_cast<std::streamsize>(Record.size())))
			{
				break;
			}
			FByteReader Reader(Record.data(), Record.size());
			uint8_t Kind = 0;
			uint32_t Id = 0;
			uint32_t Iteration = 0;
			uint8_t Compressed = 0;
			uint32_t Size = 0;
			Reader.ReadU8(Kind);
			Reader.ReadU32(Id);
			Reader.ReadU32(Iteration);
			Reader.ReadU8(Compressed);
			Reader.ReadU32(Size);
			const uint64_t PayloadOffset = Good + RecordHeaderSize;
			const bool bKnownKind = Kind == RecordStored || Kind == RecordPurged || Kind == RecordIterationApplied;
			if (!bKnownKind || Compressed > 1u || (Kind != RecordStored && Size != 0) || Size > Length - PayloadOffset)
			{
				break;
			}
			if (Kind == RecordIterationApplied)
			{
				OutFile.AppliedIterations.insert(Iteration);
			}
			else
			{
				FDatOverlayRecord& Entry = OutFile.Records[Id];
				Entry = {};
				Entry.PayloadOffset = PayloadOffset;
				Entry.Size = Size;
				Entry.Iteration = Iteration;
				Entry.bCompressed = Compressed != 0;
				Entry.bPurged = Kind == RecordPurged;
			}
			Good = PayloadOffset + Size;
		}
		return Good;
	}

	static bool OpenOverlayFile(const std::filesystem::path& Path, FOverlayFile& OutFile)
	{
		OutFile = FOverlayFile{};
		OutFile.Path = Path;
		std::error_code Error;
		const bool bExists = std::filesystem::exists(Path, Error);
		const uint64_t Length = bExists ? std::filesystem::file_size(Path, Error) : 0u;
		if (Error)
		{
			return false;
		}
		uint64_t Good = ScanOverlayFile(Path, OutFile);
		if (Good == 0)
		{
			OutFile.Records.clear();
			OutFile.AppliedIterations.clear();
			if (!WriteOverlayHeader(Path))
			{
				return false;
			}
			Good = OverlayHeaderSize;
		}
		else if (Good < Length)
		{
			std::filesystem::resize_file(Path, Good, Error);
			if (Error)
			{
				return false;
			}
		}
		OutFile.Length = Good;
		OutFile.Writer.open(Path, std::ios::binary | std::ios::app);
		OutFile.bWritable = static_cast<bool>(OutFile.Writer);
		return OutFile.bWritable;
	}

	// Copies the readable, valid prefix of an overlay this account cannot write (an administrator run left
	// it, #9060) into a fresh file under the same name. Record offsets are unchanged, so the patches it held
	// are kept; an unreadable file starts empty and the server patches it again.
	static bool RebuildOverlayFile(const std::filesystem::path& Path)
	{
		FOverlayFile Scanned;
		Scanned.Path = Path;
		const uint64_t Good = ScanOverlayFile(Path, Scanned);
		static uint32_t Counter = 0;
		const std::string Suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
			"." + std::to_string(++Counter);
		std::filesystem::path Temporary = Path;
		Temporary += "." + Suffix + ".tmp";
		bool bCopied = false;
		if (Good == 0)
		{
			bCopied = WriteOverlayHeader(Temporary);
		}
		else
		{
			std::ifstream Input(Path, std::ios::binary);
			std::ofstream Output(Temporary, std::ios::binary | std::ios::trunc);
			std::vector<char> Buffer(64 * 1024);
			uint64_t Remaining = Good;
			while (Input && Output && Remaining > 0)
			{
				const std::streamsize Chunk = static_cast<std::streamsize>(std::min<uint64_t>(Remaining, Buffer.size()));
				if (!Input.read(Buffer.data(), Chunk))
				{
					break;
				}
				Output.write(Buffer.data(), Chunk);
				Remaining -= static_cast<uint64_t>(Chunk);
			}
			Output.flush();
			bCopied = Remaining == 0 && static_cast<bool>(Output);
		}
		std::error_code Error;
		if (bCopied)
		{
			std::filesystem::rename(Temporary, Path, Error);
			if (Error)
			{
				// Replacing the name was refused; move the unwritable file aside, then take its name.
				std::filesystem::path Aside = Path;
				Aside += ".denied." + Suffix;
				std::error_code AsideError;
				std::filesystem::rename(Path, Aside, AsideError);
				Error.clear();
				if (!AsideError)
				{
					std::filesystem::rename(Temporary, Path, Error);
					if (!Error)
					{
						std::filesystem::remove(Aside, AsideError);
					}
					else
					{
						// Another game sharing this install may have created the name meanwhile: put the original
						// back if it can go, and otherwise keep it aside rather than lose the patches it holds.
						std::filesystem::rename(Aside, Path, AsideError);
					}
				}
				else
				{
					Error = AsideError;
				}
			}
		}
		if (!bCopied || Error)
		{
			std::error_code Ignored;
			std::filesystem::remove(Temporary, Ignored);
			return false;
		}
		return true;
	}

	static bool LoadOverlayFile(const std::filesystem::path& Path, FOverlayFile& OutFile)
	{
		if (OpenOverlayFile(Path, OutFile))
		{
			return true;
		}
		OutFile = FOverlayFile{};
		return RebuildOverlayFile(Path) && OpenOverlayFile(Path, OutFile);
	}

	bool LoadDatOverlayFile(const std::filesystem::path& Path, FDatOverlayFileContents& OutContents)
	{
		FOverlayFile File;
		if (!LoadOverlayFile(Path, File))
		{
			OutContents = {};
			return false;
		}
		OutContents.Length = File.Length;
		OutContents.Records = std::move(File.Records);
		OutContents.AppliedIterations = std::move(File.AppliedIterations);
		return true;
	}

	static void LoadBaseIterations(const std::filesystem::path& DatPath, FOverlayFile& InOutFile)
	{
		std::vector<uint8_t> Record;
		std::vector<FDddIterationSpan> Spans;
		if (!FDatContainer::ReadInstalledRecord(DatPath, DatIterationRecordId, Record) ||
			!DecodeDddIterationSet(Record.data(), Record.size(), Spans))
		{
			return;
		}
		// The set's logical count is checked against the reader's maximum, so expanding it stays bounded.
		for (const FDddIterationSpan& Span : Spans)
		{
			for (uint32_t Index = 0; Index < Span.Count && InOutFile.BaseIterations.size() < MaximumBaseIterations; ++Index)
			{
				InOutFile.BaseIterations.push_back(Span.FirstIteration + Index);
			}
		}
		std::sort(InOutFile.BaseIterations.begin(), InOutFile.BaseIterations.end());
		InOutFile.BaseIterations.erase(std::unique(InOutFile.BaseIterations.begin(), InOutFile.BaseIterations.end()),
			InOutFile.BaseIterations.end());
		InOutFile.bHasBase = !InOutFile.BaseIterations.empty();
	}

	static bool AppendRecord(FOverlayRegistry& Registry, EDatOverlayFile Which, uint8_t Kind, uint32_t Id,
		uint32_t Iteration, bool bCompressed, const uint8_t* Bytes, size_t Size)
	{
		const size_t Index = ToIndex(Which);
		if (!Registry.bActive || Index >= DatOverlayFileCount || static_cast<uint64_t>(Size) > 0xFFFFFFFFu || (Size && !Bytes))
		{
			return false;
		}
		FOverlayFile& File = Registry.Files[Index];
		if (!File.bWritable)
		{
			return false;
		}
		const std::array<uint8_t, RecordHeaderSize> Header = EncodeDatOverlayRecordHeader(
			static_cast<EDatOverlayRecordKind>(Kind), Id, Iteration, bCompressed, static_cast<uint32_t>(Size));
		File.Writer.write(reinterpret_cast<const char*>(Header.data()), static_cast<std::streamsize>(Header.size()));
		if (Size)
		{
			File.Writer.write(reinterpret_cast<const char*>(Bytes), static_cast<std::streamsize>(Size));
		}
		File.Writer.flush();
		if (!File.Writer)
		{
			// The file may now end in part of a record; the next load cuts it off. Stop appending after it.
			File.bWritable = false;
			File.Writer.close();
			return false;
		}
		const uint64_t PayloadOffset = File.Length + RecordHeaderSize;
		File.Length = PayloadOffset + Size;
		const uint64_t Generation = ++Registry.Generation[Index];
		if (Kind == RecordIterationApplied)
		{
			File.AppliedIterations.insert(Iteration);
			return true;
		}
		FDatOverlayRecord& Entry = File.Records[Id];
		Entry = {};
		Entry.PayloadOffset = PayloadOffset;
		Entry.Size = static_cast<uint32_t>(Size);
		Entry.Iteration = Iteration;
		Entry.bCompressed = bCompressed;
		Entry.bPurged = Kind == RecordPurged;
		Registry.Changes[Index].emplace_back(Generation, Id);
		return true;
	}

	static std::vector<FDddIterationSpan> MakeEffectiveIterations(const FOverlayFile& File)
	{
		std::vector<uint32_t> Values = File.BaseIterations;
		Values.insert(Values.end(), File.AppliedIterations.begin(), File.AppliedIterations.end());
		std::sort(Values.begin(), Values.end());
		Values.erase(std::unique(Values.begin(), Values.end()), Values.end());
		std::vector<FDddIterationSpan> Spans;
		for (const uint32_t Value : Values)
		{
			if (!Spans.empty() && Spans.back().FirstIteration + Spans.back().Count == Value)
			{
				++Spans.back().Count;
			}
			else
			{
				Spans.push_back({Value, 1u});
			}
		}
		return Spans;
	}

	static void ResetGenerations(FOverlayRegistry& Registry)
	{
		Registry.bWorldRequestsEnabled = false;
		Registry.WorldRequests.clear();
		Registry.FailedWorldRequests.clear();
		for (size_t Index = 0; Index < DatOverlayFileCount; ++Index)
		{
			Registry.ActivationGeneration[Index] = ++Registry.Generation[Index];
			Registry.Changes[Index].clear();
		}
	}

	bool FindDatOverlayFile(uint64_t DatFileStamp, EDatOverlayFile& OutFile)
	{
		for (size_t Index = 0; Index < DatOverlayFileCount; ++Index)
		{
			if (DatFileStamps[Index] == DatFileStamp)
			{
				OutFile = static_cast<EDatOverlayFile>(Index);
				return true;
			}
		}
		return false;
	}

	uint64_t GetDatOverlayFileStamp(EDatOverlayFile File)
	{
		return ToIndex(File) < DatOverlayFileCount ? DatFileStamps[ToIndex(File)] : 0u;
	}

	const char* GetDatOverlayDatName(EDatOverlayFile File)
	{
		return ToIndex(File) < DatOverlayFileCount ? DatFileNames[ToIndex(File)] : "";
	}

	uint32_t ReadInstalledDatIteration(const std::filesystem::path& DatPath)
	{
		std::vector<uint8_t> Record;
		std::vector<FDddIterationSpan> Spans;
		if (!FDatContainer::ReadInstalledRecord(DatPath, DatIterationRecordId, Record) ||
			!DecodeDddIterationSet(Record.data(), Record.size(), Spans))
		{
			return 0;
		}
		uint32_t Highest = 0;
		for (const FDddIterationSpan& Span : Spans)
		{
			if (Span.Count == 0 || Span.FirstIteration > UINT32_MAX - (Span.Count - 1))
			{
				return 0;
			}
			Highest = std::max(Highest, Span.FirstIteration + (Span.Count - 1));
		}
		return Highest;
	}

	std::string MakeDatOverlayServerKey(const std::string& Host, uint16_t Port)
	{
		std::string Key;
		for (const char Character : ToLower(Host))
		{
			const bool bSafe = (Character >= 'a' && Character <= 'z') || (Character >= '0' && Character <= '9') ||
				Character == '.' || Character == '-';
			Key.push_back(bSafe ? Character : '_');
		}
		// A key of dots alone would name the overlay root or its parent.
		if (Key.find_first_not_of('.') == std::string::npos)
		{
			Key = "server" + Key;
		}
		return Key + "_" + std::to_string(Port);
	}

	std::filesystem::path FindDatOverlayDirectory(const std::filesystem::path& Root, const std::string& ServerKey,
		const std::string& BaseSourceKey)
	{
		const bool bSafeKey = !ServerKey.empty() && ServerKey.find_first_not_of('.') != std::string::npos &&
			ServerKey.find_first_of("/\\:") == std::string::npos;
		const bool bSafeSource = BaseSourceKey.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz-") ==
			std::string::npos;
		if (!bSafeKey || !bSafeSource || Root.empty())
		{
			return {};
		}
		return BaseSourceKey.empty() ? Root / ServerKey : Root / ServerKey / "dat-sources" / BaseSourceKey;
	}

	bool ActivateDatOverlay(const std::filesystem::path& Root, const std::string& ServerKey,
		const std::filesystem::path& DatDirectory, const std::string& BaseSourceKey)
	{
		std::array<FOverlayFile, DatOverlayFileCount> Files;
		bool bLoaded = false;
		const std::filesystem::path Directory = FindDatOverlayDirectory(Root, ServerKey, BaseSourceKey);
		if (!Directory.empty())
		{
			std::error_code Error;
			std::filesystem::create_directories(Directory, Error);
			bLoaded = !Error;
			for (size_t Index = 0; bLoaded && Index < DatOverlayFileCount; ++Index)
			{
				bLoaded = LoadOverlayFile(Directory / OverlayFileNames[Index], Files[Index]);
				LoadBaseIterations(DatDirectory / DatFileNames[Index], Files[Index]);
			}
		}
		{
			FOverlayRegistry& Registry = GetRegistry();
			std::lock_guard<std::mutex> Lock(Registry.Mutex);
			Registry.Files = std::move(Files);
			Registry.bActive = bLoaded;
			ResetGenerations(Registry);
		}
		if (bLoaded && BaseSourceKey.empty())
		{
			// Only the cookless export reads the marker; a stale one costs it the overlay, never the session.
			std::ofstream Marker(Root / DatOverlayLastServerFileName, std::ios::binary | std::ios::trunc);
			Marker << ServerKey << "\n";
		}
		return bLoaded;
	}

	void DeactivateDatOverlay()
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		Registry.Files = {};
		Registry.bActive = false;
		ResetGenerations(Registry);
	}

	bool IsDatOverlayActive()
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		return Registry.bActive;
	}

	static EWorldDatRecordType WorldRecordType(uint32_t Id)
	{
		switch (Id & 0xFFFFu)
		{
		case 0xFFFFu: return EWorldDatRecordType::LandBlock;
		case 0xFFFEu: return EWorldDatRecordType::LandBlockInfo;
		default: return EWorldDatRecordType::EnvCell;
		}
	}

	EDatOverlayRecord ReadWorldDatOverlayRecord(uint32_t Id, std::vector<uint8_t>& OutBytes)
	{
		return ReadDatOverlayRecord(EDatOverlayFile::Cell, Id, OutBytes, MaximumWorldRecordBytes);
	}

	EDatOverlayRecord ReadDatOverlayRecord(EDatOverlayFile DatFile, uint32_t Id,
		std::vector<uint8_t>& OutBytes, size_t MaxBytes)
	{
		OutBytes.clear();
		const size_t FileIndex = ToIndex(DatFile);
		if (FileIndex >= DatOverlayFileCount)
		{
			return EDatOverlayRecord::Absent;
		}
		FOverlayRegistry& Registry = GetRegistry();
		std::vector<uint8_t> Stored;
		bool bCompressed = false;
		{
			std::lock_guard<std::mutex> Lock(Registry.Mutex);
			const FOverlayFile& File = Registry.Files[FileIndex];
			const auto Found = File.Records.find(Id);
			if (Found == File.Records.end())
			{
				return EDatOverlayRecord::Absent;
			}
			const FDatOverlayRecord& Record = Found->second;
			if (Record.bPurged)
			{
				return EDatOverlayRecord::Purged;
			}
			if (Record.Size == 0 || Record.Size > MaxBytes)
			{
				return EDatOverlayRecord::Invalid;
			}
			std::ifstream Reader(File.Path, std::ios::binary);
			Stored.resize(Record.Size);
			if (!Reader.seekg(Record.PayloadOffset) ||
				!Reader.read(reinterpret_cast<char*>(Stored.data()), Record.Size))
			{
				return EDatOverlayRecord::Invalid;
			}
			bCompressed = Record.bCompressed;
		}
		if (!bCompressed)
		{
			OutBytes = std::move(Stored);
			return EDatOverlayRecord::Available;
		}
		uint32_t Size = 0;
		FByteReader Header(Stored.data(), Stored.size());
		return Header.ReadU32(Size) && Size <= MaxBytes && InflateDatRecord(Stored, OutBytes)
			? EDatOverlayRecord::Available : EDatOverlayRecord::Invalid;
	}

	std::vector<uint32_t> GetDatOverlayIds(EDatOverlayFile File)
	{
		std::vector<uint32_t> Ids;
		if (ToIndex(File) < DatOverlayFileCount)
		{
			FOverlayRegistry& Registry = GetRegistry();
			std::lock_guard<std::mutex> Lock(Registry.Mutex);
			for (const auto& Record : Registry.Files[ToIndex(File)].Records)
			{
				Ids.push_back(Record.first);
			}
		}
		return Ids;
	}

	std::vector<uint32_t> GetWorldDatOverlayIds(uint32_t Block)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		const auto& Records = Registry.Files[CellOverlayIndex].Records;
		std::vector<uint32_t> Ids;
		for (auto Entry = Records.lower_bound(Block); Entry != Records.end() && (Entry->first & 0xFFFF0000u) == Block; ++Entry)
		{
			Ids.push_back(Entry->first);
		}
		return Ids;
	}

	EWorldDatRequest RequestWorldDatRecord(uint32_t Id)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		if (!Registry.bWorldRequestsEnabled || (Id & 0xFFFFu) < 0x0100u)
		{
			return EWorldDatRequest::Unavailable;
		}
		const auto& Records = Registry.Files[CellOverlayIndex].Records;
		const auto Record = Records.find(Id);
		if (Record != Records.end() && !Record->second.bPurged)
		{
			return EWorldDatRequest::Available;
		}
		if (Registry.FailedWorldRequests.count(Id))
		{
			return EWorldDatRequest::Failed;
		}
		if (Registry.WorldRequests.size() < MaximumWorldRequests)
		{
			Registry.WorldRequests.try_emplace(Id, EWorldRequestStage::Queued);
		}
		return EWorldDatRequest::Pending;
	}

	void EnableWorldDatRequests(bool bEnabled)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		Registry.bWorldRequestsEnabled = bEnabled && Registry.bActive;
		if (!Registry.bWorldRequestsEnabled)
		{
			Registry.WorldRequests.clear();
			Registry.FailedWorldRequests.clear();
		}
	}

	bool AreWorldDatRequestsEnabled()
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		return Registry.bWorldRequestsEnabled;
	}

	EWorldDatRequest GetWorldDatRequest(uint32_t Id)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		if (Registry.WorldRequests.count(Id))
		{
			return EWorldDatRequest::Pending;
		}
		return Registry.FailedWorldRequests.count(Id) ? EWorldDatRequest::Failed : EWorldDatRequest::Unavailable;
	}

	std::vector<FDddWorldRequest> TakeWorldDatRequests()
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		std::vector<FDddWorldRequest> Requests;
		for (auto& [Id, Stage] : Registry.WorldRequests)
		{
			if (Stage == EWorldRequestStage::Queued)
			{
				Stage = EWorldRequestStage::Sent;
				Requests.push_back({WorldRecordType(Id), Id});
				if (Requests.size() == WorldRequestsPerPump)
				{
					break;
				}
			}
		}
		return Requests;
	}

	bool FailWorldDatRequest(uint32_t Type, uint32_t Id)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		const auto Request = Registry.WorldRequests.find(Id);
		if (Type != static_cast<uint32_t>(WorldRecordType(Id)) || Request == Registry.WorldRequests.end() ||
			Request->second != EWorldRequestStage::Sent)
		{
			return false;
		}
		Registry.WorldRequests.erase(Request);
		Registry.FailedWorldRequests.insert(Id);
		++Registry.Generation[CellOverlayIndex]; // Wake dependent loads; no bytes were changed.
		return true;
	}

	bool StoreDatOverlayRecord(EDatOverlayFile File, uint32_t Id, uint32_t Iteration, bool bCompressed,
		const uint8_t* Bytes, size_t Size)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		const bool bStored = AppendRecord(Registry, File, RecordStored, Id, Iteration, bCompressed, Bytes, Size);
		if (bStored && File == EDatOverlayFile::Cell)
		{
			Registry.WorldRequests.erase(Id);
			Registry.FailedWorldRequests.erase(Id);
		}
		return bStored;
	}

	bool PurgeDatOverlayRecord(EDatOverlayFile File, uint32_t Id, uint32_t Iteration)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		return AppendRecord(Registry, File, RecordPurged, Id, Iteration, false, nullptr, 0);
	}

	bool ApplyDatOverlayIteration(EDatOverlayFile File, uint32_t Iteration)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		return AppendRecord(Registry, File, RecordIterationApplied, 0, Iteration, false, nullptr, 0);
	}

	std::vector<FDddIterationSpan> GetEffectiveDatIterations(EDatOverlayFile File)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		if (!Registry.bActive || ToIndex(File) >= DatOverlayFileCount)
		{
			return {};
		}
		return MakeEffectiveIterations(Registry.Files[ToIndex(File)]);
	}

	uint32_t GetEffectiveDatIteration(EDatOverlayFile File)
	{
		const std::vector<FDddIterationSpan> Spans = GetEffectiveDatIterations(File);
		return Spans.empty() ? 0u : Spans.back().FirstIteration + Spans.back().Count - 1u;
	}

	uint64_t GetDatOverlayGeneration(EDatOverlayFile File)
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		return ToIndex(File) < DatOverlayFileCount ? Registry.Generation[ToIndex(File)] : 0u;
	}

	FDatOverlayChanges CollectDatOverlayChanges(EDatOverlayFile File, uint64_t SinceGeneration)
	{
		FDatOverlayChanges Changes;
		const size_t Index = ToIndex(File);
		if (Index >= DatOverlayFileCount)
		{
			return Changes;
		}
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		Changes.Generation = Registry.Generation[Index];
		Changes.bReset = SinceGeneration < Registry.ActivationGeneration[Index];
		if (Changes.bReset)
		{
			return Changes;
		}
		const std::vector<std::pair<uint64_t, uint32_t>>& Log = Registry.Changes[Index];
		for (auto Entry = Log.rbegin(); Entry != Log.rend() && Entry->first > SinceGeneration; ++Entry)
		{
			Changes.Ids.push_back(Entry->second);
		}
		std::sort(Changes.Ids.begin(), Changes.Ids.end());
		Changes.Ids.erase(std::unique(Changes.Ids.begin(), Changes.Ids.end()), Changes.Ids.end());
		return Changes;
	}

	FDddInterrogationResponse MakeDatOverlayInterrogationResponse(uint32_t ClientLanguage)
	{
		FDddInterrogationResponse Response{};
		Response.ClientLanguage = ClientLanguage;
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		if (!Registry.bActive)
		{
			return Response;
		}
		for (size_t Index = 0; Index < DatOverlayFileCount; ++Index)
		{
			// A DAT without its own iteration record is left out: reported empty, it would ask for every iteration.
			if (Registry.Files[Index].bHasBase)
			{
				Response.InstalledIterations.push_back({DatFileStamps[Index], MakeEffectiveIterations(Registry.Files[Index])});
			}
		}
		return Response;
	}

	std::filesystem::path GetActiveDatOverlayDirectory()
	{
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		return Registry.bActive ? Registry.Files.front().Path.parent_path() : std::filesystem::path{};
	}

	std::filesystem::path MergeActiveDatOverlay(const std::filesystem::path& DatPath,
		std::map<uint32_t, FDatEntry>& OutEntries, std::unordered_set<uint32_t>& OutRemovedIds,
		std::unordered_map<uint32_t, uint64_t>& OutOffsets)
	{
		const std::string Name = ToLower(DatPath.filename().string());
		size_t Index = 0;
		while (Index < DatOverlayFileCount && Name != ToLower(DatFileNames[Index]))
		{
			++Index;
		}
		if (Index == DatOverlayFileCount)
		{
			return {};
		}
		FOverlayRegistry& Registry = GetRegistry();
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		if (!Registry.bActive)
		{
			return {};
		}
		const FOverlayFile& File = Registry.Files[Index];
		for (const auto& [Id, Record] : File.Records)
		{
			if (Record.bPurged)
			{
				OutRemovedIds.insert(Id);
				continue;
			}
			FDatEntry& Entry = OutEntries[Id];
			Entry = {};
			Entry.Size = Record.Size;
			Entry.bIsCompressed = Record.bCompressed;
			Entry.Iteration = Record.Iteration;
			Entry.bInOverlay = true;
			OutOffsets[Id] = Record.PayloadOffset;
		}
		return OutOffsets.empty() ? std::filesystem::path{} : File.Path;
	}

	void FDddPatchTracker::Begin(const FDddBegin& Message)
	{
		Pending.clear();
		for (const FDddMissingIteration& Missing : Message.MissingIterations)
		{
			EDatOverlayFile File = EDatOverlayFile::Portal;
			const bool bKept = FindDatOverlayFile(Missing.DatFileStamp, File);
			// Purges go before this offer's downloads, so a record the offer downloads again is the one that stays;
			// one that already arrived at this iteration or later is that download.
			for (size_t Index = 0; bKept && Index < Missing.PurgeIds.size(); ++Index)
			{
				const uint32_t Id = Missing.PurgeIds[Index];
				if (!HasEarlyRecord(Missing.DatFileStamp, Id, Missing.Iteration) &&
					!PurgeDatOverlayRecord(File, Id, Missing.Iteration))
				{
					bFailed = true;
				}
			}
			FPendingIteration& Iteration = Pending.emplace_back();
			Iteration.DatFileStamp = Missing.DatFileStamp;
			Iteration.Iteration = Missing.Iteration;
			for (const uint32_t Id : Missing.DownloadIds)
			{
				if (!HasEarlyRecord(Missing.DatFileStamp, Id, Missing.Iteration))
				{
					Iteration.Ids.insert(Id);
				}
			}
		}
		EarlyRecords.clear();
		bBegun = true;
		ApplyCompletedIterations();
	}

	bool StoreDatDownload(const FDddData& Data)
	{
		EDatOverlayFile File = EDatOverlayFile::Portal;
		// The installed iteration record is the client's own bookkeeping; the overlay keeps the iterations itself.
		return !FindDatOverlayFile(Data.DatFileStamp, File) || Data.DataId == DatIterationRecordId ||
			StoreDatOverlayRecord(File, Data.DataId, Data.Iteration, Data.bCompressed, Data.Contents.data(), Data.Contents.size());
	}

	bool FDddPatchTracker::Receive(const FDddData& Data)
	{
		++ReceivedCount;
		if (!StoreDatDownload(Data))
		{
			bFailed = true;
			return false;
		}
		if (!bBegun)
		{
			const auto [Early, bInserted] = EarlyRecords.try_emplace({Data.DatFileStamp, Data.DataId}, Data.Iteration);
			if (bInserted || Data.Iteration > Early->second)
			{
				Early->second = Data.Iteration;
				return true;
			}
			return false;
		}
		bool bProgress = false;
		for (FPendingIteration& Iteration : Pending)
		{
			if (Iteration.DatFileStamp == Data.DatFileStamp && Iteration.Iteration <= Data.Iteration &&
				Iteration.Ids.erase(Data.DataId) > 0)
			{
				bProgress = true;
			}
		}
		ApplyCompletedIterations();
		return bProgress;
	}

	bool FDddPatchTracker::HasEarlyRecord(uint64_t DatFileStamp, uint32_t Id, uint32_t Iteration) const
	{
		const auto Early = EarlyRecords.find({DatFileStamp, Id});
		return Early != EarlyRecords.end() && Early->second >= Iteration;
	}

	size_t FDddPatchTracker::GetPendingCount() const
	{
		size_t Count = 0;
		for (const FPendingIteration& Iteration : Pending)
		{
			Count += Iteration.Ids.size();
		}
		return Count;
	}

	void FDddPatchTracker::ApplyCompletedIterations()
	{
		for (auto Iteration = Pending.begin(); Iteration != Pending.end();)
		{
			if (!Iteration->Ids.empty())
			{
				++Iteration;
				continue;
			}
			EDatOverlayFile File = EDatOverlayFile::Portal;
			if (FindDatOverlayFile(Iteration->DatFileStamp, File) && !ApplyDatOverlayIteration(File, Iteration->Iteration))
			{
				bFailed = true;
			}
			Iteration = Pending.erase(Iteration);
		}
	}
}
