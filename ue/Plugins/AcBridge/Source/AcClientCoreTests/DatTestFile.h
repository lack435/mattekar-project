#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <vector>

namespace AcCoreTest
{
	inline constexpr size_t BlockSize = 512;
	inline constexpr size_t DirectorySize = 1716;
	inline constexpr size_t EntryStart = 252;

	inline void PutWord(std::vector<uint8_t>& Bytes, size_t Offset, uint32_t Value)
	{
		for (size_t Byte = 0; Byte < 4; ++Byte)
		{
			Bytes.at(Offset + Byte) = static_cast<uint8_t>(Value >> (8 * Byte));
		}
	}

	inline uint32_t AppendChain(std::vector<uint8_t>& File, const std::vector<uint8_t>& Bytes)
	{
		const uint32_t Start = static_cast<uint32_t>(File.size());
		size_t Read = 0;
		while (Read < Bytes.size())
		{
			const size_t Offset = File.size();
			File.resize(Offset + BlockSize);
			const size_t Take = std::min(BlockSize - 4, Bytes.size() - Read);
			std::copy_n(Bytes.data() + Read, Take, File.data() + Offset + 4);
			Read += Take;
			if (Read < Bytes.size())
			{
				PutWord(File, Offset, static_cast<uint32_t>(File.size()));
			}
		}
		return Start;
	}

	inline void AddEntry(std::vector<uint8_t>& Node, size_t Index, uint32_t Flags, uint32_t Id, uint32_t Offset,
		uint32_t Size)
	{
		const size_t Base = EntryStart + Index * 24;
		PutWord(Node, Base, Flags);
		PutWord(Node, Base + 4, Id);
		PutWord(Node, Base + 8, Offset);
		PutWord(Node, Base + 12, Size);
		PutWord(Node, Base + 16, 42);
		PutWord(Node, Base + 20, 9);
	}

	inline bool WriteFile(const std::filesystem::path& Path, const std::vector<uint8_t>& File)
	{
		std::ofstream Output(Path, std::ios::binary);
		Output.write(reinterpret_cast<const char*>(File.data()), static_cast<std::streamsize>(File.size()));
		Output.close();
		const bool bWritten = static_cast<bool>(Output);
		assert(bWritten);
		return bWritten;
	}

	inline void AppendWords(std::vector<uint8_t>& Bytes, std::initializer_list<uint32_t> Words)
	{
		for (uint32_t Word : Words)
		{
			const size_t Offset = Bytes.size();
			Bytes.resize(Offset + 4);
			PutWord(Bytes, Offset, Word);
		}
	}

	inline bool WriteMovementDat(const std::filesystem::path& Path, const std::map<uint32_t, std::vector<uint8_t>>& Records)
	{
		std::vector<uint8_t> File(BlockSize);
		PutWord(File, 0x140, 0x5442);
		PutWord(File, 0x144, BlockSize);
		std::vector<uint8_t> Directory(DirectorySize);
		PutWord(Directory, 248, static_cast<uint32_t>(Records.size()));
		size_t Index = 0;
		for (const auto& [Id, Record] : Records)
		{
			AddEntry(Directory, Index++, 0, Id, AppendChain(File, Record), static_cast<uint32_t>(Record.size()));
		}
		PutWord(File, 0x160, AppendChain(File, Directory));
		return WriteFile(Path, File);
	}

	inline std::vector<uint8_t> MakeUnposedAnimation(uint32_t Id, uint32_t Frames = 1)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, {Id, 0, 0, Frames});
		Bytes.resize(Bytes.size() + Frames * sizeof(uint32_t));
		return Bytes;
	}
}
