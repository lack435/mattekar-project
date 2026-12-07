#include "AcCore/AcTransportPacket.h"

#include <array>
#include <cassert>

using AcCore::DecodeTransportPacket;
using AcCore::EncodeTransportPacket;
using AcCore::ETransportOption;
using AcCore::FTransportHeader;
using AcCore::FTransportIsaac;
using AcCore::FTransportPacket;
using AcCore::TransportChecksum;
using AcCore::TransportHeaderChecksum;

static void CheckChecksum()
{
	constexpr uint8_t Bytes[] = {0xFF, 0x11, 0x22, 0x33, 0x44, 0x88, 0xAA, 0xCC};
	constexpr uint32_t Expected[] = {
		0, 0x11010000, 0x11240000, 0x11253300, 0x44372211, 0xCC382211, 0xCCE32211, 0xCCE4EE11
	};
	for (size_t Length = 0; Length < std::size(Expected); ++Length)
	{
		assert(TransportChecksum(Bytes + 1, Length) == Expected[Length]);
	}
	assert(TransportChecksum(nullptr, 0) == 0);

	const FTransportHeader Header{0x12345678, 0x87654321, 0xABCDEF01, 0x3210, 0x7654, 0xBA98, 0xFEDC};
	assert(TransportHeaderChecksum(Header) == 0xC9BBF71Eu);
}

static void CheckIsaac()
{
	struct FVector
	{
		uint32_t Seed;
		std::array<uint32_t, 9> Words;
	};
	constexpr FVector Vectors[] = {
		{0, {0x182600F3, 0x300B4A8D, 0x301B6622, 0xB08ACD21, 0xD91AA738,
			0xE76DD339, 0x7A68710F, 0x6554ABDA, 0xF650E4C8}},
		{0x12345678, {0xFDD4AFEB, 0x398311D2, 0xC71829A4, 0xB19DF96A, 0xD92733AF,
			0xDF7CA7E9, 0xA608787A, 0x2271E865, 0x4B91D57D}},
		{0xFFFFFFFF, {0x4317C641, 0x1D124727, 0xE877449D, 0x5C326457, 0xBD249809,
			0xFE83B016, 0xE28DC1F7, 0x7B3C165A, 0xCD945EBF}},
	};
	constexpr size_t Indices[] = {0, 1, 2, 3, 254, 255, 256, 257, 511};
	for (const FVector& Vector : Vectors)
	{
		FTransportIsaac Stream(Vector.Seed);
		size_t CheckIndex = 0;
		for (size_t Index = 0; Index < 512; ++Index)
		{
			const uint32_t Word = Stream.Next();
			if (Index == Indices[CheckIndex])
			{
				assert(Word == Vector.Words[CheckIndex++]);
			}
		}
	}
}

static void CheckPacket()
{
	// Positive ACK, six-byte flow record, then an unaligned 19-byte fragment.
	const std::vector<uint8_t> Wire = {
		2, 0, 0, 0,  6, 0x40, 0, 8,  0x0E, 0x4F, 0xDA, 0xB8,  0x12, 0x34, 0x56, 0x78,  29, 0, 0xBC, 0x9A,
		1, 0, 0, 0,  9, 0, 0, 0, 0x34, 0x12,
		1, 2, 3, 4, 5, 6, 7, 8,  1, 0, 19, 0,  0, 0, 9, 0,  0xDE, 0xAD, 0xBE
	};
	constexpr uint32_t Key = 0xFDD4AFEB;
	FTransportPacket Packet;
	assert(DecodeTransportPacket(Wire.data(), Wire.size(), Key, Packet));
	assert(Packet.Header.Sequence == 2 && Packet.Header.Flags == 0x08004006 &&
		Packet.Header.Checksum == 0xB8DA4F0E && Packet.Header.SenderId == 0x3412 &&
		Packet.Header.Interval == 0x7856 && Packet.Header.BodySize == 29 && Packet.Header.Iteration == 0x9ABC);
	assert(TransportHeaderChecksum(Packet.Header) == 0xD603E514);
	assert(Packet.Options.size() == 2 && Packet.Options[0].Type == ETransportOption::PositiveAck &&
		Packet.Options[1].Type == ETransportOption::Flow && Packet.Options[1].Bytes.size() == 6);
	assert(Packet.Fragments.size() == 1 && Packet.Fragments[0].BlobId == 0x0807060504030201ull &&
		Packet.Fragments[0].QueueId == 9 && Packet.Fragments[0].Count == 1 &&
		Packet.Fragments[0].Index == 0 && Packet.Fragments[0].Bytes == (std::vector<uint8_t>{0xDE, 0xAD, 0xBE}));

	std::swap(Packet.Options[0], Packet.Options[1]);
	std::vector<uint8_t> Encoded;
	assert(EncodeTransportPacket(Packet, Key, Encoded) && Encoded == Wire);
	assert(!EncodeTransportPacket(Packet, std::nullopt, Encoded) && Encoded.empty());
	assert(!DecodeTransportPacket(Wire.data(), Wire.size(), Key + 1, Packet) && Packet.Options.empty());
	assert(!DecodeTransportPacket(Wire.data(), Wire.size(), std::nullopt, Packet));

	for (size_t Length = 0; Length < Wire.size(); ++Length)
	{
		Packet.Header.Sequence = 34;
		assert(!DecodeTransportPacket(Wire.data(), Length, Key, Packet) && Packet.Header.Sequence == 0);
	}
	auto Damaged = Wire;
	Damaged.back() ^= 1;
	assert(!DecodeTransportPacket(Damaged.data(), Damaged.size(), Key, Packet));
	Damaged = Wire;
	Damaged[7] |= 0x80;
	assert(!DecodeTransportPacket(Damaged.data(), Damaged.size(), Key, Packet));
	Damaged = Wire;
	Damaged.push_back(0);
	assert(!DecodeTransportPacket(Damaged.data(), Damaged.size(), Key, Packet));
}

static void CheckUnkeyedOptions()
{
	constexpr uint8_t Wire[] = {
		1, 0, 0, 0,  0, 0x10, 0, 0,  0xF1, 0x80, 0xF9, 0xBA,  0, 0, 0, 0,  8, 0, 0, 0,
		1, 0, 0, 0,  10, 0, 0, 0
	};
	FTransportPacket Packet;
	assert(DecodeTransportPacket(Wire, sizeof(Wire), std::nullopt, Packet));
	assert(Packet.Options.size() == 1 && Packet.Options[0].Type == ETransportOption::NegativeAck);
	Packet.Options[0].Bytes[0] = 115;
	std::vector<uint8_t> Bytes;
	assert(!EncodeTransportPacket(Packet, std::nullopt, Bytes));
	Packet.Options[0].Bytes[0] = 1;
	Packet.Options.push_back(Packet.Options[0]);
	assert(!EncodeTransportPacket(Packet, std::nullopt, Bytes));
	Packet.Options.back() = {ETransportOption::ConnectResponse, std::vector<uint8_t>(8)};
	assert(!EncodeTransportPacket(Packet, std::nullopt, Bytes));
}

int main()
{
	CheckChecksum();
	CheckIsaac();
	CheckPacket();
	CheckUnkeyedOptions();
}
