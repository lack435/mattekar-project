#include "AcCore/AcServerRecords.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcDatInflate.h"
#include "AcDatOverlayFile.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <set>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace AcCore
{
	// Beside the overlay files. The set file names the complete set and how long each overlay file was then; a
	// server's own login patches only ever append after that. Before an install appends, the same file says so and
	// holds the lengths to cut back to. It is rewritten in place: a power cut can lose a new file's name, and an old
	// set file without its warning would pass off a half install as complete. Missing, empty or torn it names no set,
	// and the next install compares every record with its manifest. The download file keeps fetched records, in the
	// overlay's own format.
	static constexpr const char* SetFileName = "server-records";
	static constexpr const char* DownloadFileName = "server-records.download";
	static constexpr const char* SetFileMagic = "MKSR1";
	static constexpr uint32_t FirstBookkeepingId = 0xFFFF0000u;
	static constexpr std::array<EDatOverlayFile, DatOverlayFileCount> OverlayFiles = {
		EDatOverlayFile::Portal, EDatOverlayFile::Cell, EDatOverlayFile::Language};

	namespace
	{
		struct FSetState
		{
			/** An install has begun to append; Installed is the set before it, with a digest of zeros for none. */
			bool bInstalling = false;
			FInstalledServerRecords Installed;
			std::array<uint64_t, DatOverlayFileCount> Lengths{};
		};

		/** One line to append to an overlay file. */
		struct FAppend
		{
			EDatOverlayRecordKind Kind = EDatOverlayRecordKind::Purged;
			uint32_t Id = 0;
			uint32_t Iteration = 0;
			/** The manifest's record to copy from the download; none for a purge, an iteration or RetailBytes. */
			const FServerRecord* Record = nullptr;
			uint64_t DownloadOffset = 0;
			std::vector<uint8_t> RetailBytes;
		};
	}

	static size_t ToIndex(EDatOverlayFile File)
	{
		return static_cast<size_t>(File);
	}

	static std::string ToHex(const FSha256Digest& Digest)
	{
		static constexpr char Digits[] = "0123456789abcdef";
		std::string Text;
		for (const uint8_t Byte : Digest)
		{
			Text.push_back(Digits[Byte >> 4u]);
			Text.push_back(Digits[Byte & 15u]);
		}
		return Text;
	}

	static bool FromHex(const std::string& Text, FSha256Digest& OutDigest)
	{
		if (Text.size() != OutDigest.size() * 2 || Text.find_first_not_of("0123456789abcdef") != std::string::npos)
		{
			return false;
		}
		const auto Digit = [](char Character)
		{
			return static_cast<uint8_t>(Character <= '9' ? Character - '0' : Character - 'a' + 10);
		};
		for (size_t Index = 0; Index < OutDigest.size(); ++Index)
		{
			OutDigest[Index] = static_cast<uint8_t>((Digit(Text[Index * 2]) << 4u) | Digit(Text[Index * 2 + 1]));
		}
		return true;
	}

	static bool ReadState(const std::filesystem::path& Path, FSetState& OutState)
	{
		std::ifstream Input(Path, std::ios::binary);
		std::string Magic;
		std::string Phase;
		std::string Digest;
		if (!(Input >> Magic >> Phase >> Digest >> OutState.Installed.InstalledAt) || Magic != SetFileMagic ||
			(Phase != "complete" && Phase != "installing") || !FromHex(Digest, OutState.Installed.ManifestDigest))
		{
			return false;
		}
		OutState.bInstalling = Phase == "installing";
		for (uint64_t& Length : OutState.Lengths)
		{
			if (!(Input >> Length))
			{
				return false;
			}
		}
		// The closing word tells a whole file from one that was cut inside the last number.
		std::string End;
		return (Input >> End) && End == "end";
	}

	// Wait until the disk holds a file's contents, so that what is written next cannot outlive them in a power cut.
	static bool FlushToDisk(const std::filesystem::path& Path)
	{
#ifdef _WIN32
		int File = -1;
		if (_wsopen_s(&File, Path.c_str(), _O_RDWR | _O_BINARY, _SH_DENYNO, _S_IREAD | _S_IWRITE) != 0)
		{
			return false;
		}
		const bool bFlushed = _commit(File) == 0;
		_close(File);
#else
		const int File = open(Path.c_str(), O_RDWR);
		if (File < 0)
		{
			return false;
		}
		const bool bFlushed = fsync(File) == 0;
		close(File);
#endif
		return bFlushed;
	}

	static bool WriteState(const std::filesystem::path& Path, const FSetState& State)
	{
		{
			std::ofstream Output(Path, std::ios::binary | std::ios::trunc);
			Output << SetFileMagic << "\n" << (State.bInstalling ? "installing" : "complete") << "\n"
				<< ToHex(State.Installed.ManifestDigest) << "\n" << State.Installed.InstalledAt << "\n";
			for (const uint64_t Length : State.Lengths)
			{
				Output << Length << "\n";
			}
			Output << "end\n";
			Output.close();
			if (!Output)
			{
				return false;
			}
		}
		return FlushToDisk(Path);
	}

	// Cut the overlay back to what it was before an install that did not get to its end. False while it could not.
	static bool UndoInterruptedInstall(const std::filesystem::path& Directory)
	{
		FSetState State;
		if (!ReadState(Directory / SetFileName, State) || !State.bInstalling)
		{
			return true;
		}
		if (GetActiveDatOverlayDirectory() == Directory)
		{
			return false;
		}
		for (const EDatOverlayFile File : OverlayFiles)
		{
			const std::filesystem::path Path = Directory / GetDatOverlayFileName(File);
			std::error_code Error;
			const uint64_t Size = std::filesystem::exists(Path, Error) ? std::filesystem::file_size(Path, Error) : 0;
			if (!Error && Size > State.Lengths[ToIndex(File)])
			{
				std::filesystem::resize_file(Path, State.Lengths[ToIndex(File)], Error);
				if (!Error && !FlushToDisk(Path))
				{
					return false;
				}
			}
			if (Error)
			{
				return false;
			}
		}
		if (State.Installed.ManifestDigest == FSha256Digest{})
		{
			std::error_code Error;
			std::filesystem::remove(Directory / SetFileName, Error);
			return !Error;
		}
		State.bInstalling = false;
		return WriteState(Directory / SetFileName, State);
	}

	bool ReadInstalledServerRecords(const std::filesystem::path& Directory, FInstalledServerRecords& OutInstalled)
	{
		OutInstalled = {};
		FSetState State;
		if (!UndoInterruptedInstall(Directory) || !ReadState(Directory / SetFileName, State))
		{
			return false;
		}
		for (const EDatOverlayFile File : OverlayFiles)
		{
			std::error_code Error;
			const uint64_t Size = std::filesystem::file_size(Directory / GetDatOverlayFileName(File), Error);
			if (Error || Size < State.Lengths[ToIndex(File)])
			{
				return false;
			}
		}
		OutInstalled = State.Installed;
		return true;
	}

	static bool ReadPayload(std::ifstream& Input, const FDatOverlayRecord& Record, std::vector<uint8_t>& OutBytes)
	{
		OutBytes.clear();
		if (Record.bPurged || Record.Size > MaximumServerRecordBytes)
		{
			return false;
		}
		std::vector<uint8_t> Stored(Record.Size);
		Input.clear();
		Input.seekg(static_cast<std::streamoff>(Record.PayloadOffset));
		if (!Input.read(reinterpret_cast<char*>(Stored.data()), static_cast<std::streamsize>(Stored.size())))
		{
			return false;
		}
		if (!Record.bCompressed)
		{
			OutBytes = std::move(Stored);
			return true;
		}
		uint32_t Size = 0;
		FByteReader Header(Stored.data(), Stored.size());
		return Header.ReadU32(Size) && Size <= MaximumServerRecordBytes && InflateDatRecord(Stored, OutBytes);
	}

	static bool IsListedRecord(const FServerRecord& Record, const std::vector<uint8_t>& Bytes)
	{
		if (Bytes.size() != Record.Size)
		{
			return false;
		}
		const std::array<uint8_t, ServerRecordHeaderSize> Header = {0, 0,
			static_cast<uint8_t>(Record.Version), static_cast<uint8_t>(Record.Version >> 8u),
			static_cast<uint8_t>(Record.Iteration), static_cast<uint8_t>(Record.Iteration >> 8u),
			static_cast<uint8_t>(Record.Iteration >> 16u), static_cast<uint8_t>(Record.Iteration >> 24u)};
		FSha256 Hash;
		Hash.Update(Header.data(), Header.size());
		Hash.Update(Bytes.data(), Bytes.size());
		return Hash.Finish() == Record.Digest;
	}

	static bool HoldsListedRecord(std::ifstream& Input, const FDatOverlayFileContents& Contents, const FServerRecord& Record)
	{
		const auto Found = Contents.Records.find(Record.Id);
		std::vector<uint8_t> Bytes;
		return Found != Contents.Records.end() && Found->second.Iteration == Record.Iteration &&
			ReadPayload(Input, Found->second, Bytes) && IsListedRecord(Record, Bytes);
	}

	static bool OpenInstalledDats(const std::filesystem::path& DatDirectory,
		std::array<FDatContainer, DatOverlayFileCount>& OutDats, std::string& OutError)
	{
		for (const EDatOverlayFile File : OverlayFiles)
		{
			if (!OutDats[ToIndex(File)].OpenInstalled(DatDirectory / GetDatOverlayDatName(File)))
			{
				OutError = std::string("cannot read ") + GetDatOverlayDatName(File);
				return false;
			}
		}
		return true;
	}

	// The DAT of an id the manifest states none for. The DATs share one id space: landblock 0100's rooms and the
	// models 0100xxxx have the same ids. An id the player's DATs know keeps its place, the portal's first.
	static EDatOverlayFile FindFile(uint32_t Id, const std::array<FDatContainer, DatOverlayFileCount>& Dats,
		const std::unordered_set<uint32_t>& ListedIds)
	{
		const uint32_t Low = Id & 0xFFFFu;
		if (Low >= 0xFFFEu)
		{
			return EDatOverlayFile::Cell;
		}
		for (const EDatOverlayFile File : {EDatOverlayFile::Portal, EDatOverlayFile::Language, EDatOverlayFile::Cell})
		{
			if (Dats[ToIndex(File)].FindEntry(Id))
			{
				return File;
			}
		}
		const uint32_t Type = Id >> 24u;
		const bool bLanguage = Type == 0x21u || Type == 0x23u || Type == 0x41u;
		if (!bLanguage && (Type == 0 || (Type > 0x40u && Type != 0x78u)))
		{
			return EDatOverlayFile::Cell;
		}
		// A new record under a portal type is still a room when its landblock has rooms: they start at 0100 and
		// need the block's own FFFE record. Portal ids leave the landblock's second byte 0 almost always, and
		// the blocks that end in 00 are open sea.
		const uint32_t BlockInfo = Id | 0xFFFFu;
		const bool bBlockHasRooms = Dats[ToIndex(EDatOverlayFile::Cell)].FindEntry(BlockInfo - 1u) || ListedIds.count(BlockInfo - 1u);
		if (Low >= 0x0100u && (Id & 0x00FF0000u) && bBlockHasRooms)
		{
			return EDatOverlayFile::Cell;
		}
		return bLanguage ? EDatOverlayFile::Language : EDatOverlayFile::Portal;
	}

	bool FServerRecordInstall::OpenDownload(std::string& OutError)
	{
		FDatOverlayFileContents Download;
		const std::filesystem::path Path = Directory / DownloadFileName;
		if (!LoadDatOverlayFile(Path, Download))
		{
			OutError = "cannot write " + std::string(DownloadFileName);
			return false;
		}
		size_t Listed = 0;
		{
			std::ifstream Input(Path, std::ios::binary);
			for (size_t Index = 0; Index < Manifest.Records.size(); ++Index)
			{
				const FServerRecord& Record = Manifest.Records[Index];
				if (!HoldsListedRecord(Input, Download, Record))
				{
					continue;
				}
				++Listed;
				if (Planned[Index].Source == ESource::Missing)
				{
					Planned[Index].Source = ESource::Download;
					Planned[Index].DownloadOffset = Download.Records.at(Record.Id).PayloadOffset;
				}
			}
		}
		if (Listed == Download.Records.size())
		{
			DownloadLength = Download.Length;
			return true;
		}
		// The manifest changed after a download that broke off. Starting over keeps the file from growing with every
		// such change; it is rare, and costs at most one full download.
		for (FPlanned& Plan : Planned)
		{
			if (Plan.Source == ESource::Download)
			{
				Plan = {ESource::Missing, Plan.File, 0};
			}
		}
		std::error_code Error;
		std::filesystem::remove(Path, Error);
		if (Error || !LoadDatOverlayFile(Path, Download))
		{
			OutError = "cannot write " + std::string(DownloadFileName);
			return false;
		}
		DownloadLength = Download.Length;
		return true;
	}

	bool FServerRecordInstall::Begin(const FServerManifest& InManifest, const std::filesystem::path& InDirectory,
		const std::filesystem::path& InDatDirectory, std::string& OutError)
	{
		OutError.clear();
		Manifest = InManifest;
		Directory = InDirectory;
		DatDirectory = InDatDirectory;
		Planned.assign(Manifest.Records.size(), FPlanned{});
		std::error_code Error;
		std::filesystem::create_directories(Directory, Error);
		if (Error || GetActiveDatOverlayDirectory() == Directory || !UndoInterruptedInstall(Directory))
		{
			OutError = Error ? "cannot create the overlay folder" : "the overlay is in use";
			return false;
		}
		std::array<FDatContainer, DatOverlayFileCount> Dats;
		if (!OpenInstalledDats(DatDirectory, Dats, OutError))
		{
			return false;
		}
		std::unordered_set<uint32_t> ListedIds;
		for (const FServerRecord& Record : Manifest.Records)
		{
			ListedIds.insert(Record.Id);
		}
		for (size_t Index = 0; Index < Manifest.Records.size(); ++Index)
		{
			const FServerRecord& Record = Manifest.Records[Index];
			switch (Record.Dat)
			{
			case EServerRecordDat::Unstated: Planned[Index].File = FindFile(Record.Id, Dats, ListedIds); break;
			case EServerRecordDat::Portal: Planned[Index].File = EDatOverlayFile::Portal; break;
			case EServerRecordDat::Cell: Planned[Index].File = EDatOverlayFile::Cell; break;
			case EServerRecordDat::Language: Planned[Index].File = EDatOverlayFile::Language; break;
			case EServerRecordDat::Unused: Planned[Index].Source = ESource::Unneeded; break;
			}
		}
		for (const EDatOverlayFile File : OverlayFiles)
		{
			FDatOverlayFileContents Contents;
			const std::filesystem::path Path = Directory / GetDatOverlayFileName(File);
			if (!LoadDatOverlayFile(Path, Contents))
			{
				OutError = std::string("cannot write ") + GetDatOverlayFileName(File);
				return false;
			}
			// The server took a version back. An overlay cannot take an applied iteration back, and a server refuses
			// a client that reports one newer than its own: this DAT's part starts over.
			const uint32_t Reported = std::max(FindReleaseIteration(File), ReadInstalledDatIteration(DatDirectory / GetDatOverlayDatName(File)));
			if (!Contents.AppliedIterations.empty() && *Contents.AppliedIterations.rbegin() > Reported)
			{
				std::filesystem::remove(Directory / SetFileName, Error);
				if (!Error)
				{
					std::filesystem::remove(Path, Error);
				}
				if (Error || !LoadDatOverlayFile(Path, Contents))
				{
					OutError = std::string("cannot write ") + GetDatOverlayFileName(File);
					return false;
				}
			}
			std::ifstream Input(Path, std::ios::binary);
			for (size_t Index = 0; Index < Manifest.Records.size(); ++Index)
			{
				FPlanned& Plan = Planned[Index];
				if (Plan.Source == ESource::Missing && Plan.File == File && HoldsListedRecord(Input, Contents, Manifest.Records[Index]))
				{
					Plan.Source = ESource::Overlay;
				}
			}
		}
		return OpenDownload(OutError);
	}

	uint32_t FServerRecordInstall::FindReleaseIteration(EDatOverlayFile File) const
	{
		uint32_t Highest = Manifest.ReleaseIterations[ToIndex(File)];
		for (size_t Index = 0; Index < Manifest.Records.size(); ++Index)
		{
			if (Planned[Index].Source != ESource::Unneeded && Planned[Index].File == File)
			{
				Highest = std::max(Highest, Manifest.Records[Index].Iteration);
			}
		}
		return Highest;
	}

	std::vector<size_t> FServerRecordInstall::GetMissing() const
	{
		std::vector<size_t> Missing;
		for (size_t Index = 0; Index < Planned.size(); ++Index)
		{
			if (Planned[Index].Source == ESource::Missing)
			{
				Missing.push_back(Index);
			}
		}
		return Missing;
	}

	FServerRecordInstall::EReceive FServerRecordInstall::Receive(size_t RecordIndex, const uint8_t* Bytes, size_t Size)
	{
		if (RecordIndex >= Planned.size())
		{
			return EReceive::Mismatch;
		}
		const FServerRecord& Record = Manifest.Records[RecordIndex];
		if (!Bytes || Size != Record.Size + ServerRecordHeaderSize || ComputeSha256(Bytes, Size) != Record.Digest)
		{
			return EReceive::Mismatch;
		}
		// The digest covers the served header, so a server that lists a header its own line contradicts is caught here.
		FByteReader Reader(Bytes, Size);
		uint16_t Flags = 0;
		uint16_t Version = 0;
		uint32_t Iteration = 0;
		Reader.ReadU16(Flags);
		Reader.ReadU16(Version);
		Reader.ReadU32(Iteration);
		if (Flags != 0 || Version != Record.Version || Iteration != Record.Iteration)
		{
			return EReceive::Mismatch;
		}
		FPlanned& Plan = Planned[RecordIndex];
		if (Plan.Source != ESource::Missing)
		{
			return EReceive::Kept;
		}
		const std::array<uint8_t, DatOverlayRecordHeaderSize> Header = EncodeDatOverlayRecordHeader(
			EDatOverlayRecordKind::Stored, Record.Id, Record.Iteration, false, Record.Size);
		const std::filesystem::path Path = Directory / DownloadFileName;
		std::ofstream Output(Path, std::ios::binary | std::ios::app);
		Output.write(reinterpret_cast<const char*>(Header.data()), static_cast<std::streamsize>(Header.size()));
		Output.write(reinterpret_cast<const char*>(Bytes + ServerRecordHeaderSize), static_cast<std::streamsize>(Record.Size));
		Output.close();
		if (!Output)
		{
			std::error_code Ignored;
			std::filesystem::resize_file(Path, DownloadLength, Ignored);
			return EReceive::WriteFailed;
		}
		Plan.Source = ESource::Download;
		Plan.DownloadOffset = DownloadLength + DatOverlayRecordHeaderSize;
		DownloadLength = Plan.DownloadOffset + Record.Size;
		return EReceive::Kept;
	}

	// A deletion that names no DAT takes the id away from every one, as the protocol says of clients and manifests
	// without DAT lines ("takes away both").
	static bool AppliesTo(EServerRecordDat Dat, EDatOverlayFile File)
	{
		return Dat == EServerRecordDat::Unstated ||
			(Dat == EServerRecordDat::Portal && File == EDatOverlayFile::Portal) ||
			(Dat == EServerRecordDat::Cell && File == EDatOverlayFile::Cell) ||
			(Dat == EServerRecordDat::Language && File == EDatOverlayFile::Language);
	}

	// The ids of one DAT that the deletions take away. One look per id and mask, however many deletions there are;
	// the manifest's reader bounds the masks.
	static std::set<uint32_t> FindDeletedIds(const std::vector<FServerDeletion>& Deletions, EDatOverlayFile File,
		const std::vector<uint32_t>& DatIds)
	{
		std::unordered_map<uint32_t, std::unordered_set<uint32_t>> IdsByMask;
		for (const FServerDeletion& Deletion : Deletions)
		{
			if (AppliesTo(Deletion.Dat, File))
			{
				IdsByMask[Deletion.Mask].insert(Deletion.Id & Deletion.Mask);
			}
		}
		std::set<uint32_t> Deleted;
		for (const uint32_t Id : DatIds)
		{
			if (std::any_of(IdsByMask.begin(), IdsByMask.end(),
				[Id](const auto& Entry) { return Entry.second.count(Id & Entry.first) != 0; }))
			{
				Deleted.insert(Deleted.end(), Id);
			}
		}
		return Deleted;
	}

	static bool AppendAll(const std::filesystem::path& Path, const std::filesystem::path& DownloadPath,
		const std::vector<FAppend>& Appends, std::string& OutError)
	{
		std::ifstream Download(DownloadPath, std::ios::binary);
		std::ofstream Output(Path, std::ios::binary | std::ios::app);
		std::vector<uint8_t> Bytes;
		for (const FAppend& Append : Appends)
		{
			Bytes = Append.RetailBytes;
			if (Append.Record)
			{
				FDatOverlayRecord Stored;
				Stored.PayloadOffset = Append.DownloadOffset;
				Stored.Size = Append.Record->Size;
				if (!ReadPayload(Download, Stored, Bytes) || !IsListedRecord(*Append.Record, Bytes))
				{
					OutError = "a downloaded record changed on disk";
					return false;
				}
			}
			const std::array<uint8_t, DatOverlayRecordHeaderSize> Header = EncodeDatOverlayRecordHeader(
				Append.Kind, Append.Id, Append.Iteration, false, static_cast<uint32_t>(Bytes.size()));
			Output.write(reinterpret_cast<const char*>(Header.data()), static_cast<std::streamsize>(Header.size()));
			if (!Bytes.empty())
			{
				Output.write(reinterpret_cast<const char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size()));
			}
		}
		Output.close();
		if (!Output)
		{
			OutError = "cannot write " + Path.filename().string();
			return false;
		}
		return FlushToDisk(Path);
	}

	bool FServerRecordInstall::Finish(std::string& OutError)
	{
		OutError.clear();
		if (Directory.empty() || !GetMissing().empty() || GetActiveDatOverlayDirectory() == Directory)
		{
			OutError = GetMissing().empty() ? "the overlay is in use" : "records are missing";
			return false;
		}
		std::array<FDatContainer, DatOverlayFileCount> Dats;
		if (!OpenInstalledDats(DatDirectory, Dats, OutError))
		{
			return false;
		}
		std::unordered_set<uint32_t> ListedIds;
		for (const FServerRecord& Record : Manifest.Records)
		{
			ListedIds.insert(Record.Id);
		}

		std::array<std::vector<FAppend>, DatOverlayFileCount> Appends;
		FSetState Before;
		Before.bInstalling = true;
		if (!ReadInstalledServerRecords(Directory, Before.Installed))
		{
			Before.Installed = {};
		}
		for (const EDatOverlayFile File : OverlayFiles)
		{
			const size_t FileIndex = ToIndex(File);
			const FDatContainer& Dat = Dats[FileIndex];
			const std::filesystem::path Path = Directory / GetDatOverlayFileName(File);
			FDatOverlayFileContents Contents;
			if (!LoadDatOverlayFile(Path, Contents))
			{
				OutError = std::string("cannot write ") + GetDatOverlayFileName(File);
				return false;
			}
			Before.Lengths[FileIndex] = Contents.Length;
			std::vector<FAppend>& FileAppends = Appends[FileIndex];

			// A listed record wins over any deletion, whatever DAT the deletion names.
			const std::set<uint32_t> Deleted = FindDeletedIds(Manifest.Deletions, File, Dat.GetIds());
			for (const uint32_t Id : Deleted)
			{
				const auto Current = Contents.Records.find(Id);
				if (!ListedIds.count(Id) && (Current == Contents.Records.end() || !Current->second.bPurged))
				{
					FAppend& Append = FileAppends.emplace_back();
					Append.Id = Id;
				}
			}

			std::unordered_set<uint32_t> FileIds;
			for (size_t Index = 0; Index < Manifest.Records.size(); ++Index)
			{
				const FServerRecord& Record = Manifest.Records[Index];
				const FPlanned& Plan = Planned[Index];
				if (Plan.Source == ESource::Unneeded || Plan.File != File)
				{
					continue;
				}
				FileIds.insert(Record.Id);
				if (Plan.Source == ESource::Download)
				{
					FAppend& Append = FileAppends.emplace_back();
					Append.Kind = EDatOverlayRecordKind::Stored;
					Append.Id = Record.Id;
					Append.Iteration = Record.Iteration;
					Append.Record = &Record;
					Append.DownloadOffset = Plan.DownloadOffset;
				}
			}

			// The manifest is the whole truth: what the overlay holds beyond it reads as the player's DAT again. The
			// format has no line for that, so the DAT's own bytes, or a purge where it has none, take the place.
			std::ifstream Input(Path, std::ios::binary);
			for (const auto& [Id, Current] : Contents.Records)
			{
				if (Id >= FirstBookkeepingId || FileIds.count(Id) || (Deleted.count(Id) && !ListedIds.count(Id)))
				{
					continue;
				}
				const FDatEntry* Entry = Dat.FindEntry(Id);
				if (!Entry)
				{
					if (!Current.bPurged)
					{
						FAppend& Append = FileAppends.emplace_back();
						Append.Id = Id;
					}
					continue;
				}
				std::vector<uint8_t> Retail;
				std::vector<uint8_t> Bytes;
				if (!Dat.ReadBytes(Id, Retail))
				{
					OutError = std::string("cannot read a record of ") + GetDatOverlayDatName(File);
					return false;
				}
				if (!ReadPayload(Input, Current, Bytes) || Bytes != Retail)
				{
					FAppend& Append = FileAppends.emplace_back();
					Append.Kind = EDatOverlayRecordKind::Stored;
					Append.Id = Id;
					Append.Iteration = Entry->Iteration;
					Append.RetailBytes = std::move(Retail);
				}
			}

			// Every iteration after the player's own, as a patching server's download leaves it: one alone would
			// show a gap the server then tries to fill.
			const uint32_t Base = ReadInstalledDatIteration(DatDirectory / GetDatOverlayDatName(File));
			const uint32_t Highest = FindReleaseIteration(File);
			for (uint32_t Iteration = Base + 1; Base != 0 && Iteration <= Highest; ++Iteration)
			{
				if (!Contents.AppliedIterations.count(Iteration))
				{
					FAppend& Append = FileAppends.emplace_back();
					Append.Kind = EDatOverlayRecordKind::IterationApplied;
					Append.Iteration = Iteration;
				}
			}
		}

		const std::filesystem::path SetPath = Directory / SetFileName;
		if (!WriteState(SetPath, Before))
		{
			OutError = "cannot write " + std::string(SetFileName);
			UndoInterruptedInstall(Directory);
			return false;
		}
		bool bWritten = true;
		FSetState Set;
		Set.Installed.ManifestDigest = Manifest.Digest;
		Set.Installed.InstalledAt = std::chrono::duration_cast<std::chrono::seconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
		for (const EDatOverlayFile File : OverlayFiles)
		{
			const std::filesystem::path Path = Directory / GetDatOverlayFileName(File);
			bWritten = bWritten && AppendAll(Path, Directory / DownloadFileName, Appends[ToIndex(File)], OutError);
			if (bWritten)
			{
				std::error_code Error;
				Set.Lengths[ToIndex(File)] = std::filesystem::file_size(Path, Error);
				bWritten = !Error;
			}
		}
		if (bWritten && !WriteState(SetPath, Set))
		{
			bWritten = false;
		}
		if (!bWritten)
		{
			if (OutError.empty())
			{
				OutError = "cannot write " + std::string(SetFileName);
			}
			UndoInterruptedInstall(Directory);
			return false;
		}
		std::error_code Error;
		std::filesystem::remove(Directory / DownloadFileName, Error);
		return true;
	}
}
