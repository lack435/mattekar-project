#include "AcFindTargetNearby.h"

#include "Algo/Sort.h"
#include "Math/UnrealMathUtility.h"

static constexpr uint32 GNearbyPlayerFlag = 0x8;
static constexpr uint32 GNearbyVendorFlag = 0x200;
static constexpr uint32 GNearbyDoorFlag = 0x1000;
static constexpr uint32 GNearbyCorpseFlag = 0x2000;
static constexpr uint32 GNearbyLifestoneFlag = 0x4000;
static constexpr uint32 GNearbyPortalFlag = 0x40000;
static constexpr uint32 GNearbyCreatureItemType = 0x10;
static constexpr uint32 GNearbyPortalItemType = 0x10000;
static constexpr uint32 GNearbyLifestoneItemType = 0x10000000;
static constexpr uint32 GNearbySignIcons[] = {0x060012D3, 0x06002356};

AcFindTarget::ENearbyKind AcFindTarget::ClassifyNearby(const FNearbyObject& Object)
{
	if (Object.bFellow)
	{
		return ENearbyKind::Fellow;
	}
	if (Object.DescriptionFlags & GNearbyPlayerFlag)
	{
		return ENearbyKind::Player;
	}
	if (Object.DescriptionFlags & GNearbyCorpseFlag)
	{
		return ENearbyKind::Corpse;
	}
	if ((Object.ItemType & GNearbyPortalItemType) || (Object.DescriptionFlags & GNearbyPortalFlag))
	{
		return ENearbyKind::Portal;
	}
	if ((Object.ItemType & GNearbyLifestoneItemType) || (Object.DescriptionFlags & GNearbyLifestoneFlag))
	{
		return ENearbyKind::Lifestone;
	}
	if (Object.DescriptionFlags & GNearbyVendorFlag)
	{
		return ENearbyKind::Vendor;
	}
	if (Object.ItemType & GNearbyCreatureItemType)
	{
		return Object.bAttackable ? ENearbyKind::Monster : ENearbyKind::Npc;
	}
	if (Object.DescriptionFlags & GNearbyDoorFlag)
	{
		return ENearbyKind::Door;
	}
	for (const uint32 Icon : GNearbySignIcons)
	{
		if (Object.IconId == Icon)
		{
			return ENearbyKind::Sign;
		}
	}
	return ENearbyKind::Other;
}

static bool IsPlayerKind(const AcFindTarget::ENearbyKind Kind)
{
	return Kind == AcFindTarget::ENearbyKind::Player || Kind == AcFindTarget::ENearbyKind::Fellow;
}

static bool NameHoldsAny(const FString& Name, const std::initializer_list<const TCHAR*> Words)
{
	for (const TCHAR* Word : Words)
	{
		if (Name.Contains(Word, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

double AcFindTarget::NearbyRelevance(const FNearbyObject& Object, const ENearbyKind Kind, const double AgeSeconds,
	const bool bUniqueName)
{
	const bool bPlayer = IsPlayerKind(Kind);
	double Score = 0.0;
	if (AgeSeconds >= 0.0)
	{
		Score += AgeSeconds <= 5.0 ? 1000.0 : AgeSeconds <= 15.0 ? 600.0 : AgeSeconds <= 30.0 ? 250.0 : 0.0;
	}
	if (bUniqueName && !bPlayer)
	{
		Score += Kind == ENearbyKind::Monster ? 350.0 : 500.0;
	}
	if (bPlayer)
	{
		Score -= 200.0;
	}
	else if (Object.Name.TrimStartAndEnd().Equals(TEXT("Exploration Marker"), ESearchCase::IgnoreCase))
	{
		Score += 450.0;
	}
	else if (Kind == ENearbyKind::Npc || Kind == ENearbyKind::Vendor)
	{
		Score += 180.0;
	}
	else if (Kind == ENearbyKind::Portal)
	{
		Score += 120.0;
	}
	else if (Kind == ENearbyKind::Corpse)
	{
		Score += bUniqueName ? -300.0 : -600.0;
	}
	else
	{
		Score += 300.0;
	}
	if (!bPlayer && Kind != ENearbyKind::Monster && Kind != ENearbyKind::Corpse)
	{
		if (NameHoldsAny(Object.Name, {TEXT("lever"), TEXT("switch"), TEXT("button"), TEXT("pedestal"), TEXT("altar")}))
		{
			Score += 900.0;
		}
		if (NameHoldsAny(Object.Name, {TEXT("key"), TEXT("gate"), TEXT("door"), TEXT("cache"), TEXT("crystal"),
			TEXT("orb"), TEXT("idol"), TEXT("fragment")}))
		{
			Score += 650.0;
		}
		// Long seen, or there before the list's first build, it fades.
		Score -= AgeSeconds < 0.0 ? 500.0 : FMath::Min(500.0, FMath::Max(0.0, AgeSeconds - 60.0) * 2.0);
	}
	if (Object.Name.Contains(TEXT("'s Legendary"), ESearchCase::IgnoreCase) || Object.bPet)
	{
		Score -= 2500.0;
	}
	Score += 400.0 / (1.0 + FMath::Max(0.0, Object.DistanceMeters) / 20.0);
	return Score;
}

void AcFindTarget::FNearbyList::Build(const double Now, const TConstArrayView<FNearbyObject> Objects)
{
	Entries.Reset(Objects.Num());
	TSet<int64> Present;
	Present.Reserve(Objects.Num());
	for (const FNearbyObject& Object : Objects)
	{
		const ENearbyKind Kind = ClassifyNearby(Object);
		Entries.Add({Object, Kind});
		Present.Add(Object.ObjectIid);
		FSeen* Found = Seen.Find(Object.ObjectIid);
		// A new name or kind is a new object.
		if (!Found || Found->Name != Object.Name || Found->Kind != Kind)
		{
			Found = &Seen.Add(Object.ObjectIid, {Object.Name, Kind, bBuilt ? Now : -1.0, 0});
		}
		Found->Misses = 0;
	}
	for (auto It = Seen.CreateIterator(); It; ++It)
	{
		if (!Present.Contains(It.Key()) && ++It.Value().Misses >= NearbyForgetAfterMisses)
		{
			It.RemoveCurrent();
		}
	}
	bBuilt = true;
}

void AcFindTarget::FNearbyList::Reset()
{
	Entries.Reset();
	Seen.Reset();
	bBuilt = false;
}

const AcFindTarget::FNearbyObject* AcFindTarget::FNearbyList::Find(const int64 ObjectIid) const
{
	const FEntry* Found = Entries.FindByPredicate([ObjectIid](const FEntry& Entry)
	{
		return Entry.Object.ObjectIid == ObjectIid;
	});
	return Found ? &Found->Object : nullptr;
}

/** The Default order's kind rank: players and fellows, monsters, NPCs, vendors, portals, lifestones, corpses, signs. */
static int32 DefaultKindRank(const AcFindTarget::ENearbyKind Kind)
{
	using AcFindTarget::ENearbyKind;
	switch (Kind)
	{
	case ENearbyKind::Fellow:
	case ENearbyKind::Player:
		return 0;
	case ENearbyKind::Monster:
		return 1;
	case ENearbyKind::Npc:
		return 2;
	case ENearbyKind::Vendor:
		return 3;
	case ENearbyKind::Portal:
		return 4;
	case ENearbyKind::Lifestone:
		return 5;
	case ENearbyKind::Corpse:
		return 6;
	case ENearbyKind::Sign:
		return 7;
	default:
		return 8;
	}
}

/** A kind's group key and label; an empty key is a row of its own (a fellow). Others group by name. */
static void NearbyGroupOf(const AcFindTarget::ENearbyKind Kind, const FString& Name, FString& OutKey, FString& OutLabel)
{
	using AcFindTarget::ENearbyKind;
	switch (Kind)
	{
	case ENearbyKind::Fellow:
		OutKey.Reset();
		OutLabel = FString::Printf(TEXT("Fellow: %s"), *Name);
		return;
	case ENearbyKind::Player:
		OutKey = TEXT("kind:players");
		OutLabel = TEXT("Players");
		return;
	case ENearbyKind::Portal:
		OutKey = TEXT("kind:portals");
		OutLabel = TEXT("Portals");
		return;
	case ENearbyKind::Npc:
		OutKey = TEXT("kind:npcs");
		OutLabel = TEXT("NPCs");
		return;
	case ENearbyKind::Vendor:
		OutKey = TEXT("kind:vendors");
		OutLabel = TEXT("Vendors");
		return;
	case ENearbyKind::Corpse:
		OutKey = TEXT("kind:corpses");
		OutLabel = TEXT("Corpses");
		return;
	case ENearbyKind::Lifestone:
		OutKey = TEXT("kind:lifestones");
		OutLabel = TEXT("Lifestones");
		return;
	case ENearbyKind::Sign:
		OutKey = TEXT("kind:signs");
		OutLabel = TEXT("Signs");
		return;
	default:
		OutKey = TEXT("name:") + Name.TrimStartAndEnd().ToLower();
		OutLabel = Name;
		return;
	}
}

TArray<AcFindTarget::FNearbyRow> AcFindTarget::FNearbyList::MakeRows(const double Now, const FOptions& Options,
	const FString& Filter, const TSet<FString>& OpenGroups) const
{
	struct FListed
	{
		const FEntry* Entry = nullptr;
		FString LowerName;
		double Score = 0.0;
	};
	const FString Needle = Filter.TrimStartAndEnd();
	TArray<FListed> Listed;
	TMap<FString, int32> NameCounts;
	for (const FEntry& Entry : Entries)
	{
		const bool bShown = IsPlayerKind(Entry.Kind) ? Options.bShowPlayers :
			Entry.Kind == ENearbyKind::Monster ? Options.bShowMonsters : Options.bShowOther;
		if (!bShown || Entry.Object.DistanceMeters > Options.DetectionRange ||
			Entry.Object.Name.TrimStartAndEnd().IsEmpty() ||
			(!Needle.IsEmpty() && !Entry.Object.Name.Contains(Needle, ESearchCase::IgnoreCase)))
		{
			continue;
		}
		FListed& Item = Listed.AddDefaulted_GetRef();
		Item.Entry = &Entry;
		Item.LowerName = Entry.Object.Name.TrimStartAndEnd().ToLower();
		++NameCounts.FindOrAdd(Item.LowerName);
	}
	for (FListed& Item : Listed)
	{
		const FSeen* Found = Seen.Find(Item.Entry->Object.ObjectIid);
		const double Age = Found && Found->FirstSeconds >= 0.0 ? FMath::Max(0.0, Now - Found->FirstSeconds) : -1.0;
		Item.Score = NearbyRelevance(Item.Entry->Object, Item.Entry->Kind, Age, NameCounts.FindRef(Item.LowerName) == 1);
	}
	const ENearbyOrder Order = Options.NearbyOrder;
	Algo::Sort(Listed, [Order](const FListed& A, const FListed& B)
	{
		const double DistanceA = A.Entry->Object.DistanceMeters;
		const double DistanceB = B.Entry->Object.DistanceMeters;
		const int32 NameOrder = A.LowerName.Compare(B.LowerName);
		const auto ById = [&A, &B]() { return A.Entry->Object.ObjectIid < B.Entry->Object.ObjectIid; };
		switch (Order)
		{
		case ENearbyOrder::Default:
		{
			const int32 RankA = DefaultKindRank(A.Entry->Kind);
			const int32 RankB = DefaultKindRank(B.Entry->Kind);
			if (RankA != RankB)
			{
				return RankA < RankB;
			}
			break;
		}
		case ENearbyOrder::Name:
			if (NameOrder != 0)
			{
				return NameOrder < 0;
			}
			return DistanceA != DistanceB ? DistanceA < DistanceB : ById();
		case ENearbyOrder::Relevance:
			if (A.Score != B.Score)
			{
				return A.Score > B.Score;
			}
			break;
		default:
			break;
		}
		if (DistanceA != DistanceB)
		{
			return DistanceA < DistanceB;
		}
		return NameOrder != 0 ? NameOrder < 0 : ById();
	});

	const auto MakeObjectRow = [](const FNearbyObject& Object, const ENearbyRowType Type, const FString& Label)
	{
		FNearbyRow Row;
		Row.Type = Type;
		Row.Label = Label;
		Row.ObjectIid = Object.ObjectIid;
		Row.DistanceMeters = Object.DistanceMeters;
		Row.IconId = Object.IconId;
		Row.UnderlayIconId = Object.UnderlayIconId;
		Row.OverlayIconId = Object.OverlayIconId;
		return Row;
	};
	TArray<FNearbyRow> Rows;
	Rows.Reserve(Listed.Num());
	if (Options.bExpandAll)
	{
		for (const FListed& Item : Listed)
		{
			FString Key;
			FString Label = Item.Entry->Object.Name;
			if (Item.Entry->Kind == ENearbyKind::Fellow)
			{
				NearbyGroupOf(Item.Entry->Kind, Item.Entry->Object.Name, Key, Label);
			}
			Rows.Add(MakeObjectRow(Item.Entry->Object, ENearbyRowType::Object, Label));
		}
		return Rows;
	}
	// Each group in its first member's place; its members, in the list's order, after it while it is open.
	TArray<FString> Keys;
	Keys.Reserve(Listed.Num());
	TMap<FString, TArray<int32>> Members;
	for (int32 Index = 0; Index < Listed.Num(); ++Index)
	{
		FString Key;
		FString Label;
		NearbyGroupOf(Listed[Index].Entry->Kind, Listed[Index].Entry->Object.Name, Key, Label);
		Keys.Add(Key);
		if (!Key.IsEmpty())
		{
			Members.FindOrAdd(Key).Add(Index);
		}
	}
	TSet<FString> Emitted;
	for (int32 Index = 0; Index < Listed.Num(); ++Index)
	{
		const FNearbyObject& Object = Listed[Index].Entry->Object;
		const FString& Key = Keys[Index];
		FString UnusedKey;
		FString Label;
		NearbyGroupOf(Listed[Index].Entry->Kind, Object.Name, UnusedKey, Label);
		const TArray<int32>* Group = Key.IsEmpty() ? nullptr : Members.Find(Key);
		if (!Group || Group->Num() < 2)
		{
			Rows.Add(MakeObjectRow(Object, ENearbyRowType::Object,
				Listed[Index].Entry->Kind == ENearbyKind::Fellow ? Label : Object.Name));
			continue;
		}
		if (Emitted.Contains(Key))
		{
			continue;
		}
		Emitted.Add(Key);
		const FListed* Nearest = &Listed[(*Group)[0]];
		for (const int32 Member : *Group)
		{
			const FNearbyObject& Candidate = Listed[Member].Entry->Object;
			const FNearbyObject& Best = Nearest->Entry->Object;
			if (Candidate.DistanceMeters < Best.DistanceMeters ||
				(Candidate.DistanceMeters == Best.DistanceMeters && Candidate.ObjectIid < Best.ObjectIid))
			{
				Nearest = &Listed[Member];
			}
		}
		FNearbyRow GroupRow = MakeObjectRow(Nearest->Entry->Object, ENearbyRowType::Group,
			FString::Printf(TEXT("%s (%d)"), *Label, Group->Num()));
		GroupRow.GroupKey = Key;
		GroupRow.Count = Group->Num();
		GroupRow.bOpen = OpenGroups.Contains(Key);
		Rows.Add(GroupRow);
		if (GroupRow.bOpen)
		{
			for (const int32 Member : *Group)
			{
				FNearbyRow MemberRow = MakeObjectRow(Listed[Member].Entry->Object, ENearbyRowType::Member,
					Listed[Member].Entry->Object.Name);
				MemberRow.GroupKey = Key;
				Rows.Add(MemberRow);
			}
		}
	}
	return Rows;
}
