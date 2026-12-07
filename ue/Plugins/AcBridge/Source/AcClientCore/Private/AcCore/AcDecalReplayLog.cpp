#include "AcCore/AcDecalReplayLog.h"

#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcMagicCombatEvents.h"
#include "AcCore/AcMotionMessages.h"
#include "AcCore/AcQualityDeltas.h"

#include <cstring>
#include <type_traits>
#include <variant>

namespace AcCore
{
	static constexpr uint8_t InboundDirection = 1;
	static constexpr uint8_t OutboundDirection = 2;
	// A local notice (shared/include/ac_decal_action_channel.h, FNotice): two words, kind and object. Kind 1
	// is a vendor close; the others are chat offers, which are never state.
	static constexpr uint8_t NoticeDirection = 3;
	static constexpr uint32_t VendorClosedNotice = 1;
	// A record's size framed as a ring record: a 24-byte header and the payload padded to 8.
	static constexpr size_t RecordHeaderBytes = 24;

	static size_t FramedSize(size_t PayloadSize)
	{
		return RecordHeaderBytes + ((PayloadSize + 7u) & ~static_cast<size_t>(7u));
	}

	void FDecalReplayLog::Observe(uint32_t Sequence, uint8_t Direction, uint16_t Queue, const uint8_t* Bytes, size_t Size)
	{
		if (!Bytes || Size < sizeof(uint32_t))
		{
			return;
		}
		if (bOverflowed)
		{
			// Only a new character list, which starts the log over, ends an overflow. The latest WorldInfo is
			// still kept, as the sidecar keeps the world across that list.
			uint32_t Opcode = 0;
			std::memcpy(&Opcode, Bytes, sizeof(Opcode));
			if (Direction != InboundDirection
				|| (Opcode != CharacterListMessageType && Opcode != WorldInfoMessageType))
			{
				return;
			}
			if (Opcode == CharacterListMessageType)
			{
				bOverflowed = false;
			}
		}
		FEntry Entry;
		Entry.Record = {Sequence, Direction, Queue, std::vector<uint8_t>(Bytes, Bytes + Size)};
		if (Direction == InboundDirection)
		{
			ObserveInbound(std::move(Entry));
		}
		else if (Direction == OutboundDirection)
		{
			ObserveOutbound(std::move(Entry));
		}
		else if (Direction == NoticeDirection)
		{
			ObserveNotice(std::move(Entry));
		}
	}

	void FDecalReplayLog::Reset()
	{
		Entries.clear();
		Latest.clear();
		ByObject.clear();
		Instances.clear();
		StateStamps.clear();
		ListedPlacements.clear();
		LatestPlacer.clear();
		CharacterId = 0;
		VendorId = 0;
		PayloadBytes = 0;
		FramedBytes = 0;
		bOverflowed = false;
	}

	std::vector<const FReplayRecord*> FDecalReplayLog::GetRecords() const
	{
		std::vector<const FReplayRecord*> Records;
		Records.reserve(Entries.size());
		for (const FEntry& Entry : Entries)
		{
			Records.push_back(&Entry.Record);
		}
		return Records;
	}

	void FDecalReplayLog::ObserveInbound(FEntry Entry)
	{
		const uint8_t* Bytes = Entry.Record.Bytes.data();
		const size_t Size = Entry.Record.Bytes.size();
		uint32_t Opcode = 0;
		std::memcpy(&Opcode, Bytes, sizeof(Opcode));
		if (Opcode == CharacterListMessageType)
		{
			// The log starts over, but the sidecar keeps the world a WorldInfo named before the list.
			FEntry World;
			const auto Kept = Latest.find(FKey{EKey::WorldInfo, 0, 0, 0});
			const bool bWorld = Kept != Latest.end();
			if (bWorld)
			{
				World = std::move(*Kept->second);
			}
			Reset();
			if (bWorld)
			{
				Add(std::move(World));
			}
			Entry.bCharacterList = true;
			Add(std::move(Entry));
			return;
		}
		if (Opcode == WorldInfoMessageType)
		{
			Entry.bKeyed = true;
			Entry.Key = FKey{EKey::WorldInfo, 0, 0, 0};
			Add(std::move(Entry));
			return;
		}
		FInboundMessage Message;
		if (DecodeInboundMessage(Bytes, Size, Message) != EInboundDecode::Decoded)
		{
			Add(std::move(Entry));
			return;
		}
		const uint32_t ObjectId = Message.ObjectId;
		const auto Keyed = [&Entry](EKey Kind, uint32_t A, uint32_t B = 0, uint32_t C = 0)
		{
			Entry.bKeyed = true;
			Entry.Key = FKey{Kind, A, B, C};
		};
		const auto Stamped = [&Entry](uint8_t Stamp)
		{
			Entry.bStamped = true;
			Entry.Stamp = Stamp;
		};
		bool bKeep = true;
		bool bRefresh = false;
		const auto Known = Instances.find(ObjectId);
		std::visit([&](const auto& Payload)
		{
			using PayloadType = std::decay_t<decltype(Payload)>;
			if constexpr (std::is_same_v<PayloadType, FCreateObject>)
			{
				// The sidecar refreshes an object created again at the same instance (keeping its placement and
				// appraisal) and removes one created at a new instance before adding it.
				const uint16_t Instance = Payload.Physics.Timestamps[8];
				if (Known != Instances.end() && Known->second == Instance)
				{
					RefreshObject(ObjectId);
					bRefresh = true;
				}
				else if (Known != Instances.end())
				{
					// A kept list may still place the item: the previous create stays, so the replayed create
					// removes that placement again.
					if (IsPlacedByList(ObjectId))
					{
						const auto Range = ByObject.equal_range(ObjectId);
						for (auto Owned = Range.first; Owned != Range.second; ++Owned)
						{
							const FIterator Previous = Owned->second;
							if (Previous->bCreate)
							{
								ByObject.erase(Owned);
								Previous->ObjectId = 0;
								const FKey Key{EKey::Remover, ObjectId, 0, 0};
								if (const auto Older = Latest.find(Key); Older != Latest.end())
								{
									Erase(Older->second);
								}
								Previous->bKeyed = true;
								Previous->Key = Key;
								Latest[Key] = Previous;
								break;
							}
						}
					}
					DropObject(ObjectId);
				}
				Instances[ObjectId] = Instance;
				StateStamps[ObjectId] = Payload.Physics.Timestamps[2];
				Entry.ObjectId = ObjectId;
				Entry.bCreate = true;
			}
			else if constexpr (std::is_same_v<PayloadType, FDeleteObject>)
			{
				// The sidecar ignores a delete for another instance of the object.
				bKeep = false;
				if (Known == Instances.end() || Known->second == Payload.InstanceSequence)
				{
					DropObject(ObjectId);
					Instances.erase(ObjectId);
					StateStamps.erase(ObjectId);
					// A kept list may still place the item: replaying the delete removes that placement again.
					if (IsPlacedByList(ObjectId))
					{
						Keyed(EKey::Remover, ObjectId);
						bKeep = true;
					}
				}
			}
			else if constexpr (std::is_same_v<PayloadType, FUpdatePosition>)
			{
				// The sidecar ignores a position for another instance of the object.
				Entry.ObjectId = ObjectId;
				Keyed(EKey::ObjectUpdate, Message.Type.Opcode, ObjectId);
				bKeep = Known == Instances.end() || Known->second == Payload.Position.InstanceTimestamp;
			}
			else if constexpr (std::is_same_v<PayloadType, FSetState>)
			{
				// The sidecar takes a state update only for the object's current instance and a state timestamp
				// no older than the one it holds, so a rejected update never replaces the kept one (#7006).
				Entry.ObjectId = ObjectId;
				Keyed(EKey::ObjectUpdate, Message.Type.Opcode, ObjectId);
				if (Known != Instances.end())
				{
					uint16_t& Stamp = StateStamps[ObjectId];
					const uint16_t Newer = static_cast<uint16_t>(Stamp - Payload.StateTimestamp);
					bKeep = Known->second == Payload.InstanceTimestamp && (Newer == 0 || Newer >= 0x8000u);
					if (bKeep)
					{
						Stamp = Payload.StateTimestamp;
					}
				}
			}
			else if constexpr (std::is_same_v<PayloadType, FUpdateMotion>
				|| std::is_same_v<PayloadType, FUpdatePositionAndMovement> || std::is_same_v<PayloadType, FVectorUpdate>
				|| std::is_same_v<PayloadType, FObjectDescriptionUpdate>
				|| std::is_same_v<PayloadType, FParentEvent> || std::is_same_v<PayloadType, FPickupEvent>)
			{
				Entry.ObjectId = ObjectId;
				Keyed(EKey::ObjectUpdate, Message.Type.Opcode, ObjectId);
			}
			else if constexpr (std::is_same_v<PayloadType, FPlayScriptId> || std::is_same_v<PayloadType, FPlayScriptType>)
			{
				Entry.ObjectId = ObjectId;
			}
			else if constexpr (std::is_same_v<PayloadType, FQualityDelta>)
			{
				Entry.ObjectId = ObjectId;
				Keyed(EKey::QualityDelta, static_cast<uint32_t>(Payload.Type), ObjectId, Payload.Key);
				Stamped(Payload.Timestamp);
			}
			else if constexpr (std::is_same_v<PayloadType, FPlayerDescription>)
			{
				// It resets the shadow's quality timestamps, as dropping the private updates before it does.
				DropKind(EKey::PrivateQuality);
				Keyed(EKey::PlayerDescription, 0);
				CharacterId = Payload.ObjectId; // The sidecar's character, as EnterWorld names it.
				Entry.bList = true;
				for (const FPlayerDescriptionInventoryItem& Item : Payload.Inventory)
				{
					Entry.PlacedIds.push_back(Item.ObjectId);
				}
				for (const FPlayerDescriptionEquipmentItem& Item : Payload.Equipment)
				{
					Entry.PlacedIds.push_back(Item.ObjectId);
				}
			}
			else if constexpr (std::is_same_v<PayloadType, FPrivateQualityUpdate>)
			{
				Keyed(EKey::PrivateQuality, static_cast<uint32_t>(Payload.Type), Payload.Key);
				Stamped(Payload.Timestamp);
			}
			else if constexpr (std::is_same_v<PayloadType, FInventoryEvent>)
			{
				const auto Placement = [&Entry, &Keyed](uint32_t Id)
				{
					Entry.ObjectId = Id;
					Keyed(EKey::Placement, Id);
					Entry.PlacedIds.push_back(Id);
				};
				switch (Payload.Type)
				{
				case EInventoryEventType::PutInContainer:
					if (const auto* Put = std::get_if<FPutInContainerEvent>(&Payload.Payload))
					{
						Placement(Put->Placement.ItemId);
					}
					break;
				case EInventoryEventType::Wield:
					if (const auto* Wield = std::get_if<FWieldItem>(&Payload.Payload))
					{
						Placement(Wield->ItemId);
					}
					break;
				case EInventoryEventType::Remove:
				case EInventoryEventType::Drop:
					if (const auto* Id = std::get_if<uint32_t>(&Payload.Payload))
					{
						Placement(*Id);
					}
					break;
				case EInventoryEventType::SetStackSize:
					if (const auto* Stack = std::get_if<FStackSizeUpdate>(&Payload.Payload))
					{
						Entry.ObjectId = Stack->ItemId;
						Keyed(EKey::StackSize, Stack->ItemId);
					}
					break;
				case EInventoryEventType::ViewContents:
					// Not dropped with the container: its items keep the placement in the sidecar's world.
					if (const auto* Contents = std::get_if<FContainerContents>(&Payload.Payload))
					{
						Keyed(EKey::Contents, Contents->ContainerId);
						Entry.bList = true;
						for (const FContentProfile& Content : Contents->Items)
						{
							Entry.PlacedIds.push_back(Content.ObjectId);
						}
					}
					break;
				case EInventoryEventType::CloseContainer:
					Keyed(EKey::CloseContainer, 0);
					break;
				case EInventoryEventType::VendorInfo:
					// The native sidecar ignores a vendor ID of zero and another character's vendor.
					if (const auto* Vendor = std::get_if<FVendorInfo>(&Payload.Payload);
						Vendor && Vendor->VendorId && Payload.Envelope.ObjectId == CharacterId)
					{
						VendorId = Vendor->VendorId;
						Keyed(EKey::Vendor, 0);
					}
					else
					{
						bKeep = false;
					}
					break;
				default:
					break;
				}
			}
			else if constexpr (std::is_same_v<PayloadType, FAppraisalResponse>)
			{
				// The sidecar applies only a successful appraisal of an object it holds, for its character.
				Entry.ObjectId = Payload.ObjectId;
				Keyed(EKey::Appraisal, Payload.ObjectId);
				bKeep = Payload.Profile.WireSuccess && Instances.count(Payload.ObjectId) != 0 && Payload.Envelope
					&& Payload.Envelope->ObjectId == CharacterId;
			}
			else if constexpr (std::is_same_v<PayloadType, FCommunicationEvent>)
			{
				bKeep = false;
			}
		}, Message.Payload);
		if (!bKeep)
		{
			return;
		}
		Add(std::move(Entry));
		if (bRefresh && !bOverflowed)
		{
			// The refreshed object keeps its appraisal, which needs the object: move it after the create.
			if (const auto Appraisal = Latest.find(FKey{EKey::Appraisal, ObjectId, 0, 0}); Appraisal != Latest.end())
			{
				Entries.splice(Entries.end(), Entries, Appraisal->second);
			}
		}
	}

	void FDecalReplayLog::ObserveOutbound(FEntry Entry)
	{
		const uint8_t* Bytes = Entry.Record.Bytes.data();
		const size_t Size = Entry.Record.Bytes.size();
		uint32_t Opcode = 0;
		std::memcpy(&Opcode, Bytes, sizeof(Opcode));
		FLoginComplete Complete;
		FEnterWorld Enter;
		FGameActionEnvelope Action;
		if (DecodeLoginComplete(Bytes, Size, Complete))
		{
			Add(std::move(Entry));
		}
		else if (Opcode == CharacterLogoffMessageType)
		{
			Entry.bKeyed = true;
			Entry.Key = FKey{EKey::Logoff, 0, 0, 0};
			Add(std::move(Entry));
		}
		else if (DecodeEnterWorld(Bytes, Size, Enter))
		{
			// The sidecar starts the world over: only the character list and world survive.
			for (auto It = Entries.begin(); It != Entries.end();)
			{
				const auto Next = std::next(It);
				const bool bWorldInfo = It->bKeyed && std::get<0>(It->Key) == EKey::WorldInfo;
				if (!It->bCharacterList && !bWorldInfo)
				{
					Erase(It);
				}
				It = Next;
			}
			Instances.clear();
			StateStamps.clear();
			CharacterId = Enter.CharacterId;
			VendorId = 0;
			Add(std::move(Entry));
		}
		else if (DecodeGameActionEnvelope(Bytes, Size, Action))
		{
			FMagicCombatAction Combat;
			const bool bCombatMode = DecodeMagicCombatAction(Bytes, Size, Combat)
				&& Combat.Type == EMagicCombatActionType::ChangeCombatMode;
			// The sidecar keeps the player's latest motion request apart from the action sequence (#7022).
			FMoveToState Move;
			const bool bMotion = DecodeMoveToState(Bytes, Size, Move);
			Entry.bKeyed = true;
			Entry.Key = FKey{bCombatMode ? EKey::CombatMode : (bMotion ? EKey::Motion : EKey::Action), 0, 0, 0};
			Add(std::move(Entry));
		}
		else
		{
			Add(std::move(Entry)); // Unclassified: plugins see it through the network filters.
		}
	}

	void FDecalReplayLog::ObserveNotice(FEntry Entry)
	{
		// The sidecar's vendor closes only on a close of the vendor it has open; that close supersedes the
		// vendor's VendorInfo. Chat offers are never replayed.
		const std::vector<uint8_t>& Bytes = Entry.Record.Bytes;
		uint32_t Words[2] = {};
		if (Bytes.size() != sizeof(Words))
		{
			return;
		}
		std::memcpy(Words, Bytes.data(), sizeof(Words));
		if (Words[0] != VendorClosedNotice || !Words[1] || Words[1] != VendorId)
		{
			return;
		}
		VendorId = 0;
		Entry.bKeyed = true;
		Entry.Key = FKey{EKey::Vendor, 0, 0, 0};
		Add(std::move(Entry));
	}

	void FDecalReplayLog::Add(FEntry Entry)
	{
		if (bOverflowed && !(Entry.bKeyed && std::get<0>(Entry.Key) == EKey::WorldInfo))
		{
			return;
		}
		if (Entry.bKeyed)
		{
			if (const auto Existing = Latest.find(Entry.Key); Existing != Latest.end())
			{
				// The shadow rejects a quality update older than the one it holds, so the held one stays.
				if (Entry.bStamped && Existing->second->bStamped && !IsCurrentQualityStamp(Entry.Stamp, Existing->second->Stamp))
				{
					return;
				}
				Supersede(Existing->second);
			}
		}
		PayloadBytes += Entry.Record.Bytes.size();
		FramedBytes += FramedSize(Entry.Record.Bytes.size());
		const FIterator It = Entries.insert(Entries.end(), std::move(Entry));
		if (It->bKeyed)
		{
			Latest[It->Key] = It;
		}
		if (It->ObjectId)
		{
			ByObject.emplace(It->ObjectId, It);
		}
		for (const uint32_t Placed : It->PlacedIds)
		{
			if (It->bList)
			{
				++ListedPlacements[Placed];
			}
			SetPlacer(Placed, It);
		}
		if (FramedBytes > Capacity && !bOverflowed)
		{
			// Latched until the next character list: the log no longer describes the session. It keeps only
			// the latest WorldInfo, which that list's log starts with.
			const uint32_t Character = CharacterId;
			FEntry World;
			const auto Kept = Latest.find(FKey{EKey::WorldInfo, 0, 0, 0});
			const bool bWorld = Kept != Latest.end();
			if (bWorld)
			{
				World = std::move(*Kept->second);
			}
			Reset();
			CharacterId = Character;
			bOverflowed = true;
			if (bWorld)
			{
				Add(std::move(World));
			}
		}
	}

	void FDecalReplayLog::Supersede(FIterator It)
	{
		// A list that is still some item's latest placement stays, unkeyed, until it is not.
		if (It->bList && It->LatestPlacements != 0)
		{
			Latest.erase(It->Key);
			It->bKeyed = false;
			It->bSuperseded = true;
			return;
		}
		Erase(It);
	}

	void FDecalReplayLog::Erase(FIterator It)
	{
		if (It->bKeyed)
		{
			if (const auto Existing = Latest.find(It->Key); Existing != Latest.end() && Existing->second == It)
			{
				Latest.erase(Existing);
			}
		}
		if (It->ObjectId)
		{
			const auto Range = ByObject.equal_range(It->ObjectId);
			for (auto Owned = Range.first; Owned != Range.second; ++Owned)
			{
				if (Owned->second == It)
				{
					ByObject.erase(Owned);
					break;
				}
			}
		}
		for (const uint32_t Placed : It->PlacedIds)
		{
			if (It->bList)
			{
				if (const auto Count = ListedPlacements.find(Placed); Count != ListedPlacements.end() && --Count->second == 0)
				{
					ListedPlacements.erase(Count);
				}
			}
			if (const auto Placer = LatestPlacer.find(Placed); Placer != LatestPlacer.end() && Placer->second == It)
			{
				LatestPlacer.erase(Placer);
			}
		}
		PayloadBytes -= It->Record.Bytes.size();
		FramedBytes -= FramedSize(It->Record.Bytes.size());
		Entries.erase(It);
	}

	void FDecalReplayLog::SetPlacer(uint32_t ItemId, FIterator It)
	{
		const auto Found = LatestPlacer.find(ItemId);
		if (Found != LatestPlacer.end())
		{
			if (Found->second == It)
			{
				return;
			}
			const FIterator Previous = Found->second;
			Found->second = It;
			ReleasePlacer(Previous);
		}
		else
		{
			LatestPlacer.emplace(ItemId, It);
		}
		++It->LatestPlacements;
	}

	void FDecalReplayLog::ForgetPlacement(uint32_t ItemId)
	{
		const auto Found = LatestPlacer.find(ItemId);
		if (Found == LatestPlacer.end())
		{
			return;
		}
		const FIterator Previous = Found->second;
		LatestPlacer.erase(Found);
		ReleasePlacer(Previous);
	}

	void FDecalReplayLog::ReleasePlacer(FIterator It)
	{
		if (It->LatestPlacements != 0 && --It->LatestPlacements == 0 && It->bSuperseded)
		{
			Erase(It);
		}
	}

	bool FDecalReplayLog::IsPlacedByList(uint32_t ObjectId) const
	{
		return ListedPlacements.count(ObjectId) != 0;
	}

	void FDecalReplayLog::DropObject(uint32_t ObjectId)
	{
		if (!ObjectId)
		{
			return;
		}
		std::vector<FIterator> Owned;
		const auto Range = ByObject.equal_range(ObjectId);
		for (auto It = Range.first; It != Range.second; ++It)
		{
			Owned.push_back(It->second);
		}
		for (const FIterator It : Owned)
		{
			Erase(It);
		}
		// The sidecar's removal clears the item's placement, so no list is its latest placement any more.
		ForgetPlacement(ObjectId);
	}

	void FDecalReplayLog::RefreshObject(uint32_t ObjectId)
	{
		// A refresh replaces the object's description, position and stack; its placement, appraisal and
		// quality changes survive.
		std::vector<FIterator> Superseded;
		const auto Range = ByObject.equal_range(ObjectId);
		for (auto It = Range.first; It != Range.second; ++It)
		{
			const FEntry& Entry = *It->second;
			const EKey Kind = std::get<0>(Entry.Key);
			if (!Entry.bKeyed || (Kind != EKey::Placement && Kind != EKey::Appraisal && Kind != EKey::QualityDelta))
			{
				Superseded.push_back(It->second);
			}
		}
		for (const FIterator It : Superseded)
		{
			Erase(It);
		}
	}

	void FDecalReplayLog::DropKind(EKey Kind)
	{
		std::vector<FIterator> Matching;
		for (const auto& [Key, It] : Latest)
		{
			if (std::get<0>(Key) == Kind)
			{
				Matching.push_back(It);
			}
		}
		for (const FIterator It : Matching)
		{
			Erase(It);
		}
	}
}
