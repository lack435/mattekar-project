#if WITH_EDITOR

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcStaticParticles.h"
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "UObject/UObjectGlobals.h"

static TWeakObjectPtr<AActor> GAcParticlePreviewActor;
static TWeakObjectPtr<UWorld> GAcParticlePreviewWorld;
static FDelegateHandle GAcParticlePreviewCleanup;

static void ClearAcParticlePreview(bool bDestroyActor)
{
	if (GAcParticlePreviewCleanup.IsValid())
	{
		FWorldDelegates::OnWorldCleanup.Remove(GAcParticlePreviewCleanup);
		GAcParticlePreviewCleanup.Reset();
	}
	if (AActor* Actor = GAcParticlePreviewActor.Get(); Actor && bDestroyActor) { Actor->Destroy(); }
	GAcParticlePreviewActor.Reset();
	GAcParticlePreviewWorld.Reset();
}

static void RunAcParticlePreview(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	if (Arguments.Num() == 1 && Arguments[0].Equals(TEXT("clear"), ESearchCase::IgnoreCase))
	{
		ClearAcParticlePreview(true);
		Output.Log(TEXT("particle_preview_cleared"));
		return;
	}
	FString SetupHex = Arguments.Num() == 1 ? Arguments[0] : FString();
	SetupHex.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	if (SetupHex.Len() != 8 || !SetupHex.StartsWith(TEXT("02")))
	{
		Output.Log(TEXT("Usage: ac.ParticlePreview <0200027B|0x02001661|clear> (hex setup DID)"));
		return;
	}
	for (const TCHAR Character : SetupHex)
	{
		if (!FChar::IsHexDigit(Character)) { Output.Log(TEXT("particle_preview_invalid_setup_id")); return; }
	}
	const uint32 SetupId = static_cast<uint32>(FCString::Strtoui64(*SetupHex, nullptr, 16));
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
	UAcEffectsDomain* Effects = Bridge ? Bridge->GetDomain<UAcEffectsDomain>() : nullptr;
	AActor* Camera = Bridge ? Bridge->GetFollowCameraActor() : nullptr;
	if (!World || (World->WorldType != EWorldType::Editor && World->WorldType != EWorldType::PIE) ||
		!Assets || !Effects || !Camera)
	{
		Output.Log(TEXT("particle_preview_requires_editor_bridge_and_follow_camera"));
		return;
	}
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets->GetParticlePrograms();
	const FAcParticleSetupProgram* Setup = Programs ? Programs->Setups.Find(SetupId) : nullptr;
	if (!Setup || !Setup->DefaultScript)
	{
		Output.Logf(TEXT("particle_preview_no_accepted_program setup=0x%08X"), SetupId);
		return;
	}
	ClearAcParticlePreview(true);
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.Name = MakeUniqueObjectName(World->PersistentLevel, AActor::StaticClass(),
		FName(*FString::Printf(TEXT("AcParticlePreview_%08X"), SetupId)));
	SpawnParameters.ObjectFlags = RF_Transient | RF_DuplicateTransient;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Actor = World->SpawnActor<AActor>(SpawnParameters);
	if (!Actor) { Output.Log(TEXT("particle_preview_spawn_failed")); return; }
	USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("ParticlePreviewRoot"), RF_Transient);
	Root->SetMobility(EComponentMobility::Movable);
	Actor->SetRootComponent(Root);
	Actor->AddInstanceComponent(Root);
	Root->RegisterComponent();
	Actor->SetActorEnableCollision(false);
	Actor->SetActorLabel(Actor->GetName(), false);
	Actor->Tags.Add(TEXT("AcParticlePreview"));
	const FVector Location = Camera->GetActorLocation() + Camera->GetActorForwardVector() * 500.0 -
		FVector(0.0, 0.0, 100.0);
	Actor->SetActorLocationAndRotation(Location, FRotator(0.0, Camera->GetActorRotation().Yaw, 0.0));
	GAcParticlePreviewActor = Actor;
	GAcParticlePreviewWorld = World;
	GAcParticlePreviewCleanup = FWorldDelegates::OnWorldCleanup.AddLambda(
		[](UWorld* CleanupWorld, bool, bool)
		{
			if (GAcParticlePreviewWorld.Get() == CleanupWorld) { ClearAcParticlePreview(false); }
		});
	if (UAcStaticParticleComponent* Program = Effects->AttachStaticParticleProgram(Actor, SetupId, 0, /*bExamination*/ true))
	{
		Output.Logf(TEXT("particle_preview %s location=%s"), *Program->GetStats(), *Location.ToString());
	}
	else
	{
		ClearAcParticlePreview(true);
		Output.Log(TEXT("particle_preview_program_start_failed"));
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcParticlePreviewCommand(
	TEXT("ac.ParticlePreview"),
	TEXT("Editor-only: execute an accepted static DefaultScript near the follow camera. "
		"Usage: ac.ParticlePreview <hex setup DID|clear>. Replaces the previous transient preview."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunAcParticlePreview));

#endif
