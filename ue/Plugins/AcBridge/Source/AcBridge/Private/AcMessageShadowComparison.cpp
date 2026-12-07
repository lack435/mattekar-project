#include "AcMessageShadowComparison.h"

#include "AcBridgeReader.h"
#include "AcPresentationFrame.h"
#include "Containers/Set.h"

static const TCHAR* ShadowChannelName(EAcShadowChannel Channel)
{
	switch (Channel)
	{
	case EAcShadowChannel::Objects: return TEXT("objects");
	case EAcShadowChannel::Inventory: return TEXT("inventory");
	case EAcShadowChannel::Character: return TEXT("character");
	case EAcShadowChannel::Social: return TEXT("social-friends");
	case EAcShadowChannel::Magic: return TEXT("magic");
	case EAcShadowChannel::Vendor: return TEXT("vendor");
	case EAcShadowChannel::Trade: return TEXT("trade");
	case EAcShadowChannel::Titles: return TEXT("titles");
	case EAcShadowChannel::Housing: return TEXT("housing");
	case EAcShadowChannel::Books: return TEXT("books");
	case EAcShadowChannel::Contracts: return TEXT("contracts");
	case EAcShadowChannel::Fellowship: return TEXT("fellowship");
	case EAcShadowChannel::Allegiance: return TEXT("allegiance");
	default: return TEXT("unknown");
	}
}

void FAcMessageShadowComparison::Reset()
{
	PlayerId = 0;
	BridgeEpoch = 0;
	LastFrame = 0;
	InventorySequence = 0;
	CharacterSequence = 0;
	FriendsSequence = 0;
	MagicSequence = 0;
	VendorSequence = 0;
	TradeSequence = 0;
	TitleSequence = 0;
	HousingSequence = 0;
	HousingProfileSequence = 0;
	HousingAccessSequence = 0;
	BookSequence = 0;
	JournalSequence = 0;
	FellowshipSequence = 0;
	AllegianceSequence = 0;
	Inventory = {};
	Character = {};
	Friends = {};
	Magic = {};
	Vendor = {};
	Trade = {};
	Titles = {};
	Housing = {};
	HousingProfile = {};
	HousingAccess = {};
	BookSnapshot = {};
	Journal = {};
	Fellowship = {};
	Allegiance = {};
	Pending.Reset();
}

void FAcMessageShadowComparison::Compare(const AcCore::FShadowState& State, const FAcFrameContextV2& Context, double Now)
{
	if (!Context.bInWorld || !Context.Frame || !Context.Reader || Context.PlayerGuid == 0)
	{
		return;
	}
	if (PlayerId != Context.PlayerGuid || BridgeEpoch != Context.BridgeEpoch)
	{
		Reset();
		PlayerId = Context.PlayerGuid;
		BridgeEpoch = Context.BridgeEpoch;
	}
	if (LastFrame == Context.Frame->header.frame_index)
	{
		return;
	}
	LastFrame = Context.Frame->header.frame_index;

	FAcBridgeReader& Reader = *Context.Reader;
	Reader.ReadBridgeInventory(InventorySequence, Inventory);
	Reader.ReadBridgeCharacter(CharacterSequence, Character);
	Reader.ReadBridgeFriends(FriendsSequence, Friends);
	Reader.ReadMagicChannel(MagicSequence, Magic);
	Reader.ReadBridgeVendor(VendorSequence, Vendor);
	Reader.ReadBridgeTradeSession(TradeSequence, Trade);
	Reader.ReadBridgeTitles(TitleSequence, Titles);
	Reader.ReadBridgeHousing(HousingSequence, Housing);
	Reader.ReadBridgeHousingProfile(HousingProfileSequence, HousingProfile);
	Reader.ReadBridgeHousingAccess(HousingAccessSequence, HousingAccess);
	Reader.ReadBridgeBookSession(BookSequence, BookSnapshot);
	Reader.ReadBridgeJournal(JournalSequence, Journal);
	Reader.ReadBridgeSocial(FellowshipSequence, Fellowship);
	Reader.ReadBridgeAllegiance(AllegianceSequence, Allegiance);

	StartSample(Now);
	CompareObjects(State, *Context.Frame);
	if (State.GetPlayerId() == PlayerId)
	{
		if (State.GetQualities())
		{
			if (Inventory.bValid && Inventory.bComplete && Inventory.PlayerIid == PlayerId)
			{
				CompareInventory(State, Inventory);
			}
			if (Character.bValid && Character.bComplete && Character.PlayerIid == PlayerId)
			{
				CompareCharacter(State, Character);
			}
			if (Magic.bValid && Magic.bComplete && Magic.PlayerIid == PlayerId)
			{
				CompareMagic(State, Magic);
			}
		}
		if (State.GetVendor() && Vendor.bValid && Vendor.bActive && Vendor.BridgeEpoch == BridgeEpoch)
		{
			CompareVendor(*State.GetVendor(), Vendor);
		}
		if (State.GetFriends() && Friends.bValid && Friends.bComplete &&
			Friends.PlayerIid == PlayerId && Friends.BridgeEpoch == BridgeEpoch)
		{
			CompareFriends(State, Friends);
		}
		if (State.GetTrade().Source.Opcode && Trade.bValid && Trade.BridgeEpoch == BridgeEpoch)
		{
			CompareTrade(State.GetTrade(), PlayerId, Trade);
		}
		if (State.GetTitles() && Titles.bValid && Titles.bComplete &&
			Titles.PlayerIid == PlayerId && Titles.BridgeEpoch == BridgeEpoch)
		{
			CompareTitles(State, *State.GetTitles(), Titles);
		}
		CompareHousing(State.GetHousing());
		if (State.GetBook() && BookSnapshot.bValid && BookSnapshot.bOpen && BookSnapshot.BridgeEpoch == BridgeEpoch)
		{
			CompareBook(State, BookSnapshot);
		}
		if (Journal.bValid && Journal.bComplete && Journal.PlayerIid == PlayerId &&
			Journal.ActionBridgeEpoch == BridgeEpoch)
		{
			CompareContracts(State, Journal);
		}
		if (State.GetFellowship().RosterSource.Opcode && Fellowship.bValid && Fellowship.bComplete &&
			Fellowship.PlayerIid == PlayerId && Fellowship.BridgeEpoch == BridgeEpoch)
		{
			CompareFellowship(State.GetFellowship(), Fellowship);
		}
		if (State.GetAllegiance() && Allegiance.bValid && Allegiance.bComplete &&
			Allegiance.PlayerIid == PlayerId && Allegiance.BridgeEpoch == BridgeEpoch)
		{
			CompareAllegiance(*State.GetAllegiance(), Allegiance);
		}
	}
	FinishSample();
}

void FAcMessageShadowComparison::StartSample(double Now)
{
	++Sample;
	SampleTime = Now;
}

void FAcMessageShadowComparison::FinishSample()
{
	for (auto It = Pending.CreateIterator(); It; ++It)
	{
		if (It.Value().LastSample != Sample)
		{
			It.RemoveCurrent();
		}
	}
}

void FAcMessageShadowComparison::Check(EAcShadowChannel Channel, AcCore::FInboundMessageType Source, uint32 Id,
	const TCHAR* Field, uint64 Wire, uint64 Retail, int32 RowIndex)
{
	FAcShadowChannelStats& Stats = ChannelStats[static_cast<uint8>(Channel)];
	++Stats.Checks;
	if (Wire == Retail)
	{
		return;
	}
	const FAcShadowGroup Group{Source.Opcode, Source.Event, Id, FName(Field), RowIndex};
	FPendingDifference& Difference = Pending.FindOrAdd(Group, FPendingDifference{SampleTime, Sample, false});
	Difference.LastSample = Sample;
	// The ring is tapped before retail dispatch and the bridge channels publish independently.
	// Require a surviving difference across at least two sampled frames and a one-second grace period.
	if (!Difference.bReported && SampleTime - Difference.FirstSeen >= 1.0)
	{
		Difference.bReported = true;
		++Stats.Divergences;
		const uint64 Count = ++Divergences.FindOrAdd(Group);
		UE_LOG(LogAcMessageShadow, Log,
			TEXT("divergence channel=%s message=0x%04x event=0x%04x object=0x%08x field=%s wire=%llu retail=%llu count=%llu row=%d"),
			ShadowChannelName(Channel), Group.Opcode, Group.Event, Group.ObjectId, Field, Wire, Retail, Count, Group.RowIndex);
	}
}

void FAcMessageShadowComparison::CompareObjects(const AcCore::FShadowState& State, const AcBridgeFrame& Frame)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Objects;
	const auto& Objects = State.GetObjects();
	if (Objects.empty())
	{
		return;
	}
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	for (uint32 Index = 0; Index < Frame.header.object_count; ++Index)
	{
		const AcObject& Retail = Frame.objects[Index];
		const auto Found = Objects.find(Retail.object_id);
		if (Found == Objects.end())
		{
			// The bridge can include DAT-spawned scenery and drops objects outside its local walk.
			continue;
		}
		const AcCore::FShadowObject& Object = Found->second;
		const AcCore::FCreateObject& Wire = Object.Description;
		if (Wire.Weenie.WeenieClassId && Retail.weenie_class_id)
		{
			Check(Channel, Object.Source, Retail.object_id, TEXT("weenie-class"),
				Wire.Weenie.WeenieClassId, Retail.weenie_class_id);
		}
		if (Wire.Physics.SetupId && Retail.setup_id)
		{
			Check(Channel, Object.Source, Retail.object_id, TEXT("setup"),
				Wire.Physics.SetupId, Retail.setup_id);
		}
		// The bridge records simulated position, motion and animation. Their parity is stage 3.
	}
}

static bool IsOwned(uint32 ItemId, uint32 PlayerId, const std::map<uint32_t, AcCore::FShadowItem>& Items)
{
	// A valid pack graph has small depth. Bound a broken graph with a cycle.
	for (uint32 Depth = 0; ItemId && Depth < 32; ++Depth)
	{
		const auto Found = Items.find(ItemId);
		if (Found == Items.end())
		{
			break;
		}
		ItemId = Found->second.ParentId;
		if (ItemId == PlayerId)
		{
			return true;
		}
	}
	return false;
}

void FAcMessageShadowComparison::CompareInventory(const AcCore::FShadowState& State, const FAcInventorySnapshotState& Snapshot)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Inventory;
	const AcCore::FInboundMessageType Baseline = AcCore::FInboundMessageType::FromEvent(AcCore::PlayerDescriptionEventType);
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	const auto& Items = State.GetItems();
	TSet<uint32> Published;
	for (const FAcInventoryNodeState& Retail : Snapshot.Nodes)
	{
		Published.Add(Retail.Iid);
		const auto Found = Items.find(Retail.Iid);
		if (Found == Items.end())
		{
			Check(Channel, Baseline, Retail.Iid, TEXT("owned"), 0, 1);
			continue;
		}
		const AcCore::FShadowItem& Wire = Found->second;
		Check(Channel, Wire.Source, Retail.Iid, TEXT("parent"), Wire.ParentId, Retail.ParentIid);
		Check(Channel, Wire.Source, Retail.Iid, TEXT("wielded"), Wire.bWielded, Retail.bWielded);
		if (Wire.bWielded && Retail.bWielded)
		{
			Check(Channel, Wire.Source, Retail.Iid, TEXT("wield-location"),
				Wire.WieldLocation, Retail.CurrentWieldLocation);
		}
		if (Wire.StackSize && (Retail.MetadataFlags & AC_INVENTORY_META_STACK) != 0)
		{
			Check(Channel, Wire.StackSource, Retail.Iid, TEXT("stack-size"), *Wire.StackSize, Retail.StackSize);
		}
	}
	for (const auto& [Id, Wire] : Items)
	{
		if (!Published.Contains(Id) && IsOwned(Id, Snapshot.PlayerIid, Items))
		{
			Check(Channel, Wire.Source, Id, TEXT("owned"), 1, 0);
		}
	}
}

void FAcMessageShadowComparison::CompareCharacter(const AcCore::FShadowState& State, const FAcCharacterSnapshotState& Snapshot)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Character;
	using Type = AcCore::EPrivateQualityType;
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	const AcCore::FPlayerDescriptionQualities& Wire = *State.GetQualities();
	const uint32 Player = Snapshot.PlayerIid;
	const auto CompareProperty = [this, &State, Player](const auto& Entries, Type PropertyType, uint32 Key,
		const TCHAR* Field, uint64 Retail)
	{
		const auto Found = Entries.find(Key);
		const uint64 Value = Found == Entries.end() ? 0 : static_cast<uint64>(Found->second);
		Check(EAcShadowChannel::Character, State.GetQualitySource(PropertyType, Key), Player, Field, Value, Retail);
	};
	CompareProperty(Wire.Properties.LongIntegers.Entries, Type::LongInteger, 1, TEXT("total-xp"), Snapshot.TotalXp);
	CompareProperty(Wire.Properties.LongIntegers.Entries, Type::LongInteger, 2, TEXT("available-xp"), Snapshot.AvailableXp);
	CompareProperty(Wire.Properties.Integers.Entries, Type::Integer, 24, TEXT("skill-credits"), Snapshot.AvailableSkillCredits);
	CompareProperty(Wire.Properties.Integers.Entries, Type::Integer, 25, TEXT("level"), Snapshot.Level);
	for (const FAcCharacterStatState& Stat : Snapshot.Primaries)
	{
		if (Stat.Id >= 1 && Stat.Id <= Wire.Attributes.Attributes.size() &&
			(Wire.Attributes.WireMask & (1u << (Stat.Id - 1))) != 0)
		{
			const AcCore::FPlayerDescriptionAttribute& Attribute = Wire.Attributes.Attributes[Stat.Id - 1];
			const AcCore::FInboundMessageType Source = State.GetQualitySource(Type::Attribute, Stat.Id);
			const FString BaseField = FString::Printf(TEXT("primary-%u-base"), Stat.Id);
			const FString SpentField = FString::Printf(TEXT("primary-%u-xp"), Stat.Id);
			Check(Channel, Source, Player, *BaseField, Attribute.InitialLevel + Attribute.Ranks, Stat.BaseValue);
			Check(Channel, Source, Player, *SpentField, Attribute.PointsSpent, Stat.InvestedXp);
		}
	}
	for (const FAcCharacterStatState& Stat : Snapshot.Vitals)
	{
		const uint32 Index = (Stat.Id - 1) / 2;
		if (Stat.Id % 2 == 1 && Index < Wire.Attributes.Vitals.size() &&
			(Wire.Attributes.WireMask & (1u << (Index + Wire.Attributes.Attributes.size()))) != 0)
		{
			const AcCore::FPlayerDescriptionVital& Vital = Wire.Attributes.Vitals[Index];
			const FString Field = FString::Printf(TEXT("vital-%u-xp"), Stat.Id);
			Check(Channel, State.GetQualitySource(Type::Vital, Stat.Id), Player, *Field,
				Vital.Attribute.PointsSpent, Stat.InvestedXp);
		}
	}
	for (const FAcCharacterSkillState& Retail : Snapshot.Skills)
	{
		const auto Found = Wire.Skills.Entries.find(Retail.Id);
		if (Found != Wire.Skills.Entries.end() && Retail.AdvancementClass != AC_CHARACTER_CLASS_UNAVAILABLE)
		{
			const AcCore::FInboundMessageType Source = State.GetQualitySource(Type::Skill, Retail.Id);
			const FString ClassField = FString::Printf(TEXT("skill-%u-class"), Retail.Id);
			const FString SpentField = FString::Printf(TEXT("skill-%u-xp"), Retail.Id);
			Check(Channel, Source, Player, *ClassField, Found->second.AdvancementClass, Retail.AdvancementClass);
			Check(Channel, Source, Player, *SpentField, Found->second.WireExperienceSpent, Retail.InvestedXp);
		}
	}
}

void FAcMessageShadowComparison::CompareMagic(const AcCore::FShadowState& State, const FAcMagicSnapshotState& Snapshot)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Magic;
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	const auto& Book = State.GetQualities()->Spellbook.Entries;
	const auto& Effects = State.GetEnchantments();
	TSet<uint32> Learned;
	for (const FAcMagicSpellState& Retail : Snapshot.Spells)
	{
		if (Retail.bLearned)
		{
			Learned.Add(Retail.SpellId);
			Check(Channel, State.GetSpellSource(Retail.SpellId), Retail.SpellId, TEXT("learned"), Book.count(Retail.SpellId), 1);
		}
	}
	for (const auto& [Id, Spell] : Book)
	{
		if (!Learned.Contains(Id))
		{
			Check(Channel, State.GetSpellSource(Id), Id, TEXT("learned"), 1, 0);
		}
	}
	TSet<uint32> Published;
	for (const FAcMagicEffectState& Retail : Snapshot.Effects)
	{
		const uint32 Id = Retail.RawEnchantmentId;
		Published.Add(Id);
		const auto Found = Effects.find(Id);
		const AcCore::FInboundMessageType Source = State.GetEffectSource(Id);
		Check(Channel, Source, Id, TEXT("effect-present"), Found != Effects.end(), 1);
		if (Found != Effects.end())
		{
			const AcCore::FPlayerDescriptionEnchantment& Wire = Found->second;
			Check(Channel, Source, Id, TEXT("effect-caster"), Wire.CasterId, Retail.SourceIid);
			Check(Channel, Source, Id, TEXT("effect-stat-type"), Wire.StatModifierType, Retail.StatType);
			Check(Channel, Source, Id, TEXT("effect-stat-key"), Wire.StatModifierKey, Retail.StatKey);
		}
	}
	for (const auto& [Id, Effect] : Effects)
	{
		// The bridge publishes additive and multiplicative effects. Retail expires timed effects locally.
		if (!State.IsCooldownOrVitae(Id) && Effect.Duration == -1.0 && !Published.Contains(Id))
		{
			Check(Channel, State.GetEffectSource(Id), Id, TEXT("effect-present"), 1, 0);
		}
	}
}

void FAcMessageShadowComparison::CompareFriends(const AcCore::FShadowState& State, const FAcFriendsSnapshotState& Snapshot)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Social;
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	const auto& Wire = *State.GetFriends();
	TSet<uint32> Published;
	for (const FAcFriendState& Friend : Snapshot.Friends)
	{
		Published.Add(Friend.ObjectId);
		if (Wire.count(Friend.ObjectId) == 0)
		{
			Check(Channel, State.GetFriendSource(Friend.ObjectId), Friend.ObjectId, TEXT("friend-present"), 0, 1);
		}
	}
	for (const auto& [Id, Friend] : Wire)
	{
		Check(Channel, Friend.Source, Id, TEXT("friend-present"), 1, Published.Contains(Id));
	}
}

void FAcMessageShadowComparison::CompareVendor(const AcCore::FVendorInfo& Wire, const FAcVendorSnapshotState& Retail)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Vendor;
	constexpr uint32 SellCandidate = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE;
	const AcCore::FInboundMessageType Source = AcCore::FInboundMessageType::FromEvent(static_cast<uint32>(AcCore::EInventoryEventType::VendorInfo));
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	Check(Channel, Source, Wire.VendorId, TEXT("vendor-id"), Wire.VendorId, Retail.VendorIid);
	Check(Channel, Source, Wire.VendorId, TEXT("accepted-item-types"), Wire.ItemTypes, Retail.AcceptedItemTypes);
	Check(Channel, Source, Wire.VendorId, TEXT("alternate-currency"), Wire.CurrencyDataId != 0, Retail.bAlternateCurrency);
	if (Wire.CurrencyDataId)
	{
		Check(Channel, Source, Wire.VendorId, TEXT("currency-id"), Wire.CurrencyDataId, Retail.CurrencyWcid);
	}
	if (!Retail.bComplete)
	{
		return;
	}
	TMap<uint32, uint32> Amounts;
	for (const FAcVendorItemState& Item : Retail.Items)
	{
		if ((Item.Flags & SellCandidate) == 0)
		{
			Amounts.Add(Item.Iid, Item.Quantity);
		}
	}
	Check(Channel, Source, Wire.VendorId, TEXT("stock-row-count"), Wire.Items.size(), Amounts.Num());
	for (const AcCore::FItemProfile& Item : Wire.Items)
	{
		const uint32* Amount = Amounts.Find(Item.ItemId);
		Check(Channel, Source, Item.ItemId, TEXT("stock-present"), 1, Amount != nullptr);
		if (Amount)
		{
			Check(Channel, Source, Item.ItemId, TEXT("stock-quantity"), Item.Amount < 0 ? MAX_uint32 : Item.Amount, *Amount);
		}
	}
}

void FAcMessageShadowComparison::CompareTrade(const AcCore::FShadowTrade& Wire, uint32 Player,
	const FAcTradeSessionState& Retail)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Trade;
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	const uint32 Object = Wire.PartnerId ? Wire.PartnerId : Retail.PartnerIid;
	Check(Channel, Wire.Source, Object, TEXT("trade-open"), Wire.PartnerId != 0, Retail.bOpen);
	if (!Wire.PartnerId || !Retail.bOpen)
	{
		return;
	}
	Check(Channel, Wire.Source, Object, TEXT("trade-partner"), Wire.PartnerId, Retail.PartnerIid);
	Check(Channel, Wire.Source, Object, TEXT("trade-initiator"), Wire.InitiatorId == Player, Retail.bInitiator);
	Check(Channel, Wire.Source, Object, TEXT("trade-accepted"), Wire.bAccepted, Retail.bAccepted);
	Check(Channel, Wire.Source, Object, TEXT("trade-partner-accepted"), Wire.bPartnerAccepted, Retail.bPartnerAccepted);
	const auto CompareOffer = [this, &Wire, Object](const auto& Offer, const TArray<FAcInventoryNodeState>& Published,
		const TCHAR* CountField, const TCHAR* ItemField)
	{
		Check(EAcShadowChannel::Trade, Wire.Source, Object, CountField, Offer.size(), Published.Num());
		for (const FAcInventoryNodeState& Item : Published)
		{
			Check(EAcShadowChannel::Trade, Wire.Source, Item.Iid, ItemField, Offer.count(Item.Iid), 1);
		}
	};
	if (!Retail.bSelfOverflow)
	{
		CompareOffer(Wire.SelfItems, Retail.SelfItems, TEXT("trade-self-count"), TEXT("trade-self-item"));
	}
	if (!Retail.bPartnerOverflow)
	{
		CompareOffer(Wire.PartnerItems, Retail.PartnerItems, TEXT("trade-partner-count"), TEXT("trade-partner-item"));
	}
}

void FAcMessageShadowComparison::CompareTitles(const AcCore::FShadowState& State,
	const AcCore::FCharacterTitleTable& Wire, const FAcTitleSnapshotState& Retail)
{
	constexpr EAcShadowChannel Channel = EAcShadowChannel::Titles;
	++ChannelStats[static_cast<uint8>(Channel)].Samples;
	Check(Channel, State.GetDisplayTitleSource(), Retail.PlayerIid, TEXT("display-title"),
		Wire.DisplayTitleId, Retail.DisplayTitleId);
	Check(Channel, State.GetTitleCountSource(), Retail.PlayerIid, TEXT("title-count"), Wire.TitleIds.size(), Retail.TitleIds.Num());
	TSet<uint32> Published(Retail.TitleIds);
	for (const uint32 Id : Wire.TitleIds)
	{
		Check(Channel, State.GetTitleSource(Id), Id, TEXT("title-present"), 1, Published.Contains(Id));
	}
}

void FAcMessageShadowComparison::LogSummary() const
{
	for (uint8 Index = 0; Index < static_cast<uint8>(EAcShadowChannel::Count); ++Index)
	{
		const FAcShadowChannelStats& Stats = ChannelStats[Index];
		UE_LOG(LogAcMessageShadow, Log, TEXT("comparison channel=%s samples=%llu checks=%llu divergences=%llu"),
			ShadowChannelName(static_cast<EAcShadowChannel>(Index)), Stats.Samples, Stats.Checks, Stats.Divergences);
	}
}
