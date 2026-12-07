#if WITH_DEV_AUTOMATION_TESTS

#include "AcEffectsDomain.h"
#include "AcOriginalViewScene.h"
#include "AcParticlePrograms.h"
#include "AcParticleTestWorld.h"
#include "AcStaticParticles.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewSkyParticleRootsTest,
	"Mattekar.OriginalView.Sky.NativeParticleRoots", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewSkyParticleRootsTest::RunTest(const FString&)
{
	constexpr uint32 ScriptedSetup = 0x02000714;
	constexpr uint32 SilentSetup = 0x02000BA6;
	FAcParticleProgramLibrary Programs;
	Programs.Setups.Add(ScriptedSetup).DefaultScript = 0x330007DB;
	Programs.Setups.Add(SilentSetup);

	const auto Row = [](uint32 GfxId, uint32 Properties, float Heading = 0.0f, float Arc = 0.0f)
	{
		AcCore::FRegionSkyRow Sampled;
		Sampled.GfxId = GfxId;
		Sampled.Properties = Properties;
		Sampled.Heading = Heading;
		Sampled.Arc = Arc;
		return Sampled;
	};
	std::vector<AcCore::FRegionSkyRow> Rows{
		Row(0x010015EE, 0),           // a GfxObj body: drawn as a mesh, no script
		Row(ScriptedSetup, 0, 90.0f, 30.0f),
		Row(ScriptedSetup, 4),        // the weather bit
		Row(ScriptedSetup, 1),        // bit 0
		Row(0, 0),                    // out of its window
		Row(SilentSetup, 0),          // a Setup without a default script
		Row(0x02000999, 0),           // a Setup the program catalog does not carry
		Row(ScriptedSetup, 13),       // viewer-relative weather, after landscape
		Row(ScriptedSetup, 13),       // a fully transparent row keeps its program
	};
	Rows[7].Transparency = 25.0f;
	Rows[8].Transparency = 100.0f;
	const FVector BlockOrigin(-8480.0, 9900.0, 0.0);
	const FVector Camera(-8200.0, 10300.0, 9400.0);
	TArray<FAcSkyParticleRoot> Roots;
	AcOriginalView::SelectSkyParticleRoots(Rows, Programs, BlockOrigin, Camera, true, Roots);
	if (!TestEqual(TEXT("both passes admit in-window scripted roots when weather is enabled"), Roots.Num(), 5))
	{
		return false;
	}
	TestEqual(TEXT("the root keeps its row slot"), Roots[0].Slot, 1u);
	TestEqual(TEXT("the root runs that row's Setup"), Roots[0].SetupId, ScriptedSetup);
	TestTrue(TEXT("the root stands at the camera block's origin"), Roots[0].Transform.GetLocation().Equals(BlockOrigin));
	TestTrue(TEXT("the root turns by the row's heading and arc"),
		Roots[0].Transform.GetRotation().Equals(FRotator(-30.0, 90.0, 0.0).Quaternion(), 1.0e-4));
	TestFalse(TEXT("the ordinary sky remains before landscape"), Roots[0].bAfterLandscape);
	TestTrue(TEXT("weather without bit8 follows viewer XY at minus120 metres"),
		Roots[1].Transform.GetLocation().Equals(FVector(Camera.X, Camera.Y, -12000.0)));
	TestTrue(TEXT("bit0 puts a non-weather root after landscape"), Roots[2].bAfterLandscape);
	TestEqual(TEXT("the weather root keeps its sampled slot order"), Roots[3].Slot, 7u);
	TestTrue(TEXT("bit8 retains the viewer height"), Roots[3].Transform.GetLocation().Equals(Camera));
	TestTrue(TEXT("weather bit0 selects the second pass"), Roots[3].bAfterLandscape);
	TestEqual(TEXT("sampled translucency controls card opacity"), Roots[3].Opacity, 0.75f);
	TestEqual(TEXT("a hidden row retains a running root with no visible cards"), Roots[4].Opacity, 0.0f);
	AcOriginalView::SelectSkyParticleRoots(Rows, Programs, BlockOrigin, Camera, false, Roots);
	TestEqual(TEXT("disabling weather retires only weather roots"), Roots.Num(), 2);
	TestEqual(TEXT("the ordinary sky survives the weather toggle"), Roots[0].Slot, 1u);
	TestEqual(TEXT("non-weather after-cell ownership survives too"), Roots[1].Slot, 3u);

	TArray<FAcSkyParticleRoot> Previous = Roots;
	AcOriginalView::SelectSkyParticleRoots({Row(0, 0), Row(0, 0)}, Programs, BlockOrigin, Camera, true, Previous);
	TestEqual(TEXT("a row leaving its window leaves no root"), Previous.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewSkyRootReuseTest,
	"Mattekar.OriginalView.Sky.RootReuse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewSkyRootReuseTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UWorld* World = Fixture.GetWorld();
	if (!TestNotNull(TEXT("sky root world"), World))
	{
		return false;
	}
	UAcEffectsDomain* Effects = NewObject<UAcEffectsDomain>();
	AActor* Actor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("retained sky actor"), Actor))
	{
		return false;
	}
	USceneComponent* Frame = NewObject<USceneComponent>(Actor);
	Frame->SetMobility(EComponentMobility::Movable);
	Actor->SetRootComponent(Frame);
	Frame->RegisterComponent();
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
	Program->SetupAttachment(Frame);
	Program->RegisterComponent();
	constexpr uint32 Slot = 7;
	constexpr uint32 Setup = 0x02000589;
	Effects->SkyParticleOwners.Add(Slot, {Actor, Program, Setup});
	FAcSkyParticleRoot Root{Slot, Setup, FTransform(FRotator(0, 45, 0), FVector(100, 200, 300)), true, 0.25f};
	Effects->SetOriginalViewSkyRoots(*World, MakeArrayView(&Root, 1));
	const UAcEffectsDomain::FSkyParticleOwner& Owner = Effects->SkyParticleOwners.FindChecked(Slot);
	TestTrue(TEXT("retained actor follows the current viewer frame"), Actor->GetActorTransform().Equals(Root.Transform));
	TestTrue(TEXT("retained owner takes the current pass"), Owner.bAfterLandscape);
	TestEqual(TEXT("retained owner takes the current opacity"), Owner.Opacity, 0.25f);
	TestTrue(TEXT("the program is not restarted"), Owner.Program.Get() == Program);
	Root.Transform.SetLocation(FVector(400, 500, 600));
	Root.bAfterLandscape = false;
	Root.Opacity = 0.0f;
	Effects->SetOriginalViewSkyRoots(*World, MakeArrayView(&Root, 1));
	TestTrue(TEXT("another frame moves the same actor"), Actor->GetActorTransform().Equals(Root.Transform));
	TestFalse(TEXT("another frame changes the same owner's pass"), Owner.bAfterLandscape);
	TestEqual(TEXT("a hidden row updates without retiring its program"), Owner.Opacity, 0.0f);
	TestTrue(TEXT("the hidden root retains its program"), Owner.Program.Get() == Program);
	Effects->SetOriginalViewSkyRoots(*World, {});
	TestEqual(TEXT("leaving the window retires the root"), Effects->SkyParticleOwners.Num(), 0);
	return true;
}

#endif
