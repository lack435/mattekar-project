#include "AcCore/AcContractTracker.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cstring>
#include <vector>

using AcCore::ContractTrackerTableEventType;
using AcCore::ContractTrackerUpdateEventType;
using AcCore::DecodeContractTrackerTable;
using AcCore::DecodeContractTrackerUpdate;
using AcCore::EInboundDecode;
using AcCore::FContractTracker;
using AcCore::FContractTrackerState;
using AcCore::FContractTrackerTable;
using AcCore::FContractTrackerUpdate;
using AcCore::FInboundMessage;
using AcCore::FShadowState;
using AcCore::GameEventMessageType;

template <typename ValueType>
static void Append(std::vector<uint8_t>& Message, ValueType Value)
{
	const size_t Offset = Message.size();
	Message.resize(Offset + sizeof(Value));
	std::memcpy(Message.data() + Offset, &Value, sizeof(Value));
}

static std::vector<uint8_t> Event(uint32_t Type)
{
	std::vector<uint8_t> Message;
	Append(Message, GameEventMessageType);
	Append(Message, uint32_t{0x50001234});
	Append(Message, uint32_t{17});
	Append(Message, Type);
	return Message;
}

static void AppendTracker(std::vector<uint8_t>& Message, const FContractTracker& Tracker)
{
	Append(Message, Tracker.Version);
	Append(Message, Tracker.ContractId);
	Append(Message, Tracker.Stage);
	Append(Message, Tracker.TimeWhenDone);
	Append(Message, Tracker.TimeWhenRepeats);
}

static std::vector<uint8_t> UpdateMessage(const FContractTracker& Tracker, uint32_t Remove, uint32_t Display)
{
	std::vector<uint8_t> Message = Event(ContractTrackerUpdateEventType);
	AppendTracker(Message, Tracker);
	Append(Message, Remove);
	Append(Message, Display);
	return Message;
}

static void TestTable()
{
	std::vector<uint8_t> Message = Event(ContractTrackerTableEventType);
	Append(Message, uint16_t{2});
	Append(Message, uint16_t{32});
	Append(Message, uint32_t{41});
	AppendTracker(Message, {9, 41, 2, -1.5, 783.25});
	Append(Message, uint32_t{73});
	AppendTracker(Message, {1, 73, 3, 129.25, 1673.5});

	FContractTrackerTable Table;
	for (size_t Size = 0; Size < Message.size(); ++Size)
	{
		assert(DecodeContractTrackerTable(Message.data(), Message.size(), Table));
		assert(!DecodeContractTrackerTable(Message.data(), Size, Table));
		assert(Table.Trackers.empty() && Table.Envelope.EventType == 0 && Table.BucketCount == 0);
	}

	Message.push_back(0xA5);
	assert(DecodeContractTrackerTable(Message.data(), Message.size(), Table));
	assert(Table.Envelope.ObjectId == 0x50001234 && Table.Envelope.Sequence == 17);
	assert(Table.BucketCount == 32 && Table.Trackers.size() == 2);
	const FContractTracker& First = Table.Trackers.at(41);
	assert(First.Version == 9 && First.ContractId == 41 && First.Stage == 2);
	assert(First.TimeWhenDone == -1.5 && First.TimeWhenRepeats == 783.25);
	const FContractTracker& Second = Table.Trackers.at(73);
	assert(Second.Version == 1 && Second.ContractId == 73 && Second.Stage == 3);
	assert(Second.TimeWhenDone == 129.25 && Second.TimeWhenRepeats == 1673.5);

	Message[18] = 0;
	assert(!DecodeContractTrackerTable(Message.data(), Message.size(), Table));
	Message[18] = 32;
	Message[52] = 41;
	assert(!DecodeContractTrackerTable(Message.data(), Message.size(), Table));
	Message[60] = 41;
	assert(!DecodeContractTrackerTable(Message.data(), Message.size(), Table));
}

static void TestUpdate()
{
	std::vector<uint8_t> Message = UpdateMessage({7, 41, 3, 339.5, 401.25}, 0x100, 0x80000000);
	FContractTrackerUpdate Update;
	for (size_t Size = 0; Size < Message.size(); ++Size)
	{
		assert(DecodeContractTrackerUpdate(Message.data(), Message.size(), Update));
		assert(!DecodeContractTrackerUpdate(Message.data(), Size, Update));
		assert(Update.Envelope.EventType == 0 && Update.Tracker.ContractId == 0);
		assert(Update.RemoveFlag == 0 && Update.DisplayFlag == 0);
	}
	Message.push_back(0xA5);
	assert(DecodeContractTrackerUpdate(Message.data(), Message.size(), Update));
	assert(Update.Envelope.EventType == ContractTrackerUpdateEventType);
	assert(Update.Tracker.Version == 7 && Update.Tracker.ContractId == 41 && Update.Tracker.Stage == 3);
	assert(Update.Tracker.TimeWhenDone == 339.5 && Update.Tracker.TimeWhenRepeats == 401.25);
	assert(Update.RemoveFlag == 0x100 && Update.DisplayFlag == 0x80000000);

	FContractTrackerTable Table;
	assert(!DecodeContractTrackerTable(Message.data(), Message.size(), Table));
	Message[12] = 0x14;
	assert(!DecodeContractTrackerUpdate(Message.data(), Message.size(), Update));
	Message[12] = 0x15;
	Message[0] = 0xB1;
	assert(!DecodeContractTrackerUpdate(Message.data(), Message.size(), Update));
}

static void TestProjection()
{
	FContractTrackerState State;
	assert(!State.HasTable());
	const auto ApplyUpdate = [&State](const FContractTracker& Tracker, uint32_t Remove)
	{
		const std::vector<uint8_t> Message = UpdateMessage(Tracker, Remove, 1);
		FContractTrackerUpdate Update;
		assert(DecodeContractTrackerUpdate(Message.data(), Message.size(), Update));
		State.Apply(Update);
	};
	ApplyUpdate({7, 41, 1, 0.0, 0.0}, 0);
	assert(!State.HasTable() && State.GetTrackerCount() == 1);

	std::vector<uint8_t> Message = Event(ContractTrackerTableEventType);
	Append(Message, uint16_t{1});
	Append(Message, uint16_t{32});
	Append(Message, uint32_t{73});
	AppendTracker(Message, {9, 73, 2, 11.0, 23.0});
	FContractTrackerTable Table;
	assert(DecodeContractTrackerTable(Message.data(), Message.size(), Table));
	State.Apply(Table);
	assert(State.HasTable() && State.GetTrackerCount() == 1 && !State.FindTracker(41));
	assert(State.FindTracker(73) && State.FindTracker(73)->Version == 9);

	ApplyUpdate({7, 73, 3, 29.5, 33.0}, 0);
	const FContractTracker* Tracker = State.FindTracker(73);
	assert(Tracker && Tracker->Version == 9 && Tracker->Stage == 3);
	assert(Tracker->TimeWhenDone == 29.5 && Tracker->TimeWhenRepeats == 33.0);
	ApplyUpdate({8, 73, 3, 39.0, 43.0}, 2);
	assert(!State.FindTracker(73));
	ApplyUpdate({8, 73, 3, 39.0, 43.0}, 2);
	assert(State.FindTracker(73) && State.FindTracker(73)->Version == 8);

	Message = Event(ContractTrackerTableEventType);
	Append(Message, uint32_t{0});
	assert(DecodeContractTrackerTable(Message.data(), Message.size(), Table));
	State.Apply(Table);
	assert(State.HasTable() && State.GetTrackerCount() == 0);
}

static void TestShadowDispatch()
{
	FShadowState Shadow;
	FInboundMessage Decoded;
	const uint32_t CreatePlayer[] = {0xF746, 0x50001234};
	const uint8_t* CreateBytes = reinterpret_cast<const uint8_t*>(CreatePlayer);
	assert(Shadow.Consume(CreateBytes, sizeof(CreatePlayer), Decoded) == EInboundDecode::Decoded);
	assert(Shadow.GetPlayerId() == 0x50001234);

	std::vector<uint8_t> Table = Event(ContractTrackerTableEventType);
	Append(Table, uint32_t{0});
	assert(Shadow.Consume(Table.data(), Table.size(), Decoded) == EInboundDecode::Decoded);
	assert(Shadow.GetContracts().HasTable());

	std::vector<uint8_t> Update = UpdateMessage({9, 73, 2, 11.0, 24.0}, 0, 1);
	assert(Shadow.Consume(Update.data(), Update.size() - 1, Decoded) == EInboundDecode::Malformed);
	assert(Shadow.GetContracts().GetTrackerCount() == 0);
	Update[4] = 0x35;
	assert(Shadow.Consume(Update.data(), Update.size(), Decoded) == EInboundDecode::Decoded);
	assert(Shadow.GetContracts().GetTrackerCount() == 0);
	Update[4] = 0x34;
	assert(Shadow.Consume(Update.data(), Update.size(), Decoded) == EInboundDecode::Decoded);
	assert(Shadow.GetContracts().FindTracker(73) && Shadow.GetContracts().FindTracker(73)->Stage == 2);
	const uint64_t Revision = Shadow.GetContracts().GetRevision();
	Update = UpdateMessage({9, 0, 2, 11.0, 24.0}, 0, 1);
	assert(Shadow.Consume(Update.data(), Update.size(), Decoded) == EInboundDecode::Malformed);
	assert(Shadow.GetContracts().GetRevision() == Revision && Shadow.GetContracts().GetTrackerCount() == 1);
	assert(!Shadow.GetContracts().FindTracker(0));
	FContractTrackerUpdate InvalidUpdate;
	InvalidUpdate.Tracker.ContractId = 73;
	assert(!DecodeContractTrackerUpdate(Update.data(), Update.size(), InvalidUpdate));
	assert(InvalidUpdate.Tracker.ContractId == 0 && InvalidUpdate.Envelope.EventType == 0);
	Table = Event(ContractTrackerTableEventType);
	Append(Table, uint16_t{1});
	Append(Table, uint16_t{32});
	Append(Table, uint32_t{0});
	AppendTracker(Table, {9, 0, 2, 11.0, 24.0});
	assert(Shadow.Consume(Table.data(), Table.size(), Decoded) == EInboundDecode::Malformed);
	assert(Shadow.GetContracts().GetRevision() == Revision && Shadow.GetContracts().FindTracker(73));
	Shadow.Reset();
	assert(!Shadow.GetContracts().HasTable() && Shadow.GetContracts().GetTrackerCount() == 0);
}

int main()
{
	TestTable();
	TestUpdate();
	TestProjection();
	TestShadowDispatch();
}
