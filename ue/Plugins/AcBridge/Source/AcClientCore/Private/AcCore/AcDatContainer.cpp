#include "AcCore/AcDatContainer.h"

#include "AcCore/AcByteReader.h"
#include "AcDatInflate.h"
#include "AcDatOverlayIndex.h"
#include <algorithm>
#include <array>
#include <iterator>
#include <system_error>
#include <tuple>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t FreeBlockBit = 0x80000000;
	static constexpr size_t NodeChildCount = 62;
	static constexpr size_t NodeEntryLimit = 61;
	static constexpr size_t NodeSize = NodeChildCount * 4 + 4 + NodeEntryLimit * 24;

	namespace
	{
		// The file as it was when it was indexed: a replaced or patched one gets an index of its own.
		using FIndexKey = std::tuple<std::filesystem::path, uint64_t, std::filesystem::file_time_type, uint32_t>;

		struct FIndexRegistry
		{
			std::mutex Mutex;
			std::map<FIndexKey, std::weak_ptr<const std::map<uint32_t, FDatEntry>>> Indexes;
		};
	}

	static FIndexRegistry& GetIndexRegistry()
	{
		static FIndexRegistry Registry;
		return Registry;
	}

	bool FDatContainer::OpenFile(const std::filesystem::path& Path, uint32_t& OutRootOffset)
	{
		Installed.reset();
		OverlayEntries.clear();
		RemovedIds.clear();
		OverlayOffsets.clear();
		OverlayFile = std::ifstream();
		OutRootOffset = 0;
		File = std::ifstream(Path, std::ios::binary | std::ios::ate);
		const std::streamoff End = File.tellg();
		if (End < 0)
		{
			return false;
		}
		FileLength = static_cast<uint64_t>(End);
		std::array<uint8_t, 0x24> FileInfo{};
		if (!ReadAt(0x140, FileInfo.data(), FileInfo.size()))
		{
			return false;
		}
		FByteReader Reader(FileInfo.data(), FileInfo.size());
		uint32_t Magic = 0;
		uint32_t StoredBlockSize = 0;
		const uint8_t* Unused = nullptr;
		Reader.ReadU32(Magic);
		Reader.ReadU32(StoredBlockSize);
		Reader.ReadBytes(0x18, Unused);
		Reader.ReadU32(OutRootOffset);
		if (Magic != 0x5442 || StoredBlockSize <= 4)
		{
			return false;
		}
		BlockSize = StoredBlockSize;
		return true;
	}

	bool FDatContainer::OpenInstalled(const std::filesystem::path& Path)
	{
		uint32_t RootOffset = 0;
		if (!OpenFile(Path, RootOffset))
		{
			return false;
		}
		if (RootOffset)
		{
			Installed = FindOrLoadIndex(Path, RootOffset);
		}
		return !RootOffset || Installed;
	}

	std::shared_ptr<const FDatContainer::FIndex> FDatContainer::FindOrLoadIndex(const std::filesystem::path& Path,
		uint32_t RootOffset) const
	{
		std::error_code PathError;
		std::error_code TimeError;
		const FIndexKey Key{std::filesystem::canonical(Path, PathError), FileLength,
			std::filesystem::last_write_time(Path, TimeError), RootOffset};
		const bool bShareable = !PathError && !TimeError;
		FIndexRegistry& Registry = GetIndexRegistry();
		if (bShareable)
		{
			std::lock_guard<std::mutex> Lock(Registry.Mutex);
			const auto Known = Registry.Indexes.find(Key);
			if (std::shared_ptr<const FIndex> Shared = Known == Registry.Indexes.end() ? nullptr : Known->second.lock())
			{
				return Shared;
			}
		}
		// Read outside the lock: the cell file takes a while, and another thread may want a small one meanwhile.
		std::shared_ptr<FIndex> Loaded = std::make_shared<FIndex>();
		std::unordered_set<uint32_t> Visited;
		if (!LoadDirectory(RootOffset, 0, Visited, *Loaded))
		{
			return nullptr;
		}
		if (!bShareable)
		{
			return Loaded;
		}
		std::lock_guard<std::mutex> Lock(Registry.Mutex);
		for (auto It = Registry.Indexes.begin(); It != Registry.Indexes.end();)
		{
			It = It->second.expired() ? Registry.Indexes.erase(It) : std::next(It);
		}
		std::weak_ptr<const FIndex>& Slot = Registry.Indexes[Key];
		if (std::shared_ptr<const FIndex> Shared = Slot.lock())
		{
			return Shared; // Another thread indexed the same file meanwhile.
		}
		Slot = Loaded;
		return Loaded;
	}

	bool FDatContainer::Open(const std::filesystem::path& Path)
	{
		if (!OpenInstalled(Path))
		{
			return false;
		}
		const std::filesystem::path Overlay = MergeActiveDatOverlay(Path, OverlayEntries, RemovedIds, OverlayOffsets);
		if (!Overlay.empty())
		{
			OverlayFile = std::ifstream(Overlay, std::ios::binary);
			if (!OverlayFile)
			{
				// Without its payloads the overlay's entries cannot be read; the file's own records still can.
				for (const auto& [Id, Offset] : OverlayOffsets)
				{
					OverlayEntries.erase(Id);
					RemovedIds.insert(Id);
				}
				OverlayOffsets.clear();
			}
		}
		return true;
	}

	bool FDatContainer::ReadInstalledRecord(const std::filesystem::path& Path, uint32_t Id,
		std::vector<uint8_t>& OutBytes, size_t MaxBytes)
	{
		OutBytes.clear();
		FDatContainer Dat;
		uint32_t RootOffset = 0;
		FDatEntry Entry{};
		if (!Dat.OpenFile(Path, RootOffset) || !RootOffset || !Dat.SearchDirectory(RootOffset, Id, Entry))
		{
			return false;
		}
		Dat.OverlayEntries[Id] = Entry;
		return Dat.ReadBytes(Id, OutBytes, MaxBytes);
	}

	const FDatEntry* FDatContainer::FindEntry(uint32_t Id) const
	{
		if (const auto Entry = OverlayEntries.find(Id); Entry != OverlayEntries.end())
		{
			return &Entry->second;
		}
		if (!Installed || RemovedIds.count(Id))
		{
			return nullptr;
		}
		const auto Entry = Installed->find(Id);
		return Entry == Installed->end() ? nullptr : &Entry->second;
	}

	std::vector<uint32_t> FDatContainer::GetIds() const
	{
		std::vector<uint32_t> Ids;
		Ids.reserve((Installed ? Installed->size() : 0) + OverlayEntries.size());
		for (const auto& [Id, Entry] : OverlayEntries)
		{
			Ids.push_back(Id);
		}
		if (Installed)
		{
			const auto OverlayEnd = static_cast<std::ptrdiff_t>(Ids.size());
			for (const auto& [Id, Entry] : *Installed)
			{
				if (!RemovedIds.count(Id) && !OverlayEntries.count(Id))
				{
					Ids.push_back(Id);
				}
			}
			std::inplace_merge(Ids.begin(), Ids.begin() + OverlayEnd, Ids.end());
		}
		return Ids;
	}

	bool FDatContainer::ReadBytes(uint32_t Id, std::vector<uint8_t>& OutBytes, size_t MaxBytes) const
	{
		OutBytes.clear();
		const FDatEntry* Entry = FindEntry(Id);
		std::vector<uint8_t> Stored;
		if (!Entry || Entry->Size > MaxBytes || !ReadStored(*Entry, Id, Stored))
		{
			return false;
		}
		if (Entry->bIsCompressed)
		{
			// The inflater grows to the size the record declares: a caller's limit refuses a larger one first.
			uint32_t Declared = 0;
			FByteReader Header(Stored.data(), Stored.size());
			if (!Header.ReadU32(Declared) || Declared > MaxBytes)
			{
				return false;
			}
			return InflateDatRecord(Stored, OutBytes);
		}
		OutBytes = std::move(Stored);
		return true;
	}

	bool FDatContainer::ReadStored(const FDatEntry& Entry, uint32_t Id, std::vector<uint8_t>& OutStored) const
	{
		if (!Entry.bInOverlay)
		{
			return ReadChain(Entry.Offset, Entry.Size, OutStored);
		}
		const auto Offset = OverlayOffsets.find(Id);
		if (Offset == OverlayOffsets.end())
		{
			return false;
		}
		OutStored.resize(Entry.Size);
		return Entry.Size == 0 || ReadOverlayAt(Offset->second, OutStored.data(), OutStored.size());
	}

	bool FDatContainer::ReadAt(uint64_t Offset, uint8_t* OutBytes, size_t Size) const
	{
		if (Offset > FileLength || Size > FileLength - Offset)
		{
			return false;
		}
		std::lock_guard<std::mutex> Lock(FileMutex);
		File.clear();
		File.seekg(static_cast<std::streamoff>(Offset));
		return static_cast<bool>(File.read(reinterpret_cast<char*>(OutBytes), static_cast<std::streamsize>(Size)));
	}

	bool FDatContainer::ReadOverlayAt(uint64_t Offset, uint8_t* OutBytes, size_t Size) const
	{
		// The overlay only grows while it is open (records are appended), so a merged entry stays in place.
		std::lock_guard<std::mutex> Lock(FileMutex);
		OverlayFile.clear();
		OverlayFile.seekg(static_cast<std::streamoff>(Offset));
		return static_cast<bool>(OverlayFile.read(reinterpret_cast<char*>(OutBytes), static_cast<std::streamsize>(Size)));
	}

	bool FDatContainer::ReadChain(uint32_t Offset, size_t Size, std::vector<uint8_t>& OutBytes) const
	{
		if (Size > FileLength)
		{
			return false;
		}
		std::vector<uint8_t> Block;
		std::unordered_set<uint32_t> Visited;
		while (OutBytes.size() < Size)
		{
			const size_t Take = std::min(BlockSize - 4, Size - OutBytes.size());
			if (!Offset || (Offset & FreeBlockBit) || Take + 4 > FileLength ||
				Offset > FileLength - (Take + 4) || !Visited.insert(Offset).second)
			{
				return false;
			}
			Block.resize(Take + 4);
			if (!ReadAt(Offset, Block.data(), Block.size()))
			{
				return false;
			}
			FByteReader Reader(Block.data(), Block.size());
			Reader.ReadU32(Offset);
			OutBytes.insert(OutBytes.end(), Block.data() + 4, Block.data() + Block.size());
		}
		return true;
	}

	bool FDatContainer::LoadDirectory(uint32_t Offset, unsigned Depth, std::unordered_set<uint32_t>& Visited,
		FIndex& OutIndex) const
	{
		std::vector<uint8_t> Node;
		if (Depth > 32 || !Visited.insert(Offset).second || !ReadChain(Offset, NodeSize, Node))
		{
			return false;
		}
		FByteReader Reader(Node.data(), Node.size());
		std::array<uint32_t, NodeChildCount> Children{};
		for (uint32_t& Child : Children)
		{
			Reader.ReadU32(Child);
		}
		uint32_t Count = 0;
		Reader.ReadU32(Count);
		if (Count > NodeEntryLimit)
		{
			return false;
		}
		for (size_t Index = 0; Index <= Count; ++Index)
		{
			// Some DAT editing tools write a leaf with garbage child slots (0xCDCDCDCD, the MSVC debug
			// fill) instead of zero (#7538). Retail only searches the tree, so following such a slot is a
			// failed read there, i.e. a miss; skip one that lies outside the file.
			const bool bChildInFile = static_cast<uint64_t>(Children[Index]) + 4 <= FileLength;
			if (Children[0] && Children[Index] && bChildInFile && 
				!LoadDirectory(Children[Index], Depth + 1, Visited, OutIndex))
			{
				return false;
			}
			if (Index == Count)
			{
				break;
			}
			uint32_t Flags = 0;
			uint32_t Id = 0;
			FDatEntry Entry{};
			Reader.ReadU32(Flags);
			Reader.ReadU32(Id);
			Reader.ReadU32(Entry.Offset);
			Reader.ReadU32(Entry.Size);
			Reader.ReadU32(Entry.Date);
			Reader.ReadU32(Entry.Iteration);
			Entry.bIsCompressed = (Flags & 1) != 0;
			Entry.Version = static_cast<uint16_t>(Flags >> 16);
			OutIndex[Id] = Entry;
		}
		return true;
	}

	bool FDatContainer::SearchDirectory(uint32_t RootOffset, uint32_t Id, FDatEntry& OutEntry) const
	{
		// A directory search (retail BTree_Search): each node's entries ascend by id, and child Index holds the ids
		// below entry Index.
		uint32_t Offset = RootOffset;
		std::unordered_set<uint32_t> Visited;
		for (unsigned Depth = 0; Depth <= 32 && Offset && Visited.insert(Offset).second; ++Depth)
		{
			std::vector<uint8_t> Node;
			if (!ReadChain(Offset, NodeSize, Node))
			{
				return false;
			}
			FByteReader Reader(Node.data(), Node.size());
			std::array<uint32_t, NodeChildCount> Children{};
			for (uint32_t& Child : Children)
			{
				Reader.ReadU32(Child);
			}
			uint32_t Count = 0;
			Reader.ReadU32(Count);
			if (Count > NodeEntryLimit)
			{
				return false;
			}
			size_t Index = 0;
			for (; Index < Count; ++Index)
			{
				uint32_t Flags = 0;
				uint32_t EntryId = 0;
				Reader.ReadU32(Flags);
				Reader.ReadU32(EntryId);
				if (EntryId == Id)
				{
					OutEntry = {};
					Reader.ReadU32(OutEntry.Offset);
					Reader.ReadU32(OutEntry.Size);
					Reader.ReadU32(OutEntry.Date);
					Reader.ReadU32(OutEntry.Iteration);
					OutEntry.bIsCompressed = (Flags & 1) != 0;
					OutEntry.Version = static_cast<uint16_t>(Flags >> 16);
					return true;
				}
				if (EntryId > Id)
				{
					break;
				}
				const uint8_t* Rest = nullptr;
				Reader.ReadBytes(16, Rest);
			}
			const bool bChildInFile = static_cast<uint64_t>(Children[Index]) + 4 <= FileLength;
			Offset = Children[0] && bChildInFile ? Children[Index] : 0u;
		}
		return false;
	}
}
