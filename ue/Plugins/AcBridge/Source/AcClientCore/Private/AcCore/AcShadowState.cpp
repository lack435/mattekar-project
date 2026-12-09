#include "AcCore/AcShadowState.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <utility>

namespace AcCore
{
	static constexpr size_t PositionTimestamp = 0;
	static constexpr size_t MovementTimestamp = 1;
	static constexpr size_t StateTimestamp = 2;
	static constexpr size_t VectorTimestamp = 3;
	static constexpr size_t TeleportTimestamp = 4;
	static constexpr size_t ServerControlTimestamp = 5;
	static constexpr size_t ForcePositionTimestamp = 6;
	static constexpr size_t DescriptionTimestamp = 7;
	static constexpr size_t InstanceTimestamp = 8;
	static constexpr uint32_t NoDrawPhysicsState = 0x20u;
	static constexpr uint32_t HiddenPhysicsState = 0x4000u;
	static constexpr uint32_t IntegerStamp = 0x10000u;
	static constexpr uint32_t FloatStamp = 0x20000u;
	static constexpr uint32_t PositionStamp = 0x30000u;
	static constexpr uint32_t StringStamp = 0x50000u;
	static constexpr uint32_t DataIdStamp = 0x60000u;
	static constexpr uint32_t InstanceIdStamp = 0x70000u;
	static constexpr uint32_t BooleanStamp = 0xD0000u;
	static constexpr uint32_t LongIntegerStamp = 0xE0000u;
	static constexpr uint32_t StackSizeQuality = 12;
	static constexpr uint32_t EffectsQuality = 18;
	static constexpr uint32_t StructureQuality = 92;
	static constexpr uint32_t ContainerInstanceId = 2;

	template<typename StampType>
	static bool IsLater(StampType Candidate, StampType Previous)
	{
		const StampType Difference = static_cast<StampType>(Candidate - Previous);
		return Difference != 0 && Difference < (1u << (sizeof(StampType) * 8u - 1u));
	}

	EInboundDecode FShadowState::Consume(const uint8_t* Bytes, size_t Size, FInboundMessage& OutMessage,
		double ReceivedAt, const FMessageObserver& Observe, FInboundDispatchObservation* DispatchObservation)
	{
		FInboundDispatchObservation Observation;
		const EInboundDecode Result = DecodeInboundMessage(Bytes, Size, OutMessage);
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
		// The world is the login's, not the character's: a reset within the session keeps it.
		std::string World = std::move(WorldName);
		*this = {};
		WorldName = std::move(World);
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
				// Retail's HandleCreateObject sets a known object's state (DoSetState), which shows or hides its children.
				ApplyHiddenToChildren(Id, Found->second.Description.Physics.State, Create->Physics.State);
			}
			const uint8_t HouseRestrictionTimestamp = Message.bCreatedObjectInstance
				? uint8_t{0} : Found->second.HouseRestrictionTimestamp;
			const std::optional<double> VisibilityExpiry = Found != Objects.end()
				? Found->second.VisibilityExpiry : std::nullopt;
			Objects.insert_or_assign(Id,
				FShadowObject{std::move(*Create), Source, Source, Source, HouseRestrictionTimestamp, VisibilityExpiry});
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

	void FShadowState::ApplyTitleUpdate(const FAddOrSetCharacterTitle& Update, FInboundMessageType Source)
	{
		if (!Titles)
		{
			return;
		}
		std::vector<uint32_t>& Earned = Titles->TitleIds;
		if (std::find(Earned.begin(), Earned.end(), Update.TitleId) == Earned.end())
		{
			Earned.insert(Earned.begin(), Update.TitleId);
			TitleCountSource = Source;
			AddedTitleSources.emplace(Update.TitleId, Source);
		}
		if (Update.DisplayFlag != 0 && Titles->DisplayTitleId != Update.TitleId)
		{
			Titles->DisplayTitleId = Update.TitleId;
			DisplayTitleSource = Source;
		}
	}

	FInboundMessageType FShadowState::GetTitleSource(uint32_t Id) const
	{
		const auto Found = AddedTitleSources.find(Id);
		return Found == AddedTitleSources.end() ? TitleTableSource : Found->second;
	}

	void FShadowState::ApplyBook(FBookEvent& Event)
	{
		if (Event.BookId == 0)
		{
			return;
		}
		if (FBookContents* Contents = std::get_if<FBookContents>(&Event.Payload))
		{
			const uint64_t Revision = Book ? Book->Revision + 1u : 1u;
			const uint32_t OpenGeneration = Book ? Book->OpenGeneration + 1u : 1u;
			Book = FShadowBook{Event.BookId, std::move(*Contents), {}, Revision, OpenGeneration};
			return;
		}
		if (!Book || Book->BookId != Event.BookId)
		{
			return;
		}
		std::vector<FBookPage>& Pages = Book->Contents.Pages;
		if (Event.Envelope.EventType == static_cast<uint32_t>(EBookEventType::AddPageResponse))
		{
			const FBookPageMutation* Add = std::get_if<FBookPageMutation>(&Event.Payload);
			// Opening an empty writable book requests page zero. The successful
			// response supplies the index, and retail constructs the blank page.
			if (Add && Add->Result && Add->PageIndex == 0 && Pages.empty() &&
				Book->Contents.PageLimit > 0 && PlayerId && Event.Envelope.ObjectId == PlayerId)
			{
				FBookPage Page;
				Page.AuthorId = PlayerId;
				if (Qualities)
				{
					constexpr uint32_t NameQuality = 1;
					const auto& Strings = Qualities->Properties.Strings.Entries;
					if (const auto Name = Strings.find(NameQuality); Name != Strings.end())
					{
						Page.AuthorName = Name->second.Text;
					}
				}
				Pages.push_back(std::move(Page));
				++Book->Revision;
			}
			return;
		}
		FBookPageResponse* Response = std::get_if<FBookPageResponse>(&Event.Payload);
		if (!Response || Response->PageIndex < 0)
		{
			return;
		}
		const size_t Index = static_cast<size_t>(Response->PageIndex);
		Book->RefreshedPageIndices.insert(std::min(Index, Pages.size()));
		++Book->Revision;
		if (Index < Pages.size())
		{
			Pages[Index] = Response->Page;
		}
		else
		{
			// Retail removes the old record if present and appends past the end.
			Pages.push_back(Response->Page);
		}
	}

	std::optional<std::string_view> FShadowState::GetBookTitle() const
	{
		if (!Book)
		{
			return std::nullopt;
		}
		if (Book->Contents.ScribeId)
		{
			return Book->Contents.Inscription;
		}
		const auto Object = Objects.find(Book->BookId);
		if (Object != Objects.end())
		{
			return Object->second.Description.Weenie.Name.Text;
		}
		return std::nullopt;
	}

	void FShadowState::ApplyHousing(FHousingEvent& Event, FInboundMessageType Source)
	{
		if (FHouseData* Data = std::get_if<FHouseData>(&Event.Payload))
		{
			Housing.Data = std::move(*Data);
			Housing.OwnershipSource = Source;
			Housing.bRentTimeUpdated = false;
			Housing.bRentPaymentUpdated = false;
		}
		else if (std::holds_alternative<FHouseStatus>(Event.Payload))
		{
			Housing.Data.reset();
			Housing.Access.reset();
			Housing.OwnershipSource = Source;
		}
		else if (FHouseProfile* Profile = std::get_if<FHouseProfile>(&Event.Payload))
		{
			Housing.Profile = std::move(*Profile);
		}
		else if (FHouseAccessRestrictions* Access = std::get_if<FHouseAccessRestrictions>(&Event.Payload))
		{
			Housing.Access = std::move(*Access);
		}
		else if (const FHouseObjectRestrictions* Update = std::get_if<FHouseObjectRestrictions>(&Event.Payload))
		{
			const auto Found = Objects.find(Update->ObjectId);
			if (Update->ObjectId && Update->ObjectId != PlayerId && Found != Objects.end() &&
				IsCurrentQualityStamp(Update->Timestamp, Found->second.HouseRestrictionTimestamp))
			{
				Found->second.Description.Weenie.Restrictions = Update->Restrictions;
				Found->second.HouseRestrictionTimestamp = Update->Timestamp;
			}
		}
		else if (const FHouseRentTime* Time = std::get_if<FHouseRentTime>(&Event.Payload); Time && Housing.Data)
		{
			Housing.Data->RentTime = Time->RentTime;
			Housing.bRentTimeUpdated = true;
		}
		else if (FHouseRentPayment* Payment = std::get_if<FHouseRentPayment>(&Event.Payload); Payment && Housing.Data)
		{
			Housing.Data->Rent = std::move(Payment->Rent);
			Housing.bRentPaymentUpdated = true;
		}
		else if (FAvailableHouses* Available = std::get_if<FAvailableHouses>(&Event.Payload))
		{
			Housing.Available = std::move(*Available);
		}
	}

	static void RecalculateEvenExperienceSplit(FFellowshipFullUpdate& Profile)
	{
		if (Profile.ShareExperience == 0)
		{
			return;
		}

		const auto [Lowest, Highest] = std::minmax_element(Profile.Members.begin(), Profile.Members.end(),
			[](const FFellowshipMember& Left, const FFellowshipMember& Right) { return Left.Level < Right.Level; });
		if (Lowest == Profile.Members.end() || Lowest->Level >= 50u)
		{
			Profile.EvenExperienceSplit = 1;
			return;
		}

		const auto Leader = std::find_if(Profile.Members.begin(), Profile.Members.end(),
			[&Profile](const FFellowshipMember& Member) { return Member.CharacterId == Profile.LeaderId; });
		const uint32_t LeaderLevel = Leader == Profile.Members.end() ? std::numeric_limits<uint32_t>::max() : Leader->Level;
		const uint32_t HighestEvenLevel = LeaderLevel + 5u; // Retail uses 32-bit addition.
		Profile.EvenExperienceSplit = Highest->Level <= HighestEvenLevel && LeaderLevel <= Lowest->Level + 5u ? 1 : 0;
	}

	void FShadowState::ApplySocial(FSocialEvent& Event, FInboundMessageType Source)
	{
		if (FAllegianceUpdate* AllegianceUpdate = std::get_if<FAllegianceUpdate>(&Event.Payload))
		{
			Allegiance = std::move(AllegianceUpdate->Profile);
		}
		else if (FFellowshipFullUpdate* Full = std::get_if<FFellowshipFullUpdate>(&Event.Payload))
		{
			const size_t MemberCount = Full->Members.size();
			Fellowship = {Source, std::move(*Full), {}, MemberCount};
		}
		else if (Source.Event == FellowshipDisbandEventType)
		{
			Fellowship = {Source, std::nullopt, {}};
		}
		else if (Fellowship.Profile)
		{
			FFellowshipFullUpdate& Profile = *Fellowship.Profile;
			std::vector<FFellowshipMember>& Members = Profile.Members;
			if (FFellowshipMemberUpdate* Update = std::get_if<FFellowshipMemberUpdate>(&Event.Payload))
			{
				const uint32_t Id = Update->Member.CharacterId;
				const auto Member = std::find_if(Members.begin(), Members.end(),
					[Id](const FFellowshipMember& Row) { return Row.CharacterId == Id; });
				if (Member == Members.end())
				{
					Members.push_back(std::move(Update->Member));
					Fellowship.RosterSource = Source;
				}
				else
				{
					*Member = std::move(Update->Member);
				}
				Fellowship.MemberSources.insert_or_assign(Id, Source);
				RecalculateEvenExperienceSplit(Profile);
			}
			else if (Source.Event == FellowshipQuitEventType || Source.Event == FellowshipDismissEventType)
			{
				const uint32_t Id = std::get<FFellowshipCharacterNotice>(Event.Payload).CharacterId;
				if (Id == Event.Envelope.ObjectId)
				{
					Fellowship = {Source, std::nullopt, {}};
				}
				else
				{
					const auto MatchesId = [Id](const FFellowshipMember& Row) { return Row.CharacterId == Id; };
					const auto InitialEnd = Members.begin() + Fellowship.InitialMemberCount;
					Fellowship.InitialMemberCount -= std::count_if(Members.begin(), InitialEnd, MatchesId);
					const auto Removed = std::remove_if(Members.begin(), Members.end(), MatchesId);
					if (Removed != Members.end())
					{
						Members.erase(Removed, Members.end());
						RecalculateEvenExperienceSplit(Profile);
					}
					Fellowship.MemberSources.erase(Id);
					Fellowship.RosterSource = Source;
				}
			}
		}
	}

	void FShadowState::ApplyFriends(const FFriendsUpdate& Update, FInboundMessageType Source)
	{
		if (Update.UpdateType == 0)
		{
			Friends.emplace();
			RemovedFriends.clear();
			for (const FFriendData& Friend : Update.Friends)
			{
				Friends->insert_or_assign(Friend.CharacterId, FShadowFriend{Friend.Name, Source});
			}
			return;
		}
		if (!Friends || Update.Friends.empty())
		{
			return;
		}
		const FFriendData& Friend = Update.Friends.front();
		const uint32_t Id = Friend.CharacterId;
		switch (Update.UpdateType)
		{
		case 1:
			Friends->insert_or_assign(Id, FShadowFriend{Friend.Name, Source});
			RemovedFriends.erase(Id);
			break;
		case 2:
		case 3:
			if (const auto Found = Friends->find(Id);
				Found != Friends->end() && std::strcmp(Found->second.Name.c_str(), Friend.Name.c_str()) == 0)
			{
				Friends->erase(Found);
				RemovedFriends.insert_or_assign(Id, Source);
			}
			break;
		default:
			break;
		}
	}

	FInboundMessageType FShadowState::GetFriendSource(uint32_t Id) const
	{
		const auto Found = RemovedFriends.find(Id);
		return Found == RemovedFriends.end() ? FInboundMessageType::FromEvent(FriendsUpdateEventType) : Found->second;
	}

	FInboundMessageType FShadowState::GetQualitySource(EPrivateQualityType Type, uint32_t Key) const
	{
		const auto Found = QualityChanges.find({Type, Key});
		return Found == QualityChanges.end() ? FInboundMessageType::FromEvent(PlayerDescriptionEventType)
			: Found->second.second;
	}

	const FPlayerDescriptionProperties* FShadowState::FindObjectQualityDeltas(uint32_t Id) const
	{
		const auto Found = ObjectQualityDeltas.find(Id);
		return Found == ObjectQualityDeltas.end() ? nullptr : &Found->second;
	}

	FInboundMessageType FShadowState::GetSpellSource(uint32_t Id) const
	{
		const auto Found = SpellChanges.find(Id);
		return Found == SpellChanges.end() ? FInboundMessageType::FromEvent(PlayerDescriptionEventType) : Found->second;
	}

	FInboundMessageType FShadowState::GetEffectSource(uint32_t Id) const
	{
		const auto Found = EffectChanges.find(Id);
		return Found == EffectChanges.end() ? FInboundMessageType::FromEvent(PlayerDescriptionEventType) : Found->second;
	}

	bool FShadowState::AcceptQualityStamp(uint32_t Id, uint32_t StampKey, uint8_t Timestamp)
	{
		std::map<uint32_t, uint8_t>& Stamps = QualityTimestamps[Id];
		const auto Previous = Stamps.find(StampKey);
		if (Previous != Stamps.end() && !IsCurrentQualityStamp(Timestamp, Previous->second))
		{
			return false;
		}
		Stamps.insert_or_assign(StampKey, Timestamp);
		return true;
	}

	static void ApplyPublicBooleanFlag(FPublicWeenieDesc& Description, uint32_t Key, int32_t Value)
	{
		uint32_t Mask = 0;
		bool bSet = Value != 0;
		switch (Key)
		{
		case 1: Mask = 0x4u; break; // Stuck
		case 3: Mask = 0x1u; bSet = !bSet; break; // Locked clears Openable.
		case 22: Mask = 0x2u; break; // Inscribable
		case 24: Mask = 0x80u; break; // Hidden from UI
		case 25: Mask = 1u << 22; break; // Cell barrier immune
		case 26: Mask = 0x40u; break; // Hidden admin
		default: return;
		}
		if (bSet)
		{
			Description.DescriptionFlags |= Mask;
		}
		else
		{
			Description.DescriptionFlags &= ~Mask;
		}
	}

	void FShadowState::ApplyQualityDelta(const FQualityDelta& Delta, FInboundMessageType Source)
	{
		const uint32_t Id = Delta.ObjectId.value_or(PlayerId);
		const bool bPlayer = Id != 0 && Id == PlayerId && Qualities.has_value();
		const auto Object = Objects.find(Id);
		if (Id == 0 || (!bPlayer && Object == Objects.end()))
		{
			return;
		}
		// The retail stat type keys each stamp group (Int 1, Float 2, Position 3, String 5, DataID 6, InstanceID 7,
		// Bool 13, Int64 14), and a removal shares its kind's stamps.
		EPrivateQualityType Type = EPrivateQualityType::None;
		uint32_t StampGroup = 0;
		switch (GetQualityKind(Delta.Type))
		{
		case EQualityKind::Integer: Type = EPrivateQualityType::Integer; StampGroup = IntegerStamp; break;
		case EQualityKind::LongInteger: Type = EPrivateQualityType::LongInteger; StampGroup = LongIntegerStamp; break;
		case EQualityKind::Boolean: Type = EPrivateQualityType::Boolean; StampGroup = BooleanStamp; break;
		case EQualityKind::Float: Type = EPrivateQualityType::Float; StampGroup = FloatStamp; break;
		case EQualityKind::String: Type = EPrivateQualityType::String; StampGroup = StringStamp; break;
		case EQualityKind::DataId: Type = EPrivateQualityType::DataId; StampGroup = DataIdStamp; break;
		case EQualityKind::InstanceId: Type = EPrivateQualityType::InstanceId; StampGroup = InstanceIdStamp; break;
		case EQualityKind::Position: Type = EPrivateQualityType::Position; StampGroup = PositionStamp; break;
		default: return;
		}
		if (!AcceptQualityStamp(Id, StampGroup | Delta.Key, Delta.Timestamp))
		{
			return;
		}

		FPlayerDescriptionProperties& Properties = bPlayer ? Qualities->Properties : ObjectQualityDeltas[Id];
		if (bPlayer)
		{
			QualityChanges.insert_or_assign({Type, Delta.Key}, std::make_pair(Delta.Timestamp, Source));
		}

		if (IsQualityRemoval(Delta.Type))
		{
			// #5817: the removal events (retail's RemoveXEvent handlers) erase the key.
			switch (Type)
			{
			case EPrivateQualityType::Integer:
				Properties.Integers.Entries.erase(Delta.Key);
				if (Delta.Key == StackSizeQuality)
				{
					// SetIntegerQuality caches the stack size on the item; its consumers fall back to the description.
					if (const auto Item = Items.find(Id); Item != Items.end())
					{
						Item->second.StackSize.reset();
						Item->second.StackSource = Source;
					}
				}
				break;
			case EPrivateQualityType::LongInteger: Properties.LongIntegers.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::Boolean:
				Properties.WireBooleans.Entries.erase(Delta.Key);
				if (Object != Objects.end())
				{
					ApplyPublicBooleanFlag(Object->second.Description.Weenie, Delta.Key, 0);
				}
				break;
			case EPrivateQualityType::Float: Properties.Floats.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::String: Properties.Strings.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::DataId: Properties.DataIds.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::InstanceId: Properties.InstanceIds.Entries.erase(Delta.Key); break;
			case EPrivateQualityType::Position: Properties.Positions.Entries.erase(Delta.Key); break;
			default: break;
			}
			return;
		}

		switch (Type)
		{
		case EPrivateQualityType::Integer:
			SetIntegerQuality(Properties, Id, Delta.Key, std::get<int32_t>(Delta.Value), Source);
			break;
		case EPrivateQualityType::LongInteger:
			Properties.LongIntegers.Entries.insert_or_assign(Delta.Key, std::get<int64_t>(Delta.Value));
			break;
		case EPrivateQualityType::Boolean:
		{
			const int32_t Value = std::get<int32_t>(Delta.Value);
			Properties.WireBooleans.Entries.insert_or_assign(Delta.Key, Value);
			if (Object != Objects.end())
			{
				ApplyPublicBooleanFlag(Object->second.Description.Weenie, Delta.Key, Value);
			}
			break;
		}
		case EPrivateQualityType::Float:
			Properties.Floats.Entries.insert_or_assign(Delta.Key, std::get<double>(Delta.Value));
			break;
		case EPrivateQualityType::String:
			Properties.Strings.Entries.insert_or_assign(Delta.Key, std::get<FPackedName>(Delta.Value));
			break;
		case EPrivateQualityType::DataId:
			Properties.DataIds.Entries.insert_or_assign(Delta.Key, std::get<uint32_t>(Delta.Value));
			break;
		case EPrivateQualityType::InstanceId:
		{
			const uint32_t Value = std::get<uint32_t>(Delta.Value);
			Properties.InstanceIds.Entries.insert_or_assign(Delta.Key, Value);
			if (Delta.Key == ContainerInstanceId && Value != 0 && Value != Id)
			{
				if (Object != Objects.end())
				{
					Object->second.Description.Weenie.ContainerId = Value;
					Object->second.Description.Weenie.WielderId = 0;
				}
				const auto Item = Items.find(Id);
				if (Item == Items.end() || Item->second.ParentId != Value || Item->second.bWielded)
				{
					Place(Id, Value, false, 0, Source);
				}
			}
			break;
		}
		case EPrivateQualityType::Position:
			Properties.Positions.Entries.insert_or_assign(Delta.Key, std::get<FObjectPosition>(Delta.Value));
			break;
		default:
			break;
		}
	}

	void FShadowState::SetIntegerQuality(FPlayerDescriptionProperties& Properties, uint32_t Id, uint32_t Key,
		int32_t Value, FInboundMessageType Source)
	{
		Properties.Integers.Entries.insert_or_assign(Key, Value);
		if (Key == StackSizeQuality)
		{
			FShadowItem& Item = Items[Id];
			Item.StackSize = static_cast<uint32_t>(Value);
			Item.StackSource = Source;
		}
		else if (Key == EffectsQuality)
		{
			if (const auto Object = Objects.find(Id); Object != Objects.end())
			{
				Object->second.Description.Weenie.Effects = static_cast<uint32_t>(Value);
			}
		}
		else if (Key == StructureQuality && Value >= 0 && Value <= std::numeric_limits<uint16_t>::max())
		{
			if (const auto Object = Objects.find(Id); Object != Objects.end())
			{
				Object->second.Description.Weenie.Structure = static_cast<uint16_t>(Value);
			}
		}
	}

	void FShadowState::ApplyQuality(const FPrivateQualityUpdate& Update, FInboundMessageType Source)
	{
		if (!Qualities)
		{
			return;
		}
		using Type = EPrivateQualityType;
		Type RecordType = Update.Type;
		switch (RecordType)
		{
		case Type::SkillRanks:
		case Type::SkillClass:
			RecordType = Type::Skill;
			break;
		case Type::AttributeRanks:
			RecordType = Type::Attribute;
			break;
		case Type::VitalLevel:
			RecordType = Type::Vital;
			break;
		default:
			break;
		}
		const uint32_t Key = Update.Key;
		const auto Record = std::make_pair(RecordType, Key);
		if (RecordType == Type::Integer || RecordType == Type::LongInteger || RecordType == Type::Boolean)
		{
			// The public deltas for the player share these stamp groups (ApplyQualityDelta).
			const uint32_t StampGroup = RecordType == Type::Integer ? IntegerStamp
				: RecordType == Type::LongInteger ? LongIntegerStamp : BooleanStamp;
			if (!AcceptQualityStamp(PlayerId, StampGroup | Key, Update.Timestamp))
			{
				return;
			}
		}
		else if (const auto Found = QualityChanges.find(Record);
			Found != QualityChanges.end() && !IsCurrentQualityStamp(Update.Timestamp, Found->second.first))
		{
			return;
		}
		QualityChanges.insert_or_assign(Record, std::make_pair(Update.Timestamp, Source));
		FPlayerDescriptionAttributes& Attributes = Qualities->Attributes;
		switch (Update.Type)
		{
		case Type::Integer:
			SetIntegerQuality(Qualities->Properties, PlayerId, Key, std::get<int32_t>(Update.Value), Source);
			break;
		case Type::LongInteger:
			Qualities->Properties.LongIntegers.Entries.insert_or_assign(Key, std::get<int64_t>(Update.Value));
			break;
		case Type::Boolean:
		{
			// #5779: PrivateUpdateBool, such as the AFK quality (110) the server sets for @afk.
			const int32_t Value = std::get<int32_t>(Update.Value);
			Qualities->Properties.WireBooleans.Entries.insert_or_assign(Key, Value);
			if (const auto Player = Objects.find(PlayerId); Player != Objects.end())
			{
				ApplyPublicBooleanFlag(Player->second.Description.Weenie, Key, Value);
			}
			break;
		}
		case Type::Skill:
			Qualities->Skills.Entries.insert_or_assign(Key, std::get<FPlayerDescriptionSkill>(Update.Value));
			break;
		case Type::SkillRanks:
			Qualities->Skills.Entries[Key].WireRanks = static_cast<uint16_t>(std::get<uint32_t>(Update.Value));
			break;
		case Type::SkillClass:
			Qualities->Skills.Entries[Key].AdvancementClass = std::get<uint32_t>(Update.Value);
			break;
		case Type::Attribute:
		case Type::AttributeRanks:
			if (Key >= 1 && Key <= Attributes.Attributes.size())
			{
				FPlayerDescriptionAttribute& Attribute = Attributes.Attributes[Key - 1];
				if (Update.Type == Type::Attribute)
				{
					Attribute = std::get<FPlayerDescriptionAttribute>(Update.Value);
					Attributes.WireMask |= 1u << (Key - 1);
				}
				else
				{
					Attribute.Ranks = std::get<uint32_t>(Update.Value);
				}
			}
			break;
		case Type::Vital:
		case Type::VitalLevel:
			if (Key >= 1 && Key <= 6)
			{
				const uint32_t Index = (Key - 1) / 2;
				FPlayerDescriptionVital& Vital = Attributes.Vitals[Index];
				if (Update.Type == Type::Vital)
				{
					const FPlayerDescriptionVital& Next = std::get<FPlayerDescriptionVital>(Update.Value);
					if (Key % 2 == 0) { Vital.CurrentValue = Next.CurrentValue; }
					else { Vital = Next; }
					Attributes.WireMask |= 1u << (Index + Attributes.Attributes.size());
				}
				else if (Key % 2 == 0) { Vital.CurrentValue = std::get<uint32_t>(Update.Value); }
				else { Vital.Attribute.InitialLevel = std::get<uint32_t>(Update.Value); }
			}
			break;
		default:
			break;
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
			FShadowItem& Item = Items[Stack.ItemId];
			Item.StackSize = Stack.StackSize;
			Item.StackSource = Source;
			break;
		}
		case Type::VendorInfo:
			Vendor = std::move(std::get<FVendorInfo>(Event.Payload));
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
				if (Effect != Enchantments.end() && !IsCooldownOrVitae(Id))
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
