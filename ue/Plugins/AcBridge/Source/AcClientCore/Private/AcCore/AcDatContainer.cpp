#include "AcCore/AcDatContainer.h"

#include "AcCore/AcByteReader.h"
#include "AcDatInflate.h"
#include <algorithm>
#include <array>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t FreeBlockBit = 0x80000000;
	static constexpr size_t NodeChildCount = 62;
	static constexpr size_t NodeEntryLimit = 61;
	static constexpr size_t NodeSize = NodeChildCount * 4 + 4 + NodeEntryLimit * 24;

	bool FDatContainer::Open(const std::filesystem::path& Path)
	{
		Entries.clear();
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
		uint32_t RootOffset = 0;
		Reader.ReadU32(Magic);
		Reader.ReadU32(StoredBlockSize);
		Reader.ReadBytes(0x18, Unused);
		Reader.ReadU32(RootOffset);
		if (Magic != 0x5442 || StoredBlockSize <= 4)
		{
			return false;
		}
		BlockSize = StoredBlockSize;
		std::unordered_set<uint32_t> Visited;
		if (RootOffset && !LoadDirectory(RootOffset, 0, Visited))
		{
			Entries.clear();
			return false;
		}
		return true;
	}

	const FDatEntry* FDatContainer::FindEntry(uint32_t Id) const
	{
		const auto Entry = Entries.find(Id);
		return Entry == Entries.end() ? nullptr : &Entry->second;
	}

	std::vector<uint32_t> FDatContainer::GetIds() const
	{
		std::vector<uint32_t> Ids;
		Ids.reserve(Entries.size());
		for (const auto& [Id, Entry] : Entries)
		{
			Ids.push_back(Id);
		}
		return Ids;
	}

	bool FDatContainer::ReadBytes(uint32_t Id, std::vector<uint8_t>& OutBytes, size_t MaxBytes) const
	{
		OutBytes.clear();
		const FDatEntry* Entry = FindEntry(Id);
		std::vector<uint8_t> Stored;
		if (!Entry || Entry->Size > MaxBytes || !ReadChain(Entry->Offset, Entry->Size, Stored))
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

	bool FDatContainer::LoadDirectory(uint32_t Offset, unsigned Depth, std::unordered_set<uint32_t>& Visited)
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
			if (Children[0] && Children[Index] && !LoadDirectory(Children[Index], Depth + 1, Visited))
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
			Entries[Id] = Entry;
		}
		return true;
	}
}
