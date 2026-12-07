#pragma once

// Shared fixtures for the particle automation tests: an isolated preview world with a ready
// cube mesh, scoped diagnostic CVars, and the single-particle emitter spec. Header-only so
// the per-topic test files stay small; everything here is inline for unity builds.

#include "AcParticles.h"
#include "AcRuntimeStaticMesh.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"

namespace AcParticleComponentTestPrivate
{
	// These tests run synchronously without ticking a world. Preserve the user's diagnostic
	// settings while preventing the live editor camera or debug particle cap from affecting them.
	class FScopedParticleSettings final
	{
	public:
		FScopedParticleSettings()
		{
			CullDistance = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.ParticleCullDistanceM"));
			MaxAlive = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.ParticleMaxAlive"));
			if (CullDistance)
			{
				PreviousCullDistance = CullDistance->GetFloat();
				PreviousCullPriority = static_cast<EConsoleVariableFlags>(CullDistance->GetFlags() & ECVF_SetByMask);
				CullDistance->Set(0.0f, ECVF_SetByConsole);
			}
			if (MaxAlive)
			{
				PreviousMaxAlive = MaxAlive->GetInt();
				PreviousMaxAlivePriority = static_cast<EConsoleVariableFlags>(MaxAlive->GetFlags() & ECVF_SetByMask);
				MaxAlive->Set(0, ECVF_SetByConsole);
			}
		}

		~FScopedParticleSettings()
		{
			if (CullDistance)
			{
				if (PreviousCullPriority == ECVF_SetByConsole)
				{
					// Nine significant digits round-trip a float; Set(float) formats only six.
					CullDistance->Set(*FString::Printf(TEXT("%.9g"), PreviousCullDistance), ECVF_SetByConsole);
				}
				else
				{
					// Removing only our new priority restores the exact underlying history value
					// and its set-by priority, including the constructor default. Setting flags
					// back alone would leave a hidden high-priority override in the history.
					CullDistance->Unset(ECVF_SetByConsole);
				}
			}
			if (MaxAlive)
			{
				if (PreviousMaxAlivePriority == ECVF_SetByConsole)
				{
					MaxAlive->Set(PreviousMaxAlive, ECVF_SetByConsole);
				}
				else
				{
					MaxAlive->Unset(ECVF_SetByConsole);
				}
			}
		}

	private:
		IConsoleVariable* CullDistance = nullptr;
		IConsoleVariable* MaxAlive = nullptr;
		float PreviousCullDistance = 0.0f;
		int32 PreviousMaxAlive = 0;
		EConsoleVariableFlags PreviousCullPriority = ECVF_SetByConstructor;
		EConsoleVariableFlags PreviousMaxAlivePriority = ECVF_SetByConstructor;
	};

	class FScopedParticleWorld final
	{
	public:
		FScopedParticleWorld()
		{
			if (!GEngine)
			{
				return;
			}
			UWorld::InitializationValues Initialization;
			Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
				.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
				.SetTransactional(false).CreateFXSystem(false);
			// AcBridgeSubsystem only supports Game/PIE. This isolated world cannot connect to the
			// client, spawn mirrors, move a real player, or change the current PIE world.
			World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
				true, ERHIFeatureLevel::Num, &Initialization);
			if (World)
			{
				World->SetShouldTick(false);
				// GetFirstLocalPlayerController requires a context even when this preview world
				// deliberately has no game instance or local players. Do not change GWorld.
				GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
			}
			Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		}

		~FScopedParticleWorld()
		{
			if (World)
			{
				if (GEngine)
				{
					GEngine->DestroyWorldContext(World);
				}
				World->DestroyWorld(false);
			}
		}

		UAcParticleComponent* CreateEmitter(const FAcEmitterSpec& Spec,
			const FTransform& ParentTransform = FTransform::Identity,
			const FTransform& ParentPartRelativeToMount = FTransform::Identity)
		{
			if (!World || !Mesh)
			{
				return nullptr;
			}
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient;
			AActor* Actor = World->SpawnActor<AActor>(SpawnParameters);
			if (!Actor)
			{
				return nullptr;
			}
			USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("ParticleTestRoot"), RF_Transient);
			Root->SetMobility(EComponentMobility::Movable);
			Actor->SetRootComponent(Root);
			Actor->AddInstanceComponent(Root);
			Root->RegisterComponent();
			Root->SetWorldTransform(ParentTransform);
			UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(Actor,
				TEXT("SameLocalParticleName"), RF_Transient);
			Actor->AddInstanceComponent(Emitter);
			Emitter->SetupAttachment(Root);
			Emitter->RegisterComponent();
			FAcParticleVisual Visual;
			Visual.Mesh = Mesh;
			Emitter->InitEmitter(Spec, Visual, ParentPartRelativeToMount);
			return Emitter;
		}

		UAcParticlePrimitive* CreatePrimitive(const FAcParticleVisual& Visual)
		{
			AActor* Owner = World ? World->SpawnActor<AActor>() : nullptr;
			if (!Owner) { return nullptr; }
			UAcParticlePrimitive* Primitive = NewObject<UAcParticlePrimitive>(Owner);
			Owner->SetRootComponent(Primitive);
			Owner->AddInstanceComponent(Primitive);
			Primitive->SetVisual(Visual);
			Primitive->RegisterComponent();
			return Primitive;
		}

		UWorld* GetWorld() const { return World; }

	private:
		FScopedParticleSettings Settings;
		UWorld* World = nullptr;
		UStaticMesh* Mesh = nullptr;
	};

	inline FAcEmitterSpec MakeSingleParticleSpec()
	{
		FAcEmitterSpec Spec;
		Spec.EmitterType = 1;
		Spec.ParticleType = static_cast<int32>(EAcParticleType::Still);
		Spec.Birthrate = 10.0;
		Spec.MaxParticles = 4;
		Spec.InitialParticles = 1;
		Spec.TotalParticles = 1;
		Spec.Lifespan = 100.0;
		return Spec;
	}

	// A square in the local YZ plane facing -X: the capture tests' camera sits at the origin looking
	// down +X. The runtime particle masters are one-sided (retail culls back faces), so the front face
	// must be the authored-normal side. UE's front-face normal is Cross(P2 - P0, P1 - P0), so the
	// corners run (0, 1, 2) here. A view from +X sees the back face and draws nothing; present the
	// particle turned 180 degrees about Z to face such a camera, as a billboard would.
	inline FAcRuntimeStaticMeshData MakeCameraFacingQuad(float HalfSize)
	{
		FAcRuntimeStaticMeshData Data;
		for (const FVector3f& Position : {FVector3f(0, -HalfSize, -HalfSize), FVector3f(0, HalfSize, -HalfSize),
			FVector3f(0, HalfSize, HalfSize), FVector3f(0, -HalfSize, HalfSize)})
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = Position;
			Vertex.Normal = FVector3f(-1, 0, 0);
			Vertex.Uv = FVector2f::ZeroVector;
		}
		Data.Indices = {0, 1, 2, 0, 2, 3};
		FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
		Section.SurfaceId = 0x08000001;
		Section.IndexCount = 6;
		return Data;
	}

	inline void AdvanceParticle(UAcParticleComponent& Emitter, float Seconds)
	{
		Emitter.TickComponent(Seconds, LEVELTICK_All, &Emitter.PrimaryComponentTick);
	}

	inline int32 CountVisibleParticleSlots(const UAcParticleComponent& Emitter)
	{
		int32 Count = 0;
		for (int32 Index = 0; Index < Emitter.GetParticleSlotCount(); ++Index)
		{
			const UAcParticlePrimitive* Primitive = Emitter.GetParticlePrimitive(Index);
			if (Primitive && Primitive->IsVisible())
			{
				++Count;
			}
		}
		return Count;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
