#include "AcCore/AcTransportFragments.h"

#include <cassert>

using AcCore::AppendTransportFragment;
using AcCore::DecodeTransportFragment;
using AcCore::FTransportFragment;
using AcCore::FTransportMessage;
using AcCore::FTransportReassembly;
using AcCore::SplitTransportMessage;

static void CheckFragmentWire()
{
	const std::vector<uint8_t> Wire = {
		0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,  7, 0, 18, 0,  6, 0, 0xFE, 0xCA,  0xAA, 0xBB
	};
	FTransportFragment Fragment;
	size_t Consumed = 0;
	auto WithTrailing = Wire;
	WithTrailing.push_back(0);
	assert(DecodeTransportFragment(WithTrailing.data(), WithTrailing.size(), Fragment, Consumed));
	assert(Consumed == Wire.size() && Fragment.BlobId == 0x8877665544332211ull && Fragment.Count == 7 &&
		Fragment.Index == 6 && Fragment.QueueId == 0xCAFE && Fragment.Bytes == (std::vector<uint8_t>{0xAA, 0xBB}));
	std::vector<uint8_t> Encoded;
	assert(AppendTransportFragment(Fragment, Encoded) && Encoded == Wire);
	for (size_t Length = 0; Length < Wire.size(); ++Length)
	{
		Consumed = 99;
		Fragment.Count = 9;
		assert(!DecodeTransportFragment(Wire.data(), Length, Fragment, Consumed));
		assert(Consumed == 0 && Fragment.Count == 0 && Fragment.Bytes.empty());
	}
	auto Invalid = Wire;
	Invalid[12] = 5;
	assert(!DecodeTransportFragment(Invalid.data(), Invalid.size(), Fragment, Consumed));
	Invalid[12] = 7;
	assert(!DecodeTransportFragment(Invalid.data(), Invalid.size(), Fragment, Consumed));
}

static void CheckReorderAndLoss()
{
	FTransportMessage Message{7, std::vector<uint8_t>(897)};
	for (size_t Index = 0; Index < Message.Bytes.size(); ++Index)
	{
		Message.Bytes[Index] = static_cast<uint8_t>(Index);
	}
	std::vector<FTransportFragment> Fragments;
	assert(SplitTransportMessage(0x1234, Message, Fragments));
	assert(Fragments.size() == 3 && Fragments[0].Bytes.size() == 448 &&
		Fragments[1].Bytes.size() == 448 && Fragments[2].Bytes.size() == 1);
	FTransportReassembly Receiver;
	assert(!Receiver.Accept(Fragments[2], 0));
	assert(!Receiver.Accept(Fragments[0], 0));
	assert(!Receiver.Accept(Fragments[0], 1)); // Duplicate while the middle fragment is still lost.
	auto WrongQueue = Fragments[1];
	++WrongQueue.QueueId;
	assert(!Receiver.Accept(WrongQueue, 1));
	auto Complete = Receiver.Accept(Fragments[1], 2);
	assert(Complete && Complete->QueueId == Message.QueueId && Complete->Bytes == Message.Bytes);

	FTransportFragment TooLarge{0x2345, 0xFFFF, 0, 1, std::vector<uint8_t>(448)};
	assert(!Receiver.Accept(TooLarge, 3));
	Complete = Receiver.Accept({0x2345, 1, 0, 1, {0x5A}}, 3);
	assert(Complete && Complete->Bytes == std::vector<uint8_t>{0x5A});
}

static void CheckEphemeralOrdering()
{
	constexpr uint64_t Older = 0x8100FFFF00000001ull;
	constexpr uint64_t Newer = 0x8100000000000001ull;
	const FTransportFragment OldHead{Older, 2, 0, 1, std::vector<uint8_t>(448)};
	const FTransportFragment OldTail{Older, 2, 1, 1, {0xBB}};
	const FTransportFragment NewWhole{Newer, 1, 0, 2, {0xAA}};

	FTransportReassembly Receiver;
	assert(!Receiver.Accept(OldHead, 1));
	assert(Receiver.NextExpiry() == 6);
	const auto Complete = Receiver.Accept(NewWhole, 2);
	assert(Complete && Complete->QueueId == 2 && Complete->Bytes == NewWhole.Bytes);
	assert(!Receiver.Accept(OldTail, 3));
	assert(!Receiver.Accept(NewWhole, 3));
	Receiver.Expire(7);
	assert(!Receiver.NextExpiry());
	assert(Receiver.Accept(NewWhole, 7));
}

int main()
{
	CheckFragmentWire();
	CheckReorderAndLoss();
	CheckEphemeralOrdering();
}
