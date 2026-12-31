#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcContainedWaterComponent.h"
#include "AcContainedWaterProfiles.h"
#include "AcDungeonAmbientChannels.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "AcRuntimeStaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/ScopeExit.h"
#include "Util/AcMeshCollision.h"

// A 400 cm square roof at its origin, facing down at the water below it.
static UStaticMesh* CreateWaterTestRoof()
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	Section.IndexCount = 6;
	for (const FVector2f& Corner : {FVector2f(-200, -200), FVector2f(200, -200), FVector2f(200, 200), FVector2f(-200, 200)})
	{
		FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
		Vertex.Position = FVector3f(Corner.X, Corner.Y, 0.0f);
		Vertex.Normal = FVector3f(0.0f, 0.0f, -1.0f);
		Vertex.Uv = FVector2f(0.0f, 0.0f);
	}
	Data.Indices = {0, 1, 2, 0, 2, 3};
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

static UStaticMeshComponent* SpawnWaterTestVessel(UWorld& World, const FTransform& Pose)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Vessel = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Vessel);
	Vessel->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Vessel->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Vessel->RegisterComponent();
	Vessel->SetWorldTransform(Pose);
	return Vessel;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcContainedWaterTest, "Mattekar.Effects.ContainedWater",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcContainedWaterTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : UAcContainedWaterComponent::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UStaticMesh* RoofMesh = CreateWaterTestRoof();
	if (!TestNotNull(TEXT("transient roof mesh builds"), RoofMesh)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	AcContainedWater::FVessel Trough;
	Trough.Center = FVector(10., 0., 55.);
	Trough.HalfExtent = FVector2D(80., 25.);
	Trough.Opening = AcContainedWater::EOpening::RoundedBox;
	Trough.CornerRadiusCm = 4.f;
	Trough.DepthCm = 20.f;
	Trough.FallInnerCm = 5.f;
	Trough.FallOuterCm = 18.f;
	Trough.FallStrength = .5f;
	const FTransform Pose(FRotator(0, 90, 0), FVector(1000, 2000, 300));
	UStaticMeshComponent* Vessel = SpawnWaterTestVessel(*World, Pose);
	AcDungeonAmbientChannels::SelectProp(*Vessel);
	UAcContainedWaterComponent* Water = UAcContainedWaterComponent::Attach(*Vessel, FTransform::Identity, Trough);
	if (!TestNotNull(TEXT("water attaches once its assets are loaded"), Water)) { return false; }
	auto Tick = [](UAcContainedWaterComponent* Ticked, float Seconds) { Ticked->TickComponent(Seconds, LEVELTICK_All, nullptr); };

	TestTrue(TEXT("the surface stands at the water level, in the vessel's frame"),
		Water->GetComponentLocation().Equals(Pose.TransformPosition(Trough.Center), .01));
	// The engine plane is 100 cm across.
	TestTrue(TEXT("the surface spans the opening"), Water->Surface->GetRelativeScale3D().Equals(FVector(1.6, .5, 1.), .001));
	TestEqual(TEXT("water adds no collision"), Water->Surface->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	TestFalse(TEXT("water casts no shadow"), Water->Surface->CastShadow != 0);
	TestEqual(TEXT("water is lit as the vessel that holds it"),
		uint32(GetLightingChannelMaskForStruct(Water->Surface->LightingChannels)), AcDungeonAmbientChannels::PropExact);
	FLinearColor Opening{ForceInit};
	Water->Material->GetVectorParameterValue(FName(TEXT("Opening")), Opening);
	TestTrue(TEXT("the material is cut to the named opening"), Opening.Equals(FLinearColor(80.f, 25.f, 4.f, 0.f)));
	FLinearColor Lining{ForceInit};
	Water->Material->GetVectorParameterValue(FName(TEXT("Lining")), Lining);
	TestEqual(TEXT("the material knows how deep the water stands"), Lining.A, 20.f);
	FLinearColor Fall{ForceInit};
	Water->Material->GetVectorParameterValue(FName(TEXT("Fall")), Fall);
	TestTrue(TEXT("the material knows where water falls in"), Fall.Equals(FLinearColor(5.f, 18.f, .5f, 0.f)));

	// The water draws exactly while its vessel does.
	TestFalse(TEXT("new water waits for its vessel"), Water->Surface->IsVisible());
	Tick(Water, .1f);
	TestTrue(TEXT("a drawn vessel is full"), Water->Surface->IsVisible());
	Vessel->SetVisibility(false);
	Tick(Water, .1f);
	TestFalse(TEXT("a hidden vessel takes its water with it"), Water->Surface->IsVisible());
	Vessel->SetVisibility(true);
	Tick(Water, .1f);

	// Rain and wind reach the water by the open sky over it. Its own vessel is no roof.
	auto Exposure = [](const UAcContainedWaterComponent* Read)
	{
		float Value = -1.f;
		Read->Material->GetScalarParameterValue(FName(TEXT("Exposure")), Value);
		return Value;
	};
	TestEqual(TEXT("water stays sheltered until it has looked overhead"), Exposure(Water), 0.f);
	Tick(Water, 2.f);
	TestEqual(TEXT("under nothing, the whole sky is open"), Exposure(Water), 1.f);
	TestEqual(TEXT("and the component reports it"), Water->GetSkyExposure(), 1.f);

	// A roof that streams in after the water shelters it at the next look.
	AActor* Room = World->SpawnActor<AActor>();
	UStaticMeshComponent* Roof = NewObject<UStaticMeshComponent>(Room);
	Room->SetRootComponent(Roof);
	Roof->SetRelativeLocation(Water->GetComponentLocation() + FVector(0, 0, 250));
	Roof->SetStaticMesh(RoofMesh);
	AcUtil::PrepareCameraBody(*Roof);
	Roof->RegisterComponent();
	AcUtil::SetDrawnWithCameraBody(*Roof, true);
	Tick(Water, 1.f);
	TestEqual(TEXT("shown water waits before looking up again"), Exposure(Water), 1.f);
	Tick(Water, 1.1f);
	TestEqual(TEXT("a roof keeps the rain and wind off"), Exposure(Water), 0.f);
	// An eave over half the opening: the trough's long axis runs along world Y here.
	Roof->SetWorldLocation(Water->GetComponentLocation() + FVector(0, 220, 250));
	Tick(Water, 2.1f);
	TestTrue(TEXT("an eave shelters only part of it"), Exposure(Water) > 0.f && Exposure(Water) < 1.f);

	// Landblock scenery shares one actor: a neighbour on the vessel's own actor is a roof too,
	// though the vessel itself never is.
	AcUtil::SetDrawnWithCameraBody(*Roof, false);
	Tick(Water, 2.1f);
	TestEqual(TEXT("with the roof gone the sky is open again"), Exposure(Water), 1.f);
	UStaticMeshComponent* Canopy = NewObject<UStaticMeshComponent>(Vessel->GetOwner());
	Canopy->SetupAttachment(Vessel->GetOwner()->GetRootComponent());
	Canopy->SetUsingAbsoluteLocation(true);
	Canopy->SetUsingAbsoluteRotation(true);
	Canopy->SetWorldLocation(Water->GetComponentLocation() + FVector(0, 0, 250));
	Canopy->SetStaticMesh(RoofMesh);
	AcUtil::PrepareCameraBody(*Canopy);
	Canopy->RegisterComponent();
	AcUtil::SetDrawnWithCameraBody(*Canopy, true);
	Tick(Water, 2.1f);
	TestEqual(TEXT("scenery on the vessel's own actor shelters it"), Exposure(Water), 0.f);

	// Instanced scenery: the surface stands in the instance's frame, at its scale.
	const FTransform Instance(FRotator(0, 45, 0), FVector(300, 0, 0), FVector(1.3));
	UAcContainedWaterComponent* Placed = UAcContainedWaterComponent::Attach(*Vessel, Instance, Trough);
	TestTrue(TEXT("an instance's water stands in that instance"),
		Placed->GetRelativeLocation().Equals(Instance.TransformPosition(Trough.Center), .01) &&
		Placed->GetRelativeScale3D().Equals(FVector(1.3), .001));

	// Neighbouring vessels must not ripple in step.
	UAcContainedWaterComponent* Neighbour = UAcContainedWaterComponent::Attach(
		*SpawnWaterTestVessel(*World, FTransform(FVector(1250, 2000, 300))), FTransform::Identity, Trough);
	FLinearColor AnchorA{ForceInit};
	FLinearColor AnchorB{ForceInit};
	Water->Material->GetVectorParameterValue(FName(TEXT("Anchor")), AnchorA);
	Neighbour->Material->GetVectorParameterValue(FName(TEXT("Anchor")), AnchorB);
	TestFalse(TEXT("neighbouring vessels seed apart"), FMath::IsNearlyEqual(AnchorA.B, AnchorB.B, .5f));

	TestTrue(TEXT("a vessel with no spout draws none"), Water->SpoutPieces.IsEmpty());

	// A fountain: the kit draws its spout with the water, and retail's sprites for it give way. Its
	// actor is shared, as landblock scenery's is: another effect and another fountain stand on it too.
	AcContainedWater::FVessel Fountain = AcContainedWater::BazaarFountain();
	UStaticMeshComponent* Basin = SpawnWaterTestVessel(*World, FTransform(FVector(3000, 2000, 300)));
	auto PlaceSprites = [Basin](uint32 SetupId, const FVector& Offset)
	{
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Basin->GetOwner());
		Basin->GetOwner()->AddInstanceComponent(Program);
		Program->SetupAttachment(Basin);
		Program->SetRelativeLocation(Offset);
		Program->RegisterComponent();
		Program->SetupId = SetupId;
		UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(Basin->GetOwner());
		Emitter->SetupAttachment(Program);
		Emitter->RegisterComponent();
		Program->Emitters.Add(1).Component = Emitter;
		return Emitter;
	};
	const UAcParticleComponent* Torch = PlaceSprites(0x020001EB, FVector::ZeroVector);
	UAcParticleComponent* Sprites = PlaceSprites(Fountain.Spout.RetailSetup, FVector::ZeroVector);
	const UAcParticleComponent* OtherFountain = PlaceSprites(Fountain.Spout.RetailSetup, FVector(600, 0, 0));
	UAcContainedWaterComponent* Running = UAcContainedWaterComponent::Attach(*Basin, FTransform::Identity, Fountain);
	if (!TestNotNull(TEXT("a fountain's water attaches"), Running)) { return false; }
	// The streams' threads, their splashes, the jet's body and the mist.
	if (!TestEqual(TEXT("its spout is four pieces"), Running->SpoutPieces.Num(), 4)) { return false; }
	const UInstancedStaticMeshComponent* Threads = Cast<UInstancedStaticMeshComponent>(Running->SpoutPieces[0]);
	if (!TestNotNull(TEXT("its streams are one instanced swarm"), Threads)) { return false; }
	// Each instance is one segment of one stream, and the shader is told which: a stream's
	// segments are numbered from the nozzle, and every stream has the same number of them.
	const int32 PerStream = Threads->GetInstanceCount() / Fountain.Spout.Streams;
	TestTrue(TEXT("every stream is a thread of several segments"),
		PerStream > 1 && PerStream * Fountain.Spout.Streams == Threads->GetInstanceCount());
	const TArray<float>& Numbers = Threads->PerInstanceSMCustomData;
	TestTrue(TEXT("each segment knows its stream and its place in it"),
		Threads->NumCustomDataFloats == 2 && Numbers.Num() == Threads->GetInstanceCount() * 2 &&
		Numbers[0] == 0.f && Numbers[1] == 0.f && Numbers[2] == 0.f && Numbers[3] == 1.f &&
		Numbers[PerStream * 2] == 1.f && Numbers[PerStream * 2 + 1] == 0.f &&
		Numbers.Last(1) == static_cast<float>(Fountain.Spout.Streams - 1) && Numbers.Last() == static_cast<float>(PerStream - 1));
	TestTrue(TEXT("the spout stands on the nozzle"),
		Running->SpoutPieces[0]->GetComponentLocation().Equals(Basin->GetComponentTransform().TransformPosition(Fountain.Spout.Nozzle), .01));
	FLinearColor Band{ForceInit};
	CastChecked<UMaterialInstanceDynamic>(Running->SpoutPieces[0]->GetMaterial(0))->GetVectorParameterValue(FName(TEXT("Band")), Band);
	TestTrue(TEXT("its streams land where the water's rings start"),
		FMath::IsNearlyEqual(Band.R, Fountain.FallInnerCm) && FMath::IsNearlyEqual(Band.G, Fountain.FallOuterCm));
	for (const UStaticMeshComponent* Piece : Running->SpoutPieces)
	{
		TestEqual(TEXT("a spout adds no collision"), Piece->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestFalse(TEXT("a new spout waits for its vessel"), Piece->IsVisible());
	}
	// This world has no asset library to say what Effects is: the spout waits rather than assume.
	Tick(Running, .1f);
	TestTrue(TEXT("a drawn fountain holds its water"), Running->Surface->IsVisible());
	TestFalse(TEXT("its spout waits until Effects is known to be Remastered"),
		Running->SpoutPieces[0]->IsVisible() || Sprites->bPresentationReplaced);
	Running->UpdateSpout(true);
	TestTrue(TEXT("a drawn fountain runs"), Running->SpoutPieces[0]->IsVisible() && Running->SpoutPieces[3]->IsVisible());
	TestTrue(TEXT("retail's sprites give way to the spout"), Sprites->bPresentationReplaced);
	TestFalse(TEXT("another effect on the same actor keeps its sprites"), Torch->bPresentationReplaced);
	TestFalse(TEXT("so does another fountain's"), OtherFountain->bPresentationReplaced);
	// A server object's sprites are native census rows, skipped while its actor says so.
	TestTrue(TEXT("the actor says its spout stands in for retail's sprites"),
		UAcContainedWaterComponent::ReplacesRetailSprites(*Basin->GetOwner()));
	Running->UpdateSpout(false);
	TestFalse(TEXT("a spout that stops takes its pieces with it"), Running->SpoutPieces[0]->IsVisible());
	TestFalse(TEXT("and retail's sprites are their own again"), Sprites->bPresentationReplaced);
	TestFalse(TEXT("the actor's native rows draw again"), UAcContainedWaterComponent::ReplacesRetailSprites(*Basin->GetOwner()));
	Running->UpdateSpout(true);
	Running->DestroyComponent();
	TestFalse(TEXT("destroying the water hands the sprites back"), Sprites->bPresentationReplaced);

	// A wall fountain: water pours from a mouth over the vessel. It is part of the vessel, not an
	// effect over retail's, so it runs with the water whatever Effects says.
	AcContainedWater::FVessel Wall = Trough;
	Wall.FallInnerCm = 0.f;
	Wall.FallOuterCm = 5.f;
	// 66 cm over the water, running out level along the vessel's X.
	AcContainedWater::FPour& Mouth = Wall.Pours.AddDefaulted_GetRef();
	Mouth.Mouth = FVector(-10., 5., 121.);
	Mouth.Throw = FVector(40., 0., 0.);
	Mouth.Tint = FLinearColor(.2f, .5f, 1.f);
	const AcContainedWater::FPour WallPour = Mouth;
	const FTransform WallPose(FRotator(0, 90, 0), FVector(5000, 2000, 300));
	UStaticMeshComponent* WallBasin = SpawnWaterTestVessel(*World, WallPose);
	UAcContainedWaterComponent* Poured = UAcContainedWaterComponent::Attach(*WallBasin, FTransform::Identity, Wall);
	if (!TestNotNull(TEXT("a wall fountain's water attaches"), Poured)) { return false; }
	// The rope, its splash, and the churned water and the spray where it lands.
	if (!TestEqual(TEXT("its pour is four pieces"), Poured->SpoutPieces.Num(), 4)) { return false; }
	const UInstancedStaticMeshComponent* Rope = Cast<UInstancedStaticMeshComponent>(Poured->SpoutPieces[0]);
	if (!TestNotNull(TEXT("its rope is one instanced swarm"), Rope)) { return false; }
	const int32 RopeStreams = 1 + WallPour.Strands;
	TestTrue(TEXT("the rope is a body and its strands, each a thread of segments"),
		Rope->NumCustomDataFloats == 2 && Rope->GetInstanceCount() > RopeStreams && Rope->GetInstanceCount() % RopeStreams == 0 &&
		Rope->PerInstanceSMCustomData.Last(1) == static_cast<float>(RopeStreams - 1));
	TestTrue(TEXT("the rope leaves from the mouth"),
		Rope->GetComponentLocation().Equals(WallPose.TransformPosition(WallPour.Mouth), .01));
	FLinearColor Throw{ForceInit};
	CastChecked<UMaterialInstanceDynamic>(Rope->GetMaterial(0))->GetVectorParameterValue(FName(TEXT("Throw")), Throw);
	TestTrue(TEXT("it is thrown the way the vessel faces"),
		FMath::IsNearlyEqual(Throw.R, 0.f, .01f) && FMath::IsNearlyEqual(Throw.G, 40.f, .01f) && FMath::IsNearlyEqual(Throw.B, 0.f, .01f));
	FLinearColor Tint{ForceInit};
	CastChecked<UMaterialInstanceDynamic>(Rope->GetMaterial(0))->GetVectorParameterValue(FName(TEXT("Tint")), Tint);
	TestTrue(TEXT("and takes the cast the vessel gives its water"), Tint.Equals(WallPour.Tint));
	// Falling 66 cm takes .3668 s, in which 40 cm/s carries the water 14.67 cm out from the mouth.
	const FVector Landing(WallPour.Mouth.X + 40. * FMath::Sqrt(2. * 66. / 981.), WallPour.Mouth.Y, Wall.Center.Z);
	FLinearColor FallAt{ForceInit};
	Poured->Material->GetVectorParameterValue(FName(TEXT("FallAt")), FallAt);
	TestTrue(TEXT("the water's rings start where the pour comes down"),
		FMath::IsNearlyEqual(FallAt.R, static_cast<float>(Landing.X - Wall.Center.X), .01f) &&
		FMath::IsNearlyEqual(FallAt.G, static_cast<float>(Landing.Y - Wall.Center.Y), .01f));
	TestTrue(TEXT("and its splash stands there"),
		FVector::DistXY(Poured->SpoutPieces[1]->GetComponentLocation(), WallPose.TransformPosition(Landing)) < .01);
	Water->Material->GetVectorParameterValue(FName(TEXT("FallAt")), FallAt);
	TestTrue(TEXT("a vessel with no pour keeps its rings round its middle"), FallAt.Equals(FLinearColor(0.f, 0.f, 0.f, 0.f)));
	Tick(Poured, .1f);
	TestTrue(TEXT("a pour runs with its water without asking what Effects is"),
		Poured->Surface->IsVisible() && Poured->SpoutPieces[0]->IsVisible() && Poured->SpoutPieces[3]->IsVisible());
	WallBasin->SetVisibility(false);
	Tick(Poured, .1f);
	TestFalse(TEXT("a hidden wall fountain stops pouring"), Poured->SpoutPieces[0]->IsVisible());

	// Two heads pouring into one basin, standing for retail's side streams (the garden fountain).
	AcContainedWater::FVessel Twin = Wall;
	Twin.Pours[0].RetailSetup = 0x02000AA3;
	AcContainedWater::FPour Other = Twin.Pours[0];
	Other.Mouth = FVector(10., -5., 121.);
	Other.Throw = FVector(-40., 0., 0.);
	Twin.Pours.Add(Other);
	UStaticMeshComponent* TwinBasin = SpawnWaterTestVessel(*World, FTransform(FVector(-3000, 2000, 300)));
	UAcContainedWaterComponent* Twins = UAcContainedWaterComponent::Attach(*TwinBasin, FTransform::Identity, Twin);
	if (!TestNotNull(TEXT("a two-headed fountain's water attaches"), Twins)) { return false; }
	TestEqual(TEXT("each head pours its own rope, splash and foam"), Twins->SpoutPieces.Num(), 8);
	FLinearColor TwinFall{ForceInit};
	Twins->Material->GetVectorParameterValue(FName(TEXT("Fall")), TwinFall);
	Twins->Material->GetVectorParameterValue(FName(TEXT("FallAt")), FallAt);
	TestTrue(TEXT("the water rings where each of them lands"), FMath::IsNearlyEqual(TwinFall.A, 2.f) &&
		FMath::IsNearlyEqual(FallAt.R, static_cast<float>(Landing.X - Wall.Center.X), .01f) &&
		FMath::IsNearlyEqual(FallAt.B, static_cast<float>(-Landing.X - Wall.Center.X), .01f) &&
		FMath::IsNearlyEqual(FallAt.A, static_cast<float>(-Landing.Y - Wall.Center.Y), .01f));
	Tick(Twins, .1f);
	TestTrue(TEXT("pours that stand for retail's streams wait for Remastered effects, as a spout does"),
		Twins->Surface->IsVisible() && !Twins->SpoutPieces[0]->IsVisible() && !Twins->SpoutPieces[4]->IsVisible());

	// A jet over four heads pouring round its column (the Viamontian fountain): the spout and every mouth
	// draw, and the rings stay in the spout's band round its nozzle, where all their water comes down.
	AcContainedWater::FVessel Crowned = Wall;
	Crowned.FallInnerCm = 10.f;
	Crowned.FallOuterCm = 30.f;
	// The column stands 4 cm along and 1 cm across from the middle of the water.
	const FVector Column(Crowned.Center.X + 4., Crowned.Center.Y + 1., 0.);
	Crowned.Spout.Nozzle = Column + FVector(0., 0., 140.);
	Crowned.Spout.JetHeightCm = 30.f;
	Crowned.Spout.Streams = 8;
	// A heavy jet falling back onto its column, inside the band the heads' water rings in.
	Crowned.Spout.Size = 2.f;
	Crowned.Spout.LandInnerCm = 3.f;
	Crowned.Spout.LandOuterCm = 8.f;
	Crowned.Pours.Reset();
	for (const FVector& Out : {FVector(1., 0., 0.), FVector(0., 1., 0.), FVector(-1., 0., 0.), FVector(0., -1., 0.)})
	{
		AcContainedWater::FPour& Head = Crowned.Pours.AddDefaulted_GetRef();
		Head.Mouth = Column + Out * 12. + FVector(0., 0., 110.);
		Head.Throw = Out * 30.;
	}
	UStaticMeshComponent* CrownedBasin = SpawnWaterTestVessel(*World, FTransform(FVector(-9000, 2000, 300)));
	UAcContainedWaterComponent* Crown = UAcContainedWaterComponent::Attach(*CrownedBasin, FTransform::Identity, Crowned);
	if (!TestNotNull(TEXT("a crowned fountain's water attaches"), Crown)) { return false; }
	TestEqual(TEXT("its jet draws four pieces and each head its own four"), Crown->SpoutPieces.Num(), 4 + 4 * 4);
	FLinearColor CrownFall{ForceInit};
	Crown->Material->GetVectorParameterValue(FName(TEXT("Fall")), CrownFall);
	Crown->Material->GetVectorParameterValue(FName(TEXT("FallAt")), FallAt);
	TestTrue(TEXT("the rings keep the spout's band round its nozzle"), FMath::IsNearlyEqual(CrownFall.A, 0.f) &&
		FMath::IsNearlyEqual(CrownFall.R, 10.f) && FallAt.Equals(FLinearColor(4.f, 1.f, 0.f, 0.f), .01f));
	// The same jet at the town fountain's size, landing in the vessel's band, to measure the heavy one against.
	AcContainedWater::FVessel Plain = Crowned;
	Plain.Spout.Size = 1.f;
	Plain.Spout.LandOuterCm = 0.f;
	UStaticMeshComponent* PlainBasin = SpawnWaterTestVessel(*World, FTransform(FVector(-12000, 2000, 300)));
	UAcContainedWaterComponent* Light = UAcContainedWaterComponent::Attach(*PlainBasin, FTransform::Identity, Plain);
	if (!TestNotNull(TEXT("a plain jet's water attaches"), Light) ||
		!TestTrue(TEXT("both jets draw their threads, droplets and body"), Crown->SpoutPieces.Num() >= 3 && Light->SpoutPieces.Num() >= 3))
	{
		return false;
	}
	auto SpoutParameter = [](const UAcContainedWaterComponent& Water, int32 Piece, const TCHAR* Name)
	{
		const UMaterialInstanceDynamic* Swarm = CastChecked<UMaterialInstanceDynamic>(Water.SpoutPieces[Piece]->GetMaterial(0));
		FLinearColor Value{ForceInit};
		float Scalar = 0.f;
		Swarm->GetVectorParameterValue(FName(Name), Value);
		Swarm->GetScalarParameterValue(FName(Name), Scalar);
		return FLinearColor(Value.R, Value.G, Scalar, 0.f);
	};
	TestTrue(TEXT("its streams land in its own band, not the vessel's"),
		SpoutParameter(*Crown, 0, TEXT("Band")).Equals(FLinearColor(3.f, 8.f, 0.f, 0.f), .01f) &&
		SpoutParameter(*Light, 0, TEXT("Band")).Equals(FLinearColor(10.f, 30.f, 0.f, 0.f), .01f));
	// Threads, then droplets, then the jet's body: each twice the plain jet's, and its body denser.
	TestTrue(TEXT("a heavy jet's threads, droplets and body are thicker by its size"),
		FMath::IsNearlyEqual(SpoutParameter(*Crown, 0, TEXT("Width")).B, 2.f * SpoutParameter(*Light, 0, TEXT("Width")).B, .001f) &&
		FMath::IsNearlyEqual(SpoutParameter(*Crown, 1, TEXT("Size")).B, 2.f * SpoutParameter(*Light, 1, TEXT("Size")).B, .001f) &&
		FMath::IsNearlyEqual(SpoutParameter(*Crown, 2, TEXT("Width")).B, 2.f * SpoutParameter(*Light, 2, TEXT("Width")).B, .001f) &&
		SpoutParameter(*Crown, 2, TEXT("Opacity")).B > SpoutParameter(*Light, 2, TEXT("Opacity")).B);

	// An opening the fit stood turned: its outline turns, and where the water lands is told in that frame.
	AcContainedWater::FVessel Turned = Wall;
	Turned.OpeningYawDeg = 90.f;
	UStaticMeshComponent* TurnedBasin = SpawnWaterTestVessel(*World, FTransform(FVector(-6000, 2000, 300)));
	UAcContainedWaterComponent* Turn = UAcContainedWaterComponent::Attach(*TurnedBasin, FTransform::Identity, Turned);
	if (!TestNotNull(TEXT("a turned vessel's water attaches"), Turn)) { return false; }
	TestTrue(TEXT("its outline turns with the opening"),
		FMath::IsNearlyEqual(Turn->Surface->GetRelativeRotation().Yaw, 90., .01));
	Turn->Material->GetVectorParameterValue(FName(TEXT("FallAt")), FallAt);
	TestTrue(TEXT("and the pour still lands where it falls"),
		FMath::IsNearlyEqual(FallAt.R, static_cast<float>(Landing.Y - Wall.Center.Y), .01f) &&
		FMath::IsNearlyEqual(FallAt.G, static_cast<float>(Wall.Center.X - Landing.X), .01f));

	UStaticMeshComponent* Surface = Water->Surface;
	Water->DestroyComponent();
	TestFalse(TEXT("destroying the water removes its surface"), IsValid(Surface) && Surface->IsRegistered());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcContainedWaterVesselTest, "Mattekar.Rendering.AuthoredProps.ContainedWater",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The tub, the well, the wall, town (static and server) and garden fountains and the fountain basin are empty models the
// kit fills; Classic takes the water away with the model.
bool FAcContainedWaterVesselTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	// The wall fountain is two models: its basin, and the carved face up the wall.
	const TPair<uint32, int32> Vessels[] = {{0x0200016CU, 1}, {0x02000118U, 1}, {0x02000115U, 2}, {0x0200027BU, 1}, {0x0200027FU, 1}, {0x02000467U, 1}, {0x02000117U, 1}, {0x02000AA3U, 1}};
	for (const TPair<uint32, int32>& Named : Vessels)
	{
		const uint32 Identity = Named.Key;
		UStaticMeshComponent* Source = SpawnWaterTestVessel(*World, FTransform(FVector(500, 500, 0)));
		AActor* Actor = Source->GetOwner();
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		UAcAuthoredPropComponent* Owner = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		if (!TestNotNull(TEXT("a vessel has its global owner"), Owner)) { return false; }
		Owner->PrepareAssets();
		FlushAsyncLoading();
		Owner->Present(.25f, true, false);
		if (!TestEqual(TEXT("the vessel is its empty model"), Owner->Parts.Num(), Named.Value) ||
			!TestEqual(TEXT("holding a surface of water in each of its tiers"), Owner->Waters.Num(), Identity == 0x02000AA3U ? 2 : 1))
		{
			return false;
		}
		UAcContainedWaterComponent* Water = Owner->Waters[0];
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
		UStaticMeshComponent** Surface = Meshes.FindByPredicate(
			[](const UStaticMeshComponent* Mesh) { return Mesh->ComponentHasTag(TEXT("MattekarContainedWater")); });
		if (!TestNotNull(TEXT("the water draws a surface"), Surface)) { return false; }
		// Only the fountains' and the basin's water is clear: their stone floors show through.
		UMaterialInterface* SurfaceMaterial = (*Surface)->GetMaterial(0);
		const bool bClear = SurfaceMaterial && SurfaceMaterial->GetBaseMaterial()->GetName() == TEXT("M_AcContainedWaterClear");
		TestEqual(TEXT("clear water only where the vessel asks for it"), bClear, Identity == 0x0200027BU || Identity == 0x0200027FU || Identity == 0x02000467U || Identity == 0x02000117U || Identity == 0x02000AA3U);
		// A twin runs its own copy of retail's script: its spout gives way to that copy's sprites.
		TestTrue(TEXT("a spout replaces the sprites of the setup it is drawn for"),
			!Water->bSpoutIsEffect || Water->SpoutRetailSetup == Identity);
		Water->TickComponent(.1f, LEVELTICK_All, nullptr);
		TestTrue(TEXT("Remastered fills the vessel"), Owner->Parts[0]->IsVisible() && (*Surface)->IsVisible());
		Owner->Present(.25f, false, false);
		Water->TickComponent(.1f, LEVELTICK_All, nullptr);
		TestTrue(TEXT("Classic restores retail's own water"), Source->IsVisible() && !(*Surface)->IsVisible());
		Actor->Destroy();
	}
	return !HasAnyErrors();
}
#endif
