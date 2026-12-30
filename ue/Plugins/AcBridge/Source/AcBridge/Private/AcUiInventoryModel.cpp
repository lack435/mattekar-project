#include "AcUiInventoryModel.h"
#include "AcInventoryDomain.h"
#include "AcUiModel.h" // ADR 0017 P9b2: FAcUiAppraisal full definition for ApplyAppraisalToDetail.

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

FAcUiInventoryTransferRequest UAcUiInventoryModel::MakeTransferRequest(
	EAcInventoryTransferAction Action, int64 SourceIid, int64 TargetIid,
	int32 Quantity) const
{
	FAcUiInventoryTransferRequest Request;
	Request.Action = Action;
	Request.ExpectedBridgeEpoch = BridgeEpoch;
	Request.ExpectedPlayerEpoch = PlayerEpoch;
	Request.ExpectedInventoryGeneration = Generation;
	Request.SourceIid = SourceIid;
	Request.TargetIid = TargetIid;
	Request.Quantity = Quantity;
	return Request;
}

FAcUiInventoryTransferDecision UAcUiInventoryModel::EvaluateTransfer(
	const FAcUiInventoryTransferRequest& Request) const
{
	if (ActionOwner != nullptr)
	{
		return ActionOwner->EvaluateTransferRequest(Request);
	}
	FAcUiInventoryTransferDecision Decision;
	Decision.Error = 10;
	Decision.Message = TEXT("Inventory actions are unavailable.");
	return Decision;
}

bool UAcUiInventoryModel::SubmitTransfer(
	const FAcUiInventoryTransferRequest& Request)
{
	return ActionOwner != nullptr && ActionOwner->SubmitTransferRequest(Request);
}

bool UAcUiInventoryModel::FindItem(int64 Iid, FAcUiInventoryItem& OutItem) const
{
	if (Iid <= 0 || Iid > 0xFFFFFFFFll)
	{
		return false;
	}
	const int32* Index = IndexByIid.Find(static_cast<uint32>(Iid));
	if (Index == nullptr || !Items.IsValidIndex(*Index))
	{
		return false;
	}
	OutItem = Items[*Index];
	return true;
}

int64 UAcUiInventoryModel::CountHeld(int64 Wcid) const
{
	int64 Total = 0;
	// A partial snapshot's sum would read as the whole total.
	if (!bValid || !bComplete || Wcid <= 0)
	{
		return Total;
	}
	for (const FAcUiInventoryItem& Item : Items)
	{
		if (Item.Wcid == Wcid && !Item.bContainerSlot)
		{
			Total += FMath::Max(1, Item.StackSize);
		}
	}
	return Total;
}

bool UAcUiInventoryModel::FindExternalItem(int64 Iid, FAcUiInventoryItem& OutItem) const
{
	if (Iid <= 0 || Iid > 0xFFFFFFFFll)
	{
		return false;
	}
	if (Iid == ExternalContainer.RootIid && ExternalContainer.bActive)
	{
		OutItem.Iid = ExternalContainer.RootIid;
		OutItem.Wcid = ExternalContainer.Wcid;
		OutItem.ItemType = ExternalContainer.ItemType;
		OutItem.ClientFlags = ExternalContainer.ClientFlags;
		OutItem.ItemCapacity = static_cast<int32>(
			FMath::Min<int64>(ExternalContainer.ItemCapacity, MAX_int32));
		OutItem.ContainerCapacity = static_cast<int32>(
			FMath::Min<int64>(ExternalContainer.ContainerCapacity, MAX_int32));
		OutItem.BaseIconDid = ExternalContainer.BaseIconDid;
		OutItem.UnderlayIconDid = ExternalContainer.UnderlayIconDid;
		OutItem.OverlayIconDid = ExternalContainer.OverlayIconDid;
		OutItem.UiEffects = ExternalContainer.UiEffects;
		OutItem.Name = ExternalContainer.Name;
		return true;
	}
	const int32* Index = ExternalIndexByIid.Find(static_cast<uint32>(Iid));
	if (Index == nullptr || !ExternalItems.IsValidIndex(*Index))
	{
		return false;
	}
	OutItem = ExternalItems[*Index];
	return true;
}

bool UAcUiInventoryModel::IsOpenExternalItem(int64 Iid) const
{
	return ExternalContainer.bActive && Iid > 0 && Iid <= 0xFFFFFFFFll && Iid != ExternalContainer.RootIid &&
		ExternalIndexByIid.Contains(static_cast<uint32>(Iid));
}

TArray<FAcUiInventoryItem> UAcUiInventoryModel::GetExternalChildren(int64 ParentIid) const
{
	TArray<FAcUiInventoryItem> Result;
	for (const FAcUiInventoryItem& Item : ExternalItems)
	{
		if (Item.ParentIid == ParentIid)
		{
			Result.Add(Item);
		}
	}
	Result.StableSort([](const FAcUiInventoryItem& A, const FAcUiInventoryItem& B)
	{
		const bool bAContainer = A.bContainerSlot;
		const bool bBContainer = B.bContainerSlot;
		if (bAContainer != bBContainer) return !bAContainer;
		if (A.Ordinal != B.Ordinal) return A.Ordinal < B.Ordinal;
		return A.Iid < B.Iid;
	});
	return Result;
}

TArray<FAcUiInventoryItem> UAcUiInventoryModel::GetChildren(int64 ParentIid) const
{
	TArray<FAcUiInventoryItem> Result;
	for (const FAcUiInventoryItem& Item : Items)
	{
		if (Item.ParentIid == ParentIid)
		{
			Result.Add(Item);
		}
	}
	Result.Sort([](const FAcUiInventoryItem& A, const FAcUiInventoryItem& B)
	{
		return A.Ordinal < B.Ordinal;
	});
	return Result;
}

bool UAcUiInventoryModel::IsOfferedInTrade(int64 Iid) const
{
	return Trade.SelfItems.ContainsByPredicate([Iid](const FAcUiInventoryItem& Item) { return Item.Iid == Iid; });
}

int64 UAcUiInventoryModel::FindStackToJoin(int64 SourceIid, int64 ContainerIid, int32 Quantity) const
{
	FAcUiInventoryItem Source;
	if (Quantity <= 0 || ContainerIid <= 0 || !FindItem(SourceIid, Source) || IsOfferedInTrade(SourceIid))
	{
		return 0;
	}
	for (const FAcUiInventoryItem& Target : GetChildren(ContainerIid))
	{
		if (Target.Iid != SourceIid && !Target.bWielded && !Target.bContainerSlot &&
			AcInventoryStackFits(static_cast<uint32>(Source.Wcid), static_cast<uint32>(FMath::Max(0, Source.MaxStackSize)),
				static_cast<uint32>(Quantity), static_cast<uint32>(Target.Wcid),
				static_cast<uint32>(FMath::Max(0, Target.StackSize)), static_cast<uint32>(FMath::Max(0, Target.MaxStackSize))) &&
			!IsOfferedInTrade(Target.Iid))
		{
			return Target.Iid;
		}
	}
	return 0;
}

int32 UAcUiInventoryModel::GetItemSlotCount(int64 ParentIid) const
{
	int32 Count = 0;
	for (const FAcUiInventoryItem& Item : Items)
	{
		if (Item.ParentIid == ParentIid && !Item.bWielded &&
			!Item.bContainerSlot)
		{
			++Count;
		}
	}
	return Count;
}

int32 UAcUiInventoryModel::GetContainerSlotCount(int64 ParentIid) const
{
	int32 Count = 0;
	for (const FAcUiInventoryItem& Item : Items)
	{
		if (Item.ParentIid == ParentIid && !Item.bWielded &&
			Item.bContainerSlot)
		{
			++Count;
		}
	}
	return Count;
}

int32 UAcUiInventoryModel::GetFirstFreeOrdinal(int64 ParentIid,
	bool bContainerSlot) const
{
	int32 Capacity = 0;
	if (ParentIid == static_cast<int64>(PlayerIid))
	{
		Capacity = bContainerSlot ? ContainerCapacity : ItemCapacity;
	}
	else
	{
		FAcUiInventoryItem Parent;
		if (!FindItem(ParentIid, Parent))
		{
			return -1;
		}
		Capacity = bContainerSlot ? Parent.ContainerCapacity : Parent.ItemCapacity;
	}
	for (int32 Ordinal = 0; Ordinal < Capacity; ++Ordinal)
	{
		bool bOccupied = false;
		for (const FAcUiInventoryItem& Item : Items)
		{
			const bool bItemIsContainer = Item.bContainerSlot;
			if (!Item.bWielded && Item.ParentIid == ParentIid &&
				Item.Ordinal == Ordinal && bItemIsContainer == bContainerSlot)
			{
				bOccupied = true;
				break;
			}
		}
		if (!bOccupied)
		{
			return Ordinal;
		}
	}
	return -1;
}

TArray<FAcUiInventoryItem> UAcUiInventoryModel::GetEquippedItems() const
{
	TArray<FAcUiInventoryItem> Result;
	for (const FAcUiInventoryItem& Item : Items)
	{
		if (Item.bWielded)
		{
			Result.Add(Item);
		}
	}
	Result.Sort([](const FAcUiInventoryItem& A, const FAcUiInventoryItem& B)
	{
		return A.Ordinal < B.Ordinal;
	});
	return Result;
}

TArray<FAcUiInventoryItem> UAcUiInventoryModel::GetViewItems(EAcInventoryView View,
	int64 ContainerIid, EAcInventorySort Sort, EAcInventoryFilter Filter,
	const FString& Search) const
{
	TArray<FAcUiInventoryItem> Result;
	for (const FAcUiInventoryItem& Item : Items)
	{
		const bool bOrdinaryOwnedItem = !Item.bWielded && !Item.bContainerSlot;
		const bool bInView = View == EAcInventoryView::Equipment ? Item.bWielded :
			View == EAcInventoryView::OneBag ? bOrdinaryOwnedItem :
			bOrdinaryOwnedItem && Item.ParentIid == ContainerIid;
		if (!bInView || (Filter == EAcInventoryFilter::Favorites && !Item.bFavorite) ||
			(Filter == EAcInventoryFilter::Protected && !Item.bProtected) ||
			(Filter == EAcInventoryFilter::Usable && Item.Useability == 0) ||
			(!Search.IsEmpty() && !Item.Name.Contains(Search, ESearchCase::IgnoreCase)))
		{
			continue;
		}
		Result.Add(Item);
	}
	Result.StableSort([&](const FAcUiInventoryItem& A, const FAcUiInventoryItem& B)
	{
		if (Sort == EAcInventorySort::Manual)
		{
			const int32 ASlot = GetManualSlot(A.Iid);
			const int32 BSlot = GetManualSlot(B.Iid);
			if (ASlot != BSlot) return ASlot < BSlot;
		}
		else if (Sort == EAcInventorySort::Type && A.ItemType != B.ItemType)
		{
			return A.ItemType < B.ItemType;
		}
		else if (Sort == EAcInventorySort::Value && A.BaseValue != B.BaseValue)
		{
			return A.BaseValue > B.BaseValue;
		}
		else if (Sort == EAcInventorySort::Burden && A.BaseBurden != B.BaseBurden)
		{
			return A.BaseBurden > B.BaseBurden;
		}
		// Items the chosen key leaves equal go by name, so the same items stand together (#10150).
		if (Sort != EAcInventorySort::Manual && Sort != EAcInventorySort::Physical)
		{
			const int32 Compare = A.Name.Compare(B.Name, ESearchCase::IgnoreCase);
			if (Compare != 0) return Compare < 0;
		}
		if (A.ParentIid != B.ParentIid) return A.ParentIid < B.ParentIid;
		if (A.Ordinal != B.Ordinal) return A.Ordinal < B.Ordinal;
		return A.Iid < B.Iid;
	});
	return Result;
}

void UAcUiInventoryModel::GetDetailSummary(int32& OutCached, int32& OutKnown,
	int32& OutSpells, int32& OutValueBits, int32& OutTextChars) const
{
	OutCached = DetailsByIid.Num();
	OutKnown = 0;
	OutSpells = 0;
	OutValueBits = 0;
	OutTextChars = 0;
	for (const TPair<int64, FAcUiInventoryDetail>& Pair : DetailsByIid)
	{
		if (Pair.Value.State == EAcUiInventoryDetailState::Known)
		{
			++OutKnown;
		}
		OutSpells += Pair.Value.Spells.Num();
		OutValueBits |= Pair.Value.ValuePresentMask;
		// Total captured long-text characters, so the mirror assert can prove the v60 text
		// field reached the model. Count only KNOWN text: ADR 0017 P9b2 renders failure/timeout
		// banners locally in the widget and never writes them to Text, but the TextState gate stays
		// as a defensive guarantee that only genuine captured item text is tallied here.
		if (Pair.Value.TextState == AC_ITEM_DETAIL_KNOWN)
		{
			OutTextChars += Pair.Value.Text.Len();
		}
	}
}

// ---------------------------------------------------------------------------------------------
// ADR 0017 P9b2: comparison core + appraisal-channel mutators (pure, unit-testable).
// ---------------------------------------------------------------------------------------------

bool FAcComparableStatDesc::Present(const FAcUiInventoryDetail& Detail) const
{
	switch (Kind)
	{
	case EKind::ValueSlot:
		// Per-slot presence; there is NO aggregate value-group state (invariant 6).
		return Detail.HasValue(Index);
	case EKind::ArmorMod:
		return Detail.AppraisalState == EAcUiInventoryDetailState::Known &&
			Detail.HasAppraisalField(AppraisalBit) && Detail.ArmorMods.Num() >= 8;
	case EKind::AppraisalScalar:
		return Detail.AppraisalState == EAcUiInventoryDetailState::Known &&
			Detail.HasAppraisalField(AppraisalBit);
	}
	return false;
}

double FAcComparableStatDesc::Value(const FAcUiInventoryDetail& Detail) const
{
	switch (Kind)
	{
	case EKind::ValueSlot:
		return Detail.Values.IsValidIndex(Index) ? static_cast<double>(Detail.Values[Index]) : 0.0;
	case EKind::ArmorMod:
		return Detail.ArmorMods.IsValidIndex(Index) ? static_cast<double>(Detail.ArmorMods[Index]) : 0.0;
	case EKind::AppraisalScalar:
		break;
	}
	switch (StatId)
	{
	case EAcComparableStat::ArmorLevel:     return static_cast<double>(Detail.ArmorLevel);
	case EAcComparableStat::WeaponDamage:   return static_cast<double>(Detail.WeaponDamage);
	case EAcComparableStat::WeaponTime:     return static_cast<double>(Detail.WeaponTime);
	case EAcComparableStat::DamageVariance: return static_cast<double>(Detail.DamageVariance);
	case EAcComparableStat::DamageMod:      return static_cast<double>(Detail.DamageMod);
	case EAcComparableStat::WeaponOffense:  return static_cast<double>(Detail.WeaponOffense);
	case EAcComparableStat::WeaponDefense:  return static_cast<double>(Detail.WeaponDefense);
	case EAcComparableStat::DamageType:     return static_cast<double>(Detail.DamageType);
	case EAcComparableStat::WeaponSkill:    return static_cast<double>(Detail.WeaponSkill);
	case EAcComparableStat::ItemValue:      return static_cast<double>(Detail.Value);
	case EAcComparableStat::Encumbrance:    return static_cast<double>(Detail.Encumbrance);
	case EAcComparableStat::Workmanship:    return static_cast<double>(Detail.Workmanship);
	default:                                return 0.0;
	}
}

EAcStatEnchantment UAcUiInventoryModel::GetStatEnchantment(const FAcUiInventoryDetail& Detail, EAcComparableStat Stat)
{
	if (Detail.EnchantState != AC_ITEM_DETAIL_KNOWN)
	{
		return EAcStatEnchantment::Unknown;
	}
	uint32 Bits = 0u;
	uint32 Bit = 0u;
	if (Stat == EAcComparableStat::ArmorLevel)
	{
		Bits = static_cast<uint32>(Detail.ArmorEnchantBits);
		Bit = AC_ITEM_DETAIL_ARMOR_ENCHANT_ARMOR_LEVEL;
	}
	else if (Stat >= EAcComparableStat::ArmorMod0 && Stat <= EAcComparableStat::ArmorMod7)
	{
		// The protections follow armor level in AcUiArmorModIndex order, nether last.
		Bits = static_cast<uint32>(Detail.ArmorEnchantBits);
		Bit = AC_ITEM_DETAIL_ARMOR_ENCHANT_SLASH <<
			(static_cast<uint32>(Stat) - static_cast<uint32>(EAcComparableStat::ArmorMod0));
	}
	else if (Stat == EAcComparableStat::ManaConversion || Stat == EAcComparableStat::ElementalDamage)
	{
		// The resist bitfield's mana conversion (0x1000) and elemental damage (0x2000) bits, which
		// ShowCasterData colours those lines from (re/offsets/item-examine-panel.md section 3).
		Bits = static_cast<uint32>(Detail.ResistEnchantBits);
		Bit = Stat == EAcComparableStat::ManaConversion ? 0x1000u : 0x2000u;
	}
	else
	{
		Bits = static_cast<uint32>(Detail.WeaponEnchantBits);
		switch (Stat)
		{
		case EAcComparableStat::WeaponOffense: Bit = AC_ITEM_DETAIL_WEAPON_ENCHANT_OFFENSE; break;
		case EAcComparableStat::WeaponDefense: Bit = AC_ITEM_DETAIL_WEAPON_ENCHANT_MELEE_DEFENSE; break;
		case EAcComparableStat::WeaponTime: Bit = AC_ITEM_DETAIL_WEAPON_ENCHANT_SPEED; break;
		case EAcComparableStat::WeaponDamage: Bit = AC_ITEM_DETAIL_WEAPON_ENCHANT_DAMAGE; break;
		case EAcComparableStat::DamageVariance: Bit = AC_ITEM_DETAIL_WEAPON_ENCHANT_VARIANCE; break;
		case EAcComparableStat::DamageMod: Bit = AC_ITEM_DETAIL_WEAPON_ENCHANT_DAMAGE_MOD; break;
		default: return EAcStatEnchantment::Unknown;
		}
	}
	if ((Bits & Bit) == 0u)
	{
		return EAcStatEnchantment::None;
	}
	return (Bits & (Bit << AC_ITEM_DETAIL_ENCHANT_BENEFICIAL_SHIFT)) != 0u
		? EAcStatEnchantment::Beneficial : EAcStatEnchantment::Harmful;
}

const TArray<FAcComparableStatDesc>& UAcUiInventoryModel::GetComparableStatDescriptors()
{
	using EStat = EAcComparableStat;
	using EKind = FAcComparableStatDesc::EKind;
	// Order is authoritative: the widget iterates this to emit lines. {StatId, Kind, Index,
	// AppraisalBit, bFloat, bIsDelta}.
	static const TArray<FAcComparableStatDesc> Descs = {
		{ EStat::Value0,  EKind::ValueSlot, 0,  0, false, true },
		{ EStat::Value1,  EKind::ValueSlot, 1,  0, false, true },
		{ EStat::Value2,  EKind::ValueSlot, 2,  0, false, true },
		{ EStat::Value3,  EKind::ValueSlot, 3,  0, false, true },
		{ EStat::Value4,  EKind::ValueSlot, 4,  0, false, true },
		{ EStat::Value5,  EKind::ValueSlot, 5,  0, false, true },
		{ EStat::Value6,  EKind::ValueSlot, 6,  0, false, true },
		{ EStat::Value7,  EKind::ValueSlot, 7,  0, false, true },
		{ EStat::Value8,  EKind::ValueSlot, 8,  0, false, true },
		{ EStat::Value9,  EKind::ValueSlot, 9,  0, false, true },
		{ EStat::Value10, EKind::ValueSlot, 10, 0, false, true },
		{ EStat::TinkerCount, EKind::ValueSlot, AC_ITEM_DETAIL_VALUE_TINKER_COUNT,
			0, false, false },
		{ EStat::ArmorLevel, EKind::AppraisalScalar, 0, AcAppraisalField::ArmorLevel, false, true },
		{ EStat::ArmorMod0, EKind::ArmorMod, 0, AcAppraisalField::ArmorMods, true, true },
		{ EStat::ArmorMod1, EKind::ArmorMod, 1, AcAppraisalField::ArmorMods, true, true },
		{ EStat::ArmorMod2, EKind::ArmorMod, 2, AcAppraisalField::ArmorMods, true, true },
		{ EStat::ArmorMod3, EKind::ArmorMod, 3, AcAppraisalField::ArmorMods, true, true },
		{ EStat::ArmorMod4, EKind::ArmorMod, 4, AcAppraisalField::ArmorMods, true, true },
		{ EStat::ArmorMod5, EKind::ArmorMod, 5, AcAppraisalField::ArmorMods, true, true },
		{ EStat::ArmorMod6, EKind::ArmorMod, 6, AcAppraisalField::ArmorMods, true, true },
		{ EStat::ArmorMod7, EKind::ArmorMod, 7, AcAppraisalField::ArmorMods, true, true },
		{ EStat::WeaponDamage,   EKind::AppraisalScalar, 0, AcAppraisalField::Weapon, false, true },
		{ EStat::WeaponTime,     EKind::AppraisalScalar, 0, AcAppraisalField::Weapon, false, true },
		{ EStat::DamageVariance, EKind::AppraisalScalar, 0, AcAppraisalField::Weapon, true,  true },
		{ EStat::DamageMod,      EKind::AppraisalScalar, 0, AcAppraisalField::Weapon, true,  true },
		{ EStat::WeaponOffense,  EKind::AppraisalScalar, 0, AcAppraisalField::Weapon, true,  true },
		{ EStat::WeaponDefense,  EKind::AppraisalScalar, 0, AcAppraisalField::WeaponDefense, true, true },
		{ EStat::DamageType,  EKind::AppraisalScalar, 0, AcAppraisalField::Weapon, false, false },
		{ EStat::WeaponSkill, EKind::AppraisalScalar, 0, AcAppraisalField::Weapon, false, false },
		{ EStat::ItemValue,   EKind::AppraisalScalar, 0, AcAppraisalField::Value,       false, true },
		{ EStat::Encumbrance, EKind::AppraisalScalar, 0, AcAppraisalField::Encumbrance, false, true },
		{ EStat::Workmanship, EKind::AppraisalScalar, 0, AcAppraisalField::Workmanship, false, true },
	};
	return Descs;
}

const FAcComparableStatDesc* UAcUiInventoryModel::FindComparableStat(EAcComparableStat StatId)
{
	for (const FAcComparableStatDesc& Desc : GetComparableStatDescriptors())
	{
		if (Desc.StatId == StatId)
		{
			return &Desc;
		}
	}
	return nullptr;
}

TArray<FAcUiInventoryItem> UAcUiInventoryModel::GetEquippedOccupants(int64 SelectedIid) const
{
	TArray<FAcUiInventoryItem> Result;
	FAcUiInventoryItem Selected;
	// Only an owned, NOT-currently-wielded candidate has an equipped item it "would replace".
	if (!FindItem(SelectedIid, Selected) || Selected.bWielded)
	{
		return Result;
	}
	const int64 ValidMask = Selected.ValidWieldLocations;
	if (ValidMask == 0)
	{
		return Result;
	}
	for (const FAcUiInventoryItem& Item : Items)
	{
		// Multi-slot intrinsic: an int64 AND matches EVERY slot the candidate could occupy, so a
		// two-hander picks up both the mainhand weapon and the shield. Do NOT break on first match.
		if (Item.bWielded && Item.Iid != SelectedIid &&
			(Item.CurrentWieldLocation & ValidMask) != 0)
		{
			Result.Add(Item);
		}
	}
	Result.Sort([](const FAcUiInventoryItem& A, const FAcUiInventoryItem& B)
	{
		if (A.Ordinal != B.Ordinal) return A.Ordinal < B.Ordinal;
		return A.Iid < B.Iid;
	});
	return Result;
}

bool UAcUiInventoryModel::HasAnyDeltaStat(const FAcUiInventoryDetail& Detail) const
{
	for (const FAcComparableStatDesc& Desc : GetComparableStatDescriptors())
	{
		if (Desc.bIsDelta && Desc.Present(Detail))
		{
			return true;
		}
	}
	return false;
}

void UAcUiInventoryModel::GetComparisonSummary(int64 SelectedIid, int32& OutOccupants,
	int32& OutComparable, int32& OutWeaponDamageDelta) const
{
	OutOccupants = 0;
	OutComparable = 0;
	OutWeaponDamageDelta = 0;
	FAcUiInventoryDetail Selected;
	// Parity gate: the pane suppresses comparison unless the selected has comparable data, so the
	// summary must report 0/0/0 in exactly that case -- never a delta the UI hides.
	if (!GetItemDetail(SelectedIid, Selected) || !HasAnyDeltaStat(Selected))
	{
		return;
	}
	const TArray<FAcUiInventoryItem> Occupants = GetEquippedOccupants(SelectedIid);
	OutOccupants = Occupants.Num();
	const TArray<FAcComparableStatDesc>& Descs = GetComparableStatDescriptors();
	const FAcComparableStatDesc* WeaponDamage = FindComparableStat(EAcComparableStat::WeaponDamage);
	bool bWeaponDeltaSet = false;
	for (const FAcUiInventoryItem& Occupant : Occupants)
	{
		FAcUiInventoryDetail OccDetail;
		if (!GetItemDetail(Occupant.Iid, OccDetail))
		{
			continue;
		}
		bool bShares = false;
		for (const FAcComparableStatDesc& Desc : Descs)
		{
			// Present() folds each stat's channel state, so this is the whole "comparable" test.
			if (Desc.bIsDelta && Desc.Present(Selected) && Desc.Present(OccDetail))
			{
				bShares = true;
				break;
			}
		}
		if (bShares)
		{
			++OutComparable;
		}
		// First occupant (already sorted) that shares WeaponDamage supplies the single summary delta.
		if (!bWeaponDeltaSet && WeaponDamage != nullptr &&
			WeaponDamage->Present(Selected) && WeaponDamage->Present(OccDetail))
		{
			OutWeaponDamageDelta = static_cast<int32>(
				WeaponDamage->Value(Selected) - WeaponDamage->Value(OccDetail));
			bWeaponDeltaSet = true;
		}
	}
}

void UAcUiInventoryModel::ApplyAppraisalToDetail(FAcUiInventoryDetail& Detail,
	const FAcUiAppraisal& Appraisal)
{
	if (!Appraisal.bSuccess)
	{
		MarkAppraisalFailed(Detail, AC_UI_DETAIL_ERR_APPRAISAL_FAILED);
	}
	else
	{
		Detail.AppraisalState = EAcUiInventoryDetailState::Known;
		Detail.AppraisalErrorCode = 0;
		// Merge each field behind its presence guard and OR-in the bit. A success that omits a
		// field RETAINS the prior bit + value (invariant 6), because we never clear on success.
		if (Appraisal.bHasValue)
		{
			Detail.Value = Appraisal.Value;
			Detail.AppraisalPresentMask |= AcAppraisalField::Value;
		}
		if (Appraisal.bHasEncumbrance)
		{
			Detail.Encumbrance = Appraisal.Encumbrance;
			Detail.AppraisalPresentMask |= AcAppraisalField::Encumbrance;
		}
		if (Appraisal.bHasWorkmanship)
		{
			Detail.Workmanship = Appraisal.Workmanship;
			Detail.AppraisalPresentMask |= AcAppraisalField::Workmanship;
		}
		if (Appraisal.bHasArmorLevel)
		{
			Detail.ArmorLevel = Appraisal.ArmorLevel;
			Detail.AppraisalPresentMask |= AcAppraisalField::ArmorLevel;
		}
		if (Appraisal.bHasArmor)
		{
			Detail.ArmorMods = Appraisal.ArmorMods;
			Detail.AppraisalPresentMask |= AcAppraisalField::ArmorMods;
		}
		if (Appraisal.bHasWeapon)
		{
			Detail.DamageType = static_cast<int32>(Appraisal.DamageType);
			Detail.WeaponSkill = static_cast<int32>(Appraisal.WeaponSkill);
			Detail.WeaponDamage = Appraisal.WeaponDamage;
			Detail.WeaponTime = Appraisal.WeaponTime;
			Detail.DamageVariance = Appraisal.DamageVariance;
			Detail.DamageMod = Appraisal.DamageMod;
			Detail.WeaponOffense = Appraisal.WeaponOffense;
			Detail.AppraisalPresentMask |= AcAppraisalField::Weapon;
		}
		if (Appraisal.bHasWeaponDefense)
		{
			Detail.WeaponDefense = Appraisal.WeaponDefense;
			Detail.AppraisalPresentMask |= AcAppraisalField::WeaponDefense;
		}
	}
	RecomputeOverallState(Detail);
}

void UAcUiInventoryModel::MarkAppraisalFailed(FAcUiInventoryDetail& Detail, int32 ErrorCode)
{
	// Appraisal channel ONLY. A failed appraisal must not keep stale numbers comparing (risk 10),
	// but it must not touch the v60 half, Text/TextState, or the overall State (callers recompute).
	Detail.AppraisalState = EAcUiInventoryDetailState::Failed;
	Detail.AppraisalErrorCode = ErrorCode;
	Detail.AppraisalPresentMask = 0;
	Detail.Value = 0;
	Detail.Encumbrance = 0;
	Detail.Workmanship = 0;
	Detail.ArmorLevel = 0;
	Detail.ArmorMods.Reset();
	Detail.DamageType = 0;
	Detail.WeaponSkill = 0;
	Detail.WeaponDamage = 0;
	Detail.WeaponTime = 0;
	Detail.DamageVariance = 0.0f;
	Detail.DamageMod = 0.0f;
	Detail.WeaponOffense = 0.0f;
	Detail.WeaponDefense = 0.0f;
}

void UAcUiInventoryModel::RecomputeOverallState(FAcUiInventoryDetail& Detail)
{
	const int32 Known = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	const bool bHasV60 =
		Detail.ValuePresentMask != 0 ||
		Detail.Spells.Num() > 0 ||
		Detail.MagicState == Known ||
		Detail.RestrictionState == Known ||
		Detail.TextState == Known;
	if (bHasV60 || Detail.AppraisalState == EAcUiInventoryDetailState::Known)
	{
		Detail.State = EAcUiInventoryDetailState::Known;
	}
	else if (Detail.AppraisalState == EAcUiInventoryDetailState::Failed)
	{
		Detail.State = EAcUiInventoryDetailState::Failed;
	}
	else if (Detail.State == EAcUiInventoryDetailState::Stale)
	{
		// An explicit stale-cancellation set this and there is no data to supersede it; preserve.
	}
	else
	{
		Detail.State = EAcUiInventoryDetailState::Unknown;
	}
}

bool UAcUiInventoryModel::SetFavorite(int64 Iid, bool bFavorite)
{
	FAcUiInventoryItem Item;
	if (!FindItem(Iid, Item)) return false;
	const uint32 Key = static_cast<uint32>(Iid);
	if (bFavorite) FavoriteIids.Add(Key); else FavoriteIids.Remove(Key);
	Items[IndexByIid[Key]].bFavorite = bFavorite;
	for (FAcUiVendorItem& VendorItem : VendorItems)
	{
		if (VendorItem.Iid == Iid) VendorItem.bFavorite = bFavorite;
	}
	++LocalRevision;
	OnInventoryChanged.Broadcast();
	if (Vendor.bActive) OnVendorChanged.Broadcast();
	return true;
}

bool UAcUiInventoryModel::SetProtected(int64 Iid, bool bProtected)
{
	FAcUiInventoryItem Item;
	if (!FindItem(Iid, Item)) return false;
	const uint32 Key = static_cast<uint32>(Iid);
	if (bProtected) ProtectedIids.Add(Key); else ProtectedIids.Remove(Key);
	Items[IndexByIid[Key]].bProtected = bProtected;
	for (FAcUiVendorItem& VendorItem : VendorItems)
	{
		if (VendorItem.Iid == Iid) VendorItem.bProtected = bProtected;
	}
	++LocalRevision;
	OnInventoryChanged.Broadcast();
	if (Vendor.bActive) OnVendorChanged.Broadcast();
	return true;
}

bool UAcUiInventoryModel::SetManualSlot(int64 Iid, int32 Slot)
{
	FAcUiInventoryItem Item;
	if (Slot < 0 || !FindItem(Iid, Item)) return false;
	const uint32 Key = static_cast<uint32>(Iid);
	const int32 Previous = GetManualSlot(Iid);
	uint32 DisplacedKey = 0u;
	for (TPair<uint32, int32>& Pair : ManualSlots)
	{
		if (Pair.Key != Key && Pair.Value == Slot)
		{
			if (Previous != MAX_int32) Pair.Value = Previous;
			else DisplacedKey = Pair.Key;
			break;
		}
	}
	if (DisplacedKey != 0u) ManualSlots.Remove(DisplacedKey);
	ManualSlots.Add(Key, Slot);
	++LocalRevision;
	OnInventoryChanged.Broadcast();
	return true;
}

bool UAcUiInventoryModel::SetManualOrder(const TArray<int64>& Iids)
{
	bool bChanged = false;
	int32 Slot = 0;
	for (const int64 Iid : Iids)
	{
		FAcUiInventoryItem Item;
		if (!FindItem(Iid, Item))
		{
			continue;
		}
		const uint32 Key = static_cast<uint32>(Iid);
		const int32* Saved = ManualSlots.Find(Key);
		if (Saved == nullptr || *Saved != Slot)
		{
			ManualSlots.Add(Key, Slot);
			bChanged = true;
		}
		++Slot;
	}
	if (bChanged)
	{
		++LocalRevision;
		OnInventoryChanged.Broadcast();
	}
	return Slot > 0;
}

int32 UAcUiInventoryModel::GetManualSlot(int64 Iid) const
{
	const int32* Slot = Iid > 0 && Iid <= 0xFFFFFFFFll
		? ManualSlots.Find(static_cast<uint32>(Iid)) : nullptr;
	return Slot != nullptr ? *Slot : MAX_int32;
}

bool UAcUiInventoryModel::FindVendorGoods(int64 Iid, FAcUiVendorItem& OutItem) const
{
	return FindVendorItem(Iid, false, OutItem);
}

bool UAcUiInventoryModel::FindVendorItem(int64 Iid, bool bPlayerItem, FAcUiVendorItem& OutItem) const
{
	if (!Vendor.bActive || Iid <= 0)
	{
		return false;
	}
	const FAcUiVendorItem* Match = VendorItems.FindByPredicate([Iid, bPlayerItem](const FAcUiVendorItem& Item)
	{
		if (Item.Iid != Iid)
		{
			return false;
		}
		return bPlayerItem ? (Item.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0
			: (Item.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) == 0 &&
				(Item.Flags & (AC_VENDOR_ITEM_STOCK | AC_VENDOR_ITEM_RECENTLY_SOLD)) != 0;
	});
	if (Match == nullptr)
	{
		return false;
	}
	OutItem = *Match;
	return true;
}

bool UAcUiInventoryModel::KeepsItemDetail(int64 Iid) const
{
	FAcUiVendorItem Goods;
	return (Iid > 0 && Iid <= 0xFFFFFFFFll && IndexByIid.Contains(static_cast<uint32>(Iid))) ||
		FindVendorGoods(Iid, Goods) || GoodsAwaitingOwnership.Contains(Iid) || IsOpenExternalItem(Iid) || IsTradeItem(Iid);
}

void UAcUiInventoryModel::PruneItemDetails()
{
	for (auto It = DetailsByIid.CreateIterator(); It; ++It)
	{
		// v163: a portal's is kept too: the world tooltip asks about each portal once a session (IsPortalAppraised).
		// The world holds a few thousand at most, and the set starts over with the player (ReplaceSnapshot).
		if (!KeepsItemDetail(It.Key()) && !It.Value().Extras.Use.Has(AC_ITEM_USE_PORTAL))
		{
			It.RemoveCurrent();
			++DetailRevision;
		}
	}
}

bool UAcUiInventoryModel::GetItemDetail(int64 Iid, FAcUiInventoryDetail& OutDetail) const
{
	const FAcUiInventoryDetail* Detail = DetailsByIid.Find(Iid);
	if (Detail == nullptr)
	{
		return false;
	}
	OutDetail = *Detail;
	return true;
}

void UAcUiInventoryModel::ReplaceSnapshot(bool bInValid, bool bInComplete,
	uint32 InSnapshotFlags, uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint32 InPlayerIid,
	uint64 InGeneration, int32 InCurrentBurden, int32 InMaximumBurden,
	int32 InEncumbranceState, int32 InMainPackFreeSlots, int32 InContainerFreeSlots,
	int32 InItemCapacity, int32 InContainerCapacity, int32 InDirectCount,
	int32 InEquippedCount, int32 InRecursiveCount,
	TArray<FAcUiInventoryItem>&& InItems, uint32 InHeritageGroup, uint32 InAetheriaBitfield, uint32 InGender,
	uint32 InPlayerKillerStatus)
{
	const int64 PreviousBridgeEpoch = BridgeEpoch;
	const int64 PreviousEpoch = PlayerEpoch;
	const int64 PreviousGeneration = Generation;
	bValid = bInValid;
	bComplete = bInComplete;
	SnapshotFlags = static_cast<int64>(InSnapshotFlags);
	BridgeEpoch = static_cast<int64>(InBridgeEpoch);
	PlayerEpoch = static_cast<int64>(InPlayerEpoch);
	PlayerIid = static_cast<int64>(InPlayerIid);
	Generation = static_cast<int64>(InGeneration);
	CurrentBurden = InCurrentBurden;
	MaximumBurden = InMaximumBurden;
	EncumbranceState = InEncumbranceState;
	MainPackFreeSlots = InMainPackFreeSlots;
	ContainerFreeSlots = InContainerFreeSlots;
	ItemCapacity = InItemCapacity;
	ContainerCapacity = InContainerCapacity;
	DirectCount = InDirectCount;
	EquippedCount = InEquippedCount;
	RecursiveCount = InRecursiveCount;
	// v102: a value without its KNOWN bit (or on an invalid snapshot) is unknown, never zero.
	bHeritageKnown = bInValid && (InSnapshotFlags & AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN) != 0u;
	HeritageGroup = bHeritageKnown ? static_cast<int32>(InHeritageGroup) : 0;
	bAetheriaKnown = bInValid && (InSnapshotFlags & AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN) != 0u;
	AetheriaBitfield = bAetheriaKnown ? static_cast<int32>(InAetheriaBitfield) : 0;
	// v199: the same rule for the gender and PK status; a status the protocol does not name is Unknown.
	bGenderKnown = bInValid && (InSnapshotFlags & AC_INVENTORY_SNAPSHOT_GENDER_KNOWN) != 0u;
	Gender = bGenderKnown ? static_cast<int32>(InGender) : 0;
	const bool bPlayerKillerStatusKnown = bInValid &&
		(InSnapshotFlags & AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN) != 0u;
	PlayerKillerStatus = bPlayerKillerStatusKnown && InPlayerKillerStatus >= AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER &&
		InPlayerKillerStatus <= AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE
		? static_cast<EAcPlayerKillerStatus>(InPlayerKillerStatus) : EAcPlayerKillerStatus::Unknown;
	Items = MoveTemp(InItems);
	const bool bIdentityChanged = PreviousBridgeEpoch != BridgeEpoch || PreviousEpoch != PlayerEpoch;
	if (bIdentityChanged)
	{
		DetailsByIid.Reset();
		++DetailRevision;
		GoodsAwaitingOwnership.Reset();
		HoldingIids.Reset();
		PendingRequestId = 0;
		PendingAction = 0;
		PendingSourceIid = 0;
		PendingTargetIid = 0;
		PendingItemIids.Reset();
	}
	if (bIdentityChanged || (PreviousGeneration != 0 && PreviousGeneration != Generation))
	{
		FavoriteIids.Reset();
		ProtectedIids.Reset();
		ManualSlots.Reset();
	}
	IndexByIid.Reset();
	IndexByIid.Reserve(Items.Num());
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		Items[Index].bFavorite = FavoriteIids.Contains(static_cast<uint32>(Items[Index].Iid));
		Items[Index].bProtected = ProtectedIids.Contains(static_cast<uint32>(Items[Index].Iid));
		IndexByIid.Add(static_cast<uint32>(Items[Index].Iid), Index);
	}
	if (!bIdentityChanged)
	{
		// Ownership is current now: goods that left a vendor's list are kept only if they are the player's.
		GoodsAwaitingOwnership.Reset();
		PruneItemDetails();
		for (auto It = FavoriteIids.CreateIterator(); It; ++It)
		{
			if (!IndexByIid.Contains(*It)) It.RemoveCurrent();
		}
		for (auto It = ProtectedIids.CreateIterator(); It; ++It)
		{
			if (!IndexByIid.Contains(*It)) It.RemoveCurrent();
		}
		for (auto It = ManualSlots.CreateIterator(); It; ++It)
		{
			if (!IndexByIid.Contains(It.Key())) It.RemoveCurrent();
		}
	}
	for (FAcUiVendorItem& VendorItem : VendorItems)
	{
		const uint32 Iid = static_cast<uint32>(VendorItem.Iid);
		VendorItem.bFavorite = FavoriteIids.Contains(Iid);
		VendorItem.bProtected = ProtectedIids.Contains(Iid);
	}
	// A pack filled or emptied changes whether the vendor will take it.
	ApplyServerSellRefusals();
	++SnapshotApplyCount;
	OnInventoryChanged.Broadcast();
	if (Vendor.bActive) OnVendorChanged.Broadcast();
}

static_assert(static_cast<uint32>(EAcPlayerKillerStatus::NonPlayerKiller) == AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER &&
	static_cast<uint32>(EAcPlayerKillerStatus::PlayerKiller) == AC_PLAYER_KILLER_STATUS_PLAYER_KILLER &&
	static_cast<uint32>(EAcPlayerKillerStatus::PlayerKillerLite) == AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE,
	"EAcPlayerKillerStatus mirrors AcPlayerKillerStatus by value");

EAcHeritageGroup UAcUiInventoryModel::GetHeritage() const
{
	return bHeritageKnown && HeritageGroup >= 1 &&
		HeritageGroup <= static_cast<int32>(EAcHeritageGroup::OlthoiAcid)
		? static_cast<EAcHeritageGroup>(HeritageGroup) : EAcHeritageGroup::Unknown;
}

void UAcUiInventoryModel::ResetSnapshot()
{
	ReplaceSnapshot(false, false, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, {});
}

void UAcUiInventoryModel::ReplaceExternalSnapshot(
	const FAcUiExternalContainer& InContainer, TArray<FAcUiInventoryItem>&& InItems)
{
	const bool bSameSession = ExternalContainer.bActive && InContainer.bActive &&
		ExternalContainer.RootIid == InContainer.RootIid &&
		ExternalContainer.SessionGeneration == InContainer.SessionGeneration;
	ExternalContainer = InContainer;
	ExternalItems = MoveTemp(InItems);
	ExternalIndexByIid.Reset();
	ExternalIndexByIid.Reserve(ExternalItems.Num());
	for (int32 Index = 0; Index < ExternalItems.Num(); ++Index)
	{
		ExternalIndexByIid.Add(static_cast<uint32>(ExternalItems[Index].Iid), Index);
	}
	// #2325: the container's items keep their appraisals for the session. One that leaves it mid-session
	// (a take keeps its iid) is kept until the next inventory snapshot says whether the player owns it;
	// the session's end drops the rest at once.
	if (!bSameSession)
	{
		PruneItemDetails();
	}
	OnExternalContainerChanged.Broadcast();
}

void UAcUiInventoryModel::ResetExternalSnapshot()
{
	ReplaceExternalSnapshot({}, {});
}

void UAcUiInventoryModel::AppendOperationResult(const FAcUiInventoryOperationResult& Result)
{
	if (Result.RequestId != 0 && Result.RequestId == PendingRequestId &&
		(Result.State == AC_INVENTORY_OPERATION_SUCCEEDED ||
		 Result.State == AC_INVENTORY_OPERATION_FAILED ||
		 Result.State == AC_INVENTORY_OPERATION_CANCELLED ||
		 Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		 Result.State == AC_INVENTORY_OPERATION_INDETERMINATE))
	{
		PendingRequestId = 0;
		PendingAction = 0;
		PendingSourceIid = 0;
		PendingTargetIid = 0;
		PendingItemIids.Reset();
	}
	RecentResults.Add(Result);
	if (RecentResults.Num() > 64)
	{
		RecentResults.RemoveAt(0, RecentResults.Num() - 64, EAllowShrinking::No);
	}
	OnOperationResult.Broadcast(Result);
}

void UAcUiInventoryModel::MarkOperationSubmitted(uint64 RequestId, uint32 Action,
	uint32 SourceIid, TArray<int64> ItemIids, uint32 TargetIid)
{
	PendingRequestId = static_cast<int64>(RequestId);
	PendingAction = static_cast<int32>(Action);
	PendingSourceIid = static_cast<int64>(SourceIid);
	PendingTargetIid = static_cast<int64>(TargetIid);
	PendingItemIids = MoveTemp(ItemIids);
}

bool UAcUiInventoryModel::IsItemRequestPending(int64 Iid) const
{
	return PendingRequestId != 0 && Iid > 0 && (Iid == PendingSourceIid || PendingItemIids.Contains(Iid));
}

void UAcUiInventoryModel::SetItemDetail(const FAcUiInventoryDetail& Detail)
{
	if (Detail.Iid <= 0 || Detail.PlayerEpoch != PlayerEpoch)
	{
		return;
	}
	DetailsByIid.Add(Detail.Iid, Detail);
	++DetailRevision;
	OnDetailChanged.Broadcast(Detail);
	// An appraisal that says the item cannot be sold refuses it on the open vendor's list.
	if (Vendor.bActive && ApplyServerSellRefusals())
	{
		OnVendorChanged.Broadcast();
	}
}

bool UAcUiInventoryModel::ApplyServerSellRefusals()
{
	// ACE's sell check (Player.VerifySellItems) refuses an item that is not IsSellable and a container
	// with anything in it; retail's VendorProfile::InqAcceptability, which the bridge runs, sees neither.
	constexpr int64 ServerRefusals = AC_UI_VENDOR_ITEM_REJECTED_UNSELLABLE | AC_UI_VENDOR_ITEM_REJECTED_NOT_EMPTY;
	// Only a whole tree shows a pack empty: an incomplete snapshot may leave its contents out, so the
	// packs last seen holding something are still taken to hold it.
	if (bValid && bComplete)
	{
		HoldingIids.Reset();
	}
	for (const FAcUiInventoryItem& Item : Items)
	{
		HoldingIids.Add(Item.ParentIid);
	}
	// #2552: IsSellable is the weenie's, so an appraisal of one item (the player's, or the vendor's own
	// stock: Arrows at a shop that sells them) answers for every item of its class not yet appraised.
	TSet<int64> UnsellableWcids;
	const auto NoteUnsellable = [this, &UnsellableWcids](int64 Iid, int64 Wcid)
	{
		const FAcUiInventoryDetail* Detail = Wcid > 0 ? DetailsByIid.Find(Iid) : nullptr;
		if (Detail && Detail->Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD))
		{
			UnsellableWcids.Add(Wcid);
		}
	};
	for (const FAcUiInventoryItem& Item : Items)
	{
		NoteUnsellable(Item.Iid, Item.Wcid);
	}
	for (const FAcUiVendorItem& Listed : VendorItems)
	{
		NoteUnsellable(Listed.Iid, Listed.Wcid);
	}
	bool bChanged = false;
	for (FAcUiVendorItem& Candidate : VendorItems)
	{
		if ((Candidate.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) == 0)
		{
			continue;
		}
		// A refusal here only ever replaced the bridge's ACCEPTED: restore that, then judge afresh.
		int64 Flags = Candidate.Flags;
		if ((Flags & ServerRefusals) != 0)
		{
			Flags = (Flags & ~ServerRefusals) | AC_VENDOR_ITEM_ACCEPTED;
		}
		if ((Flags & AC_VENDOR_ITEM_ACCEPTED) != 0)
		{
			int64 Refusal = 0;
			const FAcUiInventoryDetail* Detail = DetailsByIid.Find(Candidate.Iid);
			// The item's own appraisal decides; without one, its class's does.
			const bool bOwnVerdict = Detail && Detail->Extras.Has(AC_ITEM_DETAIL_EXTRA_READ);
			if (bOwnVerdict ? Detail->Extras.HasItemFlag(AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD)
				: UnsellableWcids.Contains(Candidate.Wcid))
			{
				Refusal = AC_UI_VENDOR_ITEM_REJECTED_UNSELLABLE;
			}
			else if (HoldingIids.Contains(Candidate.Iid))
			{
				Refusal = AC_UI_VENDOR_ITEM_REJECTED_NOT_EMPTY;
			}
			if (Refusal != 0)
			{
				Flags = (Flags & ~static_cast<int64>(AC_VENDOR_ITEM_ACCEPTED)) | Refusal;
			}
		}
		if (Flags != Candidate.Flags)
		{
			Candidate.Flags = Flags;
			bChanged = true;
		}
	}
	if (bChanged && !bUsesNativeVendorStage)
	{
		VendorStage.RemoveAll([this](const FAcUiVendorStageEntry& Entry)
		{
			FAcUiVendorItem Candidate;
			return Entry.bSell && FindVendorItem(Entry.Iid, true, Candidate) &&
				(Candidate.Flags & AC_VENDOR_ITEM_ACCEPTED) == 0;
		});
	}
	return bChanged;
}
