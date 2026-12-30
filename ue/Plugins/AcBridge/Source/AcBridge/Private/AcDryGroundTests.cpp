#if WITH_DEV_AUTOMATION_TESTS

#include "AcDryGround.h"
#include "AcQuietVolcanicGround.h"
#include "AcRegionalScenery.h"
#include "AcWorldStreamerTerrainMeshRep.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PSOPrecache.h"
#include "PipelineStateCache.h"
#include "StaticMeshResources.h"

/** A console variable's value for the length of a test. */
class FDryGroundTestVariable final
{
public:
	FDryGroundTestVariable(const TCHAR* Name, int32 Value) : Variable(IConsoleManager::Get().FindConsoleVariable(Name))
	{
		if (Variable)
		{
			Before = Variable->GetInt();
			bByConsole = (Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
			Variable->Set(Value, ECVF_SetByConsole);
		}
	}
	~FDryGroundTestVariable()
	{
		if (Variable && bByConsole)
		{
			Variable->Set(Before, ECVF_SetByConsole);
		}
		else if (Variable)
		{
			Variable->Unset(ECVF_SetByConsole);
		}
	}

private:
	IConsoleVariable* Variable = nullptr;
	int32 Before = 0;
	bool bByConsole = false;
};

// #10274: both switches on for the test channel only, and a switch set by hand stays as it is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDryGroundChannelTest, "Mattekar.World.DryGroundOnForTestOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDryGroundChannelTest::RunTest(const FString&)
{
	for (const TCHAR* Name : {TEXT("ac.Terrain.DryGround"), TEXT("ac.Terrain.DryGroundFill")})
	{
		if ((IConsoleManager::Get().FindConsoleVariable(Name)->GetFlags() & ECVF_SetByMask) != ECVF_SetByConstructor)
		{
			// Set in this run, by an ini, the command line or the console: no default to test, and nothing to disturb.
			AddInfo(FString::Printf(TEXT("%s is set by hand: the channel's default is skipped"), Name));
			return true;
		}
	}
	// Both were as registered, so this puts them back.
	const auto Unset = []()
	{
		for (const TCHAR* Name : {TEXT("ac.Terrain.DryGround"), TEXT("ac.Terrain.DryGroundFill")})
		{
			IConsoleManager::Get().FindConsoleVariable(Name)->Unset(ECVF_SetByProjectSetting);
		}
	};
	ON_SCOPE_EXIT { Unset(); };
	for (const TCHAR* Channel : {TEXT("beta"), TEXT("stable"), TEXT("")})
	{
		FAcDryGround::ApplyChannelDefaults(Channel);
		TestFalse(FString::Printf(TEXT("off on '%s'"), Channel), FAcDryGround::IsEnabled() || FAcDryGround::IsFillEnabled());
	}
	FAcDryGround::ApplyChannelDefaults(TEXT("test"));
	TestTrue(TEXT("on for test, the fill too"), FAcDryGround::IsEnabled() && FAcDryGround::IsFillEnabled());
	{
		const FDryGroundTestVariable Off(TEXT("ac.Terrain.DryGround"), 0);
		TestFalse(TEXT("turned off by hand later"), FAcDryGround::IsEnabled() || FAcDryGround::IsFillEnabled());
	}
	Unset();
	const FDryGroundTestVariable Off(TEXT("ac.Terrain.DryGround"), 0);
	FAcDryGround::ApplyChannelDefaults(TEXT("test"));
	TestFalse(TEXT("turned off by hand before"), FAcDryGround::IsEnabled() || FAcDryGround::IsFillEnabled());
	return true;
}

static UStaticMesh* BuildDryGroundTestBlock(const UObject& Owner, FString& OutError)
{
	const TArray<FVector> Positions{FVector::ZeroVector, FVector(2400.0, 0.0, 0.0), FVector(0.0, -2400.0, 0.0), FVector(2400.0, -2400.0, 0.0)};
	const TArray<FVector2D> Uvs{FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(0.0, 1.0), FVector2D(1.0, 1.0)};
	TArray<FVector> Normals;
	Normals.Init(FVector::UpVector, Positions.Num());
	TArray<FLinearColor> Colors;
	Colors.Init(FLinearColor::White, Positions.Num());
	UStaticMesh* Mesh = AcTerrainMeshRep::BuildTerrainStaticMesh(&Owner, Positions, Normals, Uvs, Colors, {0, 1, 2, 2, 1, 3}, 0.0f, OutError, nullptr, 0.0f);
	if (Mesh)
	{
		FAcDryGround::MoveToDrawnSlot(*Mesh);
	}
	return Mesh;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDryGroundTest, "Mattekar.World.DryGround",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDryGroundTest::RunTest(const FString&)
{
	const FString Shared = TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/");
	const auto DryOf = [&Shared](const TCHAR* Name)
	{
		return FAcDryGround::FindVariantPath(FSoftObjectPath(FString::Printf(TEXT("%s%s.%s"), *Shared, Name, Name))).GetAssetName();
	};
	TestEqual(TEXT("the common ground's dry version"), DryOf(TEXT("MI_AcSurfaceTerrain_Common_High")), FString(TEXT("MI_AcSurfaceTerrain_Common_Dry_High")));
	TestEqual(TEXT("the full ground's"), DryOf(TEXT("MI_AcSurfaceTerrain_High")), FString(TEXT("MI_AcSurfaceTerrain_Dry_High")));
	TestTrue(TEXT("the quiet ground has none"), DryOf(TEXT("MI_AcSurfaceTerrain_Quiet_High")).IsEmpty());
	TestTrue(TEXT("a dry ground has none"), DryOf(TEXT("MI_AcSurfaceTerrain_Common_Dry_High")).IsEmpty());
	TestTrue(TEXT("shallow water is water"), FAcDryGround::HasWaterType({0, 18}));
	TestFalse(TEXT("sand, mud and snow are not"), FAcDryGround::HasWaterType({2, 15, 21, 23, 31}));

	// Every pipeline counts as ready at once.
	const FDryGroundTestVariable Ready(TEXT("r.PSOPrecache.ProxyCreationStrategy"), static_cast<int32>(EPSOPrecacheProxyCreationStrategy::AlwaysCreate));
	const FDryGroundTestVariable Dry(TEXT("ac.Terrain.DryGround"), 1);
	const FDryGroundTestVariable Fill(TEXT("ac.Terrain.DryGroundFill"), 0);
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	UAcRegionalScenerySubsystem* Scenery = World->GetSubsystem<UAcRegionalScenerySubsystem>();
	UMaterialInterface* Common = LoadObject<UMaterialInterface>(nullptr, *(Shared + TEXT("MI_AcSurfaceTerrain_Common_High")));
	if (!TestNotNull(TEXT("the regions"), Scenery) || !TestNotNull(TEXT("the common ground"), Common))
	{
		return false;
	}
	FAcDryGround& Grounds = Scenery->GetDryGround();
	const auto AddBlock = [this, World, Common, &Grounds](uint32 Landblock, bool bWet)
	{
		FString Error;
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector(Landblock * 2400.0, 0.0, 0.0), FRotator::ZeroRotator);
		UStaticMeshComponent* Surface = Actor->GetStaticMeshComponent();
		Surface->SetMobility(EComponentMobility::Movable);
		Surface->SetStaticMesh(BuildDryGroundTestBlock(*World, Error));
		TestTrue(*FString::Printf(TEXT("the block builds %s"), *Error), Surface->GetStaticMesh() != nullptr);
		Grounds.Register(*Surface, bWet);
		AcQuietVolcanicGround::SetMaterial(*Surface, *UMaterialInstanceDynamic::Create(Common, Actor));
		return Surface;
	};
	const auto Wears = [this](const TCHAR* What, const UStaticMeshComponent* Surface, const TCHAR* Drawn)
	{
		const auto ParentOf = [Surface](int32 Slot)
		{
			const UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Surface->GetMaterial(Slot));
			return GetNameSafe(Material ? Material->Parent.Get() : nullptr);
		};
		TestEqual(What, ParentOf(FAcDryGround::DrawnSlot), FString(Drawn));
		TestEqual(TEXT("regions, water and quality know it by its own ground"), ParentOf(0), FString(TEXT("MI_AcSurfaceTerrain_Common_High")));
	};
	const TCHAR* const Wet = TEXT("MI_AcSurfaceTerrain_Common_High");
	const TCHAR* const DryName = TEXT("MI_AcSurfaceTerrain_Common_Dry_High");

	UStaticMeshComponent* Inland = AddBlock(1, false);
	TestFalse(TEXT("nothing draws with the slot regions know"), FAcDryGround::DrawsSlot(*Inland, 0));
	Wears(TEXT("a dry block in a dry window"), Inland, DryName);
	AcQuietVolcanicGround::Write(*Inland, [](UMaterialInstanceDynamic& Material)
	{
		Material.SetScalarParameterValue(TEXT("SurfaceResponseStrength"), 0.25f);
	});
	float Strength = 0.0f;
	Inland->GetMaterial(FAcDryGround::DrawnSlot)->GetScalarParameterValue(FMaterialParameterInfo(TEXT("SurfaceResponseStrength")), Strength);
	TestEqual(TEXT("a live parameter reaches what is drawn"), Strength, 0.25f);

	// The shore comes into the window.
	Grounds.NeedWater.Add(FSoftObjectPath(Common));
	UStaticMeshComponent* Shore = AddBlock(2, true);
	Wears(TEXT("a block with water"), Shore, Wet);
	FAcDryGround::FGround& Ground = Grounds.FindGround(*Common, *Shore);
	Ground.Water.bReady = false;
	TestTrue(TEXT("it waits for its own ground: the dry one would show a dark band along the shore"),
		Ground.Dry.bReady && &Grounds.ChooseVersion({true}, Ground, *Shore) == &Ground.Water);
	Ground.Water.bReady = true;
	Grounds.Update(FVector::ZeroVector, 1.0);
	Wears(TEXT("the dry block keeps what it wears"), Inland, DryName);

	// A window that needs the water version from the start wears it everywhere, until the background step.
	Grounds.Grounds.Reset();
	UStaticMeshComponent* Near = AddBlock(3, false);
	UStaticMeshComponent* Far = AddBlock(4, false);
	Wears(TEXT("a dry block beside water"), Near, Wet);
	Grounds.Update(FVector::ZeroVector, 2.0);
	Wears(TEXT("it stays so without the background step"), Near, Wet);
	// The background step waits until nothing compiles, and the tests before this one may have left something that does.
	const double WaitEnd = FPlatformTime::Seconds() + 60.0;
	while (PipelineStateCache::NumActivePrecacheRequests() > 0 && FPlatformTime::Seconds() < WaitEnd)
	{
		FPlatformProcess::Sleep(0.01f);
	}
	TestEqual(TEXT("nothing else compiles"), PipelineStateCache::NumActivePrecacheRequests(), 0u);
	const FDryGroundTestVariable NowFill(TEXT("ac.Terrain.DryGroundFill"), 1);
	for (double Seconds = 3.0; Seconds < 4.0 && Cast<UMaterialInstanceDynamic>(Far->GetMaterial(FAcDryGround::DrawnSlot))->Parent == Common; Seconds += 0.2)
	{
		Grounds.Update(FVector::ZeroVector, Seconds);
	}
	Wears(TEXT("the background step takes the farthest first"), Far, DryName);
	Wears(TEXT("then the nearer"), Near, Wet);
	Grounds.Update(FVector::ZeroVector, 5.0);
	Wears(TEXT("in the end the nearest"), Near, DryName);
	Wears(TEXT("never one with water"), Shore, Wet);
	return true;
}

#endif
