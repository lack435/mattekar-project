#include "AcNativeHousing.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"

#include <bit>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHousingLifecycleTest,
	"Mattekar.NativeCore.Gameplay.Housing.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeHousingLifecycleTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Marker = 0x79000008u;
	constexpr uint32 OtherMarker = 0x79000009u;
	constexpr uint32 Item = 0x80002000u;
	constexpr uint32 Cell = 0x90000001u;
	AcCore::FShadowState World;
	FAcNativeHousing Session;
	AcCore::FInboundMessage Message;
	double Now = 1.0;
	const auto Apply = [&](const TArray<uint32>& Words)
	{
		TestTrue(TEXT("the fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.GetData()),
			Words.Num() * sizeof(uint32), Message, Now, [&](const AcCore::FInboundMessage& Applied)
			{
				Session.Observe(World, Applied, Now);
			}) == AcCore::EInboundDecode::Decoded);
	};
	const auto Place = [&](uint32 Id, float East)
	{
		Apply({AcCore::CreateObjectMessageType, Id, 0x11,
			AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
			Cell, std::bit_cast<uint32>(East), 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001,
			0, 0, 0, 0, 1, (1u << 20) | (1u << 23), 0, 1, 0x10, 0, 0});
	};
	uint32 Sequence = 4;
	const auto Profile = [&](uint32 Id, uint32 Owner, uint32 Paid)
	{
		Apply({0xF7B0, Player, ++Sequence, 0x021D, Id, 5551, Owner, 0, 20, 0, 0, 0, 0, 4,
			0, 0, 1, 10000, Paid, 273, 0x00500001, 0x00500001});
	};
	Apply({AcCore::CreatePlayerMessageType, Player});
	Place(Player, 188.0f);
	Place(Marker, 190.0f);
	Place(OtherMarker, 191.0f);
	Apply({0xF745, Item, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10000001, 0x100, 0});
	Apply({0xF7B0, Player, 2, 0x22, Item, Player, 0, 0});

	uint32 Revision = 0;
	FAcNativeHousingProfile Published;
	const auto Copy = [&]() { return Session.CopyProfile(World, Revision, Published); };
	Session.ExpectUse(Marker, 2.0);
	Profile(Marker, 0, 0);
	TestTrue(TEXT("marker use publishes its profile and rent row"), Copy() && Published.bActive &&
		Published.Profile.MarkerId == Marker && Published.Profile.Rent.size() == 1);
	FAcNativeHousingPayment Payment;
	Payment.Items.Add(Item);
	// #9048: retail has no limit on a payment's items, so one past the bridge's AC_HOUSING_MAX_STAGED_ITEMS goes too.
	for (uint32 Index = 1; Index <= AC_HOUSING_MAX_STAGED_ITEMS; ++Index)
	{
		Apply({0xF745, Item + Index, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10000001, 0x100, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x22, Item + Index, Player, 0, 0});
		Payment.Items.Add(Item + Index);
	}
	Payment.RequestId = 1;
	Payment.ProfileGeneration = Published.Generation;
	Payment.PlayerId = Player;
	Payment.MarkerId = Marker;
	Payment.Action = AC_HOUSING_ACTION_BUY;
	FAcNativeHousingResult Result;
	TestTrue(TEXT("apartment buy can send without landscape confirmation"), Session.BeginPayment(World, Payment, Now));
	Apply({0xF7B0, Player, ++Sequence, 0x028B, 1160, 0x30320002});
	TestTrue(TEXT("level refusal settles the pending purchase"), Session.TakeResult(Payment.RequestId, Result) &&
		Result.State == AC_HOUSING_ACTION_STATE_FAILED);
	AcCore::FPlayerMovementSnapshot Movement{};
	AcCore::FPlayerMovement PlayerMovement;
	TestEqual(TEXT("refusal refreshes the current marker"), Session.Tick(World, PlayerMovement, Movement, Now), Marker);
	Profile(Marker, 0, 0);
	TestTrue(TEXT("an unchanged refresh advances generation"), Copy() && Published.Generation > Payment.ProfileGeneration);
	TestFalse(TEXT("the old generation cannot dispatch"), Session.BeginPayment(World, Payment, Now));
	TestTrue(TEXT("a stale submission has an identified failure"), Session.TakeResult(Payment.RequestId, Result) &&
		Result.Error == AC_HOUSING_ACTION_ERROR_STALE_PROFILE);
	Payment.ProfileGeneration = Published.Generation;
	Payment.RequestId = 2;
	TestTrue(TEXT("fresh purchase is accepted for dispatch"), Session.BeginPayment(World, Payment, Now));
	Apply({0xF7B0, Player, ++Sequence, 0x0225, 10, 20, 4, 0, 0, 0, Cell, 0, 0, 0, 0x3F800000, 0, 0, 0});
	FAcNativeHousingState Owned;
	uint32 StateRevision = 0;
	TestTrue(TEXT("HouseData applies the authoritative ownership"), Session.CopyState(World, StateRevision, Owned) &&
		Owned.House && Owned.House->HouseType == 4);
	TestFalse(TEXT("HouseData alone does not settle payment"), Session.TakeResult(Payment.RequestId, Result));
	Profile(Marker, Player, 0);
	TestTrue(TEXT("the matching owner reconciles buy"), Session.TakeResult(Payment.RequestId, Result) &&
		Result.State == AC_HOUSING_ACTION_STATE_SUCCEEDED && Copy());
	Payment.ProfileGeneration = Published.Generation;
	Payment.Action = AC_HOUSING_ACTION_MAINTENANCE;
	Payment.RequestId = 3;
	TestTrue(TEXT("owner can submit partial maintenance"), Session.BeginPayment(World, Payment, Now));
	Session.Dismiss(Marker);
	Profile(Marker, Player, 500);
	TestTrue(TEXT("paid rent settles after close without reopening"), Session.TakeResult(Payment.RequestId, Result) &&
		Result.State == AC_HOUSING_ACTION_STATE_SUCCEEDED && Copy() && !Published.bActive);
	Session.ExpectUse(Marker, 2.0);
	Profile(Marker, Player, 500);
	TestTrue(TEXT("using the marker again reopens the new profile"), Copy() && Published.bActive);
	Payment.ProfileGeneration = Published.Generation;
	Payment.RequestId = 4;
	TestTrue(TEXT("another partial payment can begin"), Session.BeginPayment(World, Payment, Now));
	Session.ExpectUse(OtherMarker, 2.0);
	Profile(OtherMarker, 0, 0);
	Profile(Marker, Player, 500);
	TestTrue(TEXT("a delayed refresh cannot replace a different used marker"), Copy() && Published.bActive &&
		Published.Profile.MarkerId == OtherMarker);
	Movement.ObjectId = Player;
	Movement.Position.CellId = Cell + 0x01000000u;
	Movement.Position.Origin.X = 1.0f;
	Session.Tick(World, PlayerMovement, Movement, Now);
	TestFalse(TEXT("the adjacent block may still be within range"), Copy());
	Movement.Position.Origin.X = 10.0f;
	Now = 16.0;
	Session.Tick(World, PlayerMovement, Movement, Now);
	TestTrue(TEXT("range exit publishes inactivity"), Copy() && !Published.bActive);
	TestTrue(TEXT("unchanged rent times out with an indeterminate result"), Session.TakeResult(Payment.RequestId, Result) &&
		Result.State == AC_HOUSING_ACTION_STATE_INDETERMINATE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeOwnedHousingTest,
	"Mattekar.NativeCore.Gameplay.Housing.OwnedProperty",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeOwnedHousingTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Cell = 0x90000001u;
	AcCore::FShadowState World;
	FAcNativeHousing Session;
	AcCore::FInboundMessage Message;
	double Now = 1.0;
	uint32 Sequence = 0;
	const auto Apply = [&](const TArray<uint32>& Words)
	{
		TestTrue(TEXT("the fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.GetData()),
			Words.Num() * sizeof(uint32), Message, Now, [&](const AcCore::FInboundMessage& Applied)
			{
				Session.Observe(World, Applied, Now);
			}) == AcCore::EInboundDecode::Decoded);
	};
	const auto House = [&](uint32 Location)
	{
		Apply({0xF7B0, Player, ++Sequence, 0x0225, 10, 20, 4, 0, 0, 0, Location, 0, 0, 0, 0x3F800000, 0, 0, 0});
	};
	const auto Access = [&](uint32 Flags)
	{
		Apply({0xF7B0, Player, ++Sequence, 0x0257, 0x10000002, Flags, 0, 0, 0});
	};
	Apply({AcCore::CreatePlayerMessageType, Player});
	TestTrue(TEXT("the native session asks for unknown ownership only once"),
		Session.TakeInitialOwnershipQuery() && !Session.TakeInitialOwnershipQuery());
	House(Cell);
	TestTrue(TEXT("knowing the owner requests its HAR"), Session.TakeAccessRefresh(Now));
	Access(0);
	uint32 AccessRevision = 0;
	uint32 StateRevision = 0;
	FAcNativeHousingAccess Published;
	FAcNativeHousingState Owned;
	TestTrue(TEXT("the current owner's access snapshot arrives"),
		Session.CopyAccess(Player, AccessRevision, Published) && Published.Restrictions &&
		Session.CopyState(World, StateRevision, Owned) && Owned.House);
	FAcNativeHousingManagement Request;
	Request.RequestId = 1;
	Request.PlayerId = Player;
	Request.HouseGeneration = Owned.Generation;
	Request.AccessGeneration = Published.Generation;
	Request.Action = AcCore::EHousingActionType::SetOpenHouseStatus;
	Request.bValue = true;
	TestTrue(TEXT("the current access and ownership bind the mutation"), Session.BeginManagement(Request, Player));
	Session.MarkManagementDispatched(Now);
	TestTrue(TEXT("dispatch asks for authoritative access"), Session.TakeAccessRefresh(Now));
	Access(0);
	FAcNativeHousingResult Result;
	TestTrue(TEXT("an unchanged HAR leaves the request pending and schedules a bounded refresh"),
		!Session.TakeResult(Request.RequestId, Result) && !Session.TakeAccessRefresh(Now + 0.49) &&
		Session.TakeAccessRefresh(Now + 0.5));
	Now += 0.5;
	Access(AC_HOUSING_HAR_OPEN);
	TestTrue(TEXT("the matching newer HAR settles the action"),
		Session.TakeResult(Request.RequestId, Result) && Result.State == AC_HOUSING_ACTION_STATE_SUCCEEDED &&
		Session.CopyAccess(Player, AccessRevision, Published) && Published.Restrictions &&
		Published.Restrictions->Bitmask == AC_HOUSING_HAR_OPEN);

	Request.RequestId = 2;
	TestTrue(TEXT("a stale access generation cannot dispatch"),
		!Session.BeginManagement(Request, Player) && Session.TakeResult(Request.RequestId, Result) &&
		Result.Error == AC_HOUSING_ACTION_ERROR_STALE_PROFILE);
	Request.RequestId = 3;
	Request.AccessGeneration = Published.Generation;
	Request.Action = AcCore::EHousingActionType::SetAllegianceGuest;
	TestTrue(TEXT("the next action binds the new generation"), Session.BeginManagement(Request, Player));
	Session.MarkManagementDispatched(Now);
	TestTrue(TEXT("the refusal case has an unanswered query"), Session.TakeAccessRefresh(Now));
	Apply({0xF7B0, Player, ++Sequence, 0x028A, 0x0414});
	TestTrue(TEXT("the correlated refusal settles without publishing access"),
		Session.TakeResult(Request.RequestId, Result) && Result.State == AC_HOUSING_ACTION_STATE_FAILED &&
		!Session.CopyAccess(Player, AccessRevision, Published));

	House(Cell + 1);
	TestTrue(TEXT("changes of property invalidate access"),
		Session.CopyAccess(Player, AccessRevision, Published) && !Published.Restrictions &&
		!Session.TakeAccessRefresh(Now));
	Access(AC_HOUSING_HAR_OPEN);
	TestTrue(TEXT("the prior property's delayed reply only releases the read slot"),
		!Session.CopyAccess(Player, AccessRevision, Published) && Session.TakeAccessRefresh(Now));
	Access(0);
	TestTrue(TEXT("the new property receives its own access"),
		Session.CopyAccess(Player, AccessRevision, Published) && Published.Restrictions &&
		Published.Restrictions->Bitmask == 0 && Session.CopyState(World, StateRevision, Owned));

	Request.RequestId = 4;
	Request.HouseGeneration = Owned.Generation;
	Request.Action = AcCore::EHousingActionType::AbandonHouse;
	TestTrue(TEXT("abandon is scoped to the owned property before confirmation"),
		Session.BeginManagement(Request, Player));
	Session.MarkManagementDispatched(Now);
	House(Cell + 1);
	TestFalse(TEXT("owned HouseData alone does not settle abandonment"), Session.TakeResult(Request.RequestId, Result));
	Apply({0xF7B0, Player, ++Sequence, 0x0226, 0});
	TestTrue(TEXT("an explicit no-house reply settles abandonment and invalidates access"),
		Session.TakeResult(Request.RequestId, Result) && Result.State == AC_HOUSING_ACTION_STATE_SUCCEEDED &&
		Session.CopyAccess(Player, AccessRevision, Published) && !Published.Restrictions);

	House(Cell + 2);
	TestTrue(TEXT("an unanswered read stays in flight until its deadline"),
		Session.TakeAccessRefresh(Now) && !Session.TakeAccessRefresh(Now + 9.99));
	Now += 10.0;
	const double ReadExpiredAt = Now;
	TestTrue(TEXT("a server that never sent this house's list is not asked again"),
		!Session.TakeAccessRefresh(Now) && !Session.TakeAccessRefresh(Now + 30.0));
	Access(0);
	TestTrue(TEXT("a fresh reply can restore the same property's list during recovery"),
		Session.CopyAccess(Player, AccessRevision, Published) && Published.Restrictions &&
		Session.CopyState(World, StateRevision, Owned));
	Request.RequestId = 5;
	Request.HouseGeneration = Owned.Generation;
	Request.AccessGeneration = Published.Generation;
	Request.Action = AcCore::EHousingActionType::SetOpenHouseStatus;
	TestTrue(TEXT("the restored listing supports a later request"), Session.BeginManagement(Request, Player));
	Session.MarkManagementDispatched(Now);
	TestTrue(TEXT("the later request still sends a read during recovery"), Session.TakeAccessRefresh(Now));
	Access(AC_HOUSING_HAR_OPEN);
	TestFalse(TEXT("a matching late reply cannot confirm the later request"), Session.TakeResult(Request.RequestId, Result));
	Access(0);
	Now += 15.0;
	AcCore::FPlayerMovement PlayerMovement;
	Session.Tick(World, PlayerMovement, {}, Now);
	TestTrue(TEXT("a request without trusted confirmation settles as indeterminate"),
		Session.TakeResult(Request.RequestId, Result) && Result.State == AC_HOUSING_ACTION_STATE_INDETERMINATE);

	House(Cell + 3);
	TestTrue(TEXT("ownership invalidates the old list during recovery"),
		Session.CopyAccess(Player, AccessRevision, Published) && !Published.Restrictions);
	Access(AC_HOUSING_HAR_OPEN);
	TestTrue(TEXT("late replies cannot populate a different property's list"),
		!Session.CopyAccess(Player, AccessRevision, Published) && !Session.TakeAccessRefresh(Now));
	Now = ReadExpiredAt + 60.0;
	TestTrue(TEXT("the new property can read once the reply grace period ends"), Session.TakeAccessRefresh(Now));
	Access(0);
	TestTrue(TEXT("the post-recovery read publishes the new property's list"),
		Session.CopyAccess(Player, AccessRevision, Published) && Published.Restrictions && Published.Restrictions->Bitmask == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTypedHouseActionReadTest,
	"Mattekar.NativeCore.Gameplay.Housing.TypedActionRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTypedHouseActionReadTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50001234u;
	AcCore::FShadowState World;
	FAcNativeHousing Session;
	AcCore::FInboundMessage Message;
	double Now = 1.0;
	uint32 Sequence = 0;
	const auto Apply = [&](const TArray<uint32>& Words)
	{
		TestTrue(TEXT("the fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.GetData()),
			Words.Num() * sizeof(uint32), Message, Now, [&](const AcCore::FInboundMessage& Applied)
			{
				Session.Observe(World, Applied, Now);
			}) == AcCore::EInboundDecode::Decoded);
	};
	const auto Access = [&](uint32 Flags)
	{
		Apply({0xF7B0, Player, ++Sequence, 0x0257, 0x10000002, Flags, 0, 0, 0});
	};
	Apply({AcCore::CreatePlayerMessageType, Player});
	Apply({0xF7B0, Player, ++Sequence, 0x0225, 10, 20, 4, 0, 0, 0, 0x90000001u, 0, 0, 0, 0x3F800000, 0, 0, 0});
	TestTrue(TEXT("the owned property reads its access"), Session.TakeAccessRefresh(Now));
	Access(0);
	uint32 AccessRevision = 0;
	uint32 StateRevision = 0;
	FAcNativeHousingAccess Published;
	FAcNativeHousingState Owned;
	Session.CopyAccess(Player, AccessRevision, Published);
	Session.CopyState(World, StateRevision, Owned);
	FAcNativeHousingManagement Request;
	Request.RequestId = 1;
	Request.PlayerId = Player;
	Request.HouseGeneration = Owned.Generation;
	Request.AccessGeneration = Published.Generation;
	Request.Action = AcCore::EHousingActionType::SetOpenHouseStatus;
	Request.bValue = true;
	TestTrue(TEXT("a Property-tab change binds"), Session.BeginManagement(Request, Player));
	Session.MarkManagementDispatched(Now);
	TestTrue(TEXT("its read is in flight"), Session.TakeAccessRefresh(Now));

	// #5904: a typed `@house` action while that read is in flight asks for its own later read.
	Session.ScheduleAccessRead(Now + 1.0);
	Access(0);
	TestTrue(TEXT("an unchanged reply sends the Property tab's earlier retry first"), Session.TakeAccessRefresh(Now + 0.5));
	Access(AC_HOUSING_HAR_OPEN);
	FAcNativeHousingResult Result;
	TestTrue(TEXT("the Property-tab change settles on its reply"),
		Session.TakeResult(Request.RequestId, Result) && Result.State == AC_HOUSING_ACTION_STATE_SUCCEEDED);
	TestTrue(TEXT("the typed action's read survives the settled change and fires at its time"),
		!Session.TakeAccessRefresh(Now + 0.99) && Session.TakeAccessRefresh(Now + 1.0));
	return true;
}

#endif
