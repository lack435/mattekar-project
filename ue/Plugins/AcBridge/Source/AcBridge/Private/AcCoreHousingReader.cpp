#include "AcBridgeReader.h"

#include "AcBookCodePage.h"
#include "AcCore/AcShadowState.h"
#include "AcCoreHousingProjection.h"
#include "AcDomainSources.h"
#include "AcInventoryHelpers.h"
#include "AcLobbyNativeHousing.h"
#include "AcNativeHousingState.h"
#include "Containers/StringConv.h"

#include <algorithm>

static FString CopyHousingName(const std::string& Name, size_t Capacity, uint32 TruncatedFlag,
	uint32& OutFlags)
{
	if (Name.size() >= Capacity)
	{
		OutFlags |= TruncatedFlag;
	}
	const std::string Bounded = Name.substr(0, Capacity - 1);
	return AcBookCodePage::Decode(Bounded);
}

static FAcHousingPaymentState ProjectHousePayment(const AcCore::FHousePayment& Payment)
{
	FAcHousingPaymentState Out;
	Out.Wcid = Payment.WeenieClassId;
	Out.Required = static_cast<uint32>(Payment.Required);
	Out.Paid = static_cast<uint32>(Payment.Paid);
	Out.Singular = CopyHousingName(Payment.SingularName, AC_HOUSING_PAYMENT_NAME_MAX,
		AC_HOUSING_PAYMENT_SINGULAR_TRUNCATED, Out.Flags);
	Out.Plural = CopyHousingName(Payment.PluralName, AC_HOUSING_PAYMENT_NAME_MAX,
		AC_HOUSING_PAYMENT_PLURAL_TRUNCATED, Out.Flags);
	return Out;
}

static bool ProjectHousePayments(const std::vector<AcCore::FHousePayment>& Wire,
	TArray<FAcHousingPaymentState>& InOutPayments)
{
	if (Wire.size() != static_cast<size_t>(InOutPayments.Num()))
	{
		return false;
	}
	for (int32 Index = 0; Index < InOutPayments.Num(); ++Index)
	{
		FAcHousingPaymentState Projected = ProjectHousePayment(Wire[Index]);
		FAcHousingPaymentState& Retail = InOutPayments[Index];
		if (Projected.Wcid != Retail.Wcid || Projected.Required != Retail.Required ||
			Projected.Paid != Retail.Paid || Projected.Flags != Retail.Flags ||
			Projected.Singular != Retail.Singular || Projected.Plural != Retail.Plural)
		{
			return false;
		}
		Retail = MoveTemp(Projected);
	}
	return true;
}

void AcProjectNativeHousePayments(const std::vector<AcCore::FHousePayment>& Wire, TArray<FAcHousingPaymentState>& Out)
{
	Out.Reserve(static_cast<int32>(Wire.size()));
	for (const AcCore::FHousePayment& Payment : Wire)
	{
		FAcHousingPaymentState& Row = Out.Add_GetRef(ProjectHousePayment(Payment));
		Row.Required = static_cast<uint32>(std::max(Payment.Required, 0));
		Row.Paid = static_cast<uint32>(std::max(Payment.Paid, 0));
		// Classic GDL leaves the plural name empty.
		if (Row.Plural.IsEmpty())
		{
			Row.Plural = Row.Wcid == AcInventoryHelpers::PyrealWcid ? FString(TEXT("Pyreals")) : Row.Singular;
		}
	}
}

void AcProjectNativeHouseAccess(const AcCore::FHouseAccessRestrictions& Access, FAcHousingAccessState& InOutAccess)
{
	InOutAccess.bValid = InOutAccess.bComplete = true;
	InOutAccess.Flags = AC_HOUSING_ACCESS_VALID | AC_HOUSING_ACCESS_COMPLETE;
	InOutAccess.HarVersion = Access.WireHeader;
	InOutAccess.MonarchIid = Access.MonarchId;
	InOutAccess.RoommateCount = static_cast<uint32>(Access.RoommateIds.size());
	InOutAccess.bOpenHouse = (Access.Bitmask & AC_HOUSING_HAR_OPEN) != 0;
	InOutAccess.bAllegianceGuest = (Access.Bitmask & AC_HOUSING_HAR_ALLEGIANCE_GUEST) != 0;
	InOutAccess.bAllegianceStorage = (Access.Bitmask & AC_HOUSING_HAR_ALLEGIANCE_STORAGE) != 0;
	InOutAccess.Guests.Reset(static_cast<int32>(Access.Guests.size()));
	for (const AcCore::FHouseGuest& Guest : Access.Guests)
	{
		FAcHousingGuestState& Row = InOutAccess.Guests.AddDefaulted_GetRef();
		Row.Iid = Guest.ObjectId;
		Row.bStorage = Guest.StoragePermission != 0;
		Row.Flags = Row.bStorage ? AC_HOUSING_GUEST_STORAGE : 0;
		Row.Name = AcBookCodePage::Decode(Guest.Name.data(), static_cast<int32>(Guest.Name.size()));
	}
}

bool FAcBridgeReader::ReadNativeHousing(uint32& InOutSequence, FAcHousingSnapshotState& Out) const
{
	FAcNativeHousingState Snapshot;
	if (!NativeEpoch || !AcLobbyNativeHousing::CopyState(*NativeLobby, InOutSequence, Snapshot))
	{
		return false;
	}
	Out = {};
	Out.bValid = Out.bComplete = true;
	Out.BridgeEpoch = Out.PlayerEpoch = NativeEpoch;
	Out.PlayerIid = Snapshot.PlayerId;
	Out.Generation = Snapshot.Generation;
	Out.bHasHouse = Snapshot.House.has_value();
	if (Snapshot.House)
	{
		const AcCore::FHouseData& Data = *Snapshot.House;
		Out.PurchaseTime = static_cast<uint32>(Data.PurchaseTime);
		Out.MaintenanceTime = static_cast<uint32>(Data.RentTime);
		Out.HouseType = Data.HouseType;
		Out.MaintenanceFree = static_cast<uint32>(Data.MaintenanceFree);
		Out.CellId = Data.Position.CellId;
		Out.Origin = FVector3f(Data.Position.Origin.X, Data.Position.Origin.Y, Data.Position.Origin.Z);
		Out.HookVisibility = Snapshot.HookVisibility;
		Out.HookGeneration = Snapshot.HookGeneration;
		Out.bComplete = !Out.Origin.ContainsNaN();
		AcProjectNativeHousePayments(Data.Purchase, Out.Purchase);
		AcProjectNativeHousePayments(Data.Rent, Out.Maintenance);
	}
	return true;
}

bool FAcBridgeReader::ReadNativeHousingProfile(uint32& InOutSequence, FAcHousingProfileState& Out) const
{
	FAcNativeHousingProfile Snapshot;
	if (!NativeEpoch || !AcLobbyNativeHousing::CopyProfile(*NativeLobby, InOutSequence, Snapshot))
	{
		return false;
	}
	const AcCore::FHouseProfile& Profile = Snapshot.Profile;
	Out = {};
	Out.BridgeEpoch = Out.PlayerEpoch = NativeEpoch;
	Out.PlayerIid = Snapshot.PlayerId;
	Out.Generation = Snapshot.Generation;
	Out.bValid = Profile.MarkerId && Profile.PropertyId;
	Out.bActive = Snapshot.bActive;
	Out.MarkerIid = Profile.MarkerId;
	Out.HouseId = Profile.PropertyId;
	Out.OwnerIid = Profile.OwnerId;
	Out.Bitmask = Profile.Bitmask;
	Out.HouseType = Profile.HouseType;
	Out.MinLevel = static_cast<uint32>(Profile.MinimumLevel);
	Out.MaxLevel = static_cast<uint32>(Profile.MaximumLevel);
	Out.MinAllegianceRank = static_cast<uint32>(Profile.MinimumAllegianceRank);
	Out.MaxAllegianceRank = static_cast<uint32>(Profile.MaximumAllegianceRank);
	Out.MaintenanceFree = static_cast<uint32>(Profile.MaintenanceFree);
	Out.OwnerName = CopyHousingName(Profile.OwnerName, AC_HOUSING_OWNER_NAME_MAX,
		AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED, Out.Flags);
	AcProjectNativeHousePayments(Profile.Purchase, Out.Purchase);
	AcProjectNativeHousePayments(Profile.Rent, Out.Maintenance);
	Out.bComplete = true;
	return true;
}

bool FAcBridgeReader::ReadNativeHousingAccess(uint32& InOutSequence, FAcHousingAccessState& Out) const
{
	FAcNativeHousingAccess Snapshot;
	if (!NativeEpoch || !AcLobbyNativeHousing::CopyAccess(*NativeLobby, InOutSequence, Snapshot))
	{
		return false;
	}
	Out = {};
	Out.BridgeEpoch = Out.PlayerEpoch = NativeEpoch;
	Out.PlayerIid = Snapshot.PlayerId;
	Out.Generation = Snapshot.Generation;
	if (!Snapshot.Restrictions)
	{
		return true;
	}
	AcProjectNativeHouseAccess(*Snapshot.Restrictions, Out);
	return true;
}

static bool ProjectHouse(const AcCore::FShadowHousing& Wire, FAcHousingSnapshotState& InOutHouse)
{
	if (!Wire.OwnershipSource.Opcode || Wire.Data.has_value() != InOutHouse.bHasHouse)
	{
		return false;
	}
	InOutHouse.bHasHouse = Wire.Data.has_value();
	if (!Wire.Data)
	{
		return true;
	}

	const AcCore::FHouseData& Data = *Wire.Data;
	const uint32 PurchaseTime = static_cast<uint32>(Data.PurchaseTime);
	const uint32 RentTime = static_cast<uint32>(Data.RentTime);
	const uint32 MaintenanceFree = static_cast<uint32>(Data.MaintenanceFree);
	const FVector3f Origin(Data.Position.Origin.X, Data.Position.Origin.Y, Data.Position.Origin.Z);
	if (PurchaseTime != InOutHouse.PurchaseTime || RentTime != InOutHouse.MaintenanceTime ||
		Data.HouseType != InOutHouse.HouseType || MaintenanceFree != InOutHouse.MaintenanceFree ||
		Data.Position.CellId != InOutHouse.CellId || Origin != InOutHouse.Origin ||
		!ProjectHousePayments(Data.Purchase, InOutHouse.Purchase) ||
		!ProjectHousePayments(Data.Rent, InOutHouse.Maintenance))
	{
		return false;
	}
	InOutHouse.PurchaseTime = PurchaseTime;
	InOutHouse.MaintenanceTime = RentTime;
	InOutHouse.HouseType = Data.HouseType;
	InOutHouse.MaintenanceFree = MaintenanceFree;
	InOutHouse.CellId = Data.Position.CellId;
	InOutHouse.Origin = Origin;
	return true;
}

static bool ProjectHouseProfile(const AcCore::FShadowHousing& Wire, FAcHousingProfileState& InOutProfile)
{
	if (!Wire.Profile || !InOutProfile.bActive)
	{
		return false;
	}

	const AcCore::FHouseProfile& Profile = *Wire.Profile;
	const uint32 MinLevel = static_cast<uint32>(Profile.MinimumLevel);
	const uint32 MaxLevel = static_cast<uint32>(Profile.MaximumLevel);
	const uint32 MinRank = static_cast<uint32>(Profile.MinimumAllegianceRank);
	const uint32 MaxRank = static_cast<uint32>(Profile.MaximumAllegianceRank);
	const uint32 MaintenanceFree = static_cast<uint32>(Profile.MaintenanceFree);
	uint32 NameFlags = 0;
	FString OwnerName = CopyHousingName(Profile.OwnerName, AC_HOUSING_OWNER_NAME_MAX,
		AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED, NameFlags);
	if (Profile.MarkerId != InOutProfile.MarkerIid || Profile.PropertyId != InOutProfile.HouseId ||
		Profile.OwnerId != InOutProfile.OwnerIid || Profile.Bitmask != InOutProfile.Bitmask ||
		Profile.HouseType != InOutProfile.HouseType || MinLevel != InOutProfile.MinLevel ||
		MaxLevel != InOutProfile.MaxLevel || MinRank != InOutProfile.MinAllegianceRank ||
		MaxRank != InOutProfile.MaxAllegianceRank || MaintenanceFree != InOutProfile.MaintenanceFree ||
		NameFlags != (InOutProfile.Flags & AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED) ||
		OwnerName != InOutProfile.OwnerName ||
		!ProjectHousePayments(Profile.Purchase, InOutProfile.Purchase) ||
		!ProjectHousePayments(Profile.Rent, InOutProfile.Maintenance))
	{
		return false;
	}
	InOutProfile.MarkerIid = Profile.MarkerId;
	InOutProfile.HouseId = Profile.PropertyId;
	InOutProfile.OwnerIid = Profile.OwnerId;
	InOutProfile.Bitmask = Profile.Bitmask;
	InOutProfile.HouseType = Profile.HouseType;
	InOutProfile.MinLevel = MinLevel;
	InOutProfile.MaxLevel = MaxLevel;
	InOutProfile.MinAllegianceRank = MinRank;
	InOutProfile.MaxAllegianceRank = MaxRank;
	InOutProfile.MaintenanceFree = MaintenanceFree;
	InOutProfile.OwnerName = MoveTemp(OwnerName);
	return true;
}

static bool ProjectHouseAccess(const AcCore::FShadowHousing& Wire, FAcHousingAccessState& InOutAccess)
{
	if (!Wire.Access)
	{
		return false;
	}
	const AcCore::FHouseAccessRestrictions& Access = *Wire.Access;
	const bool bOpenHouse = (Access.Bitmask & AC_HOUSING_HAR_OPEN) != 0u;
	const bool bAllegianceGuest = (Access.Bitmask & AC_HOUSING_HAR_ALLEGIANCE_GUEST) != 0u;
	const bool bAllegianceStorage = (Access.Bitmask & AC_HOUSING_HAR_ALLEGIANCE_STORAGE) != 0u;
	if (Access.WireHeader != InOutAccess.HarVersion || Access.MonarchId != InOutAccess.MonarchIid ||
		Access.RoommateIds.size() != InOutAccess.RoommateCount ||
		Access.Guests.size() != static_cast<size_t>(InOutAccess.Guests.Num()) ||
		bOpenHouse != InOutAccess.bOpenHouse || bAllegianceGuest != InOutAccess.bAllegianceGuest ||
		bAllegianceStorage != InOutAccess.bAllegianceStorage)
	{
		return false;
	}
	for (FAcHousingGuestState& Retail : InOutAccess.Guests)
	{
		const std::vector<AcCore::FHouseGuest>::const_iterator Guest = std::find_if(
			Access.Guests.begin(), Access.Guests.end(), [&Retail](const AcCore::FHouseGuest& Row)
			{
				return Row.ObjectId == Retail.Iid;
			});
		if (Guest == Access.Guests.end())
		{
			return false;
		}
		FAcHousingGuestState Projected;
		Projected.Iid = Guest->ObjectId;
		Projected.bStorage = Guest->StoragePermission != 0;
		Projected.Flags = Projected.bStorage ? AC_HOUSING_GUEST_STORAGE : 0u;
		std::string Name = Guest->Name;
		for (char& Character : Name)
		{
			const uint8 Byte = static_cast<uint8>(Character);
			if (Byte < 0x20u || Byte >= 0x7Fu)
			{
				Character = '?';
			}
		}
		Projected.Name = CopyHousingName(Name, AC_HOUSING_GUEST_NAME_MAX,
			AC_HOUSING_GUEST_NAME_TRUNCATED, Projected.Flags);
		if (Projected.Flags != Retail.Flags || Projected.Name != Retail.Name)
		{
			return false;
		}
		Retail = MoveTemp(Projected);
	}
	InOutAccess.HarVersion = Access.WireHeader;
	InOutAccess.MonarchIid = Access.MonarchId;
	InOutAccess.RoommateCount = static_cast<uint32>(Access.RoommateIds.size());
	InOutAccess.bOpenHouse = bOpenHouse;
	InOutAccess.bAllegianceGuest = bAllegianceGuest;
	InOutAccess.bAllegianceStorage = bAllegianceStorage;
	return true;
}

void FAcBridgeReader::ClearCoreHousing()
{
	CoreHouseSequence = 0;
	CoreHouseProfileSequence = 0;
	CoreHouseAccessSequence = 0;
}

uint32 FAcBridgeReader::GetCoreHouseSequence() const
{
	return Shared && Shared->housing_extension.snapshot.seq == CoreHouseSequence ? CoreHouseSequence : 0;
}

uint32 FAcBridgeReader::GetCoreHouseProfileSequence() const
{
	return Shared && Shared->housing_extension.profile.seq == CoreHouseProfileSequence ? CoreHouseProfileSequence : 0;
}

uint32 FAcBridgeReader::GetCoreHouseAccessSequence() const
{
	return Shared && Shared->housing_extension.access.seq == CoreHouseAccessSequence ? CoreHouseAccessSequence : 0;
}

bool FAcBridgeReader::HasCoreHousing() const
{
	if (!GetCoreHouseSequence())
	{
		return false;
	}
	if (!GetCoreHouseProfileSequence())
	{
		uint32 Sequence = 0;
		FAcHousingProfileState Profile;
		if (ReadBridgeHousingProfile(Sequence, Profile) && Profile.bValid && Profile.bComplete && Profile.bActive)
		{
			return false;
		}
	}
	if (!GetCoreHouseAccessSequence())
	{
		uint32 Sequence = 0;
		FAcHousingAccessState Access;
		if (ReadBridgeHousingAccess(Sequence, Access) && Access.bValid && Access.bComplete)
		{
			return false;
		}
	}
	return true;
}

template <typename SnapshotType, typename ReadType, typename ProjectType>
static void PublishHousingProjection(uint32& InOutSequence, SnapshotType& Out, ReadType ReadRetail,
	ProjectType Project, const AcCore::FShadowState& State, uint32 BridgeEpoch)
{
	if (InOutSequence && Out.BridgeEpoch == BridgeEpoch && Out.PlayerIid == State.GetPlayerId())
	{
		return;
	}
	InOutSequence = 0;
	uint32 Sequence = 0;
	SnapshotType Envelope;
	// The ring and bridge can advance in different frames. Match the payload before
	// attaching the action generation, including same-marker and same-count updates.
	if (ReadRetail(Sequence, Envelope) && Envelope.bValid && Envelope.bComplete &&
		Envelope.BridgeEpoch == BridgeEpoch && Envelope.PlayerIid == State.GetPlayerId() &&
		Project(State.GetHousing(), Envelope))
	{
		Out = MoveTemp(Envelope);
		InOutSequence = Sequence;
	}
}

void FAcBridgeReader::PublishCoreHousing(const AcCore::FShadowState& State, uint32 BridgeEpoch)
{
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Housing) || !Shared)
	{
		ClearCoreHousing();
		return;
	}
	CoreHouseSequence = GetCoreHouseSequence();
	CoreHouseProfileSequence = GetCoreHouseProfileSequence();
	CoreHouseAccessSequence = GetCoreHouseAccessSequence();
	PublishHousingProjection(CoreHouseSequence, CoreHouse,
		[this](uint32& Sequence, FAcHousingSnapshotState& Out) { return ReadBridgeHousing(Sequence, Out); },
		ProjectHouse, State, BridgeEpoch);
	PublishHousingProjection(CoreHouseProfileSequence, CoreHouseProfile,
		[this](uint32& Sequence, FAcHousingProfileState& Out) { return ReadBridgeHousingProfile(Sequence, Out); },
		ProjectHouseProfile, State, BridgeEpoch);
	PublishHousingProjection(CoreHouseAccessSequence, CoreHouseAccess,
		[this](uint32& Sequence, FAcHousingAccessState& Out) { return ReadBridgeHousingAccess(Sequence, Out); },
		ProjectHouseAccess, State, BridgeEpoch);
}
