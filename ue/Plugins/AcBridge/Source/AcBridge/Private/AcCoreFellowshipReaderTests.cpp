#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcCore/AcShadowState.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFellowshipSourceReplayTest,
	"Mattekar.NativeCore.Gameplay.Fellowship.SourceReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFellowshipSourceReplayTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Fellowship"));
	if (!TestNotNull(TEXT("Fellowship source console variable"), Source))
	{
		return false;
	}
	if ((Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail Fellowship defaults to core"), Source->GetString(), FString(TEXT("core")));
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
	Source->Set(TEXT("bridge"), ECVF_SetByConsole);

	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Peer = 0x50001235u;
	constexpr uint32 NameA = 0x00410001u;
	constexpr uint32 NameB = 0x00420001u;
	constexpr uint32 BridgeEpoch = 7u;
	AcCore::FShadowState Shadow;
	const auto Inbound = [&Shadow](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		Shadow.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message);
	};
	Inbound({0xF746u, Player});
	Inbound({0xF7B0u, Player, 1u, 0x02BEu, 0x00010002u,
		Player, 0u, 0u, 5u, 100u, 90u, 80u, 100u, 90u, 80u, 0u, NameA,
		Peer, 21u, 22u, 6u, 100u, 90u, 80u, 100u, 90u, 80u, 1u, NameB,
		NameA, Player, 1u, 0u, 1u, 0u, 0u});

	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcSocialSnapshot& Retail = Shared->social_extension.snapshot;
	Retail.seq = 2u;
	Retail.schema = AC_SOCIAL_SCHEMA;
	Retail.byte_size = sizeof(Retail);
	Retail.flags = AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_SNAPSHOT_COMPLETE | AC_SOCIAL_FELLOWSHIP_PRESENT;
	Retail.bridge_epoch = BridgeEpoch;
	Retail.player_epoch = 4u;
	Retail.player_iid = Player;
	Retail.generation_lo = 20u;
	Retail.leader_iid = Player;
	Retail.fellowship_flags = AC_FELLOWSHIP_SHARE_XP;
	Retail.fellowship_name[0] = 'R';
	Retail.member_count = 2;
	Retail.members[0].object_id = Peer; // opposite the wire order
	Retail.members[0].name[0] = 'B';
	Retail.members[0].xp_share_percent = 60u;
	Retail.members[1].object_id = Player;
	Retail.members[1].name[0] = 'A';
	Retail.members[1].xp_share_percent = 40u;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 Sequence = 0;
	FAcSocialSnapshotState View;
	if (!TestTrue(TEXT("Bridge initially supplies the same reader"), Reader.ReadSocial(Sequence, View)))
	{
		return false;
	}
	TestEqual(TEXT("Bridge name"), View.FellowshipName, FString(TEXT("R")));

	Source->Set(TEXT("core"), ECVF_SetByConsole);
	FAcBridgeReaderTestAccess::ProjectFellowship(Reader, BridgeEpoch, Shadow);
	if (!TestTrue(TEXT("Source switch reads the same retail generation"), Reader.ReadSocial(Sequence, View)) ||
		!TestEqual(TEXT("Both members remain"), View.Members.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("Core profile available"), Reader.HasCoreFellowship());
	TestEqual(TEXT("Core name"), View.FellowshipName, FString(TEXT("A")));
	TestEqual(TEXT("Core flags"), View.FellowshipFlags, uint32{AC_FELLOWSHIP_SHARE_XP | AC_FELLOWSHIP_OPEN});
	TestEqual(TEXT("Retail action generation"), View.Generation, uint64{20});
	TestEqual(TEXT("Retail action player epoch"), View.PlayerEpoch, 4u);
	TestEqual(TEXT("Retail order"), View.Members[0].ObjectId, Peer);
	TestEqual(TEXT("Retail calculated share"), View.Members[0].XpSharePercent, 60);
	TestEqual(TEXT("Core cached XP"), View.Members[0].CachedCp, 21u);

	Inbound({0xF7B0u, Player, 2u, 0x02C0u,
		Peer, 21u, 22u, 6u, 100u, 90u, 80u, 50u, 90u, 80u, 1u, NameB, 3u});
	Retail.seq = 3u;
	FAcBridgeReaderTestAccess::ProjectFellowship(Reader, BridgeEpoch, Shadow);
	TestFalse(TEXT("An in-progress write preserves the current view"), Reader.ReadSocial(Sequence, View));
	Retail.seq = 4u;
	Retail.generation_lo = 21u;
	Retail.members[0].xp_share_percent = 75u;
	Retail.members[1].xp_share_percent = 75u;
	FAcBridgeReaderTestAccess::ProjectFellowship(Reader, BridgeEpoch, Shadow);
	if (!TestTrue(TEXT("The next retail envelope delivers the update"), Reader.ReadSocial(Sequence, View)) ||
		!TestEqual(TEXT("The roster remains complete"), View.Members.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("Kind 3 updates core vitals"), View.Members[0].CurrentHealth, 50u);
	TestTrue(TEXT("Kind 3 also recomputes the even flag"), (View.FellowshipFlags & AC_FELLOWSHIP_EVEN_XP_SPLIT) != 0u);
	TestEqual(TEXT("Updated retail rounding"), View.Members[0].XpSharePercent, 75);
	TestFalse(TEXT("The projection consumes the envelope once"), Reader.ReadSocial(Sequence, View));

	Inbound({0xF7B0u, Player, 3u, 0x02BFu});
	Retail.seq = 6u;
	Retail.generation_lo = 22u;
	Retail.flags = AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_SNAPSHOT_COMPLETE | AC_SOCIAL_FELLOWSHIP_INVITE_PENDING;
	Retail.fellowship_flags = 0u;
	Retail.leader_iid = 0u;
	Retail.fellowship_name[0] = '\0';
	Retail.member_count = 0u;
	Retail.pending_invite_context = 12u;
	Retail.pending_inviter_name[0] = 'B';
	FAcBridgeReaderTestAccess::ProjectFellowship(Reader, BridgeEpoch, Shadow);
	TestTrue(TEXT("Disband publishes the empty core roster"), Reader.ReadSocial(Sequence, View) && Reader.HasCoreFellowship());
	TestFalse(TEXT("Fellowship closed"), View.bFellowshipPresent);
	TestTrue(TEXT("The invite stays actionable"), View.bInvitePending);
	TestEqual(TEXT("The retail invite context survives the projection"), View.PendingInviteContext, 12u);
	return true;
}

#endif
