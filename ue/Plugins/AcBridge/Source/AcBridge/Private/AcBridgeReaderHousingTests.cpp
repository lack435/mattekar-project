#include "AcBridgeReader.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcBridgeReaderTestAccess.h"
#include "AcCore/AcShadowState.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Misc/CString.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

namespace AcHousingReaderTestPrivate
{
	/** A valid, active profile of another player's Cottage with one maintenance row, as the bridge publishes it. */
	static TUniquePtr<AcHousingProfileSnapshot> MakeProfile(const char* OwnerName)
	{
		TUniquePtr<AcHousingProfileSnapshot> Profile = MakeUnique<AcHousingProfileSnapshot>();
		FMemory::Memzero(Profile.Get(), sizeof(AcHousingProfileSnapshot));
		Profile->seq = 2u;
		Profile->schema = AC_HOUSING_PROFILE_SCHEMA;
		Profile->byte_size = sizeof(AcHousingProfileSnapshot);
		Profile->flags = AC_HOUSING_PROFILE_VALID | AC_HOUSING_PROFILE_COMPLETE | AC_HOUSING_PROFILE_ACTIVE;
		Profile->bridge_epoch = 1u;
		Profile->player_epoch = 1u;
		Profile->player_iid = 0x50000016u;
		Profile->generation_lo = 3u;
		Profile->marker_iid = 0x796B60A7u;
		Profile->house_id = 674u;
		Profile->owner_iid = 0x50000012u;
		Profile->house_type = 1u;
		Profile->maintenance_count = 1u;
		AcHousingPayment& Row = Profile->maintenance[0];
		Row.wcid = 273u;
		Row.required = 30000u;
		Row.paid = 1016u;
		FCStringAnsi::Strncpy(Row.singular, "Pyreal", AC_HOUSING_PAYMENT_NAME_MAX);
		FCStringAnsi::Strncpy(Row.plural, "Pyreals", AC_HOUSING_PAYMENT_NAME_MAX);
		FCStringAnsi::Strncpy(Profile->owner_name, OwnerName, AC_HOUSING_OWNER_NAME_MAX);
		return Profile;
	}
}

// #2086 (v111): the marker profile carries its owner's name, empty when the game gave none; a name the bridge
// cut to fit keeps its flag, and a name with no terminator refuses the whole record.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingReaderOwnerNameTest,
	"Mattekar.Housing.Reader.ProfileOwnerName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingReaderOwnerNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingReaderTestPrivate;
	FAcHousingProfileState State;
	TUniquePtr<AcHousingProfileSnapshot> Named = MakeProfile("Re");
	if (!TestTrue(TEXT("a named profile decodes"), FAcBridgeReader::DecodeHousingProfile(*Named, State)))
	{
		return false;
	}
	TestEqual(TEXT("with its owner's name"), State.OwnerName, FString(TEXT("Re")));
	TestEqual(TEXT("and the rest as before"), State.Maintenance.Num(), 1);

	TUniquePtr<AcHousingProfileSnapshot> Unnamed = MakeProfile("");
	TestTrue(TEXT("no name is still a profile"), FAcBridgeReader::DecodeHousingProfile(*Unnamed, State) &&
		State.OwnerName.IsEmpty());

	TUniquePtr<AcHousingProfileSnapshot> Truncated = MakeProfile("Aerlinthe");
	Truncated->flags |= AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED;
	TestTrue(TEXT("a truncated name keeps its flag"), FAcBridgeReader::DecodeHousingProfile(*Truncated, State) &&
		(State.Flags & AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED) != 0u);

	TUniquePtr<AcHousingProfileSnapshot> Unterminated = MakeProfile("");
	FMemory::Memset(Unterminated->owner_name, 'x', AC_HOUSING_OWNER_NAME_MAX);
	TestFalse(TEXT("an unterminated name refuses the record"),
		FAcBridgeReader::DecodeHousingProfile(*Unterminated, State));
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreHousingSourceReplayTest,
	"Mattekar.NativeCore.Gameplay.Housing.SourceReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreHousingSourceReplayTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Housing"));
	if (!TestNotNull(TEXT("Housing source console variable"), Source))
	{
		return false;
	}
	if ((Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail Housing defaults to core"), Source->GetString(), FString(TEXT("core")));
	}
	const FString Previous = Source->GetString();
	const bool bWasConsoleOverride = (Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	ON_SCOPE_EXIT
	{
		if (bWasConsoleOverride)
		{
			Source->Set(*Previous, ECVF_SetByConsole);
		}
		else
		{
			Source->Unset(ECVF_SetByConsole);
		}
	};
	Source->Set(TEXT("core"), ECVF_SetByConsole);

	constexpr uint32 Player = 0x50000016u;
	constexpr uint32 BridgeEpoch = 1u;
	constexpr uint32 Cell = 0xABCD0102u;
	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcHousingSnapshot& House = Shared->housing_extension.snapshot;
	House.seq = 2;
	House.schema = AC_HOUSING_SCHEMA;
	House.byte_size = sizeof(House);
	House.bridge_epoch = BridgeEpoch;
	House.player_epoch = 1;
	House.player_iid = Player;
	House.generation_lo = 7;
	House.flags = AC_HOUSING_VALID | AC_HOUSING_COMPLETE | AC_HOUSING_HAS_HOUSE;
	House.cell_id = Cell;
	House.origin_x = 1.0f;
	House.purchase_time = 21;
	House.maintenance_time = 30;
	House.house_type = 4;
	AcHousingProfileSnapshot& Profile = Shared->housing_extension.profile;
	Profile = *AcHousingReaderTestPrivate::MakeProfile("Re");

	AcCore::FShadowState Shadow;
	const auto Inbound = [&Shadow](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		Shadow.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message);
	};
	Inbound({0xF746u, Player});
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	const auto Publish = [&]()
	{
		FAcBridgeReaderTestAccess::ProjectHousing(Reader, BridgeEpoch, Shadow);
	};

	uint32 HouseCursor = 0;
	FAcHousingSnapshotState HouseView;
	Publish();
	TestFalse(TEXT("An absent wire observation cannot supply the house"), Reader.HasCoreHousing());
	TestTrue(TEXT("The bridge is usable while the wire observation is absent"),
		Reader.ReadHousing(HouseCursor, HouseView) && HouseView.bHasHouse && (HouseCursor & 1u) == 0u);

	Inbound({0xF7B0u, Player, 1u, 0x0225u, 21u, 30u, 4u, 0u, 0u, 0u,
		Cell, 0x3F800000u, 0u, 0u, 0x3F800000u, 0u, 0u, 0u});
	Publish();
	TestFalse(TEXT("Pairing HouseData with a consumed retail generation does not republish"),
		Reader.ReadHousing(HouseCursor, HouseView));
	TestTrue(TEXT("The reader switched to the paired generation"), (HouseCursor & 1u) != 0u);
	HouseCursor = 0;
	TestTrue(TEXT("A new consumer reads HouseData from core"),
		Reader.ReadHousing(HouseCursor, HouseView) && (HouseCursor & 1u) != 0u);
	TestEqual(TEXT("The action generation is the bridge generation"), HouseView.Generation, uint64{7});
	TestEqual(TEXT("The house origin uses the wire position"), HouseView.Origin.X, 1.0f);

	Inbound({0xF7B0u, Player, 2u, 0x0227u, 35u});
	Publish();
	TestFalse(TEXT("A wire rent delta alone does not publish a newer generation"),
		Reader.ReadHousing(HouseCursor, HouseView));
	House.seq = 3;
	Publish();
	TestFalse(TEXT("A torn retail write keeps the prior view"), Reader.ReadHousing(HouseCursor, HouseView));
	House.seq = 4;
	House.maintenance_time = 35;
	House.generation_lo = 8;
	Publish();
	TestTrue(TEXT("The matching rent generation publishes once from core"),
		Reader.ReadHousing(HouseCursor, HouseView) && (HouseCursor & 1u) != 0u &&
		HouseView.Generation == 8u && HouseView.MaintenanceTime == 35u);
	TestFalse(TEXT("An unchanged snapshot does not publish again"), Reader.ReadHousing(HouseCursor, HouseView));

	// Packed strings are length-prefixed, with padding to a four-byte boundary.
	Inbound({0xF7B0u, Player, 3u, 0x021Du, Profile.marker_iid, Profile.house_id, Profile.owner_iid,
		0u, 0u, 0u, 0u, 0u, 0u, Profile.house_type, 0x65520002u, 0u, 1u, 30000u, 1016u,
		273u, 0x79500006u, 0x6C616572u, 0x79500007u, 0x6C616572u, 0x00000073u});
	Publish();
	uint32 ProfileCursor = 0;
	FAcHousingProfileState ProfileView;
	TestTrue(TEXT("The active profile includes the wire owner and terms"),
		Reader.ReadHousingProfile(ProfileCursor, ProfileView) && (ProfileCursor & 1u) != 0u &&
		ProfileView.OwnerName == TEXT("Re") && ProfileView.Maintenance.Num() == 1);
	TestTrue(TEXT("Ownership and active profile both project"), Reader.HasCoreHousing());
	Profile.seq = 4;
	Profile.generation_lo = 4;
	Profile.flags &= ~AC_HOUSING_PROFILE_ACTIVE;
	Publish();
	TestTrue(TEXT("A local range exit deactivates the profile without a wire update"),
		Reader.ReadHousingProfile(ProfileCursor, ProfileView) && !ProfileView.bActive &&
		(ProfileCursor & 1u) == 0u);

	AcHousingAccessSnapshot& Access = Shared->housing_extension.access;
	Access.seq = 2;
	Access.schema = AC_HOUSING_ACCESS_SCHEMA;
	Access.byte_size = sizeof(Access);
	Access.bridge_epoch = BridgeEpoch;
	Access.player_epoch = 1;
	Access.player_iid = Player;
	Access.generation_lo = 1;
	Access.flags = AC_HOUSING_ACCESS_VALID | AC_HOUSING_ACCESS_COMPLETE;
	Access.har_version = 0x10000002u;
	Access.access_bitmask = AC_HOUSING_HAR_OPEN;
	Access.guest_count = 1;
	Access.roommate_count = 1;
	Access.guests[0].iid = 41;
	Access.guests[0].flags = AC_HOUSING_GUEST_STORAGE;
	FCStringAnsi::Strncpy(Access.guests[0].name, "R?", AC_HOUSING_GUEST_NAME_MAX);
	Inbound({0xF7B0u, Player, 4u, 0x0257u, 0x10000002u, 1u, 0u, 0x00800001u,
		41u, 1u, 0xE9520002u, 1u, 71u});
	Publish();
	uint32 AccessCursor = 0;
	FAcHousingAccessState AccessView;
	TestTrue(TEXT("Modern access projects guest storage and roommate count"),
		Reader.ReadHousingAccess(AccessCursor, AccessView) && (AccessCursor & 1u) != 0u &&
		AccessView.bOpenHouse && AccessView.RoommateCount == 1 && AccessView.Guests.Num() == 1 &&
		AccessView.Guests[0].bStorage && AccessView.Guests[0].Name == TEXT("R?"));
	TestTrue(TEXT("An inactive profile does not require a core projection"), Reader.HasCoreHousing());

	Inbound({0xF7B0u, Player, 5u, 0x0226u, 0u});
	House.seq = 6;
	House.generation_lo = 9;
	House.flags &= ~AC_HOUSING_HAS_HOUSE;
	House.cell_id = 0;
	House.origin_x = 0;
	House.purchase_time = 0;
	House.maintenance_time = 0;
	House.house_type = 0;
	Access.seq = 4;
	Access.generation_lo = 2;
	Access.flags = 0;
	Access.access_bitmask = 0;
	Access.guest_count = 0;
	Access.roommate_count = 0;
	Publish();
	TestTrue(TEXT("The explicit no-house reply clears ownership"),
		Reader.ReadHousing(HouseCursor, HouseView) && (HouseCursor & 1u) != 0u && !HouseView.bHasHouse);
	TestTrue(TEXT("No-house also retires the previous guest access"),
		Reader.ReadHousingAccess(AccessCursor, AccessView) && !AccessView.bValid);

	Source->Set(TEXT("bridge"), ECVF_SetByConsole);
	TestFalse(TEXT("Switching to bridge does not republish the same generation"),
		Reader.ReadHousing(HouseCursor, HouseView));
	TestTrue(TEXT("The bridge remains selectable at the same generation"),
		(HouseCursor & 1u) == 0u && HouseView.Generation == 9u);
	return true;
}

#endif
