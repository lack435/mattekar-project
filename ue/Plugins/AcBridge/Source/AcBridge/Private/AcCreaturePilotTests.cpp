#include "AcCreaturePilotPayload.h"
#include "AcCreaturePilotComponent.h"
#include "AcCreaturePilotPayloadLoads.h"
#include "AcCreaturePilotSetComponent.h"
#include "AcCreaturePilotRegistration.h"
#include "AcCreatureAppearance.h"
#include "MattekarRenditionSubsystem.h"
#include "AcCharacterPresentationParticipants.h"

#if WITH_DEV_AUTOMATION_TESTS
#include <limits>
#include "AcCreaturePilotTestRig.h"
#include "AcPrimitiveDataSlots.h"
#include "Animation/Skeleton.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Package.h"

static FString PilotSyntheticPayload()
{
	return TEXT(R"({"format":"mattekar-authored-creature-pilot-1",
"bones":[["Root",-1,0,0,0,0,0,0,1],["Child",0,0,0,10,0,0,0,1]],
"vertices":[[0,0,0,0,0,1,1,0,0,1,0,0,0,1,0,0,0.5,0.5,0,0],
[10,0,0,0,0,1,1,0,0,1,1,0,0,1,0,0,0.25,0.75,0,0],
[0,10,0,0,0,1,1,0,0,1,0,1,1,0,0,0,1,0,0,0]],"indices":[0,1,2]})");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotPayloadTest,
	"AcBridge.CreaturePilot.AuthoredIntake", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotPayloadTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Mesh;
	FString Error;
	const FString Clean = PilotSyntheticPayload();
	TestTrue(TEXT("independent synthetic mesh accepted"), AcReadCreaturePilotPayload(Clean, Mesh, Error));
	TestEqual(TEXT("weights retained"), Mesh.Vertices[1].BoneWeights[1], 0.75f);
	FString Contaminated = Clean;
	Contaminated.RemoveAt(Contaminated.Len()-1);
	Contaminated += TEXT(",\"retail_bind\":[0,0,0]}");
	TestFalse(TEXT("compatibility extension refused"), AcReadCreaturePilotPayload(Contaminated, Mesh, Error));
	TestTrue(TEXT("failed intake produces no partial mesh"), Mesh.Vertices.IsEmpty());
	TestFalse(TEXT("retail part rig cannot enter authored intake"), AcReadCreaturePilotPayload(Clean.Replace(TEXT("Root"),TEXT("Part00")),Mesh,Error));
	TestFalse(TEXT("index overflow refused"), AcReadCreaturePilotPayload(Clean.Replace(TEXT("[0,1,2]"),TEXT("[0,1,99]")),Mesh,Error));
	TestFalse(TEXT("unnormalized weights refused"), AcReadCreaturePilotPayload(Clean.Replace(TEXT("0.5,0.5"),TEXT("0.5,0.1")),Mesh,Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotWeightsTest,
	"AcBridge.CreaturePilot.SmoothWeights", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotWeightsTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Data;
	FString Error;
	if (!TestTrue(TEXT("fixture parses"), AcReadCreaturePilotPayload(PilotSyntheticPayload(),Data,Error))) { return false; }
	USkeleton* Skeleton = nullptr;
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(*Error,Mesh)) { return false; }
	const FSkinWeightVertexBuffer& Buffer = Mesh->GetResourceForRendering()->LODRenderData[0].SkinWeightVertexBuffer;
	TestEqual(TEXT("second bone survives upload"), Buffer.GetBoneIndex(0,1), uint32(1));
	TestTrue(TEXT("second influence survives upload"), FMath::Abs(double(Buffer.GetBoneWeight(1,1))/65535.0 - 0.75) < 0.005);
	TestTrue(TEXT("authored runtime mesh transient"), Mesh->HasAnyFlags(RF_Transient));
	Data.Bones.Add({TEXT("Third"),0,FTransform(FVector(10,0,0))});
	Data.Bones.Add({TEXT("Fourth"),0,FTransform(FVector(0,10,0))});
	for (int32 Influence = 0; Influence < 4; ++Influence)
	{
		if (Influence > 0) { Data.Vertices[0].AdditionalBoneIndices[Influence-1] = Influence; }
		Data.Vertices[0].BoneWeights[Influence] = 0.1f * (Influence+1);
	}
	USkeletalMesh* FourWeightMesh = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(*Error,FourWeightMesh)) { return false; }
	const FSkinWeightVertexBuffer& FourWeights = FourWeightMesh->GetResourceForRendering()->LODRenderData[0].SkinWeightVertexBuffer;
	for (int32 Influence = 0; Influence < 4; ++Influence)
	{
		TestEqual(TEXT("all four bone indices survive upload"),FourWeights.GetBoneIndex(0,Influence),uint32(Influence));
		TestTrue(TEXT("all four weights survive upload"),FMath::Abs(double(FourWeights.GetBoneWeight(0,Influence))/65535.0 - 0.1*(Influence+1)) < 0.0001);
	}
	Data.Vertices[0].AdditionalBoneIndices[0] = 300;
	TestNull(TEXT("invalid additional bone rejected"), FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotPersistenceTest,
	"AcBridge.CreaturePilot.PosePersistence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotPersistenceTest::RunTest(const FString& Parameters)
{
	UAcCreaturePilotComponent* Component = NewObject<UAcCreaturePilotComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	Component->ClearFlags(RF_Transient);
	TArray<uint8> Bytes;
	FMemoryWriter Archive(Bytes,true);
	Component->Serialize(Archive);
	TestTrue(TEXT("persistent serialization refused despite cleared flags"), Archive.IsError());
	TestEqual(TEXT("no component pose written"), Bytes.Num(), 0);
	Component->SetFlags(RF_Transient);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotSourceSwapTest,
	"AcBridge.CreaturePilot.SourceSwap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotSourceSwapTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Data;
	FString Error;
	if (!AcReadCreaturePilotPayload(PilotSyntheticPayload(),Data,Error)) { return false; }
	USkeleton* Skeleton = nullptr;
	USkeletalMesh* First = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	USkeletalMesh* Replacement = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(TEXT("first synthetic driver"),First) ||
		!TestNotNull(TEXT("replacement synthetic driver"),Replacement)) { return false; }
	USkeletalMeshComponent* Driver = NewObject<USkeletalMeshComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	Pilot->SourceMesh = First;
	Pilot->SourceReference = First->GetRefSkeleton();
	Pilot->PartBones = {1};
	Driver->SetSkeletalMesh(First);
	TestTrue(TEXT("unchanged driver accepted"),Pilot->RefreshSourceBinding(*Driver,Error));
	Pilot->LastPose.Add(FTransform::Identity);
	Driver->SetSkeletalMesh(Replacement);
	TestTrue(TEXT("motion mesh replacement retains fit"),Pilot->RefreshSourceBinding(*Driver,Error));
	TestTrue(TEXT("replacement becomes driver"),Pilot->SourceMesh.Get() == Replacement);
	TestTrue(TEXT("replacement forces fresh pose evaluation"),Pilot->LastPose.IsEmpty());
	Driver->SetSkeletalMesh(First);
	TestTrue(TEXT("return to previous motion retains fit"),Pilot->RefreshSourceBinding(*Driver,Error));
	// A rounded outfit adds seam bones under the parts (#9372); the one after it may add others, or none.
	FAcRuntimeSkeletalMeshData Outfit = Data;
	Outfit.Bones.Add({TEXT("Part00_Seam1"),1,FTransform::Identity});
	USkeletalMesh* Seamed = FAcRuntimeSkeletalMesh::Build(Outfit,Skeleton,Error);
	Outfit.Bones.Last().Name = TEXT("Part00_Seam2");
	USkeletalMesh* OtherSeams = FAcRuntimeSkeletalMesh::Build(Outfit,Skeleton,Error);
	if (!TestNotNull(TEXT("synthetic outfit"),Seamed) || !TestNotNull(TEXT("second synthetic outfit"),OtherSeams)) { return false; }
	for (USkeletalMesh* Next : {Seamed, OtherSeams, First})
	{
		Driver->SetSkeletalMesh(Next);
		TestTrue(TEXT("outfit seam bones retain fit"),Pilot->RefreshSourceBinding(*Driver,Error));
		TestTrue(TEXT("outfit becomes driver"),Pilot->SourceMesh.Get() == Next);
	}
	Outfit.Bones.Last().Name = TEXT("Part01");
	USkeletalMesh* MoreParts = FAcRuntimeSkeletalMesh::Build(Outfit,Skeleton,Error);
	if (!TestNotNull(TEXT("synthetic rig of more parts"),MoreParts)) { return false; }
	Driver->SetSkeletalMesh(MoreParts);
	TestFalse(TEXT("a rig of more parts rejected"),Pilot->RefreshSourceBinding(*Driver,Error));
	Driver->SetSkeletalMesh(First);
	Driver->SetWorldScale3D(FVector(0.95));
	TestFalse(TEXT("changed instance scale rejected"),Pilot->RefreshSourceBinding(*Driver,Error));
	Driver->SetWorldScale3D(FVector::OneVector);
	Data.Bones[1].Pose.AddToTranslation(FVector(0,0,1));
	USkeletalMesh* Changed = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(TEXT("changed synthetic driver"),Changed)) { return false; }
	Driver->SetSkeletalMesh(Changed);
	TestFalse(TEXT("changed bind frame rejected"),Pilot->RefreshSourceBinding(*Driver,Error));
	TestTrue(TEXT("rejected replacement leaves binding intact"),Pilot->SourceMesh.Get() == First);
	Driver->SetSkeletalMesh(nullptr);
	Pilot->LastPose.Add(FTransform::Identity);
	TestTrue(TEXT("temporary missing driver holds pilot"),Pilot->RefreshSourceBinding(*Driver,Error));
	TestTrue(TEXT("waiting forces new pose on resume"),Pilot->bWaitingForSource && Pilot->LastPose.IsEmpty());
	TestTrue(TEXT("missing driver retains calibration identity"),Pilot->SourceMesh.Get() == First);
	Driver->SetSkeletalMesh(Replacement);
	TestTrue(TEXT("compatible driver resumes after gap"),Pilot->RefreshSourceBinding(*Driver,Error));
	TestFalse(TEXT("driver gap cleared"),Pilot->bWaitingForSource);
	Replacement->ClearFlags(RF_Transient);
	TestFalse(TEXT("persistent driver rejected"),Pilot->RefreshSourceBinding(*Driver,Error));
	Replacement->SetFlags(RF_Transient);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotHostSwapTest,
	"AcBridge.CreaturePilot.HostSwap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotHostSwapTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Data;
	FString Error;
	if (!AcReadCreaturePilotPayload(PilotSyntheticPayload(),Data,Error)) { return false; }
	USkeleton* Skeleton = nullptr;
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(TEXT("synthetic driver mesh"),Mesh)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,
		true,ERHIFeatureLevel::Num,&Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	AActor* Carrier = World->SpawnActor<AActor>(Spawn);
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>(Carrier,NAME_None,RF_Transient);
	Carrier->SetRootComponent(Pilot);
	Pilot->SetSkeletalMesh(Mesh);
	Pilot->SourceMesh = Mesh;
	Pilot->SourceReference = Mesh->GetRefSkeleton();
	Pilot->RegisterComponent();
	ASkeletalMeshActor* First = World->SpawnActor<ASkeletalMeshActor>(Spawn);
	Pilot->TargetObjectId = 42; Pilot->TargetSetupId = 9;
	Pilot->TargetSourceEpoch = {1,2,3};
	FAcCoherentPresentationFrameV1 Frame;
	Frame.bInWorld = true; Frame.SourceEpoch = Pilot->TargetSourceEpoch;
	FAcAnimatedObjectPresentationFrameV1 Object;
	Object.Object.object_id = 42; Object.Object.setup_id = 9; Object.Object.cell_id = 1; Object.ObjectEpoch = 1;
	Frame.ObjectIndexById.Add(42,Frame.Objects.Add(Object));
	TestTrue(TEXT("current target accepted"),Pilot->HasCurrentTarget(Frame));
	Frame.Objects[0].ObjectEpoch = 2;
	Frame.Objects[0].Object.flags = AC_OBJ_STATIC_PLACEMENT;
	TestTrue(TEXT("movement epoch change retains single-instance target"),Pilot->HasCurrentTarget(Frame));
	Frame.Objects[0].Object.setup_id = 10;
	TestFalse(TEXT("new setup cannot reuse old fit"),Pilot->HasCurrentTarget(Frame));
	Frame.Objects[0].Object.setup_id = 9;
	Frame.SourceEpoch.WorldEpoch++;
	TestFalse(TEXT("new world cannot reuse old fit"),Pilot->HasCurrentTarget(Frame));
	Frame.SourceEpoch = Pilot->TargetSourceEpoch;
	Frame.ObjectIndexById.Reset();
	TestFalse(TEXT("absent target ends single-instance audition"),Pilot->HasCurrentTarget(Frame));
	ASkeletalMeshActor* Second = World->SpawnActor<ASkeletalMeshActor>(Spawn);
	auto* FirstDriver = First->GetSkeletalMeshComponent();
	auto* SecondDriver = Second->GetSkeletalMeshComponent();
	FirstDriver->SetSkeletalMesh(Mesh);
	SecondDriver->SetSkeletalMesh(Mesh);
	// The streamer's occupant glow (custom primitive data 1) on the driver reaches the pilot (#3204).
	FirstDriver->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient,4.5f);
	// So does the occupant dungeon ambient carried in its lighting channels (#4221).
	FirstDriver->SetLightingChannels(true,true,true);
	TestTrue(TEXT("initial host adopted"),Pilot->AdoptDriver(FirstDriver,Error));
	TestEqual(TEXT("pilot takes the driver's occupant ambient channels"),
		uint32(GetLightingChannelMaskForStruct(Pilot->LightingChannels)),7u);
	TestFalse(TEXT("initial retail driver suppressed"),FirstDriver->bRenderInMainPass);
	TestEqual(TEXT("pilot takes the driver's occupant glow"),Pilot->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient],4.5f);
	FirstDriver->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient,2.0f);
	Pilot->AdoptDriver(FirstDriver,Error);
	TestEqual(TEXT("pilot follows the glow as it changes"),Pilot->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient],2.0f);
	SecondDriver->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient,3.0f);
	Second->SetActorLocationAndRotation(FVector(100,200,30),FRotator(0,90,0));
	TestTrue(TEXT("replacement host adopted"),Pilot->AdoptDriver(SecondDriver,Error));
	TestTrue(TEXT("old driver rendering restored on switch"),FirstDriver->bRenderInMainPass);
	TestFalse(TEXT("new driver rendering suppressed"),SecondDriver->bRenderInMainPass);
	TestEqual(TEXT("replacement host's glow followed"),Pilot->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient],3.0f);
	TestEqual(TEXT("replacement host's default channels followed"),
		uint32(GetLightingChannelMaskForStruct(Pilot->LightingChannels)),1u);
	TestTrue(TEXT("replacement position and rotation followed"),Pilot->GetComponentTransform().Equals(SecondDriver->GetComponentTransform(),0.0001));
	// A scaled instance (a 1.3 Drudge Ravener beside a 0.95 Lurker) draws the authored
	// creature at its own scale; the fit itself stays in the Local rig's unscaled space.
	Pilot->SourceScale = 1.2;
	SecondDriver->SetWorldScale3D(FVector(1.2));
	TestTrue(TEXT("scaled host adopted"),Pilot->AdoptDriver(SecondDriver,Error));
	TestTrue(TEXT("pilot draws at the instance scale"),Pilot->GetComponentScale().Equals(FVector(1.2),0.0001));
	SecondDriver->SetWorldScale3D(FVector::OneVector);
	Pilot->SourceScale = 1.0;
	TestTrue(TEXT("unscaled host adopted again"),Pilot->AdoptDriver(SecondDriver,Error));
	First->Destroy();
	TestTrue(TEXT("old actor destruction does not destroy pilot"),IsValid(Pilot) && Pilot->IsRegistered() && !Carrier->IsActorBeingDestroyed());
	Second->Destroy();
	TestTrue(TEXT("current actor destruction does not destroy pilot"),IsValid(Pilot) && Pilot->IsRegistered());
	TestTrue(TEXT("missing host hides pilot without failing"),Pilot->AdoptDriver(nullptr,Error));
	TestFalse(TEXT("absent host leaves no ghost visible"),Pilot->IsVisible());
	ASkeletalMeshActor* Third = World->SpawnActor<ASkeletalMeshActor>(Spawn);
	auto* ThirdDriver = Third->GetSkeletalMeshComponent();
	ThirdDriver->SetSkeletalMesh(Mesh);
	ThirdDriver->SetCastShadow(false);
	TestTrue(TEXT("pilot resumes after host retirement"),Pilot->AdoptDriver(ThirdDriver,Error));
	TestTrue(TEXT("pilot visible again"),Pilot->IsVisible());
	TestEqual(TEXT("a fresh host with no glow clears the old one"),Pilot->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient],0.0f);
	Pilot->TickComponent(0,LEVELTICK_All,nullptr);
	TestFalse(TEXT("no committed Remastered owner hides replacement"),Pilot->IsVisible());
	TestTrue(TEXT("rendition gate restores original driver"),ThirdDriver->bRenderInMainPass);
	TestTrue(TEXT("gate releases driver for a fresh later adoption"),!Pilot->Source.IsValid());
	TestTrue(TEXT("driver can be adopted again after rendition switch"),Pilot->AdoptDriver(ThirdDriver,Error));
	Carrier->Destroy();
	TestTrue(TEXT("turning pilot off restores current driver"),ThirdDriver->bRenderInMainPass);
	TestFalse(TEXT("original shadow setting restored"),ThirdDriver->CastShadow);
	TestFalse(TEXT("turning pilot off preserves current game host"),Third->IsActorBeingDestroyed());
	return true;
}

// ac_object_shot finds the pilot drawing a creature from its own host actor (#3180).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotPresentingTest,
	"AcBridge.CreaturePilot.Presenting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotPresentingTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Data;
	FString Error;
	if (!AcReadCreaturePilotPayload(PilotSyntheticPayload(),Data,Error)) { return false; }
	USkeleton* Skeleton = nullptr;
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(TEXT("synthetic driver mesh"),Mesh)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,
		true,ERHIFeatureLevel::Num,&Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	AActor* Carrier = World->SpawnActor<AActor>(Spawn);
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>(Carrier,NAME_None,RF_Transient);
	Carrier->SetRootComponent(Pilot);
	Pilot->SetSkeletalMesh(Mesh);
	Pilot->SourceMesh = Mesh;
	Pilot->SourceReference = Mesh->GetRefSkeleton();
	Pilot->TargetObjectId = 42;
	Pilot->SetVisibility(false);
	Pilot->RegisterComponent();
	ASkeletalMeshActor* Host = World->SpawnActor<ASkeletalMeshActor>(Spawn);
	USkeletalMeshComponent* Driver = Host->GetSkeletalMeshComponent();
	Driver->SetSkeletalMesh(Mesh);
	TestNull(TEXT("a prepared pilot that has not adopted its source presents nothing"),
		UAcCreaturePilotComponent::FindPresenting(*World,42));
	TestTrue(TEXT("source adopted"),Pilot->AdoptDriver(Driver,Error));
	TestTrue(TEXT("the presenting pilot is found by its target"),UAcCreaturePilotComponent::FindPresenting(*World,42) == Pilot);
	TestNull(TEXT("another object has no pilot"),UAcCreaturePilotComponent::FindPresenting(*World,43));
	TestNull(TEXT("no object id has no pilot"),UAcCreaturePilotComponent::FindPresenting(*World,0));
	Host->SetActorHiddenInGame(true);
	TestTrue(TEXT("hidden source adopted"),Pilot->AdoptDriver(Driver,Error));
	TestNull(TEXT("a pilot hidden with its creature presents nothing"),UAcCreaturePilotComponent::FindPresenting(*World,42));
	Host->SetActorHiddenInGame(false);
	TestTrue(TEXT("source shown again"),Pilot->AdoptDriver(Driver,Error));
	Pilot->Fail(TEXT("test failure"));
	TestNull(TEXT("a failed pilot hands the creature back to its source"),UAcCreaturePilotComponent::FindPresenting(*World,42));
	TestTrue(TEXT("the source draws again"),Driver->bRenderInMainPass);
	Carrier->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotFitTest,
	"AcBridge.CreaturePilot.SyntheticFit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotFitTest::RunTest(const FString& Parameters)
{
	// These cases set lone head, hand and foot targets far past the parts that carry them, to drive the attached
	// solver's reach limits; with seams on such a target is a part out of its socket and comes away instead
	// (AcCreaturePilotSeamsTests).
	IConsoleVariable* Seams = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.CreaturePilot.Seams"));
	if (!TestNotNull(TEXT("seams console variable"),Seams)) { return false; }
	const int32 PreviousSeams = Seams->GetInt();
	Seams->Set(0,ECVF_SetByCode);
	ON_SCOPE_EXIT { Seams->Set(PreviousSeams,ECVF_SetByCode); };
	FAcRuntimeSkeletalMeshData Data;
	const TCHAR* Names[] = {TEXT("Hips"),TEXT("Spine"),TEXT("Spine01"),TEXT("Spine02"),TEXT("neck"),TEXT("Head"),TEXT("head_end"),TEXT("headfront"),
		TEXT("LeftShoulder"),TEXT("LeftArm"),TEXT("LeftForeArm"),TEXT("LeftHand"),TEXT("LeftHand_End"),
		TEXT("RightShoulder"),TEXT("RightArm"),TEXT("RightForeArm"),TEXT("RightHand"),TEXT("RightHand_End"),
		TEXT("LeftUpLeg"),TEXT("LeftLeg"),TEXT("LeftFoot"),TEXT("LeftToeBase"),TEXT("LeftToe_end"),
		TEXT("RightUpLeg"),TEXT("RightLeg"),TEXT("RightFoot"),TEXT("RightToeBase"),TEXT("RightToe_end")};
	const int32 Parents[] = {-1,0,1,2,3,4,5,5,3,8,9,10,11,3,13,14,15,16,0,18,19,20,21,0,23,24,25,26};
	TArray<FTransform> Rest;
	for (int32 Index = 0; Index < 28; ++Index)
	{
		FVector Position(0,0,5);
		if (Index == 0) { Position = FVector(0,0,90); }
		if (Index == 8 || Index == 13) { Position = FVector(Index == 8 ? 10 : -10,0,3); }
		if (Index == 9 || Index == 14) { Position = FVector(Index == 9 ? 5 : -5,0,0); }
		if (Index == 10 || Index == 15) { Position = FVector(Index == 10 ? 20 : -20,4,-5); }
		if (Index == 11 || Index == 16) { Position = FVector(Index == 11 ? 18 : -18,-4,-6); }
		if (Index == 18 || Index == 23) { Position = FVector(Index == 18 ? 10 : -10,0,-5); }
		if (Index == 19 || Index == 24) { Position = FVector(0,8,-40); }
		if (Index == 20 || Index == 25) { Position = FVector(0,-8,-40); }
		if (Index == 21 || Index == 26 || Index == 22 || Index == 27) { Position = FVector(0,10,0); }
		Data.Bones.Add({Names[Index],Parents[Index],FTransform(Position)});
		Rest.Add(Parents[Index] >= 0 ? Data.Bones.Last().Pose * Rest[Parents[Index]] : Data.Bones.Last().Pose);
	}
	const int32 PartToAuthored[] = {0,3,9,10,11,14,15,16,18,19,20,23,24,25,5,21,26};
	TArray<FTransform> Bind;
	for (const int32 Bone : PartToAuthored) { Bind.Add(Rest[Bone]); }
	for (const int32 Foot : {20,25})
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = FVector3f(Rest[Foot].GetTranslation()-FVector(0,0,5));
		Vertex.BoneIndex = Foot; Data.Vertices.Add(Vertex);
	}
	FAcCreaturePilotFit Fit;
	FString Error;
	if (!TestTrue(TEXT("synthetic calibration"),Fit.Initialize(Data,Bind,Error))) { return false; }
	TArray<FTransform> Result;
	if (!TestTrue(TEXT("reference calibration before endpoint fitting"),Fit.Solve(Bind,Result,Error,false,false))) { return false; }
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{ TestTrue(FString::Printf(TEXT("reference identity bone %d"),Bone),Result[Bone].Equals(Rest[Bone],0.0001)); }
	TArray<FTransform> Backward = Bind;
	Backward[1].SetRotation(FQuat(FVector::ForwardVector,FMath::DegreesToRadians(15.0)));
	TArray<FTransform> BeforeLean, AfterLean;
	TestTrue(TEXT("uncorrected backward torso solves"),Fit.Solve(Backward,BeforeLean,Error,false));
	TestTrue(TEXT("live head target solves"),Fit.Solve(Backward,AfterLean,Error));
	TestTrue(TEXT("head moves forward toward authored toe direction"),AfterLean[5].GetTranslation().Y > BeforeLean[5].GetTranslation().Y);
	TestTrue(TEXT("head orientation remains animation-driven"),AfterLean[5].GetRotation().Equals(BeforeLean[5].GetRotation(),0.000001));
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{
		if (Bone == 0 || Bone >= 18)
		{ TestTrue(TEXT("torso correction leaves pelvis and legs identical"),AfterLean[Bone].Equals(BeforeLean[Bone],0.000001)); }
		if (Parents[Bone] >= 0)
		{
			const double BeforeLength = FVector::Distance(BeforeLean[Bone].GetTranslation(),BeforeLean[Parents[Bone]].GetTranslation());
			const double AfterLength = FVector::Distance(AfterLean[Bone].GetTranslation(),AfterLean[Parents[Bone]].GetTranslation());
			TestTrue(TEXT("torso correction preserves authored segment lengths"),FMath::Abs(BeforeLength-AfterLength) < 0.0001);
		}
	}
	// Retail's idle breathes by dropping the chest and head parts without turning them; the
	// upper body must follow that bob, and the pelvis and legs must not.
	TArray<FTransform> Breath = Bind, Breathing, Still;
	for (const int32 Part : {1,14}) { Breath[Part].AddToTranslation(FVector(0,0,-2)); }
	TestTrue(TEXT("still reference solves"),Fit.Solve(Bind,Still,Error,true,false));
	TestTrue(TEXT("breathing chest solves"),Fit.Solve(Breath,Breathing,Error,true,false));
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{
		const bool bUpperBody = Bone >= 1 && Bone < 18;
		TestTrue(bUpperBody ? TEXT("upper body follows the chest bob") : TEXT("chest bob leaves pelvis and legs"),
			Breathing[Bone].GetTranslation().Equals(Still[Bone].GetTranslation()-(bUpperBody ? FVector(0,0,2) : FVector::ZeroVector),0.0001));
	}
	TArray<FTransform> Reachable = Bind;
	const FVector HeadVector = Rest[5].GetTranslation()-Rest[0].GetTranslation();
	const FVector HeadTarget = Rest[0].GetTranslation()+FQuat(FVector::ForwardVector,FMath::DegreesToRadians(-35.0)).RotateVector(HeadVector);
	Reachable[14].SetTranslation(HeadTarget);
	TestTrue(TEXT("reachable head target solves"),Fit.Solve(Reachable,AfterLean,Error));
	TestTrue(TEXT("reachable head position matches live target"),AfterLean[5].GetTranslation().Equals(HeadTarget,0.0001));
	Reachable[14].SetTranslation(Rest[0].GetTranslation()+(HeadTarget-Rest[0].GetTranslation())*2.0);
	TestTrue(TEXT("distant head target fits without stretching"),Fit.Solve(Reachable,AfterLean,Error));
	TestTrue(TEXT("head reach stays authored when target is farther away"),AfterLean[5].GetTranslation().Equals(HeadTarget,0.0001));
	// Lengthened legs lift the authored pelvis above the Local one. The upper body must
	// follow the Local pelvis-to-head direction rather than pitch over to reach a head
	// at Local height (a pelvis-to-head line 45 deg forward would become about 72 deg).
	TArray<FTransform> ShortLegBind = Bind;
	for (const int32 Part : {0,8,11}) { ShortLegBind[Part].AddToTranslation(FVector(0,0,-20)); }
	FAcCreaturePilotFit LongLegFit;
	if (!TestTrue(TEXT("lengthened-leg calibration"),LongLegFit.Initialize(Data,ShortLegBind,Error))) { return false; }
	TArray<FTransform> Hunched = ShortLegBind, LongLegPose;
	Hunched[14].SetTranslation(ShortLegBind[0].GetTranslation()+FVector(0,30,30));
	TestTrue(TEXT("lengthened-leg head target solves"),LongLegFit.Solve(Hunched,LongLegPose,Error,true,false));
	TestTrue(TEXT("lengthened legs keep the Local pelvis-to-head direction"),
		(LongLegPose[5].GetTranslation()-LongLegPose[0].GetTranslation()).GetSafeNormal().Equals(FVector(0,1,1).GetSafeNormal(),0.0001));
	TArray<FTransform> HandPose = Bind, WithoutHands, WithHands;
	HandPose[4].SetTranslation(Rest[9].GetTranslation()+FVector(-10,20,-10));
	HandPose[7].SetTranslation(Rest[14].GetTranslation()+FVector(10,20,-10));
	TestTrue(TEXT("hand comparison baseline solves"),Fit.Solve(HandPose,WithoutHands,Error,true,false));
	TestTrue(TEXT("both live hand targets solve"),Fit.Solve(HandPose,WithHands,Error));
	for (const int32 Hand : {11,16})
	{
		const int32 Upper = Hand == 11 ? 9 : 14, Lower = Upper+1;
		const double FirstLength = FVector::Distance(Rest[Upper].GetTranslation(),Rest[Lower].GetTranslation());
		const double SecondLength = FVector::Distance(Rest[Lower].GetTranslation(),Rest[Hand].GetTranslation());
		const double Reach = FMath::Sqrt(FirstLength*FirstLength+SecondLength*SecondLength+
			2*FirstLength*SecondLength*FMath::Cos(FMath::DegreesToRadians(5.0)));
		const FVector Target = HandPose[Hand == 11 ? 4 : 7].GetTranslation();
		const FVector Inward = (Rest[Upper].GetTranslation()-Target).GetSafeNormal();
		TestTrue(TEXT("reachable grip draws inward by authored adjustment"),
			WithHands[Hand].GetTranslation().Equals(Target+Inward*(0.12*Reach),0.0001));
		FVector HandAxis = (WithHands[Hand+1].GetTranslation()-WithHands[Hand].GetTranslation()).GetSafeNormal();
		if (Hand == 11)
		{
			// Check the soft limit around the requested inward pose, undoing its
			// eight-degree hand-local bias rather than treating it as a fitting error.
			const FQuat Rotation = WithHands[Hand].GetRotation();
			HandAxis = Rotation.RotateVector(FQuat(FVector(1,0,0),FMath::DegreesToRadians(8.0)).RotateVector(
				Rotation.UnrotateVector(HandAxis)));
		}
		const FVector ForearmAxis = (WithHands[Hand].GetTranslation()-WithHands[Lower].GetTranslation()).GetSafeNormal();
		TestTrue(TEXT("fitted wrist stays within authored bend limit"),
			FVector::DotProduct(HandAxis,ForearmAxis) >= FMath::Cos(FMath::DegreesToRadians(Hand == 11 ? 5.0 : 15.0))-0.000001);
	}
	FAcCreaturePilotFitSettings Preview;
	Preview.ElbowSwivelDegrees[1] = 25;
	TArray<FTransform> PreviewPose;
	// The swivel turns a hanging arm's bend and leaves a raised or level arm on retail's plane.
	TArray<FTransform> HangingPose = Bind, Hanging, HangingSwivel;
	HangingPose[7].SetTranslation(Rest[14].GetTranslation()+FVector(-5,5,-30));
	TestTrue(TEXT("hanging arm solves"), Fit.Solve(HangingPose,Hanging,Error));
	TestTrue(TEXT("hanging arm with elbow swivel solves"), Fit.Solve(HangingPose,HangingSwivel,Error,true,true,Preview));
	TestTrue(TEXT("elbow swivel preserves wrist target"), HangingSwivel[16].GetTranslation().Equals(Hanging[16].GetTranslation(),0.0001));
	TestFalse(TEXT("elbow swivel moves a hanging elbow"), HangingSwivel[15].GetTranslation().Equals(Hanging[15].GetTranslation(),0.0001));
	TestTrue(TEXT("a hanging hand is not drawn toward the shoulder"),
		Hanging[16].GetTranslation().Equals(HangingPose[7].GetTranslation(),0.001));
	// A level hand near full reach is drawn toward the shoulder by the authored pull-in; 0 lands it.
	FAcCreaturePilotFitSettings NoPull;
	NoPull.HandPullIn = 0;
	TArray<FTransform> Landed;
	TestTrue(TEXT("no pull-in solves"), Fit.Solve(HandPose,Landed,Error,true,true,NoPull));
	TestTrue(TEXT("no pull-in lands a reachable hand on its target"),
		Landed[16].GetTranslation().Equals(HandPose[7].GetTranslation(),0.001));
	// A bow arm beyond reach: holding a launcher, the right hand keeps the client's spread to the left.
	TArray<FTransform> Draw = Bind, Apart, Spread;
	const double LeftReach = FVector::Distance(Rest[9].GetTranslation(),Rest[10].GetTranslation())+
		FVector::Distance(Rest[10].GetTranslation(),Rest[11].GetTranslation());
	Draw[4].SetTranslation(Rest[9].GetTranslation()+FVector(LeftReach*0.4,LeftReach*1.2,0));
	Draw[7].SetTranslation(Rest[14].GetTranslation()+FVector(10,30,0));
	FAcCreaturePilotFitSettings Launcher = NoPull;
	Launcher.bKeepHandSpread = true;
	TestTrue(TEXT("draw solves with the hands apart"), Fit.Solve(Draw,Apart,Error,true,true,NoPull));
	TestTrue(TEXT("draw solves keeping the spread"), Fit.Solve(Draw,Spread,Error,true,true,Launcher));
	const FVector ClientSpread = Draw[7].GetTranslation()-Draw[4].GetTranslation();
	TestTrue(TEXT("the left hand falls short of an out-of-reach bow target"),
		FVector::Distance(Spread[11].GetTranslation(),Draw[4].GetTranslation()) > 1.0);
	TestTrue(TEXT("the right hand keeps the client's spread to the left"),
		(Spread[16].GetTranslation()-Spread[11].GetTranslation()).Equals(ClientSpread,0.01));
	TestTrue(TEXT("without a launcher the right hand keeps its own target"),
		Apart[16].GetTranslation().Equals(Draw[7].GetTranslation(),0.01));
	// On a launcher each hand keeps the Local hand's rotation (no wrist limit, no left tilt), so a
	// nocked arrow keeps its angle to the bow: a wrist bent far from the forearm is not straightened.
	TArray<FTransform> Bent = Draw, Straightened, Kept;
	const FQuat WristBend(FVector::UpVector,FMath::DegreesToRadians(60.0));
	Bent[7].SetRotation((WristBend*Bind[7].GetRotation()).GetNormalized());
	TestTrue(TEXT("bent wrist solves"), Fit.Solve(Bent,Straightened,Error,true,true,NoPull));
	TestTrue(TEXT("bent wrist solves on a launcher"), Fit.Solve(Bent,Kept,Error,true,true,Launcher));
	const FQuat KeptChange = Kept[16].GetRotation()*Spread[16].GetRotation().Inverse();
	TestTrue(TEXT("on a launcher the hand takes the Local wrist bend whole"), KeptChange.Equals(WristBend,0.001));
	TestFalse(TEXT("without one the wrist limit straightens it"),
		(Straightened[16].GetRotation()*Apart[16].GetRotation().Inverse()).Equals(WristBend,0.001));
	TestTrue(TEXT("preview elbow adjustment solves"), Fit.Solve(HandPose,PreviewPose,Error,true,true,Preview));
	TestTrue(TEXT("elbow swivel leaves a level arm on retail's bend plane"), PreviewPose[15].GetTranslation().Equals(WithHands[15].GetTranslation(),0.0001));
	Preview.HandOffset[1] = FVector(2,0,0);
	TestTrue(TEXT("preview hand adjustment solves"), Fit.Solve(HandPose,PreviewPose,Error,true,true,Preview));
	TestFalse(TEXT("hand control moves wrist"), PreviewPose[16].Equals(WithHands[16],0.0001));
	TestTrue(TEXT("right preview leaves left hand unchanged"), PreviewPose[11].Equals(WithHands[11],0.0001));
	TArray<FTransform> RolledHandPose = HandPose, RolledHands;
	const FVector RightHandAxis = Rest[16].InverseTransformVectorNoScale(
		Rest[17].GetTranslation()-Rest[16].GetTranslation()).GetSafeNormal();
	const FQuat GripRoll(RightHandAxis,FMath::DegreesToRadians(30.0));
	RolledHandPose[7].SetRotation(Rest[16].GetRotation()*GripRoll);
	TestTrue(TEXT("source palm roll solves"),Fit.Solve(RolledHandPose,RolledHands,Error));
	TestTrue(TEXT("wrist correction retains source palm roll"),
		RolledHands[16].GetRotation().Equals(WithHands[16].GetRotation()*GripRoll,0.00001));
	TestTrue(TEXT("palm roll does not move wrist target"),
		RolledHands[16].GetTranslation().Equals(WithHands[16].GetTranslation(),0.000001));
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{
		if (Bone < 8 || Bone >= 18)
		{ TestTrue(TEXT("hands leave head torso and legs unchanged"),WithHands[Bone].Equals(WithoutHands[Bone],0.000001)); }
		if (Parents[Bone] >= 0)
		{
			const double Length = FVector::Distance(WithHands[Bone].GetTranslation(),WithHands[Parents[Bone]].GetTranslation());
			const double RestLength = FVector::Distance(Rest[Bone].GetTranslation(),Rest[Parents[Bone]].GetTranslation());
			TestTrue(TEXT("hands preserve independent chain lengths"),FMath::Abs(Length-RestLength) < 0.0001);
		}
	}
	HandPose[4].SetTranslation(Rest[9].GetTranslation()+FVector(0,1000,0));
	TestTrue(TEXT("unreachable hand clamps without failing the whole creature"),Fit.Solve(HandPose,WithHands,Error));
	const double ArmLength = FVector::Distance(Rest[9].GetTranslation(),Rest[10].GetTranslation())+FVector::Distance(Rest[10].GetTranslation(),Rest[11].GetTranslation());
	TestTrue(TEXT("unreachable wrist never stretches the arm"),FVector::Distance(WithHands[9].GetTranslation(),WithHands[11].GetTranslation()) < ArmLength);
	TestTrue(TEXT("unreachable wrist leaves explicit positional residual"),FVector::Distance(WithHands[11].GetTranslation(),HandPose[4].GetTranslation()) > 900);
	// Nearby targets beyond full reach must still move the wrist and elbow;
	// the previous hard clamp produced identical, nearly locked arm poses.
	TArray<FTransform> NearLimit, BeyondLimit;
	HandPose[4].SetTranslation(Rest[9].GetTranslation()+FVector(0,ArmLength,0));
	TestTrue(TEXT("full reach target softens"),Fit.Solve(HandPose,NearLimit,Error));
	HandPose[4].SetTranslation(Rest[9].GetTranslation()+FVector(0,ArmLength+1.0,0));
	TestTrue(TEXT("nearby beyond reach target softens"),Fit.Solve(HandPose,BeyondLimit,Error));
	const double NearDistance = FVector::Distance(NearLimit[9].GetTranslation(),NearLimit[11].GetTranslation());
	const double BeyondDistance = FVector::Distance(BeyondLimit[9].GetTranslation(),BeyondLimit[11].GetTranslation());
	TestTrue(TEXT("soft reach retains response without stretching"),BeyondDistance > NearDistance+0.01 && BeyondDistance < ArmLength);
	TestFalse(TEXT("elbow continues moving near full extension"),NearLimit[10].GetTranslation().Equals(BeyondLimit[10].GetTranslation(),0.001));
	TestTrue(TEXT("soft reach keeps meaningful elbow flexion"),NearDistance < ArmLength*0.97);
	for (const int32 Bone : {10,11})
	{
		const double Length = FVector::Distance(BeyondLimit[Bone].GetTranslation(),BeyondLimit[Parents[Bone]].GetTranslation());
		const double RestLength = FVector::Distance(Rest[Bone].GetTranslation(),Rest[Parents[Bone]].GetTranslation());
		TestTrue(TEXT("soft reach preserves arm segment lengths"),FMath::Abs(Length-RestLength) < 0.0001);
	}
	HandPose[4].SetTranslation(Rest[9].GetTranslation());
	TestFalse(TEXT("coincident shoulder target rejected rather than inventing direction"),Fit.Solve(HandPose,WithHands,Error));
	TArray<FTransform> Translated = Bind;
	for (FTransform& Part : Translated) { Part.AddToTranslation(FVector(20,0,0)); }
	TestTrue(TEXT("source translation solve"),Fit.Solve(Translated,Result,Error));
	TestTrue(TEXT("source root movement retained"),Result[0].GetTranslation().Equals(Rest[0].GetTranslation()+FVector(20,0,0),0.0001));
	Translated[10].AddToTranslation(FVector(10000,0,0));
	TestTrue(TEXT("unreachable foot fits without disabling creature"),Fit.Solve(Translated,Result,Error));
	TestTrue(TEXT("unreachable foot leaves positional residual"),FVector::Distance(Result[20].GetTranslation(),Translated[10].GetTranslation()) > 9000);
	auto CheckLengths = [&](const TArray<FTransform>& Pose)
	{
		for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
		{
			TestTrue(TEXT("transition pose remains valid"),Pose[Bone].IsValid());
			if (Parents[Bone] >= 0)
			{
				const double Length = FVector::Distance(Pose[Bone].GetTranslation(),Pose[Parents[Bone]].GetTranslation());
				const double RestLength = FVector::Distance(Rest[Bone].GetTranslation(),Rest[Parents[Bone]].GetTranslation());
				TestTrue(TEXT("transition preserves authored segment lengths"),FMath::Abs(Length-RestLength) < 0.0001);
			}
		}
	};
	CheckLengths(Result);
	// The synthetic legs rest bent (about 23 deg at the knee), as a hunched creature's are authored in its
	// bent-knee bind. A clip that rises on planted feet needs them straighter than that: the pelvis must
	// follow the Local one up rather than be held down at the rest bend, which crouched every such clip.
	TArray<FTransform> Rising = Bind, Risen;
	for (int32 Part = 0; Part < Rising.Num(); ++Part)
	{
		if (Part != 10 && Part != 13 && Part != 15 && Part != 16) { Rising[Part].AddToTranslation(FVector(0,0,1.2)); }
	}
	if (TestTrue(TEXT("rising pelvis on planted feet solves"),Fit.Solve(Rising,Risen,Error,false,false)))
	{
		TestTrue(TEXT("pelvis follows the Local pelvis up past the rest knee bend"),
			Risen[0].GetTranslation().Equals(Rest[0].GetTranslation()+FVector(0,0,1.2),0.001));
		const double RestFlex = FMath::RadiansToDegrees(FMath::Acos(FVector::DotProduct(
			(Rest[19].GetTranslation()-Rest[18].GetTranslation()).GetSafeNormal(),(Rest[20].GetTranslation()-Rest[19].GetTranslation()).GetSafeNormal())));
		const double RisenFlex = FMath::RadiansToDegrees(FMath::Acos(FVector::DotProduct(
			(Risen[19].GetTranslation()-Risen[18].GetTranslation()).GetSafeNormal(),(Risen[20].GetTranslation()-Risen[19].GetTranslation()).GetSafeNormal())));
		TestTrue(TEXT("the knee straightens past its rest bend"),RisenFlex < RestFlex-1.0);
		CheckLengths(Risen);
	}
	// Synthetic falls in either direction, then recovery. No retail poses persisted.
	for (const double Degrees : {0.0,30.0,60.0,90.0,120.0,90.0,60.0,30.0,0.0,-30.0,-60.0,-90.0})
	{
		const FQuat Turn(FVector::ForwardVector,FMath::DegreesToRadians(Degrees));
		TArray<FTransform> Falling = Bind;
		for (FTransform& Part : Falling)
		{
			Part.SetTranslation(Turn.RotateVector(Part.GetTranslation()-Bind[0].GetTranslation())+FVector(0,0,30));
			Part.SetRotation(Turn*Part.GetRotation());
		}
		if (TestTrue(TEXT("falling and recovery poses fit"),Fit.Solve(Falling,Result,Error))) { CheckLengths(Result); }
	}
	for (const FVector Target : {Rest[18].GetTranslation(),FVector(10,0,500),FVector(10,0,-500)})
	{
		TArray<FTransform> Extreme = Bind;
		Extreme[10].SetTranslation(Target);
		const bool bSolved = Fit.Solve(Extreme,Result,Error);
		if (TestTrue(FString::Printf(TEXT("close and incompatible-height foot targets fit: %s"),*Error),bSolved)) { CheckLengths(Result); }
	}
	TestTrue(TEXT("standing pose recovers after extremes"),Fit.Solve(Bind,Result,Error,false,false));
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{ TestTrue(TEXT("standing baseline unaffected"),Result[Bone].Equals(Rest[Bone],0.0001)); }
	TArray<FTransform> Invalid = Bind;
	Invalid[10].SetTranslation(FVector(std::numeric_limits<double>::quiet_NaN(),0,0));
	TestFalse(TEXT("nonfinite input remains rejected"),Fit.Solve(Invalid,Result,Error));
	const FAcRuntimeSkinnedVertex ThirdVertex = Data.Vertices[0];
	Data.Vertices.Add(ThirdVertex);
	Data.Vertices.Last().Position.Y += 1;
	Data.Indices = {0,1,2};
	USkeleton* Skeleton = nullptr;
	USkeletalMesh* RuntimeMesh = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(TEXT("synthetic recovery mesh"),RuntimeMesh)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,
		true,ERHIFeatureLevel::Num,&Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	AActor* Carrier = World->SpawnActor<AActor>(Spawn);
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>(Carrier,NAME_None,RF_Transient);
	Carrier->SetRootComponent(Pilot);
	Pilot->SetSkeletalMesh(RuntimeMesh);
	Pilot->RegisterComponent();
	TestTrue(TEXT("recovery fit initialized"),Pilot->InitializeFit(Data,Bind,Error));
	TestTrue(TEXT("component accepts initial pose"),Pilot->ApplyPose(Bind));
	// #2458: the runtime mesh has no physics asset, so its bounds must grow to every fitted
	// pose. Moving the source root carries the left foot's sole vertex out of the rest box.
	const FBox RestBox = RuntimeMesh->GetBounds().GetBox();
	TArray<FTransform> Moved = Bind;
	for (FTransform& Part : Moved) { Part.AddToTranslation(FVector(0,40,0)); }
	TestTrue(TEXT("moved source pose solves"),Pilot->ApplyPose(Moved));
	const FVector MovedSole = Pilot->GetBoneTransformByName(TEXT("LeftFoot"),EBoneSpaces::ComponentSpace).TransformPosition(FVector(0,0,-5));
	TestFalse(TEXT("moved sole leaves the rest box"),RestBox.IsInsideOrOn(MovedSole));
	TestTrue(TEXT("mesh bounds grow to the fitted pose"),RuntimeMesh->GetBounds().GetBox().IsInsideOrOn(MovedSole));
	TestTrue(TEXT("pilot render bounds hold the posed vertex"),Pilot->Bounds.GetBox().IsInsideOrOn(Pilot->GetComponentTransform().TransformPosition(MovedSole)));
	TestTrue(TEXT("rest pose returns"),Pilot->ApplyPose(Bind));
	TestTrue(TEXT("bounds never shrink back to the rest box"),RuntimeMesh->GetBounds().GetBox().IsInsideOrOn(MovedSole));
	const TArray<FTransform> Accepted = Pilot->LastPose;
	TestFalse(TEXT("component holds invalid transition pose"),Pilot->ApplyPose(Invalid));
	TestTrue(TEXT("pose rejection is recoverable"),Pilot->bWaitingForPose && !Pilot->bFailed);
	TestEqual(TEXT("last good pose retained"),Pilot->LastPose.Num(),Accepted.Num());
	for (int32 Part = 0; Part < Accepted.Num(); ++Part)
	{ TestTrue(TEXT("invalid pose never replaces accepted pose"),Pilot->LastPose[Part].Equals(Accepted[Part],0)); }
	TestTrue(TEXT("component recovers even to identical last good pose"),Pilot->ApplyPose(Bind));
	TestFalse(TEXT("recovered component no longer waiting"),Pilot->bWaitingForPose);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotSetupTest,
	"AcBridge.CreaturePilot.SetupMapping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotSetupTest::RunTest(const FString& Parameters)
{
	AcObject Object{};
	Object.object_id = 10; Object.setup_id = 20; Object.cell_id = 30;
	TestTrue(TEXT("explicit setup matches creature"),UAcCreaturePilotSetComponent::Matches(Object,20,99));
	Object.object_id = 11;
	TestTrue(TEXT("new corpse identity uses same setup mapping"),UAcCreaturePilotSetComponent::Matches(Object,20,99));
	TestFalse(TEXT("other setup unaffected"),UAcCreaturePilotSetComponent::Matches(Object,21,99));
	TestFalse(TEXT("local player excluded"),UAcCreaturePilotSetComponent::Matches(Object,20,11));
	Object.weenie_class_id = 193;
	TestTrue(TEXT("first variant matches its template"),UAcCreaturePilotSetComponent::Matches(Object,20,99,193));
	TestFalse(TEXT("second variant cannot replace first"),UAcCreaturePilotSetComponent::Matches(Object,20,99,1464));
	Object.weenie_class_id = 1464;
	TestTrue(TEXT("second variant matches its template"),UAcCreaturePilotSetComponent::Matches(Object,20,99,1464));
	TestFalse(TEXT("first variant cannot replace second"),UAcCreaturePilotSetComponent::Matches(Object,20,99,193));
	Object.weenie_class_id = 0;
	TestFalse(TEXT("unknown template keeps Local presentation"),UAcCreaturePilotSetComponent::Matches(Object,20,99,193));
	// #1526: a corpse is the generic Corpse template carrying its creature's appearance.
	FSHAHash Servant, Robber;
	Servant.Hash[0] = 1; Robber.Hash[0] = 2;
	Object.weenie_class_id = AcCorpseWeenieClassId;
	TestFalse(TEXT("generic corpse template is not the creature template"),UAcCreaturePilotSetComponent::Matches(Object,20,99,1631));
	TestTrue(TEXT("corpse carrying the template's appearance matches"),
		UAcCreaturePilotSetComponent::Matches(Object,20,99,1631,&Servant,&Servant));
	TestFalse(TEXT("sibling's corpse cannot take this template"),
		UAcCreaturePilotSetComponent::Matches(Object,20,99,1631,&Servant,&Robber));
	TestFalse(TEXT("corpse of unknown appearance keeps Local presentation"),
		UAcCreaturePilotSetComponent::Matches(Object,20,99,1631,&Servant,nullptr));
	TestFalse(TEXT("row without a corpse appearance leaves corpses Local"),
		UAcCreaturePilotSetComponent::Matches(Object,20,99,1631,nullptr,&Servant));
	TestFalse(TEXT("corpse appearance cannot cross setups"),
		UAcCreaturePilotSetComponent::Matches(Object,21,99,1631,&Servant,&Servant));
	Object.weenie_class_id = 1464;
	TestFalse(TEXT("appearance never overrides a living template"),
		UAcCreaturePilotSetComponent::Matches(Object,20,99,1631,&Servant,&Servant));
	Object.cell_id = 0;
	TestFalse(TEXT("contained or absent object excluded"),UAcCreaturePilotSetComponent::Matches(Object,20,99));
	UAcCreaturePilotSetComponent* Set = NewObject<UAcCreaturePilotSetComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	Set->ClearFlags(RF_Transient);
	TArray<uint8> Bytes;
	FMemoryWriter Archive(Bytes,true);
	Set->Serialize(Archive);
	TestTrue(TEXT("setup manager cannot persist instance bindings"),Archive.IsError());
	TestEqual(TEXT("no instance bindings written"),Bytes.Num(),0);
	Set->SetFlags(RF_Transient);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotRegistrationTest,
	"AcBridge.CreaturePilot.Registration", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotRegistrationTest::RunTest(const FString& Parameters)
{
	const FString Row = TEXT(R"({"setup_id":"0x02000009","directory":"../out/independent-intake"})");
	const FString Valid = TEXT("{\"version\":1,\"replacements\":[")+Row+TEXT("]}");
	TMap<uint64,FAcCreaturePilotRegistration> Registrations;
	FString Error;
	TestTrue(TEXT("independent intake registration accepted"),AcReadCreaturePilotRegistrations(Valid,Registrations,Error));
	TestEqual(TEXT("setup maps to authored path"),Registrations.FindRef(0x02000009).Directory,FString(TEXT("../out/independent-intake")));
	TestFalse(TEXT("ambiguous duplicate setup rejected"),AcReadCreaturePilotRegistrations(
		TEXT("{\"version\":1,\"replacements\":[")+Row+TEXT(",")+Row+TEXT("]}"),Registrations,Error));
	TestTrue(TEXT("failed registration cannot partially activate"),Registrations.IsEmpty());
	TestFalse(TEXT("other resource type rejected"),AcReadCreaturePilotRegistrations(Valid.Replace(TEXT("02000009"),TEXT("03000009")),Registrations,Error));
	TestFalse(TEXT("invalid ID rejected"),AcReadCreaturePilotRegistrations(Valid.Replace(TEXT("02000009"),TEXT("0200000G")),Registrations,Error));
	TestFalse(TEXT("future version rejected"),AcReadCreaturePilotRegistrations(Valid.Replace(TEXT("\"version\":1"),TEXT("\"version\":6")),Registrations,Error));
	TestFalse(TEXT("extra pose fields not accepted"),AcReadCreaturePilotRegistrations(
		Valid.Replace(TEXT("\"directory\":"),TEXT("\"local_pose\":[],\"directory\":")),Registrations,Error));
	TestTrue(TEXT("registration can be loaded again for a new world"),AcReadCreaturePilotRegistrations(Valid,Registrations,Error));
	const FString Variants = TEXT(R"({"version":2,"replacements":[{"setup_id":"0x02000009","weenie_class_id":193,"directory":"first"},{"setup_id":"0x02000009","weenie_class_id":1464,"directory":"second"}]})");
	TMap<uint64,FAcCreaturePilotRegistration> Exact;
	TestTrue(TEXT("shared setup supports distinct variants"),AcReadCreaturePilotRegistrations(Variants,Exact,Error));
	TestEqual(TEXT("two exact selectors"),Exact.Num(),2);
	TestEqual(TEXT("first retained"),Exact.FindRef(AcCreaturePilotRegistrationKey(0x02000009,193)).Directory,FString(TEXT("first")));
	TestEqual(TEXT("second separate"),Exact.FindRef(AcCreaturePilotRegistrationKey(0x02000009,1464)).Directory,FString(TEXT("second")));
	TestFalse(TEXT("version 2 rows carry no corpse identity"),Exact.FindRef(AcCreaturePilotRegistrationKey(0x02000009,193)).CorpseAppearance.IsSet());
	AcMergeCreaturePilotRegistrations(Registrations,Exact);
	TestEqual(TEXT("local variants replace the legacy group"),Registrations.Num(),2);
	TestFalse(TEXT("no overlapping legacy owner"),Registrations.Contains(0x02000009));
	for (const TCHAR* Invalid : {TEXT("0"),TEXT("-1"),TEXT("1.5"),TEXT("4294967296"),TEXT("true")})
	{ TestFalse(TEXT("invalid class rejected"),AcReadCreaturePilotRegistrations(Variants.Replace(TEXT(":193"),*(FString(TEXT(":"))+Invalid)),Exact,Error)); }
	TestFalse(TEXT("duplicate exact selector rejected"),AcReadCreaturePilotRegistrations(Variants.Replace(TEXT(":1464"),TEXT(":193")),Exact,Error));
	TestTrue(TEXT("invalid catalog has no partial result"),Exact.IsEmpty());
	TestFalse(TEXT("generic corpse template cannot own a replacement"),
		AcReadCreaturePilotRegistrations(Variants.Replace(TEXT(":1464"),TEXT(":21")),Exact,Error));
	const FString First = TEXT("9fcf03329a6e67432ee11001df98c9188e27a3a0");
	const FString Second = TEXT("616c49e30db82324e33a72935fcfcd1bb5ca23af");
	const FString Corpses = FString::Printf(TEXT(R"({"version":3,"replacements":[{"setup_id":"0x02000009","weenie_class_id":193,"directory":"first","corpse_appearance":"%s"},{"setup_id":"0x02000009","weenie_class_id":1464,"directory":"second","corpse_appearance":"%s"}]})"),*First,*Second);
	TMap<uint64,FAcCreaturePilotRegistration> WithCorpses;
	TestTrue(TEXT("version 3 records each template's corpse appearance"),AcReadCreaturePilotRegistrations(Corpses,WithCorpses,Error));
	const TOptional<FSHAHash> Parsed = WithCorpses.FindRef(AcCreaturePilotRegistrationKey(0x02000009,193)).CorpseAppearance;
	TestTrue(TEXT("corpse appearance parsed exactly"),Parsed.IsSet() && Parsed->ToString().Equals(First,ESearchCase::IgnoreCase));
	TestFalse(TEXT("siblings sharing a corpse appearance are ambiguous"),
		AcReadCreaturePilotRegistrations(Corpses.Replace(*Second,*First),WithCorpses,Error));
	TestTrue(TEXT("ambiguous catalog has no partial result"),WithCorpses.IsEmpty());
	TestTrue(TEXT("one appearance may recur on another setup"),AcReadCreaturePilotRegistrations(
		Corpses.Replace(*Second,*First).Replace(TEXT("\"0x02000009\",\"weenie_class_id\":1464"),TEXT("\"0x0200000A\",\"weenie_class_id\":1464")),WithCorpses,Error));
	TestFalse(TEXT("version 3 requires corpse appearance"),AcReadCreaturePilotRegistrations(
		Corpses.Replace(*FString::Printf(TEXT(",\"corpse_appearance\":\"%s\""),*Second),TEXT("")),WithCorpses,Error));
	for (const FString& Invalid : {First.ToUpper(),First.LeftChop(1),First.LeftChop(1)+TEXT("g")})
	{ TestFalse(TEXT("malformed corpse appearance rejected"),AcReadCreaturePilotRegistrations(Corpses.Replace(*First,*Invalid),WithCorpses,Error)); }
	FMattekarRenditionStatusSnapshot Status;
	Status.State = EMattekarRenditionTransitionState::Idle;
	Status.RequestedGeneration = Status.CommittedGeneration = 1;
	Status.Families.Reset();
	TestFalse(TEXT("missing Characters state disables replacement"),AcCreaturePilotRemastered(Status));
	FMattekarRenditionFamilyStatus Family;
	Family.Family = EMattekarRenditionFamily::Characters;
	Family.Requested = EMattekarRenditionChoiceV1::Remastered;
	Family.Effective = EMattekarRenditionChoiceV1::Classic;
	Status.Families.Add(Family);
	TestTrue(TEXT("startup uses per-object Characters request, not global Classic summary"),AcCreaturePilotRemastered(Status));
	Status.State = EMattekarRenditionTransitionState::Preparing;
	TestFalse(TEXT("in-flight request cannot initialize replacement"),AcCreaturePilotRemastered(Status));
	UAcCharacterPresentationDomain* Domain = NewObject<UAcCharacterPresentationDomain>();
	FAcSkeletalRenditionParticipant Participant(*Domain);
	FMattekarRenditionPrepareContext Context;
	Context.TransactionToken = 1;
	Context.Request = FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Remastered);
	TSharedPtr<const FMattekarRenditionPreparedHandle> Handle;
	Participant.Prepare(Context,[&Handle](auto Ready) { Handle = Ready; },[](FName) {});
	if (!TestTrue(TEXT("participant prepared"),Handle.IsValid())) { return false; }
	TestFalse(TEXT("prepare alone cannot activate replacement"),Domain->IsCreatureReplacementRemastered());
	Participant.Commit(Context,*Handle);
	TestTrue(TEXT("commit activates independent Characters registration"),Domain->IsCreatureReplacementRemastered());
	Context.Request = FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Restored);
	Participant.Prepare(Context,[&Handle](auto Ready) { Handle = Ready; },[](FName) {});
	Participant.Abort(Context,Handle,[] {});
	TestTrue(TEXT("aborted switch retains replacement"),Domain->IsCreatureReplacementRemastered());
	Participant.Prepare(Context,[&Handle](auto Ready) { Handle = Ready; },[](FName) {});
	Participant.Commit(Context,*Handle);
	TestFalse(TEXT("Restored commit disables replacement"),Domain->IsCreatureReplacementRemastered());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotRebindTest,
	"AcBridge.CreaturePilot.AutomaticRebind", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotRebindTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Data;
	FString Error;
	if (!AcReadCreaturePilotPayload(PilotSyntheticPayload(),Data,Error)) { return false; }
	USkeleton* Skeleton = nullptr;
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(TEXT("synthetic driver"),Mesh)) { return false; }
	auto* Driver = NewObject<USkeletalMeshComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	Driver->SetSkeletalMesh(Mesh);
	auto* Pilot = NewObject<UAcCreaturePilotComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	Pilot->SourceMesh = Mesh; Pilot->SourceReference = Mesh->GetRefSkeleton();
	UAcCreaturePilotSetComponent::FInstance Instance;
	Instance.Pilot = Pilot;
	TestFalse(TEXT("healthy binding is retained"),Instance.NeedsRebind(Driver));
	Driver->SetWorldScale3D(FVector(0.95));
	TestFalse(TEXT("changed scale needs recalibration"),Pilot->RefreshSourceBinding(*Driver,Error));
	Pilot->Fail(Error);
	TestTrue(TEXT("failed live fit rebinds without an object epoch change"),Instance.NeedsRebind(Driver));
	Instance.Pilot.Reset();
	Instance.RecordRejection(*Driver);
	TestFalse(TEXT("unchanged rejected input does not retry each frame"),Instance.NeedsRebind(Driver));
	TestFalse(TEXT("absent driver waits"),Instance.NeedsRebind(nullptr));
	Driver->SetWorldScale3D(FVector::OneVector);
	TestTrue(TEXT("scale change permits retry at same epoch"),Instance.NeedsRebind(Driver));
	Instance.RecordRejection(*Driver);
	Mesh->ClearFlags(RF_Transient);
	Instance.RecordRejection(*Driver);
	TestFalse(TEXT("persistent mesh rejection waits"),Instance.NeedsRebind(Driver));
	Mesh->SetFlags(RF_Transient);
	TestTrue(TEXT("restored transient input permits retry"),Instance.NeedsRebind(Driver));
	Instance.RecordRejection(*Driver);
	USkeletalMesh* Replacement = FAcRuntimeSkeletalMesh::Build(Data,Skeleton,Error);
	if (!TestNotNull(TEXT("replacement driver mesh"),Replacement)) { return false; }
	Driver->SetSkeletalMesh(Replacement);
	TestTrue(TEXT("new mesh retries previously rejected binding"),Instance.NeedsRebind(Driver));
	Instance.Pilot = NewObject<UAcCreaturePilotComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	TestFalse(TEXT("new healthy binding retained"),Instance.NeedsRebind(Driver));
	return true;
}

// A creature fitted while its payload was Near and swapped to Far holds nothing of the Near load (#4799): the fit's
// surface, an alias into the load, kept the whole Near body alive after the swap, and the markings built from it stayed
// in a cache that never let go. They now live with the load, and a creature rebuilt on the same load finds them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotTierSwapReleaseTest,
	"AcBridge.CreaturePilot.TierSwapRelease", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotTierSwapReleaseTest::RunTest(const FString& Parameters)
{
	const FAcCreaturePilotLayout& Human = FAcCreaturePilotLayout::Human();
	const TArray<FTransform> Roles = AcCreaturePilotTestRig::RolePose();
	const FAcRuntimeSkeletalMeshData Body = AcCreaturePilotTestRig::Mesh(Roles);
	auto MakeLoad = [&Body](EAcCreaturePayloadTier Tier)
	{
		const TSharedRef<FAcCreaturePilotAuthored> Load = MakeShared<FAcCreaturePilotAuthored>();
		Load->Tier = Tier;
		Load->Bones = Body.Bones;
		Load->Surface = FAcCreaturePilotSurface::Measure(Body, {});
		Load->Split.Render = Body;
		return Load;
	};
	// What a registration hands its pilots (UAcCreaturePilotSetComponent::SharedLoad): aliases into the load.
	auto SharedOf = [](const TSharedRef<FAcCreaturePilotAuthored>& Load)
	{
		FAcCreaturePilotShared Shared;
		Shared.Surface = TSharedPtr<const FAcCreaturePilotSurface>(Load, &Load->Surface);
		Shared.Render = TSharedPtr<const FAcRuntimeSkeletalMeshData>(Load, &Load->Split.Render);
		Shared.BoundsBasis = &Load->BoundsBasis;
		Shared.Markings = Load->Markings;
		Shared.bFar = Load->Tier == EAcCreaturePayloadTier::Far;
		return Shared;
	};
	FAcRuntimeSkeletalMeshData Drawn;
	FString Error;
	if (!AcReadCreaturePilotPayload(PilotSyntheticPayload(),Drawn,Error)) { return false; }
	USkeleton* Skeleton = nullptr;
	USkeletalMesh* FarMesh = FAcRuntimeSkeletalMesh::Build(Drawn,Skeleton,Error);
	if (!TestNotNull(TEXT("far mesh"),FarMesh)) { return false; }
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	UAcCreaturePilotComponent* Rebuilt = NewObject<UAcCreaturePilotComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	TWeakPtr<FAcCreaturePilotAuthored> NearHeld;
	TWeakPtr<FAcCreaturePilotMarkingsCache> NearMarkings;
	TWeakPtr<FAcCreaturePilotAuthored> FarHeld;
	{
		const TSharedRef<FAcCreaturePilotAuthored> Near = MakeLoad(EAcCreaturePayloadTier::Near);
		const TSharedRef<FAcCreaturePilotAuthored> Far = MakeLoad(EAcCreaturePayloadTier::Far);
		NearHeld = Near;
		NearMarkings = Near->Markings;
		FarHeld = Far;
		if (!TestTrue(FString::Printf(TEXT("fitted at Near: %s"),*Error),Pilot->InitializeFit(Near->Bones,
			AcCreaturePilotTestRig::InLayout(Roles,Human),Error,Human,nullptr,nullptr,SharedOf(Near)))) { return false; }
		Pilot->SwapPayload(*FarMesh,Far->Split,SharedOf(Far));
		if (!TestTrue(FString::Printf(TEXT("rebuilt at Far: %s"),*Error),Rebuilt->InitializeFit(Far->Bones,
			AcCreaturePilotTestRig::InLayout(Roles,Human),Error,Human,nullptr,nullptr,SharedOf(Far)))) { return false; }
	}
	TestTrue(TEXT("the pilot draws Far"),Pilot->bFarPayload);
	TestFalse(TEXT("nothing of the Near load is held once the registration lets go of it"),NearHeld.IsValid());
	TestFalse(TEXT("nor its markings"),NearMarkings.IsValid());
	TestTrue(TEXT("a creature rebuilt on the load it draws shares its markings"),
		Rebuilt->MarkingsCache.IsValid() && Rebuilt->MarkingsCache == Pilot->MarkingsCache);
	TestTrue(TEXT("the Far load it draws is"),FarHeld.IsValid());
	TArray<FTransform> Pose;
	TestTrue(FString::Printf(TEXT("the fit still solves: %s"),*Error),Pilot->Fit.SolveBind(Pose,Error,Pilot->FitSettings));
	return true;
}
#endif
