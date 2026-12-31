#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcExteriorLightSchedule.h"
#include "AcHoltburgDetailMesh.h"
#include "AcPrimitiveDataSlots.h"
#include "AcWinterFestiveDomain.h"
#include "UObject/Package.h"
#include "Util/AcConsoleVariableOverride.h"
#include "Util/AcWinterWindows.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterFestiveLifecycleTest,
	"Mattekar.Seasons.Festive.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterFestiveLifecycleTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWinterFestiveDomain* Domain = NewObject<UAcWinterFestiveDomain>();
	TArray<FString> Errors;
	const FString Data = TEXT(R"({"schema":"mattekar.seasons.festive.v1","placements":[
		{"landblock":"0x1234","model":"0x02000706","at":[12,34]},
		{"landblock":"0xFFFFF","model":"0x02000706","at":[12,34]},
		{"landblock":"0x2345","model":"0x0200033A","at":[23,45,67]}]})");
	if (!TestTrue(TEXT("parse fixture"), AcWinterFestive::Parse(Data, Domain->Placements, Errors)) ||
		!TestEqual(TEXT("bad block skipped"), Domain->Placements.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("only the bad block reported"), Errors.Num(), 1);
	TestFalse(TEXT("ground placement"), Domain->Placements[0].bHasZ);
	TestTrue(TEXT("absolute height"), Domain->Placements[1].bHasZ);
	Domain->Standing.SetNum(2);
	uint32 Loaded = 0x1234;
	int32 Attempts = 0;
	auto Tick = [&]()
	{
		Domain->Reconcile([&](uint32 Block) { return Block == Loaded; },
			[&](const AcWinterFestive::FPlacement&) -> AActor*
			{
				// The first mesh request is pending until the next frame.
				return ++Attempts == 1 ? nullptr : World->SpawnActor<AActor>();
			});
	};
	Tick();
	TestFalse(TEXT("pending"), Domain->Standing[0].IsValid());
	Tick();
	TWeakObjectPtr<AActor> First = Domain->Standing[0];
	TestTrue(TEXT("stands on retry"), First.IsValid());
	Tick();
	TestEqual(TEXT("no duplicate or unloaded spawn"), Attempts, 2);
	Loaded = 0x2345;
	Tick();
	TestFalse(TEXT("old block actor destroyed"), First.IsValid());
	TWeakObjectPtr<AActor> Second = Domain->Standing[1];
	TestTrue(TEXT("new block stands"), Second.IsValid());
	Domain->TickPlacements(EAcSeason::Default, 0.0f, false);
	TestFalse(TEXT("Winter Off destroys resident prop"), Second.IsValid());
	Tick();
	Second = Domain->Standing[1];
	TestTrue(TEXT("stands again"), Second.IsValid());
	Domain->OnBridgeLost();
	TestFalse(TEXT("disconnect destroys prop"), Second.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterFestiveHostPartTest,
	"Mattekar.Seasons.Festive.HostPart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterFestiveHostPartTest::RunTest(const FString&)
{
	// #9531: the editor numbers unnamed components up from 0, a packaged game down from about 2147483646, and a
	// remaster's parts do not always come up in one order. The same part must bind each time.
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Art = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/SM_iron.SM_iron"));
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	if (!TestNotNull(TEXT("stand-in part art"), Art))
	{
		return false;
	}
	enum class EPart : uint8 { Shell, Detail, Asset, Named };
	auto Check = [&](const TCHAR* What, int32 FirstNumber, int32 Step, TConstArrayView<EPart> Order)
	{
		AActor* Host = World->SpawnActor<AActor>();
		TMap<EPart, UStaticMeshComponent*> Parts;
		int32 Number = FirstNumber;
		for (const EPart Kind : Order)
		{
			const FName Name = Kind == EPart::Named ? FName(TEXT("HoltburgWell"))
				: FName(TEXT("StaticMeshComponent"), NAME_EXTERNAL_TO_INTERNAL(Number));
			Number += Step;
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Host, Name);
			Parts.Add(Kind, Component);
			if (Kind == EPart::Shell)
			{
				Host->SetRootComponent(Component);
			}
			// The shell and its detail copy draw meshes built at run time, which have generated names of their own.
			Component->SetStaticMesh(Kind == EPart::Asset ? Art : NewObject<UStaticMesh>(Host));
			if (Kind == EPart::Detail)
			{
				Component->ComponentTags.Add(AcHoltburgDetailMesh::DetailTag);
			}
		}
		auto Find = [Host](FName Part) { return UAcWinterFestiveDomain::FindHostPart(*Host, Part); };
		TestTrue(FString::Printf(TEXT("%s: the shell"), What), Find(TEXT("Shell")) == Parts[EPart::Shell]);
		TestTrue(FString::Printf(TEXT("%s: the detail copy"), What), Find(TEXT("HoltburgBuildingDetail")) == Parts[EPart::Detail]);
		TestTrue(FString::Printf(TEXT("%s: a mesh asset"), What), Find(TEXT("SM_iron")) == Parts[EPart::Asset]);
		TestTrue(FString::Printf(TEXT("%s: a named component"), What), Find(TEXT("HoltburgWell")) == Parts[EPart::Named]);
		TestNull(FString::Printf(TEXT("%s: a part the host has not got"), What), Find(TEXT("SM_SmithExterior")));
		Host->Destroy();
	};
	const EPart Usual[] = {EPart::Shell, EPart::Detail, EPart::Asset, EPart::Named};
	const EPart Late[] = {EPart::Asset, EPart::Named, EPart::Shell, EPart::Detail};
	Check(TEXT("editor names"), 0, 1, Usual);
	Check(TEXT("packaged names"), 2147483646, -1, Usual);
	Check(TEXT("another order"), 0, 1, Late);

	TArray<FString> Errors;
	TArray<AcWinterFestive::FPlacement> Rows;
	AcWinterFestive::Parse(TEXT(R"({"schema":"mattekar.seasons.festive.v1","placements":[
		{"landblock":"0xA9B4","host":{"model":"0x01000C17","at":[90,157,66],"part":"StaticMeshComponent_1"},
		 "mount":[0,0,1],"meshes":["/Game/StandIn/SM_Lantern"]},
		{"landblock":"0xA9B4","host":{"model":"0x01000C17","at":[90,157,66],"part":"StaticMeshComponent0"},
		 "mount":[0,0,1],"meshes":["/Game/StandIn/SM_Lantern"]}]})"), Rows, Errors);
	TestEqual(TEXT("a generated part name is refused"), Errors.Num(), 1);
	TestEqual(TEXT("a mesh actor's own component name is kept"), Rows.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterFestiveHostedTest,
	"Mattekar.Seasons.Festive.Hosted",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterFestiveHostedTest::RunTest(const FString&)
{
	// #7982: a hosted row dresses a live retail placement in place. The host here is a stand-in actor with a
	// remastered part; the piece a stand-in mesh and light (the shipped rows wait for the festive art).
	TArray<FString> Errors;
	TArray<AcWinterFestive::FPlacement> Rows;
	const FString Data = TEXT(R"({"schema":"mattekar.seasons.festive.v1","placements":[
		{"landblock":"0xA9B4","host":{"model":"0x02000180","at":[90.119,157.801,66],"part":"Part"},
		 "mount":[1,2,3],"heading_deg":90,"scale":0.5,"meshes":["/Game/StandIn/SM_Lantern.SM_Lantern"],
		 "light":{"intensity_cd":4,"radius_m":1.75,"at":[0,0,0.2]}},
		{"landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66]},"meshes":["/Game/StandIn/SM_Lantern"]},
		{"landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66]},"mount":[0,0,1],"model":"0x0200010B"},
		{"landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66],"within_m":20},"mount":[0,0,1],
		 "meshes":["/Game/StandIn/SM_Lantern"]},
		{"landblock":"0xA9B4","at":[90,157],"meshes":["/Game/StandIn/SM_Lantern"]},
		{"landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66]},"mount":[0,0,1],
		 "meshes":["/Game/StandIn/SM_Lantern"],"light":{"intensity_cd":4,"radius_m":30}},
		{"landblock":"0xA9B4","host":"0x02000180","at":[90,157],"model":"0x0200010B","meshes":["/Game/StandIn/SM_Lantern"]},
		{"landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66]},"mount":[0,0,1],
		 "meshes":["/Game/StandIn/SM_Lantern"]}]})");
	TestTrue(TEXT("parse"), AcWinterFestive::Parse(Data, Rows, Errors));
	if (!TestEqual(TEXT("only the whole hosted row stands"), Rows.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("no mount, a retail model, too far a match, a free piece without a model, a street-lamp reach, ")
		TEXT("a malformed host that would stand free, no part"), Errors.Num(), 7);
	const AcWinterFestive::FPlacement& Row = Rows[0];
	TestTrue(TEXT("hosted"), Row.bHosted);
	TestEqual(TEXT("host model"), Row.Host.ModelId, 0x02000180u);
	TestEqual(TEXT("host part"), Row.Host.Part, FName(TEXT("Part")));
	TestTrue(TEXT("light"), Row.Light.bPresent && Row.Light.IntensityCd == 4.0f);

	const TArray<FVector> Candidates = {FVector(40.0, 40.0, 60.0), FVector(90.5, 157.5, 66.0), FVector(90.2, 157.9, 66.0)};
	TestEqual(TEXT("the nearest placement binds"), AcWinterFestive::MatchHost(Row, Candidates), 2);
	TestEqual(TEXT("nothing near binds nothing"), AcWinterFestive::MatchHost(Row, MakeArrayView(Candidates.GetData(), 1)),
		static_cast<int32>(INDEX_NONE));
	const FTransform Mount = AcWinterFestive::MountTransform(Row);
	TestTrue(TEXT("mount in the streamer frame"), Mount.GetLocation().Equals(FVector(100.0, -200.0, 300.0), 0.01));
	TestTrue(TEXT("piece scale"), Mount.GetScale3D().Equals(FVector(0.5), 0.001));

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWinterFestiveDomain* Domain = NewObject<UAcWinterFestiveDomain>();
	Domain->Placements = Rows;
	Domain->Standing.SetNum(1);
	Domain->Anchors.SetNum(1);

	AActor* Host = World->SpawnActor<AActor>();
	USceneComponent* HostRoot = NewObject<USceneComponent>(Host);
	Host->SetRootComponent(HostRoot);
	HostRoot->RegisterComponent();
	// The remastered part: a mesh of the project's own art (a Holtburg fixture stands in for the host's part).
	UStaticMesh* PartArt = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/SM_iron.SM_iron"));
	if (!PartArt)
	{
		AddError(TEXT("the stand-in host mesh SM_iron is missing"));
		return false;
	}
	{
		UStaticMesh* Empty = NewObject<UStaticMesh>(CreatePackage(TEXT("/Game/StandIn/SM_FestiveEmptyHost")),
			TEXT("SM_FestiveEmptyHost"), RF_Transient);
		AActor* EmptyHost = World->SpawnActor<AActor>();
		UStaticMeshComponent* EmptyPart = NewObject<UStaticMeshComponent>(EmptyHost, TEXT("Part"));
		EmptyPart->SetStaticMesh(Empty);
		EmptyHost->SetRootComponent(EmptyPart);
		EmptyPart->RegisterComponent();
		TestFalse(TEXT("a project mesh without render data is no host"), UAcWinterFestiveDomain::IsAnchorShown(*EmptyPart));
		EmptyHost->Destroy();
	}
	auto MakePart = [&](AActor& Owner, USceneComponent& Root)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(&Owner, TEXT("Part"));
		Mesh->SetStaticMesh(PartArt);
		Mesh->SetupAttachment(&Root);
		Mesh->RegisterComponent();
		return Mesh;
	};
	UStaticMeshComponent* Part = MakePart(*Host, *HostRoot);
	TWeakObjectPtr<AActor> HostWeak = Host;
	TestTrue(TEXT("a mesh part of the project's art is a host"), UAcWinterFestiveDomain::IsAnchorShown(*Part));
	TestFalse(TEXT("a bare pivot is no host"), UAcWinterFestiveDomain::IsAnchorShown(*HostRoot));

	// #8443: hosted pieces take the prop ambient channel set so ac.RemasteredPropWorldAmbientScale scales them,
	// while keeping channel 0 so festive point lights still light their fittings and host walls.
	{
		Domain->Subsystem = NewObject<UAcBridgeSubsystem>(World);
		ON_SCOPE_EXIT { Domain->Subsystem = nullptr; };
		AcWinterFestive::FPlacement SpawnRow = Row;
		SpawnRow.Meshes = {TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/SM_iron.SM_iron")};
		AActor* Spawned = Domain->SpawnHosted(SpawnRow, *Part);
		if (TestNotNull(TEXT("SpawnHosted builds a hosted piece"), Spawned))
		{
			ON_SCOPE_EXIT { Spawned->Destroy(); };
			const UStaticMeshComponent* SpawnedMesh = Spawned->FindComponentByClass<UStaticMeshComponent>();
			const UPointLightComponent* SpawnedLight = Spawned->FindComponentByClass<UPointLightComponent>();
			if (TestNotNull(TEXT("hosted piece has a mesh"), SpawnedMesh))
			{
				TestTrue(TEXT("hosted piece takes the props' ambient"),
					AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(SpawnedMesh->LightingChannels)) ==
					AcDungeonAmbientChannels::EReceiver::Prop);
				TestTrue(TEXT("hosted piece stays on channel 0 for normal lights"),
					SpawnedMesh->LightingChannels.bChannel0 != 0);
			}
			if (TestNotNull(TEXT("hosted piece spawns its point light"), SpawnedLight))
			{
				TestTrue(TEXT("festive point light stays on channel 0 for fittings and host walls"),
					SpawnedLight->LightingChannels.bChannel0 != 0);
			}
		}
	}

	// A part that draws nothing real is no host: no mesh, or the mirror's engine cube for a missing model.
	UStaticMeshComponent* Placeholder = NewObject<UStaticMeshComponent>(Host, TEXT("Placeholder"));
	Placeholder->SetupAttachment(HostRoot);
	Placeholder->RegisterComponent();
	TestFalse(TEXT("an empty mesh part is no host"), UAcWinterFestiveDomain::IsAnchorShown(*Placeholder));
	Placeholder->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	TestFalse(TEXT("a placeholder cube is no host"), UAcWinterFestiveDomain::IsAnchorShown(*Placeholder));

	FAcConsoleVariableOverride FlickerOff;
	FAcConsoleVariableOverride ScheduleOff;
	ON_SCOPE_EXIT
	{
		FlickerOff.Restore();
		ScheduleOff.Restore();
	};
	FlickerOff.Apply(TEXT("ac.LightFlicker"), TEXT("0"));
	ScheduleOff.Apply(TEXT("ac.ExteriorLightsByNight"), TEXT("0"));

	bool bWanted = true;
	int32 Spawns = 0;
	auto Tick = [&](float Weight, EAcSeason Active = EAcSeason::Winter, bool bAllowDefault = true)
	{
		Domain->ReconcileHosted(Active, Weight, bAllowDefault, [&](uint32) { return bWanted; },
			[&](const AcWinterFestive::FPlacement&) -> USceneComponent*
			{
				return HostWeak.IsValid() ? static_cast<USceneComponent*>(Part) : nullptr;
			},
			[&](const AcWinterFestive::FPlacement& Placement, USceneComponent& Anchor) -> AActor*
			{
				++Spawns;
				AActor* Piece = World->SpawnActor<AActor>();
				USceneComponent* Root = NewObject<USceneComponent>(Piece);
				Piece->SetRootComponent(Root);
				Root->RegisterComponent();
				Root->AttachToComponent(&Anchor, FAttachmentTransformRules::KeepRelativeTransform);
				UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Piece, TEXT("Mesh"));
				Mesh->ComponentTags.Add(TEXT("MattekarFestivePiece"));
				Mesh->SetupAttachment(Root);
				Mesh->RegisterComponent();
				UPointLightComponent* Light = NewObject<UPointLightComponent>(Piece, TEXT("Light"));
				Light->ComponentTags.Add(TEXT("MattekarFestivePiece"));
				Light->SetupAttachment(Root);
				Light->RegisterComponent();
				return Piece;
			});
	};
	auto PieceMesh = [&]() -> const UStaticMeshComponent*
	{
		const AActor* Piece = Domain->Standing[0].Get();
		return Piece ? Piece->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	};
	auto PieceLight = [&]() -> const UPointLightComponent*
	{
		const AActor* Piece = Domain->Standing[0].Get();
		return Piece ? Piece->FindComponentByClass<UPointLightComponent>() : nullptr;
	};

	// As the ease starts, a piece waits for its turn among SpawnSpreadTicks ticks (#9433); this one is row 0.
	Domain->SpawnTick = 1;
	for (uint32 Turn = 1; Turn < AcWinterFestive::SpawnSpreadTicks; ++Turn)
	{
		Tick(0.001f);
	}
	TestEqual(TEXT("a piece waits for its turn"), Spawns, 0);
	Tick(0.001f);
	TestEqual(TEXT("and goes up on it"), Spawns, 1);
	// A season that is already under way does not wait.
	Domain->Standing[0]->Destroy();
	Spawns = 0;
	Domain->SpawnTick = 1;
	Tick(0.25f);
	TestEqual(TEXT("the piece stands on its host"), Spawns, 1);
	if (!TestNotNull(TEXT("piece mesh"), PieceMesh()) || !TestNotNull(TEXT("piece light"), PieceLight()))
	{
		return false;
	}
	TestFalse(TEXT("early in the ease the piece is not drawn"), PieceMesh()->IsVisible());
	TestEqual(TEXT("its light follows the weight"), PieceLight()->Intensity, 1.0f);
	TestTrue(TEXT("it hangs on the host's part"), Domain->Standing[0]->GetRootComponent()->GetAttachParent() == Part);
	Tick(1.0f);
	TestTrue(TEXT("full Winter draws the piece"), PieceMesh()->IsVisible());
	TestEqual(TEXT("full light"), PieceLight()->Intensity, 4.0f);
	TestEqual(TEXT("one piece"), Spawns, 1);

	// The remastered part goes away (World Art back to Classic, a failed load): the piece comes down with it.
	TWeakObjectPtr<AActor> First = Domain->Standing[0];
	Part->SetVisibility(false);
	Tick(1.0f);
	TestFalse(TEXT("a hidden host part takes the piece down"), First.IsValid());
	TestEqual(TEXT("and it does not stand again while hidden"), Spawns, 1);
	Part->SetVisibility(true);
	Tick(1.0f);
	TestEqual(TEXT("it stands again with the part"), Spawns, 2);

	// The host unloads: nothing is left floating.
	TWeakObjectPtr<AActor> Second = Domain->Standing[0];
	Host->Destroy();
	Tick(1.0f);
	TestFalse(TEXT("an unloaded host takes the piece down"), Second.IsValid());
	TestEqual(TEXT("no piece without a host"), Spawns, 2);

	// Winter Off and reloads take every piece down.
	Host = World->SpawnActor<AActor>();
	HostRoot = NewObject<USceneComponent>(Host);
	Host->SetRootComponent(HostRoot);
	HostRoot->RegisterComponent();
	Part = MakePart(*Host, *HostRoot);
	HostWeak = Host;
	Tick(1.0f);
	TWeakObjectPtr<AActor> Third = Domain->Standing[0];
	TestTrue(TEXT("a new host takes the piece"), Third.IsValid());
	bWanted = false;
	Tick(0.0f);
	TestFalse(TEXT("Default takes the piece down"), Third.IsValid());
	bWanted = true;
	Tick(1.0f);
	Third = Domain->Standing[0];
	Domain->OnBridgeLost();
	TestFalse(TEXT("disconnect takes the piece down"), Third.IsValid());
	const FString Spring = TEXT(R"({"schema":"mattekar.seasons.festive.v1","placements":[
		{"season":"spring","landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66],"part":"Part"},
		 "mount":[0,0,1],"meshes":["/Game/StandIn/SM_Flowers"]},
		{"season":"spring","landblock":"0xA9B4","model":"0x02000180","at":[90,157]}]})");
	Errors.Reset();
	if (!AcWinterFestive::Parse(Spring, Domain->Placements, Errors) ||
		!TestEqual(TEXT("Spring requires a fitted host"), Domain->Placements.Num(), 1))
	{
		return false;
	}
	Tick(1.0f);
	TestNull(TEXT("no posy in Winter"), PieceMesh());
	Tick(1.0f, EAcSeason::Spring);
	TestNotNull(TEXT("a Spring posy stands"), PieceMesh());
	Tick(0.0f, EAcSeason::Default);
	TestNull(TEXT("leaving Spring removes the posy"), PieceMesh());

	const FString Harvest = TEXT(R"({"schema":"mattekar.seasons.festive.v1","placements":[
		{"season":"autumn","landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66],"part":"Part"},
		 "mount":[0,0,1],"meshes":["/Game/StandIn/SM_Sheaf"]},
		{"season":"autumn","landblock":"0xA9B4","model":"0x02000180","at":[90,157]},
		{"season":"autumn","landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66],"part":"Part"},
		 "mount":[0,0,1],"light":{"intensity_cd":1},"meshes":["/Game/StandIn/SM_Lantern"]}]})");
	Errors.Reset();
	if (!AcWinterFestive::Parse(Harvest, Domain->Placements, Errors) ||
		!TestEqual(TEXT("only the unlit hosted harvest piece is accepted"), Domain->Placements.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("reject both the loose prop and the lamp"), Errors.Num(), 2);
	Tick(0.1f, EAcSeason::Autumn);
	TestTrue(TEXT("the sheaf waits for the ease"), PieceMesh() && !PieceMesh()->IsVisible());
	Tick(1.0f, EAcSeason::Autumn);
	TestTrue(TEXT("the sheaf appears in Autumn"), PieceMesh() && PieceMesh()->IsVisible());
	Tick(1.0f, EAcSeason::Winter);
	TestNull(TEXT("Winter removes the sheaf"), PieceMesh());

	const FString Garland = TEXT(R"({"schema":"mattekar.seasons.festive.v1","placements":[
		{"season":"spring","dissolve":true,"landblock":"0xA9B4",
		 "host":{"model":"0x02000180","at":[90,157,66],"part":"Part"},
		 "mount":[0,0,3],"meshes":["/Game/StandIn/SM_Garland"]}]})");
	Errors.Reset();
	if (!AcWinterFestive::Parse(Garland, Domain->Placements, Errors) ||
		!TestEqual(TEXT("one Spring garland"), Domain->Placements.Num(), 1))
	{
		return false;
	}
	for (const float Weight : {0.25f, 0.75f, 1.0f, 0.5f})
	{
		Tick(Weight, EAcSeason::Spring);
		const UStaticMeshComponent* Fitting = PieceMesh();
		const float ExpectedFade = FMath::Min(1.0f, 2.0f * (1.0f - Weight));
		TestTrue(TEXT("the garland fades in and back out after the Default half of the ease"), Fitting &&
			Fitting->GetCustomPrimitiveData().Data.IsValidIndex(AcPrimitiveDataSlots::DressingFade) &&
			Fitting->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::DressingFade] == ExpectedFade);
	}
	Tick(1.0f, EAcSeason::Autumn);
	TestNull(TEXT("Autumn removes the garland"), PieceMesh());

	Errors.Reset();
	if (!AcWinterFestive::Parse(Harvest.Replace(TEXT("autumn"), TEXT("default")), Domain->Placements, Errors) ||
		!TestEqual(TEXT("Default also requires an unlit host fitting"), Domain->Placements.Num(), 1))
	{
		return false;
	}
	Tick(0.0f, EAcSeason::Default);
	TestTrue(TEXT("the shade stands in Default"), PieceMesh() && PieceMesh()->IsVisible());
	Tick(0.0f, EAcSeason::Default, false);
	TestNull(TEXT("no shade in fallback Default"), PieceMesh());
	for (const EAcSeason Active : {EAcSeason::Winter, EAcSeason::Spring, EAcSeason::Autumn})
	{
		Tick(0.25f, Active);
		const UStaticMeshComponent* Shade = PieceMesh();
		TestTrue(TEXT("shade half dissolved during the ease"), Shade && Shade->IsVisible() &&
			Shade->GetCustomPrimitiveData().Data.IsValidIndex(AcPrimitiveDataSlots::DressingFade) && Shade->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::DressingFade] == 0.5f);
		Tick(AcWinterFestive::PieceShowWeight, Active);
		TestNull(TEXT("shade gone when the seasonal fitting appears"), PieceMesh());
	}
	const FString Shared = TEXT(R"({"schema":"mattekar.seasons.festive.v1","placements":[
		{"landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66],"part":"Part"},
		 "mount":[0,0,1],"meshes":["/Game/StandIn/SM_Lamp"]},
		{"season":"default","landblock":"0xA9B4","host":{"model":"0x02000180","at":[90,157,66],"part":"Part"},
		 "mount":[0,0,2],"meshes":["/Game/StandIn/SM_Shade"]}]})");
	Errors.Reset();
	if (!AcWinterFestive::Parse(Shared, Domain->Placements, Errors) ||
		!TestEqual(TEXT("two dressings on one host"), Domain->Placements.Num(), 2))
	{
		return false;
	}
	Domain->Standing.SetNum(2);
	Domain->Anchors.SetNum(2);
	Tick(0.25f);
	TestTrue(TEXT("no lamp during the shade fade"), !PieceLight() && Domain->Standing[1].IsValid());
	Tick(AcWinterFestive::PieceShowWeight);
	TestTrue(TEXT("lamp takes over without the shade"), PieceLight() && !Domain->Standing[1].IsValid());
	Domain->OnBridgeLost();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterFestiveLanternLightTest,
	"Mattekar.Seasons.Festive.LanternLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterFestiveLanternLightTest::RunTest(const FString&)
{
	UStaticMesh* PartArt = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/SM_iron.SM_iron"));
	UStaticMesh* LampBody = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Winter/SM_SmithLamp.SM_SmithLamp"));
	UStaticMesh* LampGlow = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Winter/SM_SmithLamp_Glow.SM_SmithLamp_Glow"));
	if (!TestNotNull(TEXT("stand-in host mesh"), PartArt) ||
		!TestNotNull(TEXT("smith lamp body"), LampBody) ||
		!TestNotNull(TEXT("smith lamp glow"), LampGlow))
	{
		return false;
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	FAcConsoleVariableOverride ScheduleMode;
	FAcConsoleVariableOverride DuskStart;
	FAcConsoleVariableOverride DuskEnd;
	FAcConsoleVariableOverride Flicker;
	ON_SCOPE_EXIT
	{
		Flicker.Restore();
		DuskEnd.Restore();
		DuskStart.Restore();
		ScheduleMode.Restore();
	};
	ScheduleMode.Apply(TEXT("ac.ExteriorLightsByNight"), TEXT("1"));
	Flicker.Apply(TEXT("ac.LightFlicker"), TEXT("0"));

	auto MakeHost = [&](bool bWithHostLight, USceneComponent*& OutPart) -> AActor*
	{
		AActor* Host = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Host);
		Host->SetRootComponent(Root);
		Root->RegisterComponent();
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Host, TEXT("Part"));
		Part->SetStaticMesh(PartArt);
		Part->SetupAttachment(Root);
		Part->RegisterComponent();
		if (bWithHostLight)
		{
			UPointLightComponent* HostLight = NewObject<UPointLightComponent>(Host, TEXT("HostLamp"));
			HostLight->ComponentTags.Add(AcExteriorLightSchedule::LightTag);
			HostLight->SetupAttachment(Root);
			HostLight->RegisterComponent();
		}
		OutPart = Part;
		return Host;
	};

	USceneComponent* DarkPart = nullptr;
	AActor* DarkHost = MakeHost(false, DarkPart);
	USceneComponent* LitPart = nullptr;
	AActor* LitHost = MakeHost(true, LitPart);
	if (!TestNotNull(TEXT("dark host"), DarkHost) || !TestNotNull(TEXT("lit host"), LitHost))
	{
		return false;
	}

	UAcWinterFestiveDomain* Domain = NewObject<UAcWinterFestiveDomain>();
	Domain->Subsystem = NewObject<UAcBridgeSubsystem>(World);
	ON_SCOPE_EXIT { Domain->Subsystem = nullptr; };

	AcWinterFestive::FPlacement LanternRow;
	LanternRow.Season = EAcSeason::Winter;
	LanternRow.Landblock = 0xA9B4;
	LanternRow.bHosted = true;
	LanternRow.Host.ModelId = 0x02000180;
	LanternRow.Host.Part = FName(TEXT("Part"));
	LanternRow.Meshes = {
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Winter/SM_SmithLamp.SM_SmithLamp"),
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Winter/SM_SmithLamp_Glow.SM_SmithLamp_Glow")
	};

	// Non-glow Winter piece and Spring piece spawn no derived light.
	{
		AcWinterFestive::FPlacement PlainRow = LanternRow;
		PlainRow.Meshes = {TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Winter/SM_SmithLamp.SM_SmithLamp")};
		AActor* PlainPiece = Domain->SpawnHosted(PlainRow, *DarkPart);
		if (TestNotNull(TEXT("plain Winter piece spawns"), PlainPiece))
		{
			ON_SCOPE_EXIT { PlainPiece->Destroy(); };
			TestNull(TEXT("non-glow piece spawns no point light"), PlainPiece->FindComponentByClass<UPointLightComponent>());
		}
		AcWinterFestive::FPlacement SpringRow = LanternRow;
		SpringRow.Season = EAcSeason::Spring;
		AActor* SpringPiece = Domain->SpawnHosted(SpringRow, *DarkPart);
		if (TestNotNull(TEXT("Spring piece spawns"), SpringPiece))
		{
			ON_SCOPE_EXIT { SpringPiece->Destroy(); };
			TestNull(TEXT("Spring piece spawns no point light"), SpringPiece->FindComponentByClass<UPointLightComponent>());
		}
	}

	// Row 0: hung Winter lantern on a dark host -> derived cheap shadowless point light + glow CPD 1.
	// Row 1: same meshes on a host that already carries a lamp -> no extra point light, glow CPD 1 still driven.
	Domain->Placements = {LanternRow, LanternRow};
	Domain->Standing.SetNum(2);
	Domain->Anchors.SetNum(2);
	Domain->HostedPieces.SetNum(2);

	int32 AnchorCalls = 0;
	auto TickHosted = [&](float Weight)
	{
		AnchorCalls = 0;
		Domain->ReconcileHosted(EAcSeason::Winter, Weight, true,
			[](uint32) { return true; },
			[&](const AcWinterFestive::FPlacement&) -> USceneComponent*
			{
				return AnchorCalls++ == 0 ? DarkPart : LitPart;
			},
			[&](const AcWinterFestive::FPlacement& Placement, USceneComponent& Anchor) -> AActor*
			{
				return Domain->SpawnHosted(Placement, Anchor);
			});
	};

	auto FindGlowMesh = [](const AActor* Piece) -> const UStaticMeshComponent*
	{
		if (!Piece)
		{
			return nullptr;
		}
		const UStaticMeshComponent* Found = nullptr;
		Piece->ForEachComponent<UStaticMeshComponent>(false, [&](const UStaticMeshComponent* Mesh)
		{
			if (!Found && Mesh->GetStaticMesh() && AcWinterFestive::IsGlowMeshName(Mesh->GetStaticMesh()->GetName()))
			{
				Found = Mesh;
			}
		});
		return Found;
	};
	auto ReadGlowCpd = [](const UStaticMeshComponent* Mesh) -> float
	{
		if (!Mesh)
		{
			return -1.0f;
		}
		const TArray<float>& Data = Mesh->GetCustomPrimitiveData().Data;
		return Data.IsValidIndex(AcPrimitiveDataSlots::WinterLanternGlow) ? Data[AcPrimitiveDataSlots::WinterLanternGlow] : -1.0f;
	};

	// Daytime: dusk threshold above NightBlend (0) -> light hidden and 0 cd, glow mesh stays visible with CPD 1 == 0.
	DuskStart.Apply(TEXT("ac.ExteriorLightsDuskStart"), TEXT("0.5"));
	DuskEnd.Apply(TEXT("ac.ExteriorLightsDuskEnd"), TEXT("0.8"));
	TickHosted(1.0f);

	const AActor* DarkPiece = Domain->Standing[0].Get();
	const AActor* LitPiece = Domain->Standing[1].Get();
	if (!TestNotNull(TEXT("dark-host lantern spawned"), DarkPiece) ||
		!TestNotNull(TEXT("lit-host lantern spawned"), LitPiece))
	{
		return false;
	}
	const UPointLightComponent* LanternLight = DarkPiece->FindComponentByClass<UPointLightComponent>();
	const UStaticMeshComponent* DarkGlow = FindGlowMesh(DarkPiece);
	const UStaticMeshComponent* LitGlow = FindGlowMesh(LitPiece);
	if (!TestNotNull(TEXT("hung lantern spawns derived point light"), LanternLight) ||
		!TestNotNull(TEXT("dark-host glow mesh"), DarkGlow) ||
		!TestNotNull(TEXT("lit-host glow mesh"), LitGlow))
	{
		return false;
	}
	TestNull(TEXT("host with its own light does not get a second point light"),
		LitPiece->FindComponentByClass<UPointLightComponent>());
	TestFalse(TEXT("lantern light casts no shadows"), LanternLight->CastShadows != 0);
	TestFalse(TEXT("lantern light skips translucent lighting"), LanternLight->bAffectTranslucentLighting != 0);
	TestEqual(TEXT("lantern light skips volumetric scattering"), LanternLight->VolumetricScatteringIntensity, 0.0f);
	TestEqual(TEXT("lantern light draw distance"), LanternLight->MaxDrawDistance,
		AcWinterFestive::LanternLightMaxDrawDistanceCm);
	TestEqual(TEXT("lantern light fade range"), LanternLight->MaxDistanceFadeRange,
		AcWinterFestive::LanternLightFadeRangeCm);
	TestTrue(TEXT("lantern light small radius (1.5..2.5 m)"),
		LanternLight->AttenuationRadius >= 150.0f && LanternLight->AttenuationRadius <= 250.0f);
	TestEqual(TEXT("lantern light uses candelas"), LanternLight->IntensityUnits, ELightUnits::Candelas);
	TestTrue(TEXT("lantern light sits at the glow mesh center"),
		LanternLight->GetRelativeLocation().Equals(LampGlow->GetBoundingBox().GetCenter(), 0.5));

	TestFalse(TEXT("daytime hides lantern light"), LanternLight->IsVisible());
	TestEqual(TEXT("daytime intensity is zero"), LanternLight->Intensity, 0.0f);
	TestTrue(TEXT("daytime keeps glow panes visible"), DarkGlow->IsVisible());
	TestEqual(TEXT("daytime dark-host glow CPD 1 is zero"), ReadGlowCpd(DarkGlow), 0.0f);
	TestEqual(TEXT("daytime lit-host glow CPD 1 is zero"), ReadGlowCpd(LitGlow), 0.0f);

	// Night: dusk threshold below NightBlend -> light visible at base candelas and both glow meshes lit via CPD 1.
	DuskStart.Set(TEXT("-1.0"));
	DuskEnd.Set(TEXT("-0.5"));
	TickHosted(1.0f);
	TestTrue(TEXT("night shows lantern light"), LanternLight->IsVisible());
	TestEqual(TEXT("night steady intensity"), LanternLight->Intensity, AcWinterFestive::DefaultLanternIntensityCd);
	TestTrue(TEXT("night dark-host glow CPD 1 is lit"), ReadGlowCpd(DarkGlow) > 0.0f);
	TestTrue(TEXT("night lit-host glow CPD 1 is lit"), ReadGlowCpd(LitGlow) > 0.0f);

	// Flame flicker: with ac.LightFlicker > 0, intensity and glow CPD 1 vary together over time.
	Flicker.Set(TEXT("0.25"));
	float MinIntensity = MAX_flt;
	float MaxIntensity = 0.0f;
	float FirstRatio = -1.0f;
	for (const double Time : {0.1, 0.45, 0.9, 1.4, 2.1, 2.8})
	{
		World->TimeSeconds = Time;
		TickHosted(1.0f);
		const float Intensity = LanternLight->Intensity;
		const float GlowDrive = ReadGlowCpd(DarkGlow);
		MinIntensity = FMath::Min(MinIntensity, Intensity);
		MaxIntensity = FMath::Max(MaxIntensity, Intensity);
		if (Intensity > 0.0f)
		{
			const float Ratio = GlowDrive / Intensity;
			if (FirstRatio < 0.0f)
			{
				FirstRatio = Ratio;
			}
			else
			{
				TestTrue(TEXT("glow CPD 1 flickers in lockstep with light intensity"),
					FMath::IsNearlyEqual(Ratio, FirstRatio, 1e-2f));
			}
		}
	}
	TestTrue(TEXT("flicker modulates lantern intensity over time"), MaxIntensity - MinIntensity > 0.1f);

	// Restoring ac.LightFlicker to 0 returns to steady base intensity.
	Flicker.Set(TEXT("0"));
	TickHosted(1.0f);
	TestEqual(TEXT("zero flicker restores steady base intensity"), LanternLight->Intensity,
		AcWinterFestive::DefaultLanternIntensityCd);

	Domain->DestroyAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWinterWindowsTest,
	"Mattekar.Seasons.Festive.Windows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWinterWindowsTest::RunTest(const FString&)
{
	using namespace AcWinterWindows;
	TestEqual(TEXT("noon"), DuskWeight(1.0f), 0.0f);
	TestEqual(TEXT("night"), DuskWeight(-0.1f), 1.0f);
	TestTrue(TEXT("lit before sunset"), DuskWeight(0.25f) > 0.0f && DuskWeight(0.25f) < 1.0f);
	TestTrue(TEXT("small vertical opening"), IsWindow(FVector(0.0, 1.1, 1.5)));
	TestFalse(TEXT("door"), IsWindow(FVector(1.9, 0.0, 2.5)));
	TestFalse(TEXT("wide shop front"), IsWindow(FVector(0.0, 5.0, 1.5)));
	TestFalse(TEXT("roof"), IsWindow(FVector(3.0, 4.0, 0.0)));
	// Yaraq's street arch is a 50 cm reveal cell; a lamp inside it only flooded the reveal (#8096).
	TestFalse(TEXT("arch reveal"), IsRoom(FVector(50.0, 300.0, 500.0)));
	TestTrue(TEXT("small room"), IsRoom(FVector(270.0, 740.0, 650.0)));
	bool bDark = false;
	bool bLit = false;
	for (uint32 Cell = 0x100; Cell < 0x120; ++Cell)
	{
		const float Share = RoomShare(Cell);
		bDark |= Share == 0.0f;
		bLit |= Share > 0.0f && Share < 1.0f;
	}
	TestTrue(TEXT("a street has both dark and partly lit rooms"), bDark && bLit);
	return true;
}

#endif
