#include "AcCore/AcTransportPacket.h"

#include "AcCore/AcByteReader.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace AcCore
{
	struct FTransportOptionLayout
	{
		ETransportOption Type;
		size_t FixedSize;
		uint8_t Properties;
	};

	static constexpr uint8_t Disposable = 1;
	static constexpr uint8_t Alone = 2;
	static constexpr uint32_t OptionalFlags = 0xFFFFFF00u;
	static constexpr FTransportOptionLayout OptionLayouts[] = {
		{ETransportOption::ServerSwitch, 8, 0},
		{ETransportOption::Address, 16, Disposable | Alone},
		{ETransportOption::AddressControl, 0, Disposable | Alone},
		{ETransportOption::Referral, 32, Alone},
		{ETransportOption::NegativeAck, 0, Disposable},
		{ETransportOption::EmptyAcks, 0, Disposable},
		{ETransportOption::PositiveAck, 4, Disposable},
		{ETransportOption::DisconnectRequest, 0, Disposable | Alone},
		{ETransportOption::Logon, 0, Disposable | Alone},
		{ETransportOption::ReferredLogon, 8, Disposable | Alone},
		{ETransportOption::ConnectRequest, 32, Disposable | Alone},
		{ETransportOption::ConnectResponse, 8, Disposable | Alone},
		{ETransportOption::NetError, 8, Disposable | Alone},
		{ETransportOption::Disconnect, 8, Alone},
		{ETransportOption::InterServerCommand, 8, Disposable | Alone},
		{ETransportOption::TimeSync, 8, 0},
		{ETransportOption::EchoRequest, 4, 0},
		{ETransportOption::EchoResponse, 8, 0},
		{ETransportOption::Flow, 6, 0},
	};

	static bool ReadOption(FByteReader& Reader, const FTransportOptionLayout& Layout)
	{
		const uint8_t* Ignored = nullptr;
		if (Layout.Type == ETransportOption::NegativeAck || Layout.Type == ETransportOption::EmptyAcks)
		{
			uint32_t Count = 0;
			return Reader.ReadU32(Count) && Count <= TransportMaxSequenceListSize &&
				Reader.ReadBytes(Count * 4, Ignored);
		}
		if (Layout.Type == ETransportOption::Logon)
		{
			uint16_t ShortLength = 0;
			Reader.ReadU16(ShortLength);
			uint32_t Length = ShortLength;
			if (ShortLength == 0xFFFF)
			{
				Reader.ReadU32(Length);
			}
			uint32_t AuthLength = 0;
			return Reader.ReadBytes(Length, Ignored) && Reader.AlignToFour() &&
				Reader.ReadU32(AuthLength) && Reader.ReadBytes(AuthLength, Ignored);
		}
		return Reader.ReadBytes(Layout.FixedSize, Ignored);
	}

	uint32_t TransportChecksum(const uint8_t* Bytes, size_t Size)
	{
		if (!Bytes)
		{
			return 0;
		}
		uint32_t Sum = static_cast<uint32_t>(Size) << 16;
		FByteReader Reader(Bytes, Size);
		while (Reader.GetRemaining() >= 4)
		{
			uint32_t Word = 0;
			Reader.ReadU32(Word);
			Sum += Word;
		}
		for (int32_t Shift = 24; Reader.GetRemaining() != 0; Shift -= 8)
		{
			uint8_t Byte = 0;
			Reader.ReadU8(Byte);
			Sum += static_cast<uint32_t>(Byte) << Shift;
		}
		return Sum;
	}

	static void WriteHeader(const FTransportHeader& Header, uint8_t* Bytes)
	{
		std::memcpy(Bytes, &Header.Sequence, 4);
		std::memcpy(Bytes + 4, &Header.Flags, 4);
		std::memcpy(Bytes + 8, &Header.Checksum, 4);
		std::memcpy(Bytes + 12, &Header.SenderId, 2);
		std::memcpy(Bytes + 14, &Header.Interval, 2);
		std::memcpy(Bytes + 16, &Header.BodySize, 2);
		std::memcpy(Bytes + 18, &Header.Iteration, 2);
	}

	uint32_t TransportHeaderChecksum(const FTransportHeader& Header)
	{
		FTransportHeader Copy = Header;
		Copy.Checksum = 0xBADD70DDu;
		std::array<uint8_t, TransportHeaderSize> Bytes{};
		WriteHeader(Copy, Bytes.data());
		return TransportChecksum(Bytes.data(), Bytes.size());
	}

	bool DecodeTransportHeader(const uint8_t* Data, size_t Size, FTransportHeader& OutHeader)
	{
		OutHeader = {};
		FByteReader Reader(Data, Size);
		FTransportHeader Header;
		Reader.ReadU32(Header.Sequence);
		Reader.ReadU32(Header.Flags);
		Reader.ReadU32(Header.Checksum);
		Reader.ReadU16(Header.SenderId);
		Reader.ReadU16(Header.Interval);
		Reader.ReadU16(Header.BodySize);
		Reader.ReadU16(Header.Iteration);
		if (Reader.HasFailed() || Size > TransportMaxDatagramSize || Header.BodySize != Reader.GetRemaining())
		{
			return false;
		}
		OutHeader = Header;
		return true;
	}

	static bool HasValidFraming(const FTransportHeader& Header, std::optional<uint32_t> Key, bool bRequiresKey,
		uint8_t Properties, size_t OptionCount, size_t FragmentCount)
	{
		const bool bKeyed = (Header.Flags & TransportKeyedChecksum) != 0;
		return bKeyed == bRequiresKey && bKeyed == Key.has_value() && (!bKeyed || Header.Sequence != 0) &&
			(((Header.Flags & TransportHasFragments) != 0) == (FragmentCount != 0)) &&
			(!(Properties & Alone) || OptionCount + FragmentCount == 1);
	}

	bool EncodeTransportPacket(const FTransportPacket& Packet, std::optional<uint32_t> Key,
		std::vector<uint8_t>& OutBytes)
	{
		OutBytes.clear();
		FTransportHeader Header = Packet.Header;
		Header.Flags &= ~(OptionalFlags | TransportHasFragments | TransportKeyedChecksum);
		if (!Packet.Fragments.empty())
		{
			Header.Flags |= TransportHasFragments;
		}
		if (Key)
		{
			Header.Flags |= TransportKeyedChecksum;
		}
		std::vector<uint8_t> Bytes(TransportHeaderSize);
		uint32_t BodySum = 0;
		size_t OptionCount = 0;
		uint8_t Properties = 0;
		bool bRequiresKey = !Packet.Fragments.empty();
		for (const FTransportOptionLayout& Layout : OptionLayouts)
		{
			const auto Option = std::find_if(Packet.Options.begin(), Packet.Options.end(),
				[&Layout](const FTransportOption& Value) { return Value.Type == Layout.Type; });
			if (Option == Packet.Options.end())
			{
				continue;
			}
			FByteReader Reader(Option->Bytes.data(), Option->Bytes.size());
			if (Option->Bytes.size() > TransportMaxDatagramSize - Bytes.size() ||
				!ReadOption(Reader, Layout) || Reader.GetRemaining() != 0)
			{
				return false;
			}
			Header.Flags |= static_cast<uint32_t>(Layout.Type);
			Properties |= Layout.Properties;
			bRequiresKey |= !(Layout.Properties & Disposable);
			++OptionCount;
			BodySum += TransportChecksum(Option->Bytes.data(), Option->Bytes.size());
			Bytes.insert(Bytes.end(), Option->Bytes.begin(), Option->Bytes.end());
		}
		if (OptionCount != Packet.Options.size() ||
			!HasValidFraming(Header, Key, bRequiresKey, Properties, OptionCount, Packet.Fragments.size()))
		{
			return false;
		}
		for (const FTransportFragment& Fragment : Packet.Fragments)
		{
			const size_t Offset = Bytes.size();
			if (TransportMaxDatagramSize - Offset < TransportFragmentHeaderSize ||
				Fragment.Bytes.size() > TransportMaxDatagramSize - Offset - TransportFragmentHeaderSize ||
				!AppendTransportFragment(Fragment, Bytes))
			{
				return false;
			}
			BodySum += TransportChecksum(Bytes.data() + Offset, TransportFragmentHeaderSize);
			BodySum += TransportChecksum(Fragment.Bytes.data(), Fragment.Bytes.size());
		}

		Header.BodySize = static_cast<uint16_t>(Bytes.size() - TransportHeaderSize);
		Header.Checksum = TransportHeaderChecksum(Header) + (BodySum ^ Key.value_or(0));
		WriteHeader(Header, Bytes.data());
		OutBytes = std::move(Bytes);
		return true;
	}

	bool DecodeTransportPacket(const uint8_t* Data, size_t Size, std::optional<uint32_t> Key,
		FTransportPacket& OutPacket)
	{
		OutPacket = {};
		FTransportPacket Packet;
		if (!DecodeTransportHeader(Data, Size, Packet.Header))
		{
			return false;
		}
		uint32_t UnreadFlags = Packet.Header.Flags & OptionalFlags;
		const uint8_t* Body = Data + TransportHeaderSize;
		FByteReader Reader(Body, Packet.Header.BodySize);
		uint32_t BodySum = 0;
		uint8_t Properties = 0;
		bool bRequiresKey = false;
		for (const FTransportOptionLayout& Layout : OptionLayouts)
		{
			const uint32_t Flag = static_cast<uint32_t>(Layout.Type);
			if (!(UnreadFlags & Flag))
			{
				continue;
			}
			const size_t Offset = Reader.GetPosition();
			// Options are aligned relative to their own payload, independently of the datagram.
			FByteReader OptionReader(Body + Offset, Reader.GetRemaining());
			if (!ReadOption(OptionReader, Layout))
			{
				return false;
			}
			const uint8_t* Bytes = nullptr;
			const size_t Length = OptionReader.GetPosition();
			Reader.ReadBytes(Length, Bytes);
			Packet.Options.push_back({Layout.Type, {Bytes, Bytes + Length}});
			BodySum += TransportChecksum(Bytes, Length);
			Properties |= Layout.Properties;
			bRequiresKey |= !(Layout.Properties & Disposable);
			UnreadFlags &= ~Flag;
		}
		if (UnreadFlags || (Reader.GetRemaining() && !(Packet.Header.Flags & TransportHasFragments)))
		{
			return false;
		}
		while (Reader.GetRemaining() != 0)
		{
			const uint8_t* Bytes = Body + Reader.GetPosition();
			FTransportFragment Fragment;
			size_t Length = 0;
			if (!DecodeTransportFragment(Bytes, Reader.GetRemaining(), Fragment, Length))
			{
				return false;
			}
			Reader.ReadBytes(Length, Bytes);
			BodySum += TransportChecksum(Bytes, TransportFragmentHeaderSize);
			BodySum += TransportChecksum(Bytes + TransportFragmentHeaderSize, Length - TransportFragmentHeaderSize);
			Packet.Fragments.push_back(std::move(Fragment));
			bRequiresKey = true;
		}

		if (!HasValidFraming(Packet.Header, Key, bRequiresKey, Properties, Packet.Options.size(),
			Packet.Fragments.size()) ||
			Packet.Header.Checksum - TransportHeaderChecksum(Packet.Header) != (BodySum ^ Key.value_or(0)))
		{
			return false;
		}
		OutPacket = std::move(Packet);
		return true;
	}

	bool DecodeOldLoginRefusal(const uint8_t* Data, size_t Size, EOldLoginRefusal& OutReason)
	{
		static constexpr uint32_t OldLoginRefusalFlag = 1u << 23;
		FTransportHeader Header;
		if (!DecodeTransportHeader(Data, Size, Header) || Header.Flags != OldLoginRefusalFlag ||
			Header.Sequence != 0 || Header.BodySize != sizeof(uint32_t))
		{
			return false;
		}
		const uint8_t* Body = Data + TransportHeaderSize;
		if (Header.Checksum != TransportHeaderChecksum(Header) + TransportChecksum(Body, Header.BodySize))
		{
			return false;
		}
		uint32_t Reason = 0;
		FByteReader(Body, Header.BodySize).ReadU32(Reason);
		if (Reason != static_cast<uint32_t>(EOldLoginRefusal::BadLogin) &&
			Reason != static_cast<uint32_t>(EOldLoginRefusal::ServerFull))
		{
			return false;
		}
		OutReason = static_cast<EOldLoginRefusal>(Reason);
		return true;
	}

	FTransportIsaac::FTransportIsaac(uint32_t Seed)
		: Accumulator(Seed), LastResult(Seed), Counter(Seed)
	{
		std::array<uint32_t, 8> Mix{};
		Mix.fill(0x9E3779B9u);
		const auto Shuffle = [&Mix]()
		{
			// For each lane, xor with the next lane shifted, then add to two lanes.
			constexpr int32_t Shifts[] = {11, -2, 8, -16, 10, -4, 8, -9};
			for (size_t Lane = 0; Lane < Mix.size(); ++Lane)
			{
				const size_t Next = (Lane + 1) % Mix.size();
				const uint32_t Shifted = Shifts[Lane] > 0 ?
					Mix[Next] << Shifts[Lane] : Mix[Next] >> -Shifts[Lane];
				Mix[Lane] ^= Shifted;
				Mix[(Lane + 3) % Mix.size()] += Mix[Lane];
				Mix[Next] += Mix[(Lane + 2) % Mix.size()];
			}
		};
		for (size_t Round = 0; Round < 4; ++Round)
		{
			Shuffle();
		}
		for (size_t Pass = 0; Pass < 2; ++Pass)
		{
			for (size_t Offset = 0; Offset < Memory.size(); Offset += Mix.size())
			{
				for (size_t Lane = 0; Lane < Mix.size(); ++Lane)
				{
					Mix[Lane] += Memory[Offset + Lane];
				}
				Shuffle();
				std::copy(Mix.begin(), Mix.end(), Memory.data() + Offset);
			}
		}
		Generate();
	}

	void FTransportIsaac::Generate()
	{
		LastResult += ++Counter;
		for (size_t Index = 0; Index < Memory.size(); ++Index)
		{
			const uint32_t OldWord = Memory[Index];
			const uint32_t Shifted[] = {Accumulator << 13, Accumulator >> 6, Accumulator << 2, Accumulator >> 16};
			Accumulator = (Accumulator ^ Shifted[Index % 4]) + Memory[(Index + 128) % Memory.size()];
			const uint32_t NewWord = Memory[(OldWord >> 2) & 255u] + Accumulator + LastResult;
			Memory[Index] = NewWord;
			LastResult = Memory[(NewWord >> 10) & 255u] + OldWord;
			Results[Index] = LastResult;
		}
		Remaining = Results.size();
	}

	uint32_t FTransportIsaac::Next()
	{
		if (Remaining == 0)
		{
			Generate();
		}
		return Results[--Remaining];
	}
}
