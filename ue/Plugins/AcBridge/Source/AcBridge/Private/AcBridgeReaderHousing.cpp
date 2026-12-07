// FAcBridgeReader panel readers (part 2/3): housing, crafting session, housing
// profile/access, and allegiance/friends/squelch social management. Split from
// the former single AcBridgeReaderUi.cpp.

#include "AcBridgeReader.h"
#include "AcBridgeReaderHelpers.h"
#include "AcBridgeReaderScratch.h"

#include "HAL/PlatformMisc.h"

bool FAcBridgeReader::ReadBridgeHousing(
	uint32& InOutLastSeq, FAcHousingSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) { *OutRejected = false; }
	if (Shared == nullptr) { return false; }
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) { *OutRejected = true; }
		return false;
	}
	const AcHousingSnapshot& Source = Shared->housing_extension.snapshot;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcHousingSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0) { continue; }

		constexpr uint32 KnownFlags = AC_HOUSING_VALID |
			AC_HOUSING_COMPLETE | AC_HOUSING_HAS_HOUSE |
			AC_HOUSING_OVERFLOW;
		if (Copy.schema != AC_HOUSING_SCHEMA ||
			Copy.byte_size != sizeof(AcHousingSnapshot) ||
			(Copy.flags & ~KnownFlags) != 0u ||
			Copy.purchase_count > AC_HOUSING_MAX_PAYMENTS ||
			Copy.maintenance_count > AC_HOUSING_MAX_PAYMENTS ||
			Copy.hook_visibility > AC_HOUSING_HOOK_VISIBILITY_MIXED ||
			!FMath::IsFinite(Copy.origin_x) || !FMath::IsFinite(Copy.origin_y) ||
			!FMath::IsFinite(Copy.origin_z))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}

		FAcHousingSnapshotState Tmp;
		Tmp.bValid = (Copy.flags & AC_HOUSING_VALID) != 0u;
		Tmp.bComplete = (Copy.flags & AC_HOUSING_COMPLETE) != 0u;
		Tmp.bHasHouse = (Copy.flags & AC_HOUSING_HAS_HOUSE) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation = (static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		Tmp.PurchaseTime = Copy.purchase_time;
		Tmp.MaintenanceTime = Copy.maintenance_time;
		Tmp.HouseType = Copy.house_type;
		Tmp.MaintenanceFree = Copy.maintenance_free;
		Tmp.CellId = Copy.cell_id;
		Tmp.HookVisibility = Copy.hook_visibility;
		Tmp.HookGeneration = (static_cast<uint64>(Copy.hook_generation_hi) << 32) |
			Copy.hook_generation_lo;
		Tmp.Origin = FVector3f(Copy.origin_x, Copy.origin_y, Copy.origin_z);
		if (Tmp.bValid && (Tmp.BridgeEpoch == 0u || Tmp.PlayerEpoch == 0u ||
			Tmp.PlayerIid == 0u || Tmp.Generation == 0u))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		if (!Tmp.bHasHouse && (Copy.purchase_time != 0u || Copy.maintenance_time != 0u ||
			Copy.house_type != 0u || Copy.maintenance_free != 0u || Copy.cell_id != 0u ||
			Copy.origin_x != 0.0f || Copy.origin_y != 0.0f || Copy.origin_z != 0.0f ||
			Copy.purchase_count != 0u || Copy.maintenance_count != 0u ||
			Copy.hook_visibility != AC_HOUSING_HOOK_VISIBILITY_UNKNOWN))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}

		auto CopyPayments = [&](const AcHousingPayment* SourcePayments, uint32 Count,
			TArray<FAcHousingPaymentState>& Destination) -> bool
		{
			Destination.Reserve(static_cast<int32>(Count));
			for (uint32 Index = 0; Index < Count; ++Index)
			{
				const AcHousingPayment& Payment = SourcePayments[Index];
				bool bSingularTerminated = false;
				bool bPluralTerminated = false;
				for (uint32 CharIndex = 0; CharIndex < AC_HOUSING_PAYMENT_NAME_MAX; ++CharIndex)
				{
					bSingularTerminated |= Payment.singular[CharIndex] == '\0';
					bPluralTerminated |= Payment.plural[CharIndex] == '\0';
				}
				constexpr uint32 KnownPaymentFlags =
					AC_HOUSING_PAYMENT_SINGULAR_TRUNCATED |
					AC_HOUSING_PAYMENT_PLURAL_TRUNCATED;
				if (Payment.wcid == 0u || Payment.required == 0u ||
					Payment.paid > Payment.required ||
					(Payment.flags & ~KnownPaymentFlags) != 0u ||
					!bSingularTerminated || !bPluralTerminated ||
					Payment.singular[0] == '\0' || Payment.plural[0] == '\0')
				{
					return false;
				}
				FAcHousingPaymentState Value;
				Value.Wcid = Payment.wcid;
				Value.Required = Payment.required;
				Value.Paid = Payment.paid;
				Value.Flags = Payment.flags;
				Value.Singular = UTF8_TO_TCHAR(Payment.singular);
				Value.Plural = UTF8_TO_TCHAR(Payment.plural);
				Destination.Add(MoveTemp(Value));
			}
			return true;
		};
		if (!CopyPayments(Copy.purchase, Copy.purchase_count, Tmp.Purchase) ||
			!CopyPayments(Copy.maintenance, Copy.maintenance_count, Tmp.Maintenance))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadCraftingSession(
	uint32& InOutLastSeq, FAcCraftingSessionState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) *OutRejected = false;
	if (Shared == nullptr) return false;
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) *OutRejected = true;
		return false;
	}
	const AcCraftingSessionSnapshot& Source = Shared->crafting_session;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq) return false;
		FPlatformMisc::MemoryBarrier();
		AcCraftingSessionSnapshot Copy;
		FMemory::Memcpy(&Copy, &Source, sizeof(Copy));
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0) continue;
		const uint32 KnownFlags = AC_CRAFTING_SESSION_VALID |
			AC_CRAFTING_SESSION_OPEN | AC_CRAFTING_SESSION_HOOKS_INSTALLED |
			AC_CRAFTING_SESSION_STAGING_ONLY | AC_CRAFTING_SESSION_MUTATION_READY;
		if (Copy.schema != AC_CRAFTING_SESSION_SCHEMA ||
			Copy.byte_size != sizeof(AcCraftingSessionSnapshot) ||
			(Copy.flags & ~KnownFlags) != 0u || Copy._reserved[0] != 0u ||
			Copy._reserved[1] != 0u || Copy.session_generation == 0u ||
			Copy.last_event > AC_CRAFTING_EVENT_RESET)
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		FAcCraftingSessionState Tmp;
		Tmp.Flags = Copy.flags;
		Tmp.bValid = (Copy.flags & AC_CRAFTING_SESSION_VALID) != 0u;
		Tmp.bOpen = (Copy.flags & AC_CRAFTING_SESSION_OPEN) != 0u;
		Tmp.bHooksInstalled = (Copy.flags & AC_CRAFTING_SESSION_HOOKS_INSTALLED) != 0u;
		Tmp.bStagingOnly = (Copy.flags & AC_CRAFTING_SESSION_STAGING_ONLY) != 0u;
		Tmp.bMutationReady = (Copy.flags & AC_CRAFTING_SESSION_MUTATION_READY) != 0u;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.ToolIid = Copy.tool_iid;
		Tmp.SessionGeneration = Copy.session_generation;
		Tmp.LastEvent = Copy.last_event;
		Tmp.OpenCount = Copy.open_count;
		Tmp.CloseCount = Copy.close_count;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		if (Tmp.bValid && (Tmp.BridgeEpoch == 0u || Tmp.PlayerEpoch == 0u ||
			Tmp.PlayerIid == 0u || !Tmp.bHooksInstalled ||
			(!Tmp.bStagingOnly && !Tmp.bMutationReady)))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		if (Tmp.bOpen && (!Tmp.bValid || Tmp.ToolIid == 0u))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		Out = Tmp;
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::DecodeHousingProfile(const AcHousingProfileSnapshot& Copy,
	FAcHousingProfileState& Out)
{
	constexpr uint32 KnownFlags = AC_HOUSING_PROFILE_VALID |
		AC_HOUSING_PROFILE_COMPLETE | AC_HOUSING_PROFILE_ACTIVE |
		AC_HOUSING_PROFILE_OVERFLOW | AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED;
	bool bOwnerNameTerminated = false;
	for (uint32 CharIndex = 0; CharIndex < AC_HOUSING_OWNER_NAME_MAX; ++CharIndex)
	{
		bOwnerNameTerminated |= Copy.owner_name[CharIndex] == '\0';
	}
	if (Copy.schema != AC_HOUSING_PROFILE_SCHEMA ||
		Copy.byte_size != sizeof(AcHousingProfileSnapshot) ||
		(Copy.flags & ~KnownFlags) != 0u || Copy._reserved != 0u || !bOwnerNameTerminated ||
		Copy.purchase_count > AC_HOUSING_MAX_PAYMENTS ||
		Copy.maintenance_count > AC_HOUSING_MAX_PAYMENTS)
	{
		return false;
	}
	FAcHousingProfileState Tmp;
	Tmp.bValid = (Copy.flags & AC_HOUSING_PROFILE_VALID) != 0u;
	Tmp.bComplete = (Copy.flags & AC_HOUSING_PROFILE_COMPLETE) != 0u;
	Tmp.bActive = (Copy.flags & AC_HOUSING_PROFILE_ACTIVE) != 0u;
	Tmp.Flags = Copy.flags;
	Tmp.BridgeEpoch = Copy.bridge_epoch;
	Tmp.PlayerEpoch = Copy.player_epoch;
	Tmp.PlayerIid = Copy.player_iid;
	Tmp.Generation = (static_cast<uint64>(Copy.generation_hi) << 32) |
		Copy.generation_lo;
	Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
		Copy.observed_frame_lo;
	Tmp.MarkerIid = Copy.marker_iid;
	Tmp.HouseId = Copy.house_id;
	Tmp.OwnerIid = Copy.owner_iid;
	Tmp.Bitmask = Copy.bitmask;
	Tmp.HouseType = Copy.house_type;
	Tmp.MinLevel = Copy.min_level;
	Tmp.MaxLevel = Copy.max_level;
	Tmp.MinAllegianceRank = Copy.min_allegiance_rank;
	Tmp.MaxAllegianceRank = Copy.max_allegiance_rank;
	Tmp.MaintenanceFree = Copy.maintenance_free;
	Tmp.OwnerName = UTF8_TO_TCHAR(Copy.owner_name);
	if (Tmp.bValid && (Tmp.BridgeEpoch == 0u || Tmp.PlayerEpoch == 0u ||
		Tmp.PlayerIid == 0u || Tmp.Generation == 0u || Tmp.MarkerIid == 0u ||
		Tmp.HouseId == 0u))
	{
		return false;
	}
	if (Tmp.bActive && (!Tmp.bValid || !Tmp.bComplete))
	{
		return false;
	}
	auto CopyPayments = [](const AcHousingPayment* SourcePayments, uint32 Count,
		TArray<FAcHousingPaymentState>& Destination) -> bool
	{
		Destination.Reserve(static_cast<int32>(Count));
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcHousingPayment& Payment = SourcePayments[Index];
			bool bSingularTerminated = false;
			bool bPluralTerminated = false;
			for (uint32 CharIndex = 0; CharIndex < AC_HOUSING_PAYMENT_NAME_MAX; ++CharIndex)
			{
				bSingularTerminated |= Payment.singular[CharIndex] == '\0';
				bPluralTerminated |= Payment.plural[CharIndex] == '\0';
			}
			constexpr uint32 KnownPaymentFlags =
				AC_HOUSING_PAYMENT_SINGULAR_TRUNCATED |
				AC_HOUSING_PAYMENT_PLURAL_TRUNCATED;
			if (Payment.wcid == 0u || Payment.required == 0u ||
				Payment.paid > Payment.required ||
				(Payment.flags & ~KnownPaymentFlags) != 0u ||
				!bSingularTerminated || !bPluralTerminated ||
				Payment.singular[0] == '\0' || Payment.plural[0] == '\0') return false;
			FAcHousingPaymentState Value;
			Value.Wcid = Payment.wcid;
			Value.Required = Payment.required;
			Value.Paid = Payment.paid;
			Value.Flags = Payment.flags;
			Value.Singular = UTF8_TO_TCHAR(Payment.singular);
			Value.Plural = UTF8_TO_TCHAR(Payment.plural);
			Destination.Add(MoveTemp(Value));
		}
		return true;
	};
	if (!CopyPayments(Copy.purchase, Copy.purchase_count, Tmp.Purchase) ||
		!CopyPayments(Copy.maintenance, Copy.maintenance_count, Tmp.Maintenance))
	{
		return false;
	}
	Out = MoveTemp(Tmp);
	return true;
}

bool FAcBridgeReader::ReadBridgeHousingProfile(
	uint32& InOutLastSeq, FAcHousingProfileState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) { *OutRejected = false; }
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) { *OutRejected = Shared != nullptr; }
		return false;
	}
	const AcHousingProfileSnapshot& Source = Shared->housing_extension.profile;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq) { return false; }
		FPlatformMisc::MemoryBarrier();
		const AcHousingProfileSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0) { continue; }
		FAcHousingProfileState Tmp;
		if (!DecodeHousingProfile(Copy, Tmp))
		{
			if (OutRejected != nullptr) { *OutRejected = true; }
			return false;
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadBridgeHousingAccess(
	uint32& InOutLastSeq, FAcHousingAccessState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) *OutRejected = false;
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) *OutRejected = Shared != nullptr;
		return false;
	}
	const AcHousingAccessSnapshot& Source = Shared->housing_extension.access;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq) return false;
		FPlatformMisc::MemoryBarrier();
		const AcHousingAccessSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0) continue;
		constexpr uint32 KnownFlags = AC_HOUSING_ACCESS_VALID |
			AC_HOUSING_ACCESS_COMPLETE | AC_HOUSING_ACCESS_OVERFLOW;
		constexpr uint32 KnownBits = AC_HOUSING_HAR_OPEN |
			AC_HOUSING_HAR_ALLEGIANCE_GUEST |
			AC_HOUSING_HAR_ALLEGIANCE_STORAGE;
		if (Copy.schema != AC_HOUSING_ACCESS_SCHEMA ||
			Copy.byte_size != sizeof(AcHousingAccessSnapshot) ||
			(Copy.flags & ~KnownFlags) != 0u ||
			(Copy.access_bitmask & ~KnownBits) != 0u ||
			Copy.guest_count > AC_HOUSING_MAX_GUESTS)
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		FAcHousingAccessState Tmp;
		Tmp.bValid = (Copy.flags & AC_HOUSING_ACCESS_VALID) != 0u;
		Tmp.bComplete = (Copy.flags & AC_HOUSING_ACCESS_COMPLETE) != 0u;
		Tmp.bOpenHouse = (Copy.access_bitmask & AC_HOUSING_HAR_OPEN) != 0u;
		Tmp.bAllegianceGuest = (Copy.access_bitmask &
			AC_HOUSING_HAR_ALLEGIANCE_GUEST) != 0u;
		Tmp.bAllegianceStorage = (Copy.access_bitmask &
			AC_HOUSING_HAR_ALLEGIANCE_STORAGE) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation = (static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		Tmp.HarVersion = Copy.har_version;
		Tmp.MonarchIid = Copy.monarch_iid;
		Tmp.RoommateCount = Copy.roommate_count;
		if (Tmp.bValid && (Tmp.BridgeEpoch == 0u || Tmp.PlayerEpoch == 0u ||
			Tmp.PlayerIid == 0u || Tmp.Generation == 0u ||
			Tmp.HarVersion != 0x10000002u))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		Tmp.Guests.Reserve(static_cast<int32>(Copy.guest_count));
		for (uint32 Index = 0u; Index < Copy.guest_count; ++Index)
		{
			const AcHousingGuest& Guest = Copy.guests[Index];
			bool bTerminated = false;
			for (uint32 CharIndex = 0u; CharIndex < AC_HOUSING_GUEST_NAME_MAX; ++CharIndex)
				bTerminated |= Guest.name[CharIndex] == '\0';
			constexpr uint32 KnownGuestFlags = AC_HOUSING_GUEST_STORAGE |
				AC_HOUSING_GUEST_NAME_TRUNCATED;
			if (Guest.iid == 0u || Guest.name[0] == '\0' || !bTerminated ||
				(Guest.flags & ~KnownGuestFlags) != 0u)
			{
				if (OutRejected != nullptr) *OutRejected = true;
				return false;
			}
			FAcHousingGuestState Value;
			Value.Iid = Guest.iid;
			Value.bStorage = (Guest.flags & AC_HOUSING_GUEST_STORAGE) != 0u;
			Value.Flags = Guest.flags;
			Value.Name = UTF8_TO_TCHAR(Guest.name);
			Tmp.Guests.Add(MoveTemp(Value));
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadBridgeAllegiance(
	uint32& InOutLastSeq, FAcAllegianceSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) *OutRejected = false;
	if (Shared == nullptr) return false;
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) *OutRejected = true;
		return false;
	}
	const AcAllegianceSnapshot& Source = Shared->social_extension.allegiance;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
			return false;
		FPlatformMisc::MemoryBarrier();
		const AcAllegianceSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0) continue;

		constexpr uint32 KnownFlags = AC_ALLEGIANCE_SNAPSHOT_VALID |
			AC_ALLEGIANCE_SNAPSHOT_COMPLETE | AC_ALLEGIANCE_PRESENT |
			AC_ALLEGIANCE_SWEAR_INVITE_PENDING;
		auto HasTerminator = [](const char* Value, uint32 Capacity)
		{
			for (uint32 Index = 0u; Index < Capacity; ++Index)
				if (Value[Index] == '\0') return true;
			return false;
		};
		if (Copy.schema != AC_ALLEGIANCE_SCHEMA ||
			Copy.byte_size != sizeof(AcAllegianceSnapshot) ||
			(Copy.flags & ~KnownFlags) != 0u ||
			Copy.vassal_count > AC_ALLEGIANCE_MAX_VASSALS ||
			Copy._reserved[0] != 0u || Copy._reserved[1] != 0u ||
			!HasTerminator(Copy.allegiance_name, AC_SOCIAL_NAME_MAX) ||
			!HasTerminator(Copy.pending_swearer_name, AC_SOCIAL_NAME_MAX))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		FAcAllegianceSnapshotState Tmp;
		Tmp.bValid = (Copy.flags & AC_ALLEGIANCE_SNAPSHOT_VALID) != 0u;
		Tmp.bComplete = (Copy.flags & AC_ALLEGIANCE_SNAPSHOT_COMPLETE) != 0u;
		Tmp.bPresent = (Copy.flags & AC_ALLEGIANCE_PRESENT) != 0u;
		Tmp.bInvitePending =
			(Copy.flags & AC_ALLEGIANCE_SWEAR_INVITE_PENDING) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation = (static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		Tmp.Rank = Copy.rank;
		Tmp.TotalMembers = Copy.total_members;
		Tmp.TotalFollowers = Copy.total_followers;
		Tmp.MonarchIid = Copy.monarch_iid;
		Tmp.PatronIid = Copy.patron_iid;
		Tmp.PendingSwearContext = Copy.pending_swear_context;
		Tmp.AllegianceName = UTF8_TO_TCHAR(Copy.allegiance_name);
		Tmp.PendingSwearerName = UTF8_TO_TCHAR(Copy.pending_swearer_name);
		if (Tmp.bValid && (!Tmp.bComplete || Tmp.BridgeEpoch == 0u ||
			Tmp.PlayerEpoch == 0u || Tmp.PlayerIid == 0u || Tmp.Generation == 0u))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		if (Tmp.bPresent != (Copy.self.object_id != 0u) ||
			(Tmp.bPresent && (Copy.self.object_id != Copy.player_iid ||
				Copy.monarch_iid == 0u ||
				Copy.monarch.object_id != Copy.monarch_iid ||
				Copy.total_members == 0u ||
				Copy.total_followers > Copy.total_members)) ||
			(!Tmp.bPresent && (Copy.rank != 0u || Copy.total_members != 0u ||
				Copy.total_followers != 0u || Copy.monarch_iid != 0u ||
				Copy.patron_iid != 0u || Copy.vassal_count != 0u ||
				Copy.allegiance_name[0] != '\0')) ||
			(Tmp.bInvitePending != (Copy.pending_swear_context != 0u)))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		auto CopyMember = [&](const AcAllegianceMember& SourceMember,
			FAcAllegianceMemberState& Destination, bool bRequired)
		{
			if (!bRequired && SourceMember.object_id == 0u) return true;
			if (SourceMember.object_id == 0u ||
				!HasTerminator(SourceMember.name, AC_SOCIAL_NAME_MAX) ||
				!HasTerminator(SourceMember.title, AC_SOCIAL_NAME_MAX) ||
				SourceMember.name[0] == '\0' || SourceMember.title[0] == '\0')
				return false;
			Destination.ObjectId = SourceMember.object_id;
			Destination.Rank = SourceMember.rank;
			Destination.Level = SourceMember.level;
			Destination.Gender = SourceMember.gender;
			Destination.Heritage = SourceMember.heritage;
			Destination.XpProduced = SourceMember.xp_produced;
			Destination.XpCached = SourceMember.xp_cached;
			Destination.Loyalty = SourceMember.loyalty;
			Destination.Leadership = SourceMember.leadership;
			Destination.Name = UTF8_TO_TCHAR(SourceMember.name);
			Destination.Title = UTF8_TO_TCHAR(SourceMember.title);
			Destination.bOnline = (SourceMember.bitfield & 1u) != 0;
			return true;
		};
		if (Tmp.bPresent &&
			(!CopyMember(Copy.self, Tmp.Self, true) ||
			 !CopyMember(Copy.monarch, Tmp.Monarch, true) ||
			 !CopyMember(Copy.patron, Tmp.Patron, Copy.patron_iid != 0u)))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		TSet<uint32> Seen;
		Tmp.Vassals.Reserve(static_cast<int32>(Copy.vassal_count));
		for (uint32 Index = 0u; Index < Copy.vassal_count; ++Index)
		{
			const AcAllegianceMember& SourceMember = Copy.vassals[Index];
			if (Seen.Contains(SourceMember.object_id))
			{
				if (OutRejected != nullptr) *OutRejected = true;
				return false;
			}
			FAcAllegianceMemberState Row;
			if (!CopyMember(SourceMember, Row, true))
			{
				if (OutRejected != nullptr) *OutRejected = true;
				return false;
			}
			Seen.Add(SourceMember.object_id);
			Tmp.Vassals.Add(MoveTemp(Row));
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadBridgeFriends(
	uint32& InOutLastSeq, FAcFriendsSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) *OutRejected = false;
	if (Shared == nullptr) return false;
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) *OutRejected = true;
		return false;
	}
	const AcFriendsSnapshot& Source = Shared->social_extension.friends;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
			return false;
		FPlatformMisc::MemoryBarrier();
		const AcFriendsSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0) continue;

		constexpr uint32 KnownFlags = AC_FRIENDS_SNAPSHOT_VALID |
			AC_FRIENDS_SNAPSHOT_COMPLETE;
		if (Copy.schema != AC_FRIENDS_SCHEMA ||
			Copy.byte_size != sizeof(AcFriendsSnapshot) ||
			(Copy.flags & ~KnownFlags) != 0u ||
			Copy.friend_count > AC_FRIENDS_MAX_ENTRIES ||
			Copy._reserved[0] != 0u || Copy._reserved[1] != 0u ||
			Copy._reserved[2] != 0u || Copy._reserved[3] != 0u)
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		FAcFriendsSnapshotState Tmp;
		Tmp.bValid = (Copy.flags & AC_FRIENDS_SNAPSHOT_VALID) != 0u;
		Tmp.bComplete = (Copy.flags & AC_FRIENDS_SNAPSHOT_COMPLETE) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation = (static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		if (Tmp.bValid && (!Tmp.bComplete || Tmp.BridgeEpoch == 0u ||
			Tmp.PlayerEpoch == 0u || Tmp.PlayerIid == 0u || Tmp.Generation == 0u))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		TSet<uint32> SeenIds;
		TSet<FString> SeenNames;
		Tmp.Friends.Reserve(static_cast<int32>(Copy.friend_count));
		for (uint32 Index = 0u; Index < Copy.friend_count; ++Index)
		{
			const AcFriendEntry& SourceEntry = Copy.entries[Index];
			bool bTerminated = false;
			for (uint32 CharIndex = 0u; CharIndex < AC_SOCIAL_NAME_MAX; ++CharIndex)
			{
				if (SourceEntry.name[CharIndex] == '\0')
				{
					bTerminated = true;
					break;
				}
			}
			const FString Name = bTerminated
				? FString(UTF8_TO_TCHAR(SourceEntry.name)) : FString();
			const FString FoldedName = Name.ToLower();
			if (!bTerminated || SourceEntry.object_id == 0u || Name.IsEmpty() ||
				(SourceEntry.flags & ~AC_FRIEND_ONLINE) != 0u ||
				SeenIds.Contains(SourceEntry.object_id) || SeenNames.Contains(FoldedName))
			{
				if (OutRejected != nullptr) *OutRejected = true;
				return false;
			}
			SeenIds.Add(SourceEntry.object_id);
			SeenNames.Add(FoldedName);
			FAcFriendState Row;
			Row.ObjectId = SourceEntry.object_id;
			Row.bOnline = (SourceEntry.flags & AC_FRIEND_ONLINE) != 0u;
			Row.Name = Name;
			Tmp.Friends.Add(MoveTemp(Row));
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}

bool FAcBridgeReader::ReadBridgeSquelch(
	uint32& InOutLastSeq, FAcSquelchSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) *OutRejected = false;
	if (Shared == nullptr) return false;
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) *OutRejected = true;
		return false;
	}
	const AcSquelchSnapshot& Source = Shared->social_extension.squelch;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
			return false;
		FPlatformMisc::MemoryBarrier();
		const AcSquelchSnapshot Copy = Source;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0) continue;

		constexpr uint32 KnownFlags = AC_SQUELCH_SNAPSHOT_VALID |
			AC_SQUELCH_SNAPSHOT_COMPLETE;
		if (Copy.schema != AC_SQUELCH_SCHEMA ||
			Copy.byte_size != sizeof(AcSquelchSnapshot) ||
			(Copy.flags & ~KnownFlags) != 0u ||
			Copy.entry_count > AC_SQUELCH_MAX_ENTRIES ||
			Copy._reserved[0] != 0u || Copy._reserved[1] != 0u ||
			Copy._reserved[2] != 0u || Copy._reserved[3] != 0u)
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		FAcSquelchSnapshotState Tmp;
		Tmp.bValid = (Copy.flags & AC_SQUELCH_SNAPSHOT_VALID) != 0u;
		Tmp.bComplete = (Copy.flags & AC_SQUELCH_SNAPSHOT_COMPLETE) != 0u;
		Tmp.Flags = Copy.flags;
		Tmp.BridgeEpoch = Copy.bridge_epoch;
		Tmp.PlayerEpoch = Copy.player_epoch;
		Tmp.PlayerIid = Copy.player_iid;
		Tmp.Generation = (static_cast<uint64>(Copy.generation_hi) << 32) |
			Copy.generation_lo;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy.observed_frame_hi) << 32) |
			Copy.observed_frame_lo;
		if (Tmp.bValid && (!Tmp.bComplete || Tmp.BridgeEpoch == 0u ||
			Tmp.PlayerEpoch == 0u || Tmp.PlayerIid == 0u || Tmp.Generation == 0u))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		TSet<FString> SeenNames;
		Tmp.Entries.Reserve(static_cast<int32>(Copy.entry_count));
		for (uint32 Index = 0u; Index < Copy.entry_count; ++Index)
		{
			const AcSquelchEntry& SourceEntry = Copy.entries[Index];
			bool bTerminated = false;
			for (uint32 CharIndex = 0u; CharIndex < AC_SOCIAL_NAME_MAX; ++CharIndex)
			{
				if (SourceEntry.name[CharIndex] == '\0')
				{
					bTerminated = true;
					break;
				}
			}
			const FString Name = bTerminated
				? FString(UTF8_TO_TCHAR(SourceEntry.name)) : FString();
			const FString FoldedName = Name.ToLower();
			if (!bTerminated || Name.IsEmpty() ||
				(SourceEntry.flags & ~AC_SQUELCH_ACCOUNT) != 0u ||
				SeenNames.Contains(FoldedName))
			{
				if (OutRejected != nullptr) *OutRejected = true;
				return false;
			}
			SeenNames.Add(FoldedName);
			FAcSquelchEntryState Row;
			Row.bAccount = (SourceEntry.flags & AC_SQUELCH_ACCOUNT) != 0u;
			Row.Name = Name;
			Tmp.Entries.Add(MoveTemp(Row));
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}
