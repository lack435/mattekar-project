#include "AcCore/AcShadowState.h"
#include "AcShadowStateConstants.h"
#include "AcCore/AcVendorTradeGameplay.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <limits>
#include <utility>

namespace AcCore
{
	template<typename StampType>
	static bool IsLater(StampType Candidate, StampType Previous)
	{
		const StampType Difference = static_cast<StampType>(Candidate - Previous);
		return Difference != 0 && Difference < (1u << (sizeof(StampType) * 8u - 1u));
	}

	// One count for every world state: a later session's object with the same ID never looks like one kept before.
	static uint64_t NextLookRevision()
	{
		static std::atomic<uint64_t> Last{0};
		return ++Last;
	}

	EInboundDecode FShadowState::Consume(const uint8_t* Bytes, size_t Size, FInboundMessage& OutMessage,
		double ReceivedAt, const FMessageObserver& Observe, FInboundDispatchObservation* DispatchObservation)
	{
		FInboundDispatchObservation Observation;
		const EInboundDecode Result = DecodeInboundMessage(Bytes, Size, OutMessage, &PropertyTypes);
		if (Result == EInboundDecode::Decoded)
		{
			Dispatch(OutMessage, ReceivedAt, Observe, Observation);
		}
		if (DispatchObservation)
		{
			*DispatchObservation = Observation;
		}
		return Result;
	}

	void FShadowState::Reset()
	{
		// The world and the DAT are the login's, not the character's: a reset within the session keeps them.
		std::string World = std::move(WorldName);
		FUiPropertyTypes Types = std::move(PropertyTypes);
		*this = {};
		WorldName = std::move(World);
		PropertyTypes = std::move(Types);
	}

	const FShadowConfirmation* FShadowState::FindConfirmation(uint32_t Type) const
	{
		const auto Found = Confirmations.find(Type);
		return Found != Confirmations.end() ? &Found->second : nullptr;
	}

	void FShadowState::SetPlayer(uint32_t Id)
	{
		if (PlayerId != 0 && PlayerId != Id)
		{
			Reset();
		}
		PlayerId = Id;
	}

	void FShadowState::SetPlayerDescription(FPlayerDescription& Description, FInboundMessageType Source, double ReceivedAt)
	{
		SetPlayer(Description.ObjectId);
		// Copied: the session's player state takes the options from the same decoded message after this.
		PlayerOptions = Description.Options;
		Qualities = std::move(Description.Qualities);
		EnchantmentRegistry.Reset(*Qualities, ReceivedAt);
		QualityChanges.clear();
		QualityTimestamps.erase(PlayerId);
		ObjectQualityDeltas.erase(PlayerId);
		Enchantments.clear();
		CooldownAndVitaeIds.clear();
		SpellChanges.clear();
		EffectChanges.clear();

		const FPlayerDescriptionEnchantments& Initial = Qualities->Enchantments;
		for (const auto* List : {&Initial.Additive, &Initial.Multiplicative})
		{
			for (const FPlayerDescriptionEnchantment& Effect : *List)
			{
				Enchantments.insert_or_assign(Effect.EnchantmentId, Effect);
			}
		}
		for (const FPlayerDescriptionEnchantment& Effect : Initial.Cooldowns)
		{
			Enchantments.insert_or_assign(Effect.EnchantmentId, Effect);
			CooldownAndVitaeIds.insert(Effect.EnchantmentId);
		}
		if (Initial.Vitae)
		{
			Enchantments.insert_or_assign(Initial.Vitae->EnchantmentId, *Initial.Vitae);
			CooldownAndVitaeIds.insert(Initial.Vitae->EnchantmentId);
		}
		bOwnedItemsUnread = Description.bOwnedItemsUnread;
		if (bOwnedItemsUnread)
		{
			// Each item's own create message says who holds it and where it is worn.
			return;
		}
		for (auto& [Id, Item] : Items)
		{
			if (Item.ParentId == PlayerId)
			{
				Place(Id, 0, false, 0, Source, false);
			}
		}
		uint32_t ItemOrdinal = 0;
		uint32_t PackOrdinal = 0;
		for (const FPlayerDescriptionInventoryItem& Item : Description.Inventory)
		{
			PlaceInInventory(Item.ObjectId, PlayerId, Item.ContainerProperties,
				Item.ContainerProperties ? PackOrdinal++ : ItemOrdinal++, Source);
		}
		uint32_t WieldedOrdinal = 0;
		for (const FPlayerDescriptionEquipmentItem& Item : Description.Equipment)
		{
			Place(Item.ObjectId, PlayerId, true, Item.LocationMask, Source);
			Items.at(Item.ObjectId).InventoryOrdinal = WieldedOrdinal++;
		}
	}

	void FShadowState::ApplyPosition(uint32_t Id, const FPositionPack& Position, FInboundMessageType Source)
	{
		const auto Found = Objects.find(Id);
		if (Found == Objects.end())
		{
			return;
		}
		FShadowObject& Object = Found->second;
		FPhysicsDesc& Physics = Object.Description.Physics;
		auto& Times = Physics.Timestamps;
		const bool bRepeatedPlacementEvent = Position.PositionTimestamp == Times[PositionTimestamp] &&
			(Object.PositionSource.Opcode == ParentEventMessageType ||
				Object.PositionSource.Opcode == PickupEventMessageType);
		if (Times[InstanceTimestamp] != Position.InstanceTimestamp ||
			IsLater(Times[PositionTimestamp], Position.PositionTimestamp) || bRepeatedPlacementEvent)
		{
			return;
		}
		Times[PositionTimestamp] = Position.PositionTimestamp;
		Times[TeleportTimestamp] = Position.TeleportTimestamp;
		Times[ForcePositionTimestamp] = Position.ForcePositionTimestamp;
		Physics.Position = {Position.CellId, Position.Origin, Position.Rotation};
		LeaveParent(Physics);
		Physics.Flags |= PhysicsDescFlags::HasPosition;
		if ((Position.Flags & PositionPackFlags::HasPlacement) != 0)
		{
			Physics.AnimationFrameId = Position.PlacementId;
		}
		Object.PositionSource = Source;
	}

	void FShadowState::ApplyParent(const FParentEvent& Parent, FInboundMessageType Source)
	{
		const auto ParentObject = Objects.find(Parent.ParentId);
		const auto ChildObject = Objects.find(Parent.ChildId);
		if (ParentObject == Objects.end() || ChildObject == Objects.end() ||
			ParentObject->second.Description.Physics.Timestamps[InstanceTimestamp] != Parent.ParentInstanceTimestamp)
		{
			return;
		}
		FShadowObject& Child = ChildObject->second;
		FPhysicsDesc& Physics = Child.Description.Physics;
		if (IsLater(Parent.ChildParentEventTimestamp, Physics.Timestamps[PositionTimestamp]))
		{
			Physics.Timestamps[PositionTimestamp] = Parent.ChildParentEventTimestamp;
			LeaveParent(Physics);
			Physics.Parent = {Parent.ParentId, Parent.ParentLocationId};
			Physics.AnimationFrameId = Parent.ChildPlacementId;
			Physics.Flags |= PhysicsDescFlags::HasParent;
			Child.PositionSource = Source;
			// Retail's set_parent: an item a hidden object takes is not drawn until it shows again.
			if ((ParentObject->second.Description.Physics.State & HiddenPhysicsState) != 0u)
			{
				Physics.State |= NoDrawPhysicsState;
			}
		}
	}

	void FShadowState::ApplyHiddenToChildren(uint32_t ParentId, uint32_t OldState, uint32_t NewState)
	{
		// Retail's set_hidden sets or clears NoDraw on each of the object's children. GDLE relies on it: a player
		// enters the world hidden with its wielded items NoDraw, and the SetState that shows the player shows them.
		if (((OldState ^ NewState) & HiddenPhysicsState) == 0u)
		{
			return;
		}
		const bool bHidden = (NewState & HiddenPhysicsState) != 0u;
		for (auto& [ChildId, Child] : Objects)
		{
			uint32_t& State = Child.Description.Physics.State;
			if (ChildId != ParentId && Child.Description.Physics.Parent.ObjectId == ParentId)
			{
				State = bHidden ? State | NoDrawPhysicsState : State & ~NoDrawPhysicsState;
			}
		}
	}

	void FShadowState::LeaveParent(FPhysicsDesc& Physics) const
	{
		// Retail's unset_parent: an item leaving a hidden object is drawn again.
		if (const auto Parent = Objects.find(Physics.Parent.ObjectId);
			Physics.Parent.ObjectId && Parent != Objects.end() &&
			(Parent->second.Description.Physics.State & HiddenPhysicsState) != 0u)
		{
			Physics.State &= ~NoDrawPhysicsState;
		}
		Physics.Parent = {};
		Physics.Flags &= ~PhysicsDescFlags::HasParent;
	}

	void FShadowState::ApplyPickup(const FPickupEvent& Pickup, FInboundMessageType Source)
	{
		const auto Found = Objects.find(Pickup.ObjectId);
		if (Found == Objects.end())
		{
			return;
		}
		FShadowObject& Object = Found->second;
		FPhysicsDesc& Physics = Object.Description.Physics;
		if (Physics.Timestamps[InstanceTimestamp] == Pickup.InstanceTimestamp &&
			IsLater(Pickup.PickupTimestamp, Physics.Timestamps[PositionTimestamp]))
		{
			Physics.Timestamps[PositionTimestamp] = Pickup.PickupTimestamp;
			LeaveParent(Physics);
			Physics.Flags &= ~PhysicsDescFlags::HasPosition;
			Object.PositionSource = Source;
		}
	}

	void FShadowState::ApplyMovement(uint32_t Id, uint16_t Instance, FMovementUpdate& Update,
		FInboundMessageType Source)
	{
		const auto Found = Objects.find(Id);
		if (Found == Objects.end())
		{
			return;
		}
		FShadowObject& Object = Found->second;
		FPhysicsDesc& Physics = Object.Description.Physics;
		auto& Times = Physics.Timestamps;
		if (Times[InstanceTimestamp] != Instance || IsLater(Times[MovementTimestamp], Update.MovementTimestamp) ||
			IsLater(Times[ServerControlTimestamp], Update.ServerControlTimestamp))
		{
			return;
		}
		Times[MovementTimestamp] = Update.MovementTimestamp;
		Times[ServerControlTimestamp] = Update.ServerControlTimestamp;
		Physics.DecodedMovement = std::move(Update.Movement);
		Physics.AutonomousMovement = Update.AutonomousMovement;
		Object.MotionSource = Source;
	}

	void FShadowState::Apply(FInboundMessage& Message, double ReceivedAt, FInboundDispatchObservation* OutObservation)
	{
		const uint32_t Id = Message.ObjectId;
		const FInboundMessageType Source = Message.Type;
		if (std::holds_alternative<FCreatePlayer>(Message.Payload))
		{
			SetPlayer(Id);
		}
		else if (const FWorldInfo* World = std::get_if<FWorldInfo>(&Message.Payload))
		{
			WorldName = World->WorldName;
		}
		else if (const FAdminEnvirons* Environs = std::get_if<FAdminEnvirons>(&Message.Payload))
		{
			// Retail leaves the current fog in place when processing the ambient sound options.
			if (Environs->Mode <= 6u)
			{
				bRadarBlankedByEnvironment = Environs->Mode == 6u;
			}
		}
		else if (FConfirmationEvent* Confirmation = std::get_if<FConfirmationEvent>(&Message.Payload))
		{
			const auto Open = Confirmations.find(Confirmation->Type);
			if (Message.Type.Event == ConfirmationRequestEventType)
			{
				Confirmations.insert_or_assign(Confirmation->Type,
					FShadowConfirmation{Confirmation->Context, std::move(Confirmation->Prompt)});
			}
			else if (Open != Confirmations.end() && Open->second.Context == Confirmation->Context)
			{
				Confirmations.erase(Open);
			}
		}
		else if (FCreateObject* Create = std::get_if<FCreateObject>(&Message.Payload))
		{
			RecentlyExpiredObjects.erase(Id);
			const auto Found = Objects.find(Id);
			const uint16_t Instance = Create->Physics.Timestamps[InstanceTimestamp];
			Message.bCreatedObjectInstance = Found == Objects.end() ||
				Instance != Found->second.Description.Physics.Timestamps[InstanceTimestamp];
			if (Found != Objects.end() && Instance != Found->second.Description.Physics.Timestamps[InstanceTimestamp])
			{
				QualityTimestamps.erase(Id);
				ObjectQualityDeltas.erase(Id);
			}
			const FPublicWeenieDesc& Weenie = Create->Weenie;
			if (Weenie.ContainerId || Weenie.WielderId)
			{
				Place(Id, Weenie.WielderId ? Weenie.WielderId : Weenie.ContainerId,
					Weenie.WielderId != 0, Weenie.Location, Source);
			}
			if (Weenie.MaxStackSize != 0 || Weenie.StackSize != 0)
			{
				FShadowItem& Item = Items[Id];
				Item.StackSize = Weenie.StackSize;
				Item.StackSource = Source;
			}
			if (!Message.bCreatedObjectInstance)
			{
				FPhysicsDesc& Known = Found->second.Description.Physics;
				// Retail's HandleCreateObject sets a known object's state only when its stamp is later (DoSetState), which
				// shows or hides its children. GDLE describes an item again each time it is wielded and leaves NoDraw on one
				// a hidden player held, at login or in portal space, with no new stamp: the client keeps the state it has.
				if (IsLaterPhysicsStamp(Create->Physics.Timestamps[StateTimestamp], Known.Timestamps[StateTimestamp]))
				{
					ApplyHiddenToChildren(Id, Known.State, Create->Physics.State);
				}
				else
				{
					if (Known.Parent.ObjectId != Create->Physics.Parent.ObjectId)
					{
						LeaveParent(Known);
					}
					Create->Physics.State = Known.State;
					Create->Physics.Timestamps[StateTimestamp] = Known.Timestamps[StateTimestamp];
				}
				if ((Known.Flags & PhysicsDescFlags::HasPosition) != 0 && !IsFinitePlace(Create->Physics.Position.Origin))
				{
					// A new description without a usable place leaves the object where it is, as a position update does.
					Create->Physics.Position = Known.Position;
					for (const size_t Stamp : {PositionTimestamp, TeleportTimestamp, ForcePositionTimestamp})
					{
						Create->Physics.Timestamps[Stamp] = Known.Timestamps[Stamp];
					}
				}
			}
			const uint8_t HouseRestrictionTimestamp = Message.bCreatedObjectInstance
				? uint8_t{0} : Found->second.HouseRestrictionTimestamp;
			const std::optional<double> VisibilityExpiry = Found != Objects.end()
				? Found->second.VisibilityExpiry : std::nullopt;
			Objects.insert_or_assign(Id,
				FShadowObject{std::move(*Create), Source, Source, Source, HouseRestrictionTimestamp, VisibilityExpiry,
					NextLookRevision()});
		}
		else if (FObjectDescriptionUpdate* AppearanceUpdate = std::get_if<FObjectDescriptionUpdate>(&Message.Payload))
		{
			const auto Found = Objects.find(Id);
			if (Found != Objects.end())
			{
				FCreateObject& Object = Found->second.Description;
				std::array<uint16_t, 9>& Timestamps = Object.Physics.Timestamps;
				uint16_t& Stamp = Timestamps[DescriptionTimestamp];
				if (Timestamps[InstanceTimestamp] == AppearanceUpdate->InstanceTimestamp &&
					IsLaterPhysicsStamp(AppearanceUpdate->DescriptionTimestamp, Stamp))
				{
					Object.Appearance = std::move(AppearanceUpdate->Appearance);
					Found->second.LookRevision = NextLookRevision();
					Stamp = AppearanceUpdate->DescriptionTimestamp;
				}
			}
		}
		else if (const FDeleteObject* Delete = std::get_if<FDeleteObject>(&Message.Payload))
		{
			Message.DeletedObject.reset();
			const auto Found = Objects.find(Id);
			if (Id != PlayerId && Found != Objects.end() &&
				Found->second.Description.Physics.Timestamps[InstanceTimestamp] == Delete->InstanceSequence)
			{
				Message.DeletedObject.emplace(std::move(Found->second.Description));
				ForgetObject(Found, Source);
			}
		}
		else if (const FUpdatePosition* Position = std::get_if<FUpdatePosition>(&Message.Payload))
		{
			ApplyPosition(Id, Position->Position, Source);
		}
		else if (const FParentEvent* Parent = std::get_if<FParentEvent>(&Message.Payload))
		{
			ApplyParent(*Parent, Source);
		}
		else if (const FPickupEvent* Pickup = std::get_if<FPickupEvent>(&Message.Payload))
		{
			ApplyPickup(*Pickup, Source);
		}
		else if (FUpdateMotion* Motion = std::get_if<FUpdateMotion>(&Message.Payload))
		{
			ApplyMovement(Id, Motion->InstanceTimestamp, Motion->Update, Source);
		}
		else if (FUpdatePositionAndMovement* PositionAndMovement = std::get_if<FUpdatePositionAndMovement>(&Message.Payload))
		{
			ApplyPosition(Id, PositionAndMovement->Position, Source);
			ApplyMovement(Id, PositionAndMovement->Position.InstanceTimestamp, PositionAndMovement->Update, Source);
		}
		else if (FSetState* StateUpdate = std::get_if<FSetState>(&Message.Payload))
		{
			const auto Found = Objects.find(Id);
			if (Found != Objects.end())
			{
				FPhysicsDesc& Physics = Found->second.Description.Physics;
				if (Physics.Timestamps[InstanceTimestamp] == StateUpdate->InstanceTimestamp &&
					!IsLater(Physics.Timestamps[StateTimestamp], StateUpdate->StateTimestamp))
				{
					StateUpdate->ChangedFlags = Physics.State ^ StateUpdate->StateFlags;
					const uint32_t OldState = Physics.State;
					Physics.State = StateUpdate->StateFlags;
					Physics.Timestamps[StateTimestamp] = StateUpdate->StateTimestamp;
					ApplyHiddenToChildren(Id, OldState, StateUpdate->StateFlags);
				}
			}
		}
		else if (const FVectorUpdate* VectorUpdate = std::get_if<FVectorUpdate>(&Message.Payload))
		{
			const auto Found = Objects.find(Id);
			if (Found != Objects.end())
			{
				FPhysicsDesc& Physics = Found->second.Description.Physics;
				if (Physics.Timestamps[InstanceTimestamp] == VectorUpdate->InstanceTimestamp &&
					!IsLater(Physics.Timestamps[VectorTimestamp], VectorUpdate->VectorTimestamp))
				{
					Physics.Velocity = VectorUpdate->Velocity;
					Physics.Omega = VectorUpdate->AngularVelocity;
					Physics.Timestamps[VectorTimestamp] = VectorUpdate->VectorTimestamp;
				}
			}
		}
		else if (FPlayerDescription* Description = std::get_if<FPlayerDescription>(&Message.Payload))
		{
			SetPlayerDescription(*Description, Source, ReceivedAt);
		}
		else if (const FPrivateQualityUpdate* Update = std::get_if<FPrivateQualityUpdate>(&Message.Payload))
		{
			ApplyQuality(*Update, Source);
		}
		else if (const FQualityDelta* Delta = std::get_if<FQualityDelta>(&Message.Payload))
		{
			ApplyQualityDelta(*Delta, Source);
		}
		else if (FInventoryEvent* Inventory = std::get_if<FInventoryEvent>(&Message.Payload))
		{
			ApplyInventory(*Inventory, Source);
		}
		else if (const FMagicCombatEvent* Magic = std::get_if<FMagicCombatEvent>(&Message.Payload))
		{
			ApplyMagic(*Magic, Source, ReceivedAt, OutObservation);
		}
		else if (const FFriendsUpdate* FriendsUpdate = std::get_if<FFriendsUpdate>(&Message.Payload))
		{
			ApplyFriends(*FriendsUpdate, Source);
		}
		else if (FCharacterTitleTable* TitleTable = std::get_if<FCharacterTitleTable>(&Message.Payload))
		{
			if (!Id || !PlayerId || Id == PlayerId)
			{
				Titles = std::move(*TitleTable);
				TitleTableSource = Source;
				TitleCountSource = Source;
				DisplayTitleSource = Source;
				AddedTitleSources.clear();
			}
		}
		else if (const FAddOrSetCharacterTitle* TitleUpdate = std::get_if<FAddOrSetCharacterTitle>(&Message.Payload))
		{
			if (!Id || !PlayerId || Id == PlayerId)
			{
				ApplyTitleUpdate(*TitleUpdate, Source);
			}
		}
		else if (const FContractTrackerTable* Table = std::get_if<FContractTrackerTable>(&Message.Payload))
		{
			if (PlayerId == 0 || Id == PlayerId)
			{
				Contracts.Apply(*Table);
				ContractTableSource = Source;
				ContractChanges.clear();
			}
		}
		else if (const FContractTrackerUpdate* ContractUpdate = std::get_if<FContractTrackerUpdate>(&Message.Payload))
		{
			if (PlayerId == 0 || Id == PlayerId)
			{
				Contracts.Apply(*ContractUpdate);
				ContractChanges.insert_or_assign(ContractUpdate->Tracker.ContractId, Source);
			}
		}
		else if (FBookEvent* BookEvent = std::get_if<FBookEvent>(&Message.Payload))
		{
			if (PlayerId == 0 || Id == PlayerId)
			{
				ApplyBook(*BookEvent);
			}
		}
		else if (FHousingEvent* HousingEvent = std::get_if<FHousingEvent>(&Message.Payload))
		{
			if (PlayerId == 0 || Id == PlayerId)
			{
				ApplyHousing(*HousingEvent, Source);
			}
		}
		else if (FSocialEvent* SocialEvent = std::get_if<FSocialEvent>(&Message.Payload))
		{
			if (PlayerId == 0 || Id == PlayerId)
			{
				ApplySocial(*SocialEvent, Source);
			}
		}
		else if (Source.Opcode == CharacterLogoffMessageType || Source.Opcode == CharacterListMessageType)
		{
			Reset();
		}
	}

	void FShadowState::Place(uint32_t Id, uint32_t Parent, bool bWielded, uint32_t Location,
		FInboundMessageType Source, bool bCompactSiblings)
	{
		FShadowItem& Item = Items[Id];
		if (Item.ParentId != Parent || Item.bWielded != bWielded)
		{
			if (bCompactSiblings && Item.ParentId && Item.IsPackSlot.has_value() && Item.InventoryOrdinal)
			{
				for (auto& [SiblingId, Sibling] : Items)
				{
					if (Sibling.ParentId == Item.ParentId && Sibling.IsPackSlot == Item.IsPackSlot &&
						Sibling.InventoryOrdinal && *Sibling.InventoryOrdinal > *Item.InventoryOrdinal)
					{
						--*Sibling.InventoryOrdinal;
					}
				}
			}
			Item.InventoryOrdinal.reset();
			Item.IsPackSlot.reset();
		}
		Item.ParentId = Parent;
		Item.bWielded = bWielded;
		Item.WieldLocation = Location;
		Item.Source = Source;
	}

	void FShadowState::PlaceInInventory(uint32_t Id, uint32_t Parent, uint32_t ContainerProperties,
		std::optional<uint32_t> Ordinal, FInboundMessageType Source)
	{
		Place(Id, Parent, false, 0, Source);
		FShadowItem& Item = Items.at(Id);
		Item.InventoryOrdinal = Ordinal;
		Item.IsPackSlot = ContainerProperties != 0;
	}

	bool FShadowState::IsItemOwned(uint32_t Id) const
	{
		if (!PlayerId || PlayerId == Id)
		{
			return false;
		}
		for (size_t Remaining = Items.size(); Remaining > 0; --Remaining)
		{
			const auto Item = Items.find(Id);
			if (Item == Items.end() || !Item->second.ParentId)
			{
				return false;
			}
			Id = Item->second.ParentId;
			if (Id == PlayerId)
			{
				return true;
			}
		}
		return false;
	}

	void FShadowState::ForgetObject(std::map<uint32_t, FShadowObject>::iterator Object, FInboundMessageType Source)
	{
		const uint32_t Id = Object->first;
		Objects.erase(Object);
		if (const auto Item = Items.find(Id); Item != Items.end())
		{
			Place(Id, 0, false, 0, Source);
			Items.erase(Item);
		}
		QualityTimestamps.erase(Id);
		ObjectQualityDeltas.erase(Id);
	}

	bool FShadowState::CloseVendor(uint32_t VendorId)
	{
		if (!Vendor || Vendor->VendorId != VendorId)
		{
			return false;
		}
		Vendor.reset();
		return true;
	}

	bool FShadowState::SetLocalPlayerInteger(uint32_t Key, int32_t Value)
	{
		if (!Qualities)
		{
			return false;
		}
		Qualities->Properties.Integers.Entries.insert_or_assign(Key, Value);
		return true;
	}

	bool FShadowState::SetLocalTradeAccepted(bool bAccepted)
	{
		if (!Trade.PartnerId)
		{
			return false;
		}
		Trade.bAccepted = bAccepted;
		return true;
	}

	static void RemoveTradeOfferItem(std::map<uint32_t, uint32_t>& Offer, uint32_t ItemId)
	{
		if (const auto Item = Offer.find(ItemId); Item != Offer.end())
		{
			const uint32_t Slot = Item->second;
			Offer.erase(Item);
			for (auto& [Id, Position] : Offer)
			{
				if (Position > Slot)
				{
					--Position;
				}
			}
		}
	}

	void FShadowState::ApplyInventory(FInventoryEvent& Event, FInboundMessageType Source)
	{
		using Type = EInventoryEventType;
		switch (Event.Type)
		{
		case Type::PutInContainer:
		{
			const FPutInContainerEvent& Put = std::get<FPutInContainerEvent>(Event.Payload);
			const FPutInContainer& Placement = Put.Placement;
			Place(Placement.ItemId, 0, false, 0, Source);
			std::optional<uint32_t> Ordinal;
			if (Placement.Slot >= 0)
			{
				Ordinal = static_cast<uint32_t>(Placement.Slot);
				for (auto& [SiblingId, Sibling] : Items)
				{
					if (Sibling.ParentId == Placement.ContainerId && Sibling.IsPackSlot == (Put.ContainerProperties != 0) &&
						Sibling.InventoryOrdinal && *Sibling.InventoryOrdinal >= *Ordinal)
					{
						++*Sibling.InventoryOrdinal;
					}
				}
			}
			PlaceInInventory(Placement.ItemId, Placement.ContainerId, Put.ContainerProperties, Ordinal, Source);
			// GDLE moves what a dying player held to the corpse with this event alone, no PickupEvent: it can't be on
			// the player's arm any more. Retail left it there until the object was forgotten.
			if (const auto Object = Objects.find(Placement.ItemId); Object != Objects.end() && PlayerId &&
				Object->second.Description.Physics.Parent.ObjectId == PlayerId && !IsItemOwned(Placement.ItemId))
			{
				LeaveParent(Object->second.Description.Physics);
				Object->second.Description.Physics.Flags &= ~PhysicsDescFlags::HasPosition;
			}
			break;
		}
		case Type::Wield:
		{
			const auto& Wield = std::get<FWieldItem>(Event.Payload);
			Place(Wield.ItemId, PlayerId, true, Wield.LocationMask, Source);
			break;
		}
		case Type::Remove:
		case Type::Drop:
			Place(std::get<uint32_t>(Event.Payload), 0, false, 0, Source);
			break;
		case Type::ViewContents:
		{
			const auto& Contents = std::get<FContainerContents>(Event.Payload);
			for (auto& [Id, Item] : Items)
			{
				if (Item.ParentId == Contents.ContainerId && !Item.bWielded)
				{
					Place(Id, 0, false, 0, Source, false);
				}
			}
			uint32_t ItemOrdinal = 0;
			uint32_t PackOrdinal = 0;
			for (const FContentProfile& Item : Contents.Items)
			{
				PlaceInInventory(Item.ObjectId, Contents.ContainerId, Item.ContainerProperties,
					Item.ContainerProperties ? PackOrdinal++ : ItemOrdinal++, Source);
			}
			break;
		}
		case Type::SetStackSize:
		{
			const auto& Stack = std::get<FStackSizeUpdate>(Event.Payload);
			if (Stack.ItemId == 0 || !AcceptQualityStamp(Stack.ItemId, IntegerStamp | StackSizeQuality, Stack.Timestamp))
			{
				break;
			}
			if (const auto Found = Objects.find(Stack.ItemId); Found != Objects.end())
			{
				FPublicWeenieDesc& Description = Found->second.Description.Weenie;
				if (Description.MaxStackSize != 0 && Stack.StackSize > Description.MaxStackSize)
				{
					break;
				}
				Description.Value = Stack.Value;
			}
			SetItemStackSize(Stack.ItemId, Stack.StackSize, Source);
			break;
		}
		case Type::VendorInfo:
			Vendor = std::move(std::get<FVendorInfo>(Event.Payload));
			if (Vendor->CurrencyDataId)
			{
				Vendor->CurrencyHeldAtProfile = CountOwnedVendorCurrency(*this, Vendor->CurrencyDataId);
				Vendor->CurrencySpentBeforeProfile = PendingVendorCharge;
			}
			PendingVendorCharge = 0;
			break;
		case Type::RegisterTrade:
		{
			const auto& Register = std::get<FTradeRegistration>(Event.Payload);
			const uint32_t Generation = Trade.Generation + 1;
			Trade = {};
			Trade.PartnerId = Register.PartnerId;
			Trade.InitiatorId = Register.InitiatorId;
			Trade.Generation = Generation;
			Trade.Stamp = Register.Stamp;
			Trade.Source = Source;
			break;
		}
		case Type::CloseTrade:
		{
			const uint32_t Generation = Trade.Generation;
			Trade = {};
			Trade.Generation = Generation;
			Trade.Source = Source;
			break;
		}
		case Type::ResetTrade:
		case Type::ClearTradeAcceptance:
			Trade.SelfItems.clear();
			Trade.PartnerItems.clear();
			Trade.bAccepted = false;
			Trade.bPartnerAccepted = false;
			Trade.Source = Source;
			break;
		case Type::AcceptTrade:
		case Type::DeclineTrade:
		{
			const uint32_t Who = std::get<uint32_t>(Event.Payload);
			if (Who == PlayerId || (!Who && Event.Type == Type::AcceptTrade))
			{
				Trade.bAccepted = Who != 0 && Event.Type == Type::AcceptTrade;
			}
			else if (Who == Trade.PartnerId)
			{
				Trade.bPartnerAccepted = Event.Type == Type::AcceptTrade;
			}
			Trade.Source = Source;
			break;
		}
		case Type::AddToTrade:
		{
			const auto& Added = std::get<FTradeItemAdded>(Event.Payload);
			if (Trade.PartnerId && (Added.Item.Side == 1 || Added.Item.Side == 2) && Added.Item.ItemId)
			{
				if (!Trade.SelfItems.count(Added.Item.ItemId) && !Trade.PartnerItems.count(Added.Item.ItemId))
				{
					auto& Offer = Added.Item.Side == 1 ? Trade.SelfItems : Trade.PartnerItems;
					const uint32_t Slot = static_cast<uint32_t>(std::min<size_t>(Added.Slot, Offer.size()));
					for (auto& [Id, Position] : Offer)
					{
						if (Position >= Slot)
						{
							++Position;
						}
					}
					Offer.emplace(Added.Item.ItemId, Slot);
				}
				// Even a repeated raw SDK add voids acceptance; it must not insert a second offer row.
				Trade.bAccepted = false;
				Trade.bPartnerAccepted = false;
				Trade.Source = Source;
			}
			break;
		}
		case Type::RemoveFromTrade:
		{
			const auto& Removed = std::get<FTradeItem>(Event.Payload);
			if (Removed.Side == 1 || Removed.Side == 2)
			{
				auto& Offer = Removed.Side == 1 ? Trade.SelfItems : Trade.PartnerItems;
				RemoveTradeOfferItem(Offer, Removed.ItemId);
				Trade.Source = Source;
			}
			break;
		}
		case Type::TradeFailure:
			if (Trade.PartnerId)
			{
				RemoveTradeOfferItem(Trade.SelfItems, std::get<FInventoryError>(Event.Payload).ItemId);
				Trade.bAccepted = false;
				Trade.bPartnerAccepted = false;
				Trade.Source = Source;
			}
			break;
		default:
			break;
		}
	}

	void FShadowState::ApplyMagic(const FMagicCombatEvent& Event, FInboundMessageType Source, double ReceivedAt,
		FInboundDispatchObservation* OutObservation)
	{
		if (!Qualities)
		{
			return;
		}
		const bool bRegistryChanged = EnchantmentRegistry.Apply(Event, ReceivedAt);
		using Type = EMagicCombatEventType;
		const auto AddEffect = [this, Source](const FPlayerDescriptionEnchantment& Effect)
		{
			constexpr uint32_t Vitae = 1u << 23;
			constexpr uint32_t Cooldown = 1u << 24;
			Enchantments.insert_or_assign(Effect.EnchantmentId, Effect);
			EffectChanges.insert_or_assign(Effect.EnchantmentId, Source);
			if ((Effect.StatModifierType & (Vitae | Cooldown)) != 0)
			{
				CooldownAndVitaeIds.insert(Effect.EnchantmentId);
			}
			else
			{
				CooldownAndVitaeIds.erase(Effect.EnchantmentId);
			}
		};
		const auto RemoveEffect = [this, Source](uint32_t Id)
		{
			Enchantments.erase(Id);
			CooldownAndVitaeIds.erase(Id);
			EffectChanges.insert_or_assign(Id, Source);
		};
		switch (Event.Type)
		{
		case Type::UpdateSpell:
		case Type::RemoveSpell:
		{
			const uint32_t Id = std::get<FSpellbookChange>(Event.Payload).SpellId;
			if (Event.Type == Type::UpdateSpell)
			{
				Qualities->Spellbook.Entries.try_emplace(Id);
			}
			else
			{
				Qualities->Spellbook.Entries.erase(Id);
			}
			SpellChanges.insert_or_assign(Id, Source);
			break;
		}
		case Type::UpdateEnchantment:
			AddEffect(std::get<FPlayerDescriptionEnchantment>(Event.Payload));
			break;
		case Type::UpdateMultipleEnchantments:
			for (const FPlayerDescriptionEnchantment& Effect :
				std::get<std::vector<FPlayerDescriptionEnchantment>>(Event.Payload))
			{
				AddEffect(Effect);
			}
			break;
		case Type::RemoveEnchantment:
		case Type::DispelEnchantment:
		{
			const uint32_t Id = std::get<FEnchantmentRemoval>(Event.Payload).EnchantmentId;
			if (OutObservation && bRegistryChanged && Event.Type == Type::RemoveEnchantment &&
				Event.Envelope && Event.Envelope->ObjectId == PlayerId)
			{
				const auto Effect = Enchantments.find(Id);
				if (Effect != Enchantments.end() && (!IsCooldownOrVitae(Id) || (Id & 0xFFFFu) == VitaeSpellId))
				{
					OutObservation->ExpiredSpellId = static_cast<uint16_t>(Id);
				}
			}
			RemoveEffect(Id);
			break;
		}
		case Type::RemoveMultipleEnchantments:
		case Type::DispelMultipleEnchantments:
			for (const uint32_t Id : std::get<std::vector<uint32_t>>(Event.Payload))
			{
				RemoveEffect(Id);
			}
			break;
		case Type::PurgeEnchantments:
		case Type::PurgeBadEnchantments:
		{
			constexpr uint32_t Helpful = 0x02000000u;
			for (auto It = Enchantments.begin(); It != Enchantments.end();)
			{
				const auto& Effect = It->second;
				if (!IsCooldownOrVitae(It->first) && Effect.Duration != -1.0 &&
					(Event.Type == Type::PurgeEnchantments || (Effect.StatModifierType & Helpful) == 0))
				{
					EffectChanges.insert_or_assign(It->first, Source);
					It = Enchantments.erase(It);
				}
				else
				{
					++It;
				}
			}
			break;
		}
		default:
			break;
		}
	}
}
