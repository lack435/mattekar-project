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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHouseHooksTest,
	"Mattekar.NativeCore.Gameplay.Housing.HookVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeHouseHooksTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50001234u;
	static constexpr uint32 Hook = 0x70001001u;
	constexpr uint32 OtherHook = 0x70001002u;
	constexpr uint32 Cell = 0xA9B4001Fu;
	constexpr uint32 NoDraw = 0x20u;
	AcCore::FShadowState World;
	FAcNativeHousing Session;
	AcCore::FInboundMessage Message;
	double Now = 1.0;
	uint32 Instance = 1;
	const auto Apply = [&](const TArray<uint32>& Words)
	{
		TestTrue(TEXT("the fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.GetData()),
			Words.Num() * sizeof(uint32), Message, Now, [&](const AcCore::FInboundMessage& Applied)
			{
				Session.Observe(World, Applied, Now);
			}) == AcCore::EInboundDecode::Decoded);
	};
	const auto Place = [&](uint32 State, uint32 Id = Hook)
	{
		Apply({AcCore::CreateObjectMessageType, Id, 0x11, AcCore::PhysicsDescFlags::HasPosition,
			AcCore::ObjectPhysics::Ethereal | State, Cell, 0, 0, 0, 0x3F800000u, 0, 0, 0, 0, 0, 0, 0, Instance,
			(1u << 25) | (1u << 28) | (1u << 29), 0, 1, 0x200, 0, Player, 0xFFFFu, 1});
	};
	const auto Remove = [&](uint32 Id = Hook) { Apply({AcCore::DeleteObjectMessageType, Id, Instance}); };
	AcCore::FPlayerMovement PlayerMovement;
	FAcNativeHousingState Owned;
	const auto Visibility = [&]()
	{
		Now += 1.0;
		Session.Tick(World, PlayerMovement, {}, Now);
		uint32 Revision = 0;
		Session.CopyState(World, Revision, Owned);
		return Owned.HookVisibility;
	};
	FAcNativeHousingManagement Request;
	FAcNativeHousingResult Result;
	const auto Ask = [&](bool bShow)
	{
		++Request.RequestId;
		Request.PlayerId = Player;
		Request.HouseGeneration = Owned.Generation;
		Request.HookGeneration = Owned.HookGeneration;
		Request.Action = AcCore::EHousingActionType::SetHooksVisible;
		Request.bValue = bShow;
		const bool bBegun = Session.BeginManagement(Request, Player);
		Session.MarkManagementDispatched(Now);
		return bBegun;
	};
	const auto Succeeded = [&]()
	{
		return Session.TakeResult(Request.RequestId, Result) && Result.State == AC_HOUSING_ACTION_STATE_SUCCEEDED;
	};
	Apply({AcCore::CreatePlayerMessageType, Player});
	Apply({0xF7B0, Player, 1, 0x0225, 10, 20, 4, 0, 0, 0, Cell, 0, 0, 0, 0x3F800000, 0, 0, 0});

	TestEqual(TEXT("no hook in sight tells nothing"), Visibility(), uint32(AC_HOUSING_HOOK_VISIBILITY_UNKNOWN));
	TestTrue(TEXT("hooks a server removed before the login can be shown"), Ask(true));
	TestEqual(TEXT("which stays open until one comes"), Visibility(), uint32(AC_HOUSING_HOOK_VISIBILITY_UNKNOWN));
	TestFalse(TEXT("as does the request"), Succeeded());
	Place(0);
	TestEqual(TEXT("a hook drawn is shown"), Visibility(), uint32(AC_HOUSING_HOOK_VISIBILITY_VISIBLE));
	TestTrue(TEXT("and settles the request"), Succeeded());

	Place(0, OtherHook);
	TestTrue(TEXT("shown hooks can be hidden"), Ask(false));
	TestEqual(TEXT("a request alone hides nothing"), Visibility(), uint32(AC_HOUSING_HOOK_VISIBILITY_VISIBLE));
	Remove(OtherHook);
	TestEqual(TEXT("with one of two hooks gone they are still shown"), Visibility(),
		uint32(AC_HOUSING_HOOK_VISIBILITY_VISIBLE));
	TestFalse(TEXT("and the request stays open"), Succeeded());
	Remove();
	TestEqual(TEXT("the last one removed hides them"), Visibility(), uint32(AC_HOUSING_HOOK_VISIBILITY_HIDDEN));
	TestTrue(TEXT("which settles it"), Succeeded());
	TestEqual(TEXT("and stays hidden afterwards"), Visibility(), uint32(AC_HOUSING_HOOK_VISIBILITY_HIDDEN));

	TestTrue(TEXT("hidden hooks can be shown again"), Ask(true));
	++Instance;
	Place(0);
	TestEqual(TEXT("and come back"), Visibility(), uint32(AC_HOUSING_HOOK_VISIBILITY_VISIBLE));
	TestTrue(TEXT("as asked"), Succeeded());
	Remove();
	TestEqual(TEXT("walking away from shown hooks hides none"), Visibility(),
		uint32(AC_HOUSING_HOOK_VISIBILITY_UNKNOWN));
	++Instance;
	Place(NoDraw);
	TestEqual(TEXT("a server that keeps them undrawn has them hidden"), Visibility(),
		uint32(AC_HOUSING_HOOK_VISIBILITY_HIDDEN));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHousingChatAccessTest,
	"Mattekar.NativeCore.Gameplay.Housing.ChatAccess",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeHousingChatAccessTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50001234u;
	using AcCore::EHousingActionType;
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
	// The number of lines kept out of chat.
	const auto Say = [&](const TArray<const char*>& Lines)
	{
		int32 Hidden = 0;
		for (const char* Line : Lines)
		{
			Hidden += Session.ObserveChatLine(Line, Now) ? 1 : 0;
		}
		return Hidden;
	};
	AcCore::FPlayerMovement PlayerMovement;
	const auto Wait = [&](double Seconds)
	{
		Now += Seconds;
		Session.Tick(World, PlayerMovement, {}, Now);
	};
	const TArray<const char*> Private = {"Access:", "   Public: Deny", "   Allegiance: Deny", "Storage:", "   Public: Deny",
		"   Allegiance: Deny", "Your dwelling's acess list is empty.", "Your dwelling's storage access list is empty."};
	const TArray<const char*> Shared = {"Access:", "   Public: Allow", "   Allegiance: Deny", "Storage:", "   Public: Allow",
		"   Allegiance: Allow", "Access List:", "   Ander", "   Bree Two", "Storage Access list:", "   Bree Two", "   Cole"};

	Apply({AcCore::CreatePlayerMessageType, Player});
	TestEqual(TEXT("without a house nothing is read"), Say(Private), 0);
	Apply({0xF7B0, Player, ++Sequence, 0x0225, 10, 20, 4, 0, 0, 0, 0x90000001u, 0, 0, 0, 0x3F800000, 0, 0, 0});
	uint32 AccessRevision = 0;
	uint32 StateRevision = 0;
	FAcNativeHousingAccess Published;
	FAcNativeHousingState Owned;
	Session.CopyAccess(Player, AccessRevision, Published);
	Session.CopyState(World, StateRevision, Owned);
	TestTrue(TEXT("the owned property asks for its list"), Session.TakeAccessRefresh(Now));
	TestEqual(TEXT("a line of something else stays in chat"), Say({"You feel cold.", "   Public: Allow"}), 0);
	TestEqual(TEXT("the reply to our own read stays out of chat"), Say(Private), Private.Num());
	TestTrue(TEXT("and gives the tab an empty list at once"), Session.CopyAccess(Player, AccessRevision, Published) &&
		Published.Restrictions && Published.Restrictions->Bitmask == 0 && Published.Restrictions->Guests.empty());

	TestEqual(TEXT("a reply nobody here asked for shows"), Say(Shared), 0);
	TestFalse(TEXT("a list that ends in names may go on"), Session.CopyAccess(Player, AccessRevision, Published));
	Wait(1.0);
	if (!TestTrue(TEXT("and is through once it is quiet"), Session.CopyAccess(Player, AccessRevision, Published) &&
		Published.Restrictions && Published.Restrictions->Guests.size() == 3))
	{
		return false;
	}
	const std::vector<AcCore::FHouseGuest> Guests = Published.Restrictions->Guests;
	TestEqual(TEXT("the settings are read, public storage aside"), Published.Restrictions->Bitmask,
		static_cast<uint32>(AC_HOUSING_HAR_OPEN | AC_HOUSING_HAR_ALLEGIANCE_STORAGE));
	TestTrue(TEXT("a guest, a guest with storage and one with storage alone"),
		Guests[0].Name == "Ander" && !Guests[0].StoragePermission && Guests[1].Name == "Bree Two" &&
		Guests[1].StoragePermission && Guests[2].Name == "Cole" && Guests[2].StoragePermission);
	TestTrue(TEXT("each with an id of their own"), Guests[0].ObjectId && Guests[0].ObjectId != Guests[1].ObjectId &&
		Guests[1].ObjectId != Guests[2].ObjectId);
	Say(Shared);
	TestEqual(TEXT("the next line ends the names, and shows"), Say({"You feel cold."}), 0);
	TestTrue(TEXT("a guest keeps their id"), Session.CopyAccess(Player, AccessRevision, Published) && Published.Restrictions &&
		Published.Restrictions->Guests.size() == 3 && Published.Restrictions->Guests[1].ObjectId == Guests[1].ObjectId);

	FAcNativeHousingManagement Request;
	Request.PlayerId = Player;
	Request.HouseGeneration = Owned.Generation;
	const auto Begin = [&](EHousingActionType Action, const char* Name, bool bValue)
	{
		++Request.RequestId;
		Request.AccessGeneration = Published.Generation;
		Request.Action = Action;
		Request.Name = Name;
		Request.bValue = bValue;
		return Session.BeginManagement(Request, Player);
	};
	const auto Describe = [&]
	{
		FString Text;
		for (const FAcNativeHousingManagement& Step : Session.GetManagementSteps())
		{
			Text += FString::Printf(TEXT("%x %hs %d;"), static_cast<uint32>(Step.Action), Step.Name.c_str(), Step.bValue ? 1 : 0);
		}
		return Text;
	};
	FAcNativeHousingResult Result;
	TestTrue(TEXT("the list lets the tab change it"), Begin(EHousingActionType::RemoveAllGuests, "", false));
	TestEqual(TEXT("each name goes from each list, which clearing them leaves"), Describe(),
		FString(TEXT("246 Ander 0;246 Bree Two 0;249 Bree Two 0;246 Cole 0;249 Cole 0;")));
	Session.MarkManagementDispatched(Now);
	TestTrue(TEXT("the change reads the list again"), Session.TakeAccessRefresh(Now));
	Session.NoteTypedAccessRead(Now);
	TestEqual(TEXT("a reply the player asked for too shows"), Say(Private), 0);
	TestTrue(TEXT("and settles the change"), Session.TakeResult(Request.RequestId, Result) &&
		Result.State == AC_HOUSING_ACTION_STATE_SUCCEEDED && Session.CopyAccess(Player, AccessRevision, Published));

	Session.NoteTypedAccessRead(Now);
	TestEqual(TEXT("the start of a typed reply that breaks off shows"), Say({"Access:", "You feel cold."}), 0);
	Wait(10.0);
	TestTrue(TEXT("a guest can be added"), Begin(EHousingActionType::AddGuest, "Ander", true));
	TestEqual(TEXT("as anywhere"), Describe(), FString(TEXT("245 Ander 1;")));
	Session.MarkManagementDispatched(Now);
	Session.TakeAccessRefresh(Now);
	TestEqual(TEXT("whose reply is ours alone"), Say(Shared), Shared.Num());
	Wait(1.0);
	TestTrue(TEXT("and settles it"), Session.TakeResult(Request.RequestId, Result) &&
		Result.State == AC_HOUSING_ACTION_STATE_SUCCEEDED && Session.CopyAccess(Player, AccessRevision, Published));

	TestTrue(TEXT("a record in the ordinary form takes over"), Begin(EHousingActionType::RemoveGuest, "bree two", false));
	TestEqual(TEXT("one guest goes from both lists"), Describe(), FString(TEXT("246 Bree Two 0;249 Bree Two 0;")));
	Apply({0xF7B0, Player, ++Sequence, 0x0257, 0x10000002, 0, 0, 0, 0});
	TestEqual(TEXT("where a change is one message"), Describe(), FString(TEXT("246 bree two 0;")));
	return true;
}

#endif
