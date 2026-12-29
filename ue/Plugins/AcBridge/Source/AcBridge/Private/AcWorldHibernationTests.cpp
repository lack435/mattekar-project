#if WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeDressingDomain.h"
#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcChatDomain.h"
#include "AcDungeonTestLandblock.h"
#include "AcFrameContext.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLightingController.h"
#include "AcLinkStatusDomain.h"
#include "AcLobbyDomain.h"
#include "AcObjectMirror.h"
#include "AcOverlayComposite.h"
#include "AcPaperDollPortraitDomain.h"
#include "AcPortalRig.h"
#include "AcPresentationFrameDomain.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "AcTeleportGate.h"
#include "AcUiModel.h"
#include "AcWaterDomain.h"
#include "AcWeatherDomain.h"
#include "AcWorldHibernateRenderer.h"
#include "AcWorldStreamer.h"

#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldHibernateRendererOrderTest,
	"Mattekar.StatusOnly.RendererOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldHibernateRendererOrderTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	UGameViewportClient* GameViewport = Viewport.World ? Viewport.World->GetGameViewport() : nullptr;
	if (!TestNotNull(TEXT("test viewport exists"), GameViewport))
	{
		return false;
	}

	IConsoleVariable* PoolVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streaming.PoolSize"));
	IConsoleVariable* VsmVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Enable"));
	IConsoleVariable* DefragVar = IConsoleManager::Get().FindConsoleVariable(TEXT("RHIPoolAllocator.DefragMaxPoolsToClear"));
	IConsoleVariable* EvictBgVar = IConsoleManager::Get().FindConsoleVariable(TEXT("D3D12.EvictAllResidentResourcesInBackground"));
	IConsoleVariable* ResidencyBudgetVar = IConsoleManager::Get().FindConsoleVariable(TEXT("D3D12.ResidencyDebugBudgetMB"));
	const int32 InitialPool = PoolVar ? PoolVar->GetInt() : -1;
	const int32 InitialVsm = VsmVar ? VsmVar->GetInt() : -1;
	const int32 InitialDefrag = DefragVar ? DefragVar->GetInt() : -1;
	const int32 InitialEvictBg = EvictBgVar ? EvictBgVar->GetInt() : -1;
	const int32 InitialResidencyBudget = ResidencyBudgetVar ? ResidencyBudgetVar->GetInt() : -1;

	FAcWorldHibernateRenderer Renderer;
	TestEqual(TEXT("starts Active"), static_cast<uint8>(Renderer.GetPhase()),
		static_cast<uint8>(EAcWorldHibernateRendererPhase::Active));
	TestFalse(TEXT("world rendering enabled initially"), GameViewport->bDisableWorldRendering);

	Renderer.BeginHibernate(Viewport.World, /*FlushFrames=*/2, /*DrainFrames=*/2);
	TestEqual(TEXT("Frame N enters FlushingRenderer"), static_cast<uint8>(Renderer.GetPhase()),
		static_cast<uint8>(EAcWorldHibernateRendererPhase::FlushingRenderer));
	TestFalse(TEXT("bDisableWorldRendering stays false during Frame N flush"), GameViewport->bDisableWorldRendering);
	if (PoolVar)
	{
		TestEqual(TEXT("r.Streaming.PoolSize reduced to 16 on enter"), PoolVar->GetInt(), 16);
	}
	if (VsmVar)
	{
		TestEqual(TEXT("r.Shadow.Virtual.Enable disabled on enter"), VsmVar->GetInt(), 0);
	}
	if (DefragVar)
	{
		TestEqual(TEXT("RHIPoolAllocator.DefragMaxPoolsToClear uncapped on enter"), DefragVar->GetInt(), -1);
	}
	if (EvictBgVar)
	{
		TestEqual(TEXT("D3D12.EvictAllResidentResourcesInBackground unchanged during FlushingRenderer"),
			EvictBgVar->GetInt(), InitialEvictBg);
	}

	// Frame N+1: still settling before disabling world rendering.
	Renderer.Tick(Viewport.World);
	TestEqual(TEXT("Frame N+1 remains FlushingRenderer"), static_cast<uint8>(Renderer.GetPhase()),
		static_cast<uint8>(EAcWorldHibernateRendererPhase::FlushingRenderer));
	TestFalse(TEXT("bDisableWorldRendering stays false on Frame N+1"), GameViewport->bDisableWorldRendering);

	// Frame N+2: disables world rendering and enters DrainingPools before the low FPS cap engages.
	Renderer.Tick(Viewport.World);
	TestEqual(TEXT("Frame N+2 enters DrainingPools"), static_cast<uint8>(Renderer.GetPhase()),
		static_cast<uint8>(EAcWorldHibernateRendererPhase::DrainingPools));
	TestTrue(TEXT("bDisableWorldRendering enabled once DrainingPools starts"), GameViewport->bDisableWorldRendering);
	if (EvictBgVar)
	{
		TestEqual(TEXT("D3D12.EvictAllResidentResourcesInBackground enabled post-disable"),
			EvictBgVar->GetInt(), 1);
	}
	if (ResidencyBudgetVar)
	{
		TestEqual(TEXT("D3D12.ResidencyDebugBudgetMB set to 0 post-disable"),
			ResidencyBudgetVar->GetInt(), 0);
	}

	// Frame N+3: still draining RHI pools.
	Renderer.Tick(Viewport.World);
	TestEqual(TEXT("Frame N+3 remains DrainingPools"), static_cast<uint8>(Renderer.GetPhase()),
		static_cast<uint8>(EAcWorldHibernateRendererPhase::DrainingPools));

	// Frame N+4: drain complete -> Hibernated.
	Renderer.Tick(Viewport.World);
	TestEqual(TEXT("Frame N+4 enters Hibernated"), static_cast<uint8>(Renderer.GetPhase()),
		static_cast<uint8>(EAcWorldHibernateRendererPhase::Hibernated));
	TestTrue(TEXT("bDisableWorldRendering stays enabled in Hibernated"), GameViewport->bDisableWorldRendering);

	// Restoring returns to Active, lifts bDisableWorldRendering, and unsets CVar overrides.
	Renderer.EndHibernate(Viewport.World);
	TestEqual(TEXT("EndHibernate returns to Active"), static_cast<uint8>(Renderer.GetPhase()),
		static_cast<uint8>(EAcWorldHibernateRendererPhase::Active));
	TestFalse(TEXT("bDisableWorldRendering cleared on restore"), GameViewport->bDisableWorldRendering);
	if (PoolVar)
	{
		TestEqual(TEXT("r.Streaming.PoolSize restored"), PoolVar->GetInt(), InitialPool);
	}
	if (VsmVar)
	{
		TestEqual(TEXT("r.Shadow.Virtual.Enable restored"), VsmVar->GetInt(), InitialVsm);
	}
	if (DefragVar)
	{
		TestEqual(TEXT("RHIPoolAllocator.DefragMaxPoolsToClear restored"), DefragVar->GetInt(), InitialDefrag);
	}
	if (EvictBgVar)
	{
		TestEqual(TEXT("D3D12.EvictAllResidentResourcesInBackground restored"),
			EvictBgVar->GetInt(), InitialEvictBg);
	}
	if (ResidencyBudgetVar)
	{
		TestEqual(TEXT("D3D12.ResidencyDebugBudgetMB restored"),
			ResidencyBudgetVar->GetInt(), InitialResidencyBudget);
	}

	// Idempotent EndHibernate is safe.
	Renderer.EndHibernate(Viewport.World);
	TestEqual(TEXT("repeated EndHibernate stays Active"), static_cast<uint8>(Renderer.GetPhase()),
		static_cast<uint8>(EAcWorldHibernateRendererPhase::Active));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldHibernationRuntimeCacheTest,
	"Mattekar.StatusOnly.RuntimeCacheFlush",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldHibernationRuntimeCacheTest::RunTest(const FString&)
{
	UAcRuntimeContentCacheDomain* StaticCache = NewObject<UAcRuntimeContentCacheDomain>();
	const uint64 InitialRev = StaticCache->GetResidentRevision();
	const int32 StaticEvicted = StaticCache->FlushForHibernation();
	TestEqual(TEXT("empty static cache evicts zero"), StaticEvicted, 0);
	TestTrue(TEXT("static cache resident revision advances on flush"),
		StaticCache->GetResidentRevision() > InitialRev);

	UAcRuntimeSkeletalCacheDomain* SkeletalCache = NewObject<UAcRuntimeSkeletalCacheDomain>();
	const int32 SkeletalEvicted = SkeletalCache->FlushForHibernation();
	TestEqual(TEXT("empty skeletal cache evicts zero"), SkeletalEvicted, 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldHibernationTeleportGateTest,
	"Mattekar.StatusOnly.TeleportGateHibernate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldHibernationTeleportGateTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	UAcBridgeSubsystem* Subsystem = Viewport.World ? Viewport.World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	Gate->Subsystem = Subsystem;
	Gate->PortalRig = Viewport.World->SpawnActor<AAcPortalRig>();
	if (!TestTrue(TEXT("fixture portal rig spawned"), Gate->PortalRig.IsValid()))
	{
		return false;
	}
	Gate->bHolding = true;
	Gate->bPortalActive = true;
	Gate->bSawActive = false;

	const TWeakObjectPtr<AAcPortalRig> RigWeak = Gate->PortalRig;
	Gate->OnWorldPresentationHibernated();
	TestFalse(TEXT("hibernating mid-hold despawns portal rig"), RigWeak.IsValid());
	TestFalse(TEXT("hibernating mid-hold clears holding state"), Gate->IsHolding());

	// While hibernated, an active teleport acks immediately without starting a visual hold.
	if (Subsystem)
	{
		FAcFrameContextV2 Ctx;
		Ctx.World = Viewport.World;
		Ctx.bInWorld = true;

		FAcTeleportState ActiveTeleport;
		ActiveTeleport.bActive = true;
		ActiveTeleport.TeleportSeq = 7u;
		ActiveTeleport.DestLandblock = 0x7D64u;
		ActiveTeleport.DestCellId = 0x7D640001u;
		ActiveTeleport.NativeEpoch = 0u;

		Gate->TickHibernatedTeleport(Ctx, true, ActiveTeleport);
		TestTrue(TEXT("active teleport marked ready while hibernated"), Gate->bReadySent);
		TestEqual(TEXT("teleport seq recorded"), Gate->LastTeleportSeq, 7u);
		TestEqual(TEXT("acked cell recorded"), Gate->LastHibernatedAckCellId, 0x7D640001u);
		TestFalse(TEXT("no visual hold started while hibernated"), Gate->IsHolding());
		TestFalse(TEXT("no portal rig spawned while hibernated"), Gate->PortalRig.IsValid());

		// Clearing active state resets readiness for the next portal trip.
		FAcTeleportState IdleTeleport;
		IdleTeleport.bActive = false;
		IdleTeleport.TeleportSeq = 7u;
		Gate->TickHibernatedTeleport(Ctx, true, IdleTeleport);
		TestFalse(TEXT("bReadySent clears when teleport finishes"), Gate->bReadySent);
		TestEqual(TEXT("LastHibernatedAckCellId clears when idle"), Gate->LastHibernatedAckCellId, 0u);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldHibernationDomainClassificationTest,
	"Mattekar.StatusOnly.DomainClassification",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldHibernationDomainClassificationTest::RunTest(const FString&)
{
	// 3D presentation domains pause and release during hibernation.
	TestTrue(TEXT("ObjectMirror is world presentation"), NewObject<UAcObjectMirror>()->IsWorldPresentationDomain());
	TestTrue(TEXT("WorldStreamer is world presentation"), NewObject<UAcWorldStreamer>()->IsWorldPresentationDomain());
	TestTrue(TEXT("CharacterPresentation is world presentation"),
		NewObject<UAcCharacterPresentationDomain>()->IsWorldPresentationDomain());
	TestTrue(TEXT("BiomeDressing is world presentation"),
		NewObject<UAcBiomeDressingDomain>()->IsWorldPresentationDomain());
	TestTrue(TEXT("WaterDomain is world presentation"), NewObject<UAcWaterDomain>()->IsWorldPresentationDomain());
	TestTrue(TEXT("WeatherDomain is world presentation"), NewObject<UAcWeatherDomain>()->IsWorldPresentationDomain());
	TestTrue(TEXT("LightingController is world presentation"),
		NewObject<UAcLightingController>()->IsWorldPresentationDomain());
	TestTrue(TEXT("SurfaceResponse is world presentation"),
		NewObject<UAcSurfaceResponseDomain>()->IsWorldPresentationDomain());
	TestTrue(TEXT("PaperDollPortrait is world presentation"),
		NewObject<UAcPaperDollPortraitDomain>()->IsWorldPresentationDomain());

	// Sim, network, semantic UI, Decal input, and teleport-ack domains keep running.
	TestFalse(TEXT("LobbyDomain stays active"), NewObject<UAcLobbyDomain>()->IsWorldPresentationDomain());
	TestFalse(TEXT("PresentationFrame stays active"),
		NewObject<UAcPresentationFrameDomain>()->IsWorldPresentationDomain());
	TestFalse(TEXT("UiModel stays active"), NewObject<UAcUiModel>()->IsWorldPresentationDomain());
	TestFalse(TEXT("ChatDomain stays active"), NewObject<UAcChatDomain>()->IsWorldPresentationDomain());
	TestFalse(TEXT("LinkStatusDomain stays active"), NewObject<UAcLinkStatusDomain>()->IsWorldPresentationDomain());
	TestFalse(TEXT("OverlayComposite stays active"), NewObject<UAcOverlayComposite>()->IsWorldPresentationDomain());
	TestFalse(TEXT("TeleportGate stays active"), NewObject<UAcTeleportGate>()->IsWorldPresentationDomain());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldHibernationDungeonTest,
	"Mattekar.StatusOnly.DungeonDressingResumes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #10224: after the status-only mode every generated dungeon room stayed native until the game restarted.
bool FAcWorldHibernationDungeonTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport(UGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* const Subsystem = Viewport.World ? Viewport.World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcWorldStreamer* const Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!TestTrue(TEXT("the world streams"), Streamer && Streamer->DungeonDressing))
	{
		return false;
	}
	constexpr uint32 Room = (FAcDungeonTestLandblock::Word << 16) | 0x100;
	FAcDungeonTestLandblock Landblock(*Streamer, *Streamer->DungeonDressing);
	TestTrue(TEXT("the landblock is dressed"), Landblock.SelectExport({{0x100, 0x00010000}}) && Landblock.Generate());
	TestEqual(TEXT("by its room"), Landblock.Shape(Room), 0x00010000u);

	Subsystem->SetWorldPresentationHibernated(true);
	TestFalse(TEXT("the mode lets the dressing go"), Landblock.Service->HasFit(Room));
	Subsystem->SetWorldPresentationHibernated(false);
	TestTrue(TEXT("back in the world, the landblock is dressed again"), Landblock.Generate());
	TestEqual(TEXT("by the same room"), Landblock.Shape(Room), 0x00010000u);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
