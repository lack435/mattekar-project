#include "Util/AcPlacePipelines.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcRegionalScenery.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "PipelineStateCache.h"

/** Stands in for the first view's materials, which a run that never draws does not load. */
struct FAcFirstViewLoadsTestAccess
{
	static uint32& Loads(UAcRegionalScenerySubsystem& Scenery) { return Scenery.FirstViewLoads; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFirstViewLoadsHoldSceneTest,
	"Mattekar.UI.PreWorld.CharacterScene.FirstViewLoadsHoldIt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFirstViewLoadsHoldSceneTest::RunTest(const FString&)
{
	if (PipelineStateCache::NumActivePrecacheRequests() != 0)
	{
		AddInfo(TEXT("Skipped: this editor compiles pipelines of its own just now."));
		return true;
	}
	// A game world starts the real loads, which would count into the ones set here.
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false);
	if (UAcRegionalScenerySubsystem* Scenery = World->GetSubsystem<UAcRegionalScenerySubsystem>();
		TestNotNull(TEXT("the first view's materials have an owner"), Scenery))
	{
		uint32& Loads = FAcFirstViewLoadsTestAccess::Loads(*Scenery);
		Loads = 2;
		TestEqual(TEXT("a scene waits for materials that still load (#9716)"), AcUtil::BoostScenePipelines(*World, false).Shown, 2u);
		TestEqual(TEXT("portal space does not"), AcUtil::BoostWorldPipelines(*World), 0u);
		Loads = 0;
		TestEqual(TEXT("nothing left to wait for"), AcUtil::BoostScenePipelines(*World, false).Shown, 0u);
	}
	World->DestroyWorld(false);
	return true;
}

#endif
