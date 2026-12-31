#include "AcCore/AcInventoryGameplay.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcCrafting.h"
#include "AcCore/AcShadowState.h"

#include <algorithm>
#include <limits>

namespace AcCore
{
	static constexpr uint32_t Openable = 0x01;
	static constexpr uint32_t CannotPickUp = 0x04;
	static constexpr uint32_t Creature = 0x10;
	static constexpr uint32_t CasterItemType = 1u << 15;
	static constexpr uint32_t HeldCasterLocation = 1u << 24;
	static constexpr uint32_t Container = 0x200;
	static constexpr uint32_t PlayerFlag = 0x08;
	static constexpr uint32_t DoorDescription = 0x1000;
	static constexpr uint32_t CapacityContainer = 1u << 23;
	static constexpr uint32_t NotUseable = 0x01;
	static constexpr uint32_t WieldedUse = 0x04;
	static constexpr uint32_t WieldLeft = 0x40000000u; // The description flag a Left-hand Tether sets.
	static constexpr uint32_t GameBoardItemType = 0x80000000u;

	static FInventoryDecision Refuse(EInventoryRefusal Refusal, uint32_t BlockingItemId = 0)
	{
		FInventoryDecision Decision{};
		Decision.Refusal = Refusal;
		Decision.BlockingItemId = BlockingItemId;
		return Decision;
	}

	static const FPublicWeenieDesc* FindDescription(const FShadowState& State, uint32_t Id)
	{
		const auto Found = State.GetObjects().find(Id);
		return Found == State.GetObjects().end() ? nullptr : &Found->second.Description.Weenie;
	}

	static const FShadowItem* FindItem(const FShadowState& State, uint32_t Id)
	{
		const auto Found = State.GetItems().find(Id);
		return Found == State.GetItems().end() ? nullptr : &Found->second;
	}

	static bool IsInside(const FShadowState& State, uint32_t Id, uint32_t Root)
	{
		if (Root == 0 || Root == Id)
		{
			return false;
		}
		for (size_t Remaining = State.GetItems().size(); Remaining > 0; --Remaining)
		{
			const FShadowItem* Item = FindItem(State, Id);
			if (!Item || !Item->ParentId)
			{
				return false;
			}
			if (Item->ParentId == Root)
			{
				return true;
			}
			Id = Item->ParentId;
		}
		return false;
	}

	static bool IsInTrade(const FShadowState& State, uint32_t Id, const FSalvagePanel* Salvage = nullptr)
	{
		return State.GetTrade().SelfItems.count(Id) != 0 || State.GetTrade().PartnerItems.count(Id) != 0 ||
			(Salvage && Salvage->IsStaged(Id));
	}

	FWieldedSpellEndowment FindWieldedSpellEndowment(const FShadowState& State)
	{
		const uint32_t PlayerId = State.GetPlayerId();
		if (!PlayerId)
		{
			return {};
		}
		for (const auto& [Id, Placement] : State.GetItems())
		{
			if (Placement.ParentId != PlayerId || !Placement.bWielded || !(Placement.WieldLocation & HeldCasterLocation))
			{
				continue;
			}
			const FPublicWeenieDesc* Item = FindDescription(State, Id);
			if (Item && (Item->ItemType & CasterItemType) && Item->SpellId && !IsInTrade(State, Id))
			{
				return {Id, Item->SpellId};
			}
		}
		return {};
	}

	static bool TakesPackSlot(const FPublicWeenieDesc& Description)
	{
		return (Description.ItemType & Container) != 0;
	}

	static bool OccupiesPackSlot(const FShadowState& State, uint32_t Id, const FShadowItem& Item)
	{
		if (Item.IsPackSlot)
		{
			return *Item.IsPackSlot;
		}
		const FPublicWeenieDesc* Description = FindDescription(State, Id);
		return Description && TakesPackSlot(*Description);
	}

	static uint32_t StackCount(const FShadowState& State, uint32_t Id, const FPublicWeenieDesc& Description)
	{
		const FShadowItem* Item = FindItem(State, Id);
		return std::max(1u, Item ? Item->StackSize.value_or(Description.StackSize) : Description.StackSize);
	}

	uint32_t FindStackForAutoMerge(const FShadowState& State, uint32_t ItemId, uint32_t ContainerId,
		uint32_t Quantity, const FSalvagePanel* Salvage)
	{
		const FPublicWeenieDesc* Source = FindDescription(State, ItemId);
		if (!Source || !Quantity)
		{
			return 0;
		}
		uint32_t BestId = 0;
		uint32_t BestOrdinal = std::numeric_limits<uint32_t>::max();
		for (const auto& [Id, Placement] : State.GetItems())
		{
			if (Id == ItemId || Placement.ParentId != ContainerId || Placement.bWielded || IsInTrade(State, Id, Salvage))
			{
				continue;
			}
			const FPublicWeenieDesc* Candidate = FindDescription(State, Id);
			const uint32_t Ordinal = Placement.InventoryOrdinal.value_or(std::numeric_limits<uint32_t>::max());
			if (Candidate && Candidate->WeenieClassId == Source->WeenieClassId && Candidate->MaxStackSize >= Quantity &&
				StackCount(State, Id, *Candidate) <= Candidate->MaxStackSize - Quantity && (!BestId || Ordinal < BestOrdinal))
			{
				BestId = Id;
				BestOrdinal = Ordinal;
			}
		}
		return BestId;
	}

	uint32_t FitMergeQuantity(const FShadowState& State, uint32_t TargetId, uint32_t Quantity)
	{
		const FPublicWeenieDesc* Target = FindDescription(State, TargetId);
		if (!Target)
		{
			return Quantity;
		}
		const uint32_t Count = StackCount(State, TargetId, *Target);
		return Count < Target->MaxStackSize ? std::min<uint32_t>(Quantity, Target->MaxStackSize - Count) : Quantity;
	}

	static int32_t CountOccupied(const FShadowState& State, uint32_t ContainerId, bool bPackSlots)
	{
		return static_cast<int32_t>(std::count_if(State.GetItems().begin(), State.GetItems().end(),
			[&State, ContainerId, bPackSlots](const auto& Entry)
			{
				return Entry.second.ParentId == ContainerId && !Entry.second.bWielded &&
					OccupiesPackSlot(State, Entry.first, Entry.second) == bPackSlots;
			}));
	}

	bool IsMainPackFull(const FShadowState& State)
	{
		const FPublicWeenieDesc* Player = FindDescription(State, State.GetPlayerId());
		return Player && Player->ItemCapacity > 0 &&
			CountOccupied(State, State.GetPlayerId(), false) >= Player->ItemCapacity;
	}

	static EInventoryRefusal CheckPlacement(const FShadowState& State, uint32_t ItemId,
		const FPublicWeenieDesc& Item, uint32_t DestinationId, uint32_t ExternalContainerId, bool bSplit)
	{
		const FPublicWeenieDesc* Destination = FindDescription(State, DestinationId);
		const bool bOwned = DestinationId == State.GetPlayerId() || IsInside(State, DestinationId, State.GetPlayerId());
		const bool bExternal = ExternalContainerId != 0 &&
			(DestinationId == ExternalContainerId || IsInside(State, DestinationId, ExternalContainerId));
		if (!Destination || !(bOwned || bExternal) || ItemId == DestinationId || IsInside(State, DestinationId, ItemId) ||
			IsInTrade(State, DestinationId) ||
			(DestinationId != State.GetPlayerId() && !(Destination->DescriptionFlags & Openable)))
		{
			return EInventoryRefusal::InvalidDestination;
		}
	if (Destination->HookType && Destination->HookItemTypes)
		{
			return EInventoryRefusal::Unsupported;
		}
		const bool bPackSlot = TakesPackSlot(Item);
		const int32_t Capacity = bPackSlot ? Destination->ContainerCapacity : Destination->ItemCapacity;
		if (Capacity == -1)
		{
			return EInventoryRefusal::None;
		}
		const auto Own = State.GetItems().find(ItemId);
		if (!bSplit && Own != State.GetItems().end() && Own->second.ParentId == DestinationId && !Own->second.bWielded)
		{
			return EInventoryRefusal::None;
		}
		return CountOccupied(State, DestinationId, bPackSlot) < Capacity ? EInventoryRefusal::None : EInventoryRefusal::ContainerFull;
	}

	static FInventoryDecision PlanHookPlacement(const FShadowState& State, const FInventoryIntent& Intent,
		const FPublicWeenieDesc& Item, uint32_t ExternalContainerId)
	{
		if (!ExternalContainerId || Intent.TargetId != ExternalContainerId ||
			Intent.DestinationId != ExternalContainerId || Intent.Slot || Intent.Quantity)
		{
			return Refuse(EInventoryRefusal::InvalidDestination);
		}
		const FPublicWeenieDesc* Hook = FindDescription(State, ExternalContainerId);
		if (!Hook || !(Hook->DescriptionFlags & Openable) || !Hook->HookType || !Hook->HookItemTypes ||
			IsInTrade(State, ExternalContainerId))
		{
			return Refuse(EInventoryRefusal::InvalidDestination);
		}
		if (Hook->ItemCapacity == 0 || Hook->ItemCapacity < -1 ||
			std::any_of(State.GetItems().begin(), State.GetItems().end(),
				[ExternalContainerId](const auto& Entry) { return Entry.second.ParentId == ExternalContainerId; }))
		{
			return Refuse(EInventoryRefusal::ContainerFull);
		}
		if (!Hook->HouseOwnerId || !(Item.HookType & Hook->HookType) || !(Item.ItemType & Hook->HookItemTypes))
		{
			return Refuse(EInventoryRefusal::HookIncompatible);
		}
		return {EInventoryRefusal::None, EInventoryActionType::PutInContainer,
			FPutInContainer{Intent.ItemId, ExternalContainerId, 0}};
	}

	static bool CanPlaceItem(const FShadowState& State, uint32_t Id, const FPublicWeenieDesc& Item, bool bOwned)
	{
		const FShadowItem* Placement = FindItem(State, Id);
		const uint32_t Parent = Placement ? Placement->ParentId : Item.ContainerId;
		const bool bWielded = Placement ? Placement->bWielded : Item.WielderId != 0;
		return !(Item.ItemType & Creature) && !(Item.DescriptionFlags & PlayerFlag) &&
			!((Item.DescriptionFlags & CannotPickUp) && Parent == 0 && !bWielded) &&
			(!bWielded || bOwned) && !(TakesPackSlot(Item) && Item.ContainerCapacity != 0);
	}

	static uint32_t FindCarriedPackStackForAutoMerge(const FShadowState& State, uint32_t ItemId,
		uint32_t Count, const FSalvagePanel* Salvage)
	{
		uint32_t TargetId = 0;
		uint32_t BestOrdinal = std::numeric_limits<uint32_t>::max();
		for (const auto& [PackId, Pack] : State.GetItems())
		{
			const uint32_t Ordinal = Pack.InventoryOrdinal.value_or(0);
			if (Pack.ParentId != State.GetPlayerId() || Pack.bWielded ||
				Ordinal >= BestOrdinal || !OccupiesPackSlot(State, PackId, Pack) || IsInTrade(State, PackId, Salvage))
			{
				continue;
			}
			if (const uint32_t StackId = FindStackForAutoMerge(State, ItemId, PackId, Count, Salvage))
			{
				TargetId = StackId;
				BestOrdinal = Ordinal;
			}
		}
		return TargetId;
	}

	static FInventoryDecision PlaceInBackpack(const FShadowState& State, uint32_t Id, const FPublicWeenieDesc& Item,
		uint32_t OpenPackId = 0, uint32_t SourcePackId = 0, uint32_t ExternalContainerId = 0,
		const FSalvagePanel* Salvage = nullptr, bool bSearchExternalStacks = false)
	{
		const uint32_t PlayerId = State.GetPlayerId();
		const FShadowItem* Placement = FindItem(State, Id);
		const bool bOnGround = Placement ? !Placement->ParentId && !Placement->bWielded :
			!Item.ContainerId && !Item.WielderId;
		const bool bCanAutoMerge = bOnGround || IsInside(State, Id, ExternalContainerId);
		const bool bSearchCarriedPacks = Item.MaxStackSize > 1u &&
			(bOnGround || (bSearchExternalStacks && bCanAutoMerge));
		const uint32_t Count = StackCount(State, Id, Item);
		const auto AutoMerge = [&](uint32_t ContainerId)
		{
			return bCanAutoMerge ? FindStackForAutoMerge(State, Id, ContainerId, Count, Salvage) : 0u;
		};
		const FShadowItem* OpenPack = OpenPackId && OpenPackId != PlayerId ? FindItem(State, OpenPackId) : nullptr;
		const bool bHasOpenPack = OpenPack && OpenPack->ParentId == PlayerId && !OpenPack->bWielded &&
			OccupiesPackSlot(State, OpenPackId, *OpenPack);
		if (const uint32_t Target = bHasOpenPack && !bSearchCarriedPacks ? AutoMerge(OpenPackId) : 0u)
		{
			return {EInventoryRefusal::None, EInventoryActionType::MergeStacks,
				FStackMerge{Id, Target, static_cast<int32_t>(Count)}};
		}
		const bool bPlaceInOpenPack = bHasOpenPack &&
			CheckPlacement(State, Id, Item, OpenPackId, 0, false) == EInventoryRefusal::None;
		// A preferred stack pickup searches main, then side packs in slot order.
		if (bPlaceInOpenPack && !bSearchCarriedPacks)
		{
			return {EInventoryRefusal::None, EInventoryActionType::PutInContainer, FPutInContainer{Id, OpenPackId, 0}};
		}
		uint32_t ExistingStack = AutoMerge(PlayerId);
		if (!ExistingStack && bSearchCarriedPacks)
		{
			ExistingStack = FindCarriedPackStackForAutoMerge(State, Id, Count, Salvage);
		}
		if (ExistingStack)
		{
			return {EInventoryRefusal::None, EInventoryActionType::MergeStacks,
				FStackMerge{Id, ExistingStack, static_cast<int32_t>(Count)}};
		}
		if (bPlaceInOpenPack)
		{
			return {EInventoryRefusal::None, EInventoryActionType::PutInContainer, FPutInContainer{Id, OpenPackId, 0}};
		}
		const EInventoryRefusal Failure = CheckPlacement(State, Id, Item, PlayerId, 0, false);
		if (Failure == EInventoryRefusal::None)
		{
			return {EInventoryRefusal::None, EInventoryActionType::PutInContainer, FPutInContainer{Id, PlayerId, 0}};
		}
		if (Failure != EInventoryRefusal::ContainerFull)
		{
			return Refuse(Failure);
		}
		uint32_t PackId = 0;
		uint32_t PackOrdinal = std::numeric_limits<uint32_t>::max();
		uint32_t MergeTarget = 0;
		for (const auto& [CandidateId, Candidate] : State.GetItems())
		{
			const uint32_t Ordinal = Candidate.InventoryOrdinal.value_or(0);
			const uint32_t CandidateMerge = AutoMerge(CandidateId);
			if (CandidateId != SourcePackId && Candidate.ParentId == PlayerId && !Candidate.bWielded && Ordinal < PackOrdinal &&
				OccupiesPackSlot(State, CandidateId, Candidate) &&
				(CandidateMerge || CheckPlacement(State, Id, Item, CandidateId, 0, false) == EInventoryRefusal::None))
			{
				PackId = CandidateId;
				PackOrdinal = Ordinal;
				MergeTarget = CandidateMerge;
			}
		}
		if (!PackId)
		{
			return Refuse(Failure);
		}
		if (MergeTarget)
		{
			return {EInventoryRefusal::None, EInventoryActionType::MergeStacks,
				FStackMerge{Id, MergeTarget, static_cast<int32_t>(Count)}};
		}
		return {EInventoryRefusal::None, EInventoryActionType::PutInContainer, FPutInContainer{Id, PackId, 0}};
	}

	static constexpr uint32_t MeleeWeaponLocation = 0x00100000u;
	static constexpr uint32_t OffHandLocation = 0x00200000u;
	static constexpr uint32_t MissileWeaponLocation = 1u << 22;
	static constexpr uint32_t AmmoLocation = 1u << 23;
	static constexpr uint32_t TwoHandedLocation = 0x02000000u;
	static constexpr uint32_t WeaponReadyLocations = 0x03500000u;
	static constexpr uint32_t RightWristLocation = 0x00020000u;
	static constexpr uint32_t WristLocations = 0x00030000u;
	static constexpr uint32_t RightFingerLocation = 0x00080000u;
	static constexpr uint32_t FingerLocations = 0x000C0000u;
	static constexpr uint32_t ReplaceableAccessoryLocations = 0x74008000u; // Necklace, trinket and Aetheria.
	static constexpr uint32_t WearLocations = 0x08007FFFu;
	static constexpr uint32_t AutoWearDollLocations = 0x080001FFu;

	static uint32_t ChooseAutomaticWieldLocation(const FShadowState& State, uint32_t Id, uint32_t Locations)
	{
		if (Locations & WeaponReadyLocations)
		{
			return Locations & ~OffHandLocation;
		}
		const uint32_t Preferred = Locations == WristLocations ? RightWristLocation :
			Locations == FingerLocations ? RightFingerLocation : 0;
		if (!Preferred)
		{
			return Locations;
		}
		uint32_t Occupied = 0;
		for (const auto& [OtherId, Other] : State.GetItems())
		{
			if (OtherId != Id && Other.bWielded && Other.ParentId == State.GetPlayerId())
			{
				Occupied |= Other.WieldLocation;
			}
		}
		const uint32_t Available = Locations & ~Occupied;
		return (Available & Preferred) ? Preferred : Available;
	}

	static bool BlocksOffHand(uint32_t Location, const FPublicWeenieDesc* Item)
	{
		return (Location & TwoHandedLocation) || (Item &&
			(Item->CombatUse == 5 || (Item->CombatUse == 2 && Item->AmmoType) ||
				(Item->ItemType & CasterItemType)));
	}

	uint32_t FindEquippedWeaponBlockingOffHand(const FShadowState& State)
	{
		for (const auto& [Id, Item] : State.GetItems())
		{
			if (Item.bWielded && Item.ParentId == State.GetPlayerId() &&
				(Item.WieldLocation & WeaponReadyLocations) &&
				BlocksOffHand(Item.WieldLocation, FindDescription(State, Id)))
			{
				return Id;
			}
		}
		return 0;
	}

	static FInventoryDecision PlanWornAmmoMerge(const FShadowState& State, uint32_t Id,
		const FPublicWeenieDesc& Item, uint32_t WornId, uint32_t Quantity)
	{
		for (const auto& [WeaponId, Weapon] : State.GetItems())
		{
			if (Weapon.bWielded && Weapon.ParentId == State.GetPlayerId() &&
				(Weapon.WieldLocation & MissileWeaponLocation))
			{
				const FPublicWeenieDesc* Launcher = FindDescription(State, WeaponId);
				if (Launcher && Launcher->AmmoType && Item.AmmoType && Launcher->AmmoType != Item.AmmoType)
				{
					return Refuse(EInventoryRefusal::AmmoIncompatibleWithLauncher, WeaponId);
				}
			}
		}
		const FPublicWeenieDesc* Worn = FindDescription(State, WornId);
		if (!Worn || IsInTrade(State, WornId))
		{
			return Refuse(EInventoryRefusal::InvalidTarget);
		}
		if (!Item.WeenieClassId || Item.WeenieClassId != Worn->WeenieClassId)
		{
			// CPlayerSystem::AutoWield: ammunition that cannot merge into the worn stack makes that
			// stack the blocker, which goes to the backpack before the new stack is wielded. Virindi
			// Tank equips its chosen arrows this way and retried forever on a refusal (MATTEKAR-17).
			FInventoryDecision Stow = PlaceInBackpack(State, WornId, *Worn);
			Stow.bAnnounceWieldStow = Stow.Type == EInventoryActionType::PutInContainer;
			return Stow;
		}
		const uint32_t WornCount = StackCount(State, WornId, *Worn);
		if (WornCount >= Worn->MaxStackSize || Quantity > Worn->MaxStackSize - WornCount)
		{
			return Refuse(EInventoryRefusal::InvalidQuantity);
		}
		return {EInventoryRefusal::None, EInventoryActionType::MergeStacks,
			FStackMerge{Id, WornId, static_cast<int32_t>(Quantity)}};
	}

	static FInventoryDecision PlanWield(const FShadowState& State, uint32_t Id, const FPublicWeenieDesc& Item,
		uint32_t RequestedLocations, uint32_t Quantity, bool bExplicitSlot = false)
	{
		// Use wears clothing and armour as a whole. Some doll places use that same
		// path after validating the selected place; the rest choose a wield slot.
		const bool bAutoWear = RequestedLocations != 0 && (bExplicitSlot
			? (RequestedLocations & AutoWearDollLocations) != 0
			: RequestedLocations == Item.ValidLocations && (RequestedLocations & ~WearLocations) == 0);
		uint32_t Locations = RequestedLocations;
		if (bAutoWear)
		{
			Locations = Item.ValidLocations;
		}
		else if (!bExplicitSlot)
		{
			Locations = ChooseAutomaticWieldLocation(State, Id, RequestedLocations);
		if (Locations == 0 && (RequestedLocations == WristLocations || RequestedLocations == FingerLocations))
		{
			return Refuse(EInventoryRefusal::JewellerySlotsOccupied);
		}
		}
		const FShadowItem* Placement = FindItem(State, Id);
		const bool bOffHandSlot = bExplicitSlot && Locations == OffHandLocation;
		const bool bMeleeInOffHand = bOffHandSlot && (Item.ValidLocations & MeleeWeaponLocation) != 0;
		if (!Locations || (!bMeleeInOffHand && (Locations & Item.ValidLocations) != Locations) ||
			(Placement && Placement->WieldLocation == Locations))
		{
			return Refuse(EInventoryRefusal::InvalidDestination);
		}
		const uint32_t Count = StackCount(State, Id, Item);
		const bool bSplit = Quantity != 0 && Quantity < Count;
		if (Quantity > Count || Quantity > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
			(bSplit && (!Placement || Placement->bWielded || OccupiesPackSlot(State, Id, *Placement))))
		{
			return Refuse(EInventoryRefusal::InvalidQuantity);
		}
		const bool bWantsOffHand = Locations == OffHandLocation;
		if (bWantsOffHand && FindEquippedWeaponBlockingOffHand(State))
		{
			return Refuse(EInventoryRefusal::OffHandBlockedByReadyWeapon);
		}
		// Retail's weapon-ready slot spans melee, missile, caster and two-handed
		// locations. Stow its occupant before retrying the desired wield.
		const bool bWantsReadyWeapon = (Locations & WeaponReadyLocations) != 0;
		const bool bClearsOffHand = bWantsOffHand || (bWantsReadyWeapon && BlocksOffHand(Locations, &Item));
	const bool bPairedJewellerySlot = (Locations & (WristLocations | FingerLocations)) != 0 &&
		(Locations & (Locations - 1u)) == 0;
	const bool bAccessorySlot = (Locations & ReplaceableAccessoryLocations) != 0 &&
		(Locations & (Locations - 1u)) == 0;
		uint32_t OffHandBlocker = 0;
		uint32_t AmmoBlocker = 0;
		for (const auto& [OtherId, Other] : State.GetItems())
		{
			if (OtherId == Id || !Other.bWielded || Other.ParentId != State.GetPlayerId())
			{
				continue;
			}
			if (bAutoWear)
			{
				const FPublicWeenieDesc* Worn = FindDescription(State, OtherId);
				if (Worn && (Item.Priority & Worn->Priority) != 0)
				{
					return Refuse(EInventoryRefusal::ClothingOverlap, OtherId);
				}
				continue;
			}
			if (bWantsReadyWeapon && (Other.WieldLocation & WeaponReadyLocations))
			{
				const FPublicWeenieDesc* Blocker = FindDescription(State, OtherId);
				return Blocker ? PlaceInBackpack(State, OtherId, *Blocker) : Refuse(EInventoryRefusal::MissingObject);
			}
			if ((Other.WieldLocation & OffHandLocation) && bClearsOffHand)
			{
				OffHandBlocker = OtherId;
			}
			else if (bWantsReadyWeapon && Item.AmmoType && (Other.WieldLocation & AmmoLocation))
			{
				const FPublicWeenieDesc* Ammo = FindDescription(State, OtherId);
				if (Ammo && Ammo->AmmoType != Item.AmmoType)
				{
					AmmoBlocker = OtherId;
				}
			}
			else if ((Locations & Other.WieldLocation) != 0)
			{
			if (Locations == AmmoLocation)
				{
				return PlanWornAmmoMerge(State, Id, Item, OtherId, Quantity ? Quantity : Count);
			}
			if ((Locations & WearLocations) != 0)
			{
				return Refuse(EInventoryRefusal::ClothingOverlap, OtherId);
			}
			if (!bPairedJewellerySlot && !bAccessorySlot)
			{
				return Refuse(EInventoryRefusal::InvalidDestination);
				}
				const FPublicWeenieDesc* Blocker = FindDescription(State, OtherId);
				if (!Blocker)
				{
					return Refuse(EInventoryRefusal::MissingObject);
				}
				FInventoryDecision Stow = PlaceInBackpack(State, OtherId, *Blocker);
			Stow.bAnnounceWieldStow = Stow.Type == EInventoryActionType::PutInContainer;
			Stow.bChooseWieldSlotAfterStow = Stow.bAnnounceWieldStow && bPairedJewellerySlot;
				return Stow;
			}
		}
		if (const uint32_t BlockerId = OffHandBlocker ? OffHandBlocker : AmmoBlocker)
		{
			const FPublicWeenieDesc* Blocker = FindDescription(State, BlockerId);
			return Blocker ? PlaceInBackpack(State, BlockerId, *Blocker) : Refuse(EInventoryRefusal::MissingObject);
		}
		const FWieldItem Wield{Id, Locations};
		return bSplit ? FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::SplitToWield,
			FSplitToWield{Wield, static_cast<int32_t>(Quantity)}} :
			FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::GetAndWield, Wield};
	}

	static FInventoryDecision PlanUseRequest(const FShadowState& State, const FInventoryIntent& Intent,
		const FPublicWeenieDesc& Item, bool bOwned, bool bWielded, const FSalvagePanel* Salvage)
	{
		if (Item.ItemType & (GameBoardItemType | SalvageToolItemType))
		{
			return Refuse(EInventoryRefusal::Unsupported);
		}
		const uint32_t SourceUse = Item.Useability & 0xFFFF;
		const uint32_t TargetUse = Item.Useability >> 16;
		if (!(SourceUse & 0x38) && (SourceUse & WieldedUse) && !bWielded)
		{
			return Refuse(EInventoryRefusal::MustWield);
		}
		if (!TargetUse && (!SourceUse || (SourceUse & NotUseable)))
		{
			return Refuse(Intent.Kind == EInventoryIntent::Use && (Item.DescriptionFlags & DoorDescription) ?
				EInventoryRefusal::DoorNotOperable : EInventoryRefusal::NotUseable);
		}
		if (TargetUse == 0)
		{
			return Intent.Kind == EInventoryIntent::UseOnTarget ? Refuse(EInventoryRefusal::InvalidTarget) :
				FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::Use, Intent.ItemId};
		}
		if (!Intent.TargetId)
		{
			return Refuse(EInventoryRefusal::RequiresTarget);
		}
		const FPublicWeenieDesc* Target = FindDescription(State, Intent.TargetId);
		const uint32_t PlayerId = State.GetPlayerId();
		const bool bTargetOwned = Intent.TargetId == PlayerId || State.IsItemOwned(Intent.TargetId);
		if (CheckTargetedItemUse(PlayerId, {Intent.ItemId, &Item, bOwned},
			{Intent.TargetId, Target, bTargetOwned, IsInTrade(State, Intent.TargetId, Salvage)}) != ECraftTargetRefusal::None)
		{
			return Refuse(EInventoryRefusal::InvalidTarget);
		}
		return {EInventoryRefusal::None, EInventoryActionType::UseWithTarget,
			FUseWithTarget{Intent.ItemId, Intent.TargetId}};
	}

	std::optional<bool> IsUseTargetCompatible(const FShadowState& State, uint32_t SourceId, uint32_t TargetId,
		const FSalvagePanel* Salvage)
	{
		const FPublicWeenieDesc* Source = SourceId ? FindDescription(State, SourceId) : nullptr;
		const FPublicWeenieDesc* Target = TargetId ? FindDescription(State, TargetId) : nullptr;
		const uint32_t PlayerId = State.GetPlayerId();
		if (!Source || !TargetId || (!Target && TargetId != PlayerId))
		{
			return std::nullopt;
		}
		const auto IsOwned = [&State, PlayerId](uint32_t Id) { return Id == PlayerId || State.IsItemOwned(Id); };
		return CheckTargetedItemUse(PlayerId, {SourceId, Source, IsOwned(SourceId)},
			{TargetId, Target, IsOwned(TargetId), IsInTrade(State, TargetId, Salvage)}) == ECraftTargetRefusal::None;
	}

	bool IsAimTarget(const FShadowState& State, uint32_t SourceId, uint32_t TargetId, const FSalvagePanel* Salvage)
	{
		constexpr uint32_t HealerDescription = 0x10000;
		constexpr uint32_t LockpickDescription = 0x20000;
		constexpr uint32_t CorpseDescription = 0x2000;
		constexpr uint32_t KeyItemType = 0x4000;
		if (SourceId == TargetId || !IsUseTargetCompatible(State, SourceId, TargetId, Salvage).value_or(false))
		{
			return false;
		}
		if (TargetId == State.GetPlayerId())
		{
			return true;
		}
		const FPublicWeenieDesc& Source = *FindDescription(State, SourceId);
		const FPublicWeenieDesc& Target = *FindDescription(State, TargetId);
		if (Source.DescriptionFlags & HealerDescription)
		{
			return (Target.DescriptionFlags & PlayerFlag) != 0;
		}
		if ((Source.ItemType & KeyItemType) || (Source.DescriptionFlags & LockpickDescription))
		{
			return (Target.DescriptionFlags & DoorDescription) ||
				((Target.ItemType & Container) && !(Target.DescriptionFlags & CorpseDescription));
		}
		return true;
	}

	bool IsLockedContainer(const FShadowState& State, uint32_t ItemId)
	{
		const FPublicWeenieDesc* Item = FindDescription(State, ItemId);
		return Item && !IsInside(State, ItemId, State.GetPlayerId()) && !(Item->ItemType & Creature) &&
			!(Item->DescriptionFlags & Openable) &&
			(Item->ItemCapacity || Item->ContainerCapacity || (Item->DescriptionFlags & CapacityContainer));
	}

	bool IsGiveTarget(const FShadowState& State, uint32_t TargetId)
	{
		constexpr uint32_t AttackableDescription = 0x10;
		constexpr uint32_t VendorDescription = 0x200;
		const FPublicWeenieDesc* Target = TargetId == State.GetPlayerId() ? nullptr : FindDescription(State, TargetId);
		return Target && (Target->ItemType & Creature) &&
			((Target->DescriptionFlags & (PlayerFlag | VendorDescription)) ||
				!((Target->DescriptionFlags & AttackableDescription) || Target->PetOwnerId));
	}

	bool CanBeOfferedItems(const FShadowState& State, uint32_t TargetId)
	{
		const FPublicWeenieDesc* Target = TargetId == State.GetPlayerId() ? nullptr : FindDescription(State, TargetId);
		return Target && (Target->ItemType & Creature);
	}

	static bool CanUseToMoveItem(const FPublicWeenieDesc& Item)
	{
		return !(Item.ItemType & Creature) && !(Item.DescriptionFlags & (PlayerFlag | CannotPickUp)) &&
			!(Item.ItemCapacity || Item.ContainerCapacity || (Item.DescriptionFlags & CapacityContainer));
	}

	static FInventoryDecision PlanUse(const FShadowState& State, const FInventoryIntent& Intent,
		const FPublicWeenieDesc& Item, bool bOwned, uint32_t ExternalContainerId, const FSalvagePanel* Salvage)
	{
		const FShadowItem* Placement = FindItem(State, Intent.ItemId);
		const uint32_t Parent = Placement ? Placement->ParentId : Item.ContainerId;
		const bool bWielded = Placement ? Placement->bWielded : Item.WielderId != 0;
		const bool bUseOnTarget = Intent.Kind == EInventoryIntent::UseOnTarget;
		if (State.GetVendor() && Parent == State.GetVendor()->VendorId)
		{
			return Refuse(EInventoryRefusal::InvalidItem);
		}
		if (Intent.ItemId == State.GetPlayerId())
		{
			// Retail silently completes the local player's non-useable self-use.
			return !bUseOnTarget && Item.Useability == NotUseable ?
				FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::None, {}, EInventoryLocalAction::NoOp} :
				Refuse(EInventoryRefusal::InvalidItem);
		}
		if (!bUseOnTarget && (Item.ItemType & GameBoardItemType))
		{
			return {EInventoryRefusal::None, EInventoryActionType::None, {}, EInventoryLocalAction::BeginChess};
		}
		if (!bUseOnTarget && bOwned && (Item.ItemType & SalvageToolItemType))
		{
			return {EInventoryRefusal::None, EInventoryActionType::None, {}, EInventoryLocalAction::OpenSalvage};
		}
		if (Intent.Presentation == EInventoryPresentation::DecalUseItem && bOwned && bWielded &&
			(Item.ItemType & CasterItemType))
		{
			// Decal's mode-zero UseItem equips a carried caster. Once wielded, it uses the item
			// if it has a use action and otherwise leaves it in hand. CastAway repeats this call.
			return Item.Useability == NotUseable
				? FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::None, {}, EInventoryLocalAction::NoOp}
				: PlanUseRequest(State, Intent, Item, bOwned, bWielded, Salvage);
		}
		if (!bUseOnTarget && CanUseToMoveItem(Item) &&
			((Parent == 0 && !bWielded) || (bOwned && bWielded) ||
				(ExternalContainerId && Parent == ExternalContainerId && !bWielded)))
		{
			return PlaceInBackpack(State, Intent.ItemId, Item, bOwned ? 0 : Intent.OpenPackId,
				0, ExternalContainerId, Salvage);
		}
		if (!bUseOnTarget && bOwned && !bWielded && Item.ValidLocations)
		{
			if ((Item.DescriptionFlags & WieldLeft) && (Item.ValidLocations & (MeleeWeaponLocation | OffHandLocation)))
			{
				// CPlayerSystem::UsingItem passes AutoWield the left side for a tethered weapon, which still
				// lists only its main-hand location (#9547). The off hand's occupant is stowed, never the main hand's.
				FInventoryDecision Decision = PlanWield(State, Intent.ItemId, Item, OffHandLocation, Intent.Quantity, true);
				Decision.bWieldOffHandAfterStow = Decision.Type == EInventoryActionType::PutInContainer;
				return Decision;
			}
			return PlanWield(State, Intent.ItemId, Item, Item.ValidLocations, Intent.Quantity);
		}
		return PlanUseRequest(State, Intent, Item, bOwned, bWielded, Salvage);
	}

	static FInventoryDecision PlanTradeOfferAction(const FShadowState& State, const FInventoryIntent& Intent,
		const FPublicWeenieDesc& Item, bool bOwnOffer, bool bOwned, uint32_t ExternalContainerId,
		const FSalvagePanel* Salvage)
	{
		if (Intent.Kind == EInventoryIntent::PickUp)
		{
			return Refuse(bOwnOffer ? EInventoryRefusal::PlacingOwnTradeOffer :
				EInventoryRefusal::PlacingPartnerTradeOffer);
		}
		if (bOwnOffer && Intent.Kind == EInventoryIntent::Drop)
		{
			return Refuse(EInventoryRefusal::DroppingOwnTradeOffer);
		}
		if (Intent.Kind != EInventoryIntent::Use)
		{
			return Refuse(EInventoryRefusal::InvalidItem);
		}
		if (!bOwnOffer)
		{
			const FInventoryDecision Use = PlanUseRequest(State, Intent, Item, false, Item.WielderId != 0, Salvage);
			return Use.Type == EInventoryActionType::Use ? Use : Refuse(EInventoryRefusal::PartnerTradeOfferNotUseable);
		}
		if (bOwned)
		{
			const FShadowItem* Placement = FindItem(State, Intent.ItemId);
			if (Placement && Placement->bWielded && CanUseToMoveItem(Item))
			{
				return Refuse(EInventoryRefusal::PlacingOwnTradeOffer);
			}
			const FInventoryDecision Use = PlanUse(State, Intent, Item, true, ExternalContainerId, Salvage);
			// The checked whole-item equip keeps the same IID in the offer. Stow, split and merge do not qualify.
			if (Use.Type == EInventoryActionType::GetAndWield)
			{
				return Use;
			}
		}
		return Refuse(EInventoryRefusal::UsingOwnTradeOffer);
	}

	FInventoryDecision PlanInventoryAction(const FShadowState& State, const FInventoryIntent& Intent,
		uint32_t ExternalContainerId, const FSalvagePanel* Salvage)
	{
		const FPublicWeenieDesc* Item = FindDescription(State, Intent.ItemId);
		if (!Item || !Intent.ItemId || !State.GetPlayerId())
		{
			return Refuse(EInventoryRefusal::MissingObject);
		}
		const bool bOwned = IsInside(State, Intent.ItemId, State.GetPlayerId());
		if (Salvage && Salvage->IsStaged(Intent.ItemId))
		{
			return Refuse(EInventoryRefusal::InvalidItem);
		}
		const FShadowTrade& Trade = State.GetTrade();
		const bool bOwnOffer = Trade.SelfItems.count(Intent.ItemId) != 0;
		if (bOwnOffer || Trade.PartnerItems.count(Intent.ItemId) != 0)
		{
			return PlanTradeOfferAction(State, Intent, *Item, bOwnOffer, bOwned, ExternalContainerId, Salvage);
		}
		if (Intent.Kind == EInventoryIntent::Use || Intent.Kind == EInventoryIntent::UseOnTarget)
		{
			return PlanUse(State, Intent, *Item, bOwned, ExternalContainerId, Salvage);
		}
		if (Intent.Kind == EInventoryIntent::UseEndowment)
		{
			const FWieldedSpellEndowment Endowment = FindWieldedSpellEndowment(State);
			if (GetPlayerCombatMode(State) != ECombatMode::Magic ||
				Endowment.ItemId != Intent.ItemId || Endowment.SpellId != Intent.EndowmentSpellId)
			{
				return Refuse(EInventoryRefusal::InvalidItem);
			}
			// Cast on the spell bar uses the item without running the ordinary unwield branch.
			return PlanUseRequest(State, Intent, *Item, true, true, Salvage);
		}
		if (Intent.Kind == EInventoryIntent::CloseContainer)
		{
			return Intent.ItemId == ExternalContainerId ?
				FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::Use, Intent.ItemId} :
				Refuse(EInventoryRefusal::InvalidDestination);
		}
		if (!CanPlaceItem(State, Intent.ItemId, *Item, bOwned))
		{
			return Refuse(EInventoryRefusal::InvalidItem);
		}
		const FShadowItem* Placement = FindItem(State, Intent.ItemId);
		const uint32_t Parent = Placement ? Placement->ParentId : Item->ContainerId;
		const bool bAvailable = bOwned || !Parent || IsInside(State, Intent.ItemId, ExternalContainerId);
		const uint32_t Count = StackCount(State, Intent.ItemId, *Item);
		const bool bValidQuantity = Intent.Quantity > 0 && Intent.Quantity <= Count &&
			Intent.Quantity <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max());
		switch (Intent.Kind)
		{
		case EInventoryIntent::PickUp:
			if (bOwned && Placement)
			{
				if (Placement->bWielded)
				{
					return PlaceInBackpack(State, Intent.ItemId, *Item);
				}
				const bool bInMainPack = Parent == State.GetPlayerId();
				if (bInMainPack && OccupiesPackSlot(State, Intent.ItemId, *Placement))
				{
					return Refuse(EInventoryRefusal::InvalidItem);
				}
				// Move to Inventory can merge a carried stack even when it is already in the main pack.
				if (const uint32_t Target = FindStackForAutoMerge(State, Intent.ItemId, State.GetPlayerId(), Count, Salvage))
				{
					return {EInventoryRefusal::None, EInventoryActionType::MergeStacks,
						FStackMerge{Intent.ItemId, Target, static_cast<int32_t>(Count)}};
				}
				if (bInMainPack && Item->MaxStackSize <= 1 && Placement->InventoryOrdinal.value_or(0) > 0)
				{
					return PlaceInBackpack(State, Intent.ItemId, *Item);
				}
				if (bInMainPack || (Parent == Intent.OpenPackId && Item->MaxStackSize <= 1))
				{
					return {EInventoryRefusal::None, EInventoryActionType::None, {}, EInventoryLocalAction::NoOp};
				}
				return PlaceInBackpack(State, Intent.ItemId, *Item, 0, Parent);
			}
			return bAvailable && !bOwned ? PlaceInBackpack(State, Intent.ItemId, *Item, Intent.OpenPackId,
				0, ExternalContainerId, Salvage, /*bSearchExternalStacks=*/true) :
				Refuse(EInventoryRefusal::InvalidItem);
		case EInventoryIntent::Stow:
			return bOwned ? PlaceInBackpack(State, Intent.ItemId, *Item) : Refuse(EInventoryRefusal::InvalidItem);
		case EInventoryIntent::Wield:
			return bOwned ? PlanWield(State, Intent.ItemId, *Item,
				Intent.Slot ? Intent.Slot : Item->ValidLocations, Intent.Quantity) :
				Refuse(EInventoryRefusal::InvalidItem);
		case EInventoryIntent::WieldSlot:
		{
			const uint32_t Locations = Intent.Slot == OffHandLocation ? Intent.Slot : Intent.Slot & Item->ValidLocations;
			return bOwned ? PlanWield(State, Intent.ItemId, *Item, Locations, Intent.Quantity, true) :
				Refuse(EInventoryRefusal::InvalidItem);
		}
		case EInventoryIntent::PlaceOnHook:
			if (!bOwned || !Placement || Placement->bWielded || OccupiesPackSlot(State, Intent.ItemId, *Placement))
			{
				return Refuse(EInventoryRefusal::InvalidItem);
			}
			return PlanHookPlacement(State, Intent, *Item, ExternalContainerId);
		case EInventoryIntent::Move:
		case EInventoryIntent::SplitToContainer:
		{
			if (!bAvailable || Intent.Slot > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
			{
				return Refuse(EInventoryRefusal::InvalidItem);
			}
			if (Intent.Kind == EInventoryIntent::SplitToContainer && !bValidQuantity)
			{
				return Refuse(EInventoryRefusal::InvalidQuantity);
			}
			const bool bSplit = Intent.Kind == EInventoryIntent::SplitToContainer && Intent.Quantity < Count;
			const EInventoryRefusal Failure = CheckPlacement(State, Intent.ItemId, *Item,
				Intent.DestinationId, ExternalContainerId, bSplit);
			if ((Failure == EInventoryRefusal::None || Failure == EInventoryRefusal::ContainerFull) && !bOwned &&
				IsInside(State, Intent.ItemId, ExternalContainerId) &&
				(Intent.DestinationId == State.GetPlayerId() || IsInside(State, Intent.DestinationId, State.GetPlayerId())))
			{
				const uint32_t Quantity = bSplit ? Intent.Quantity : Count;
				if (const uint32_t Target = FindStackForAutoMerge(State, Intent.ItemId, Intent.DestinationId, Quantity, Salvage))
				{
					return {EInventoryRefusal::None, EInventoryActionType::MergeStacks,
						FStackMerge{Intent.ItemId, Target, static_cast<int32_t>(Quantity)}};
				}
			}
			if (Failure != EInventoryRefusal::None)
			{
				return Refuse(Failure);
			}
			const FPutInContainer Put{Intent.ItemId, Intent.DestinationId, static_cast<int32_t>(Intent.Slot)};
			return bSplit ? FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::SplitToContainer,
				FSplitToContainer{Put, static_cast<int32_t>(Intent.Quantity)}} :
				FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::PutInContainer, Put};
		}
		case EInventoryIntent::Drop:
			if (!bOwned || !bValidQuantity)
			{
				return Refuse(bOwned ? EInventoryRefusal::InvalidQuantity : EInventoryRefusal::InvalidItem);
			}
			return Intent.Quantity == Count ?
				FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::Drop, Intent.ItemId} :
				FInventoryDecision{EInventoryRefusal::None, EInventoryActionType::SplitToGround,
					FSplitToGround{Intent.ItemId, static_cast<int32_t>(Intent.Quantity)}};
		case EInventoryIntent::Give:
			if (!bOwned || !bValidQuantity || Intent.TargetId == State.GetPlayerId() || !FindDescription(State, Intent.TargetId))
			{
				return Refuse(EInventoryRefusal::InvalidTarget);
			}
			return {EInventoryRefusal::None, EInventoryActionType::Give,
				FGiveItem{Intent.TargetId, Intent.ItemId, Intent.Quantity}};
		case EInventoryIntent::Merge:
		case EInventoryIntent::MergeFromGround:
		{
			const FPublicWeenieDesc* Target = FindDescription(State, Intent.TargetId);
			const bool bGroundMerge = Intent.Kind == EInventoryIntent::MergeFromGround;
			const FShadowItem* TargetPlacement = bGroundMerge ? FindItem(State, Intent.TargetId) : nullptr;
			const bool bSourceWielded = Placement ? Placement->bWielded : Item->WielderId != 0;
			const bool bValidSource = bGroundMerge
				? !bOwned && !Parent && !bSourceWielded && Item->WeenieClassId && Item->MaxStackSize > 1u
				: bOwned;
			if (!bValidSource || !Target || Intent.ItemId == Intent.TargetId ||
				IsInTrade(State, Intent.TargetId, bGroundMerge ? Salvage : nullptr) ||
				(bGroundMerge && (!TargetPlacement || TargetPlacement->bWielded)) ||
				!IsInside(State, Intent.TargetId, State.GetPlayerId()) || Item->WeenieClassId != Target->WeenieClassId)
			{
				return Refuse(EInventoryRefusal::InvalidTarget);
			}
			const uint32_t DestinationCount = StackCount(State, Intent.TargetId, *Target);
			if (!bValidQuantity || DestinationCount >= Target->MaxStackSize ||
				Intent.Quantity > Target->MaxStackSize - DestinationCount)
			{
				return Refuse(EInventoryRefusal::InvalidQuantity);
			}
			return {EInventoryRefusal::None, EInventoryActionType::MergeStacks,
				FStackMerge{Intent.ItemId, Intent.TargetId, static_cast<int32_t>(Intent.Quantity)}};
		}
		default:
			return Refuse(EInventoryRefusal::Unsupported);
		}
	}
}
