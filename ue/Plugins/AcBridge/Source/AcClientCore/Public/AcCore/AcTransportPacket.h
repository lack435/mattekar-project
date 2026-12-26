#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcTransportFragments.h"

#include <array>
#include <optional>

namespace AcCore
{
	constexpr size_t TransportHeaderSize = 20;
	constexpr size_t TransportMaxDatagramSize = 65507; // IPv4 UDP payload limit.
	constexpr uint32_t TransportKeyedChecksum = 0x02;
	constexpr uint32_t TransportHasFragments = 0x04;
	constexpr uint32_t TransportRetransmitted = 0x01;
	constexpr size_t TransportMaxSequenceListSize = 114;

	enum class ETransportOption : uint32_t
	{
		ServerSwitch = 0x00000100,
		Address = 0x00000200,
		AddressControl = 0x00000400,
		Referral = 0x00000800,
		NegativeAck = 0x00001000,
		EmptyAcks = 0x00002000,
		PositiveAck = 0x00004000,
		DisconnectRequest = 0x00008000,
		Logon = 0x00010000,
		ReferredLogon = 0x00020000,
		ConnectRequest = 0x00040000,
		ConnectResponse = 0x00080000,
		NetError = 0x00100000,
		Disconnect = 0x00200000,
		InterServerCommand = 1u << 22,
		TimeSync = 0x01000000,
		EchoRequest = 0x02000000,
		EchoResponse = 0x04000000,
		Flow = 0x08000000,
	};

	struct FTransportHeader
	{
		uint32_t Sequence = 0;
		uint32_t Flags = 0;
		uint32_t Checksum = 0;
		uint16_t SenderId = 0;
		uint16_t Interval = 0;
		uint16_t BodySize = 0;
		uint16_t Iteration = 0;
	};

	struct FTransportOption
	{
		ETransportOption Type = {};
		std::vector<uint8_t> Bytes;
	};

	struct FTransportPacket
	{
		FTransportHeader Header;
		std::vector<FTransportOption> Options;
		std::vector<FTransportFragment> Fragments;
	};

	uint32_t TransportChecksum(const uint8_t* Bytes, size_t Size);
	uint32_t TransportHeaderChecksum(const FTransportHeader& Header);
	bool DecodeTransportHeader(const uint8_t* Data, size_t Size, FTransportHeader& OutHeader);

	// Options and fragments determine their presence bits, body size and checksum.
	// The caller provides the packet's sequence key only for keyed packets.
	AC_CORE_API bool EncodeTransportPacket(const FTransportPacket& Packet, std::optional<uint32_t> Key,
		std::vector<uint8_t>& OutBytes);
	bool DecodeTransportPacket(const uint8_t* Data, size_t Size, std::optional<uint32_t> Key,
		FTransportPacket& OutPacket);

	// The login refusal old GDL servers send instead of NetError. It is no retail option, so the packet codec
	// rejects it; only a caller that has no session yet may accept it.
	enum class EOldLoginRefusal : uint32_t
	{
		BadLogin = 0,
		ServerFull = 5,
	};
	bool DecodeOldLoginRefusal(const uint8_t* Data, size_t Size, EOldLoginRefusal& OutReason);

	class FTransportIsaac final
	{
	public:
		explicit FTransportIsaac(uint32_t Seed);
		uint32_t Next();

	private:
		void Generate();

		std::array<uint32_t, 256> Memory{};
		std::array<uint32_t, 256> Results{};
		uint32_t Accumulator = 0;
		uint32_t LastResult = 0;
		uint32_t Counter = 0;
		size_t Remaining = 0;
	};
}
