#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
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

	inline void AppendFloats(std::vector<uint8_t>& Bytes, std::initializer_list<float> Values)
	{
		for (float Value : Values)
		{
			uint32_t Word = 0;
			std::memcpy(&Word, &Value, sizeof(Word));
			AppendWords(Bytes, {Word});
		}
	}

	// A landblock whose ground grows exactly one tree.
	namespace OneTree
	{
		inline constexpr uint32_t SetupId = 0x020012FD;
		inline constexpr uint32_t SceneId = 0x120002BC;
		inline constexpr uint32_t LandId = 0x0602FFFF;

		inline std::vector<uint8_t> MakeRegion()
		{
			std::vector<uint8_t> Region;
			AppendWords(Region, {0x13000000, 1, 3, 0});
			Region.resize(16 + 32);
			AppendFloats(Region, {22.0f, 24.0f});
			Region.resize(16 + 32 + 256 * 4);
			Region.resize(Region.size() + 9 * 4); // GameTime scalars, empty name and lists.
			AppendWords(Region, {2, 1, 0, 1, SceneId, 5});
			Region.resize(Region.size() + 4 * 12); // Four terrain types with no scenes.
			AppendWords(Region, {0, 0, 7, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, 0});
			return Region;
		}

		inline std::vector<uint8_t> MakeScene(float MinSlope)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, {SceneId, 1, SetupId});
			AppendFloats(Bytes, {-11.22f, -10.5f, 0, 1, 0, 0, 0, 0.3f, 22.5f, 6.48f, 0.7f, 3, 360, MinSlope, 1});
			AppendWords(Bytes, {0, 0, 0});
			return Bytes;
		}

		inline std::vector<uint8_t> MakeLand()
		{
			constexpr size_t SceneVertex = 9 * 6 + 7;
			std::vector<uint8_t> Land;
			AppendWords(Land, {LandId, 0});
			Land.resize(252);
			Land[8 + 2 * SceneVertex] = 0x10;
			Land[9 + 2 * SceneVertex] = 0x30;
			for (size_t X = 0; X < 9; ++X)
			{
				for (size_t Y = 7; Y < 9; ++Y)
				{
					Land[8 + 2 * 81 + 9 * X + Y] = 1;
				}
			}
			return Land;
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
