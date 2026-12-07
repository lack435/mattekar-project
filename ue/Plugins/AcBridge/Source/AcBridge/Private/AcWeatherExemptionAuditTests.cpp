// Issue #4596: a master exempt from weather as interior is reported once a placed object wears
// it, indoors or out (including a part or a finish that arrives later), and not on an env cell's own room
// geometry or for another exemption reason (a sheltered soffit is the model's own); a gated exterior finish is reported when an outdoor placement
// wears it unbound.

#include "AcWeatherExemptionAudit.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_METADATA
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#if WITH_EDITOR
#include "IMessageLogListing.h"
#include "Logging/MessageLog.h"
#include "MessageLogModule.h"
#include "Modules/ModuleManager.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeatherExemptionAuditTest,
	"Mattekar.SurfaceResponse.WeatherExemptionAudit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static UMaterial* ExemptMaster(UPackage& Package, const TCHAR* Name, const TCHAR* Exemption)
{
	UMaterial* Master = NewObject<UMaterial>(&Package, Name, RF_Transient);
	Package.GetMetaData().SetValue(Master, AcMaterialWeatherExemption::Key, Exemption);
	return Master;
}

static UStaticMeshComponent* AddPart(AActor& Actor, UMaterialInterface& Finish)
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(&Actor);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(&Finish));
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(&Actor);
	Actor.AddInstanceComponent(Part);
	Part->SetStaticMesh(Mesh);
	Part->RegisterComponent();
	return Part;
}

bool FAcWeatherExemptionAuditTest::RunTest(const FString&)
{
	TestTrue(TEXT("interior is a placement claim"), AcMaterialWeatherExemption::ClaimsInterior(TEXT("Exempt:interior")));
	TestFalse(TEXT("sheltered faces are the model's own"), AcMaterialWeatherExemption::ClaimsInterior(TEXT("Exempt:sheltered")));
	TestFalse(TEXT("emissive is the finish's own"), AcMaterialWeatherExemption::ClaimsInterior(TEXT("Exempt:emissive")));

	UMaterial* Gated = LoadObject<UMaterial>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_cooperage_oak.M_cooperage_oak"));
	float Gate = -1.0f;
	if (!TestTrue(TEXT("the cooperage finish carries the exterior gate"), Gated &&
		Gated->GetScalarParameterValue(TEXT("AuthoredExterior"), Gate)))
	{
		return false;
	}
	UPackage* Package = CreatePackage(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(),
		TEXT("/Temp/Mattekar/WeatherExemptionAuditTest")).ToString());
	Package->SetFlags(RF_Transient);
	UMaterial* Door = ExemptMaster(*Package, TEXT("M_Door"), TEXT("Exempt:interior"));
	UMaterial* Table = ExemptMaster(*Package, TEXT("M_Table"), TEXT("Exempt:interior"));
	UMaterial* RoomWall = ExemptMaster(*Package, TEXT("M_RoomWall"), TEXT("Exempt:interior"));
	UMaterial* Glass = ExemptMaster(*Package, TEXT("M_Glass"), TEXT("Exempt:glass"));
	UMaterial* Candle = ExemptMaster(*Package, TEXT("M_Candle"), TEXT("Exempt:interior"));
	UMaterial* Soffit = ExemptMaster(*Package, TEXT("M_Soffit"), TEXT("Exempt:sheltered"));
	UMaterial* Lantern = ExemptMaster(*Package, TEXT("M_Lantern"), TEXT("Exempt:interior"));
	UMaterial* Plain = NewObject<UMaterial>(Package, TEXT("M_Plain"), RF_Transient);
	TestTrue(TEXT("an untagged master has no exemption"), AcMaterialWeatherExemption::Get(*Plain).IsEmpty());

	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	// UAcSetupLightService::AttachSetupLights tags every placement, and the outdoor ones also as outdoor.
	auto Placement = [World](bool bOutdoor)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		Actor->Tags.Add(TEXT("MattekarPlacement"));
		if (bOutdoor) { Actor->Tags.Add(TEXT("MattekarOutdoorPlacement")); }
		return Actor;
	};
	AActor* Street = Placement(true);
	AddPart(*Street, *Door);
	AddPart(*Street, *Glass);
	AddPart(*Street, *Soffit);
	UStaticMeshComponent* Holder = AddPart(*Street, *Plain);
	UMaterialInstanceDynamic* Bound = UMaterialInstanceDynamic::Create(Gated, Street);
	Bound->SetScalarParameterValue(TEXT("AuthoredExterior"), 1.0f);
	AddPart(*Street, *Bound);
	AActor* Room = Placement(false);
	AddPart(*Room, *Table);
	AddPart(*Room, *Gated);
	AActor* Cell = World->SpawnActor<AActor>();
	AddPart(*Cell, *RoomWall);

#if WITH_EDITOR
	// Findings go to the PIE page of the Message Log. A fresh page is the newest, and starting one selects it, so
	// the listing's filtered messages below are this test's own whatever page an earlier session left selected.
	FMessageLog(TEXT("PIE")).NewPage(FText::FromString(TEXT("Mattekar.SurfaceResponse.WeatherExemptionAudit")));
#endif
	FAcWeatherExemptionAudit Audit;
	double Now = 100.0;
	auto Pass = [&Audit, World, &Now]()
	{
		// A pass checks a slice a tick; ticking again at the same time only finishes the pass.
		for (int32 Tick = 0; Tick < 8; ++Tick)
		{
			Audit.Tick(*World, Now);
		}
		Now += FAcWeatherExemptionAudit::SweepIntervalSeconds;
	};
	Pass();
	TestTrue(TEXT("an interior master on an outdoor placement is reported"), Audit.HasReportedExemption(*Door));
	TestTrue(TEXT("so is one on an indoor placement: its Setup can stand anywhere"), Audit.HasReportedExemption(*Table));
	TestFalse(TEXT("an env cell's own geometry is not a placement"), Audit.HasReportedExemption(*RoomWall));
	TestFalse(TEXT("a glass exemption is not reported"), Audit.HasReportedExemption(*Glass));
	TestFalse(TEXT("nor a sheltered soffit outdoors"), Audit.HasReportedExemption(*Soffit));
	TestFalse(TEXT("a bound gated finish outdoors is fine, and an unbound one indoors stays dry as it should"),
		Audit.HasReportedUnbound(*Gated));

	// A replacement's part arrives after the placement, and an owner swaps a slot's finish later.
	AddPart(*Street, *Candle);
	Holder->SetMaterial(0, Lantern);
	AddPart(*Street, *Gated);
	Audit.Tick(*World, Now - 1.0);
	TestFalse(TEXT("nothing is checked again before the interval"), Audit.HasReportedExemption(*Candle));
	Pass();
	TestTrue(TEXT("an interior part that arrived later is reported"), Audit.HasReportedExemption(*Candle));
	TestTrue(TEXT("a finish swapped onto an existing slot is reported"), Audit.HasReportedExemption(*Lantern));
	TestTrue(TEXT("a gated finish no owner bound outdoors is reported"), Audit.HasReportedUnbound(*Gated));
#if WITH_EDITOR
	// In the editor each finding is also on the PIE page of the Message Log, announced when a session ends.
	const TSharedRef<IMessageLogListing> Pie =
		FModuleManager::LoadModuleChecked<FMessageLogModule>(TEXT("MessageLog")).GetLogListing(TEXT("PIE"));
	// Every message on the page, whatever severities the Message Log's filters hide; one message a line.
	TArray<FString> Lines;
	Pie->GetAllMessagesAsString().ParseIntoArrayLines(Lines);
	auto Listed = [&Lines](const UMaterial& Master, const TCHAR* Kind)
	{
		return Lines.ContainsByPredicate([&Master, Kind](const FString& Line)
		{
			return Line.Contains(Kind) && Line.Contains(Master.GetPathName());
		});
	};
	TestTrue(TEXT("an exemption finding is on the PIE message log"), Listed(*Door, TEXT("weather exemption")));
	TestTrue(TEXT("a binding finding is on the PIE message log"), Listed(*Gated, TEXT("weather binding")));
#endif
	return true;
}
#endif
