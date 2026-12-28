#include "AcBiomeDressingDomain.h"
#include "AcFrameContext.h"
#include "Util/AcFrameMath.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeDressingTestHelpers.h"
#include "AcBiomeDressingCustomData.h"
#include "AcBiomeResponsePresentationResolver.h"
#include "AcBiomeSurfaceResponse.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

// Domain build, cull, stream and quality phases of Mattekar.Biome.P1BStaticRuntime
// (the test and its artifact phases live in AcBiomeDressingStaticRuntimeTests.cpp).
namespace AcBiomeDressingTestsPrivate
{
// #3816: sub-metre cover (the fixture's engine cube, radius 86.6 cm) fades at the quality tier's
// small-cover fraction of its distance, and the override variable re-fades resident blocks live.
static void CheckSmallCoverDistance(FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain,
	const FAcFrameContextV2& Context, AActor* Actor)
{
	IConsoleVariable* Scale = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ac.biome.SmallCoverDistanceScale"));
	if (!Test.TestNotNull(TEXT("small-cover scale variable exists"), Scale) || !Actor)
	{
		return;
	}
	const float Original = Scale->GetFloat();
	// A value set from the console outranks SetByCode; write at the variable's own priority.
	const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(FMath::Max(
		static_cast<uint32>(Scale->GetFlags() & ECVF_SetByMask), static_cast<uint32>(ECVF_SetByCode)));
	auto Expect = [&Test, Actor](const TCHAR* What, int32 Start, int32 End)
	{
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Actor);
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			Test.TestEqual(What, Component->InstanceStartCullDistance, Start);
			Test.TestEqual(What, Component->InstanceEndCullDistance, End);
		}
	};
	Scale->Set(0.5f, SetBy);
	Domain->TickDomain(Context, 0.016f);
	Expect(TEXT("small cover fades at half the High tier"), 11000, 17500);
	Scale->Set(1.0f, SetBy);
	Domain->TickDomain(Context, 0.016f);
	Expect(TEXT("scale 1 restores the High tier on resident blocks"), 22000, 35000);
	Scale->Set(0.0f, SetBy);
	Domain->TickDomain(Context, 0.016f);
	Expect(TEXT("no override uses High's own fraction (0.8)"), 17600, 28000);
	Scale->Set(Original, SetBy);
	Domain->TickDomain(Context, 0.016f);
}

void CheckBuildAndCull(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain, const FAcFrameContextV2& Context,
	UWorld* World, const FAcBiomeDressingBlock* Complete,
	FBiomeTestPresentationProvider& PresentationProvider, FAcCoherentPresentationFrameV1& Presentation,
	TOptional<FVector>& AbsoluteMesoLocationBeforeRebase)
{
	Domain->TickDomain(Context, 0.016f);
	Test.TestNull(TEXT("worker planning creates no actor"), Domain->GetPendingActorForTesting());
	Test.TestTrue(TEXT("planning worker completes"), Domain->WaitForBlockPlanForTesting());
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("partially built block remains uncommitted"),
		Domain->GetCommittedLandblockCount(), 0);
	Test.TestEqual(TEXT("partially built components remain uncommitted"),
		Domain->GetCommittedComponentCount(), 0);
	Test.TestEqual(TEXT("partially built instances remain uncommitted"),
		Domain->GetCommittedInstanceCount(), 0);
	AActor* PendingActor = Domain->GetPendingActorForTesting();
	Test.TestNotNull(TEXT("partially built actor exists"), PendingActor);
	if (PendingActor)
	{
		Test.TestTrue(TEXT("partially built actor remains hidden"), PendingActor->IsHidden());
		TInlineComponentArray<UInstancedStaticMeshComponent*> PendingComponents;
		PendingActor->GetComponents(PendingComponents);
		for (UInstancedStaticMeshComponent* Component : PendingComponents)
		{
			Test.TestFalse(TEXT("partially built component remains invisible"),
				Component->IsVisible());
		}
	}
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("one complete block commits"), Domain->GetCommittedLandblockCount(), 1);
	Test.TestEqual(TEXT("canonical groups become two components"),
		Domain->GetCommittedComponentCount(), 2);
	Test.TestEqual(TEXT("both instances commit"), Domain->GetCommittedInstanceCount(), 2);
	AActor* Actor = Domain->GetCommittedActorForTesting(0x0F5A);
	Test.TestNotNull(TEXT("committed actor exists"), Actor);
	if (Actor)
	{
		Test.TestFalse(TEXT("complete actor is visible"), Actor->IsHidden());
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components;
		Actor->GetComponents(Components);
		Test.TestEqual(TEXT("component count on actor"), Components.Num(), 2);
		if (Components.Num() == 2)
		{
			UInstancedStaticMeshComponent* MicroComponent = nullptr;
			UInstancedStaticMeshComponent* MesoComponent = nullptr;
			for (UInstancedStaticMeshComponent* Component : Components)
			{
				if (Component->ComponentHasTag(FName(TEXT("layer=1"))))
				{
					MicroComponent = Component;
				}
				else if (Component->ComponentHasTag(FName(TEXT("layer=2"))))
				{
					MesoComponent = Component;
				}
			}
			Test.TestNotNull(TEXT("Micro group exists"), MicroComponent);
			Test.TestNotNull(TEXT("Meso group exists"), MesoComponent);
			Test.TestTrue(TEXT("Micro species is stable"),
				MicroComponent && MicroComponent->ComponentHasTag(
					FName(TEXT("species=species/grass-blade"))));
			Test.TestTrue(TEXT("Meso species is stable"),
				MesoComponent && MesoComponent->ComponentHasTag(
					FName(TEXT("species=species/fern-clump"))));
			if (MesoComponent && Test.TestEqual(TEXT("fern carries the pasture sample"),
				MesoComponent->NumCustomDataFloats, PastureCustomDataFloats))
			{
				Test.TestEqual(TEXT("a fern without a streamer stays green"),
					MesoComponent->PerInstanceSMCustomData[AutumnStandCustomData], 0.0f);
			}
			if (MicroComponent)
			{
				Test.TestEqual(TEXT("grass carries its Autumn exposure"),
					MicroComponent->NumCustomDataFloats, GrassCustomDataFloats);
				Test.TestEqual(TEXT("custom data value count"),
					MicroComponent->PerInstanceSMCustomData.Num(), GrassCustomDataFloats);
				if (MicroComponent->PerInstanceSMCustomData.Num() == GrassCustomDataFloats)
				{
					Test.TestEqual(TEXT("no streamer leaves the grass unchanged in Autumn"),
						MicroComponent->PerInstanceSMCustomData[AutumnExposureCustomData], 0.0f);
					const float Arid = MicroComponent->PerInstanceSMCustomData[5];
					Test.TestTrue(TEXT("spring aridity is a 0..1 share"), Arid >= 0.0f && Arid <= 1.0f);
					const float WinterCover = MicroComponent->PerInstanceSMCustomData[4];
					Test.TestTrue(TEXT("winter cover is a 0..1 eligibility"),
						WinterCover >= 0.0f && WinterCover <= 1.0f);
					Test.TestTrue(TEXT("no ground-cover field leaves the tint neutral"), FMath::IsNearlyZero(
						MicroComponent->PerInstanceSMCustomData[3]));
					Test.TestTrue(TEXT("snow history initializes dry"), FMath::IsNearlyZero(
						MicroComponent->PerInstanceSMCustomData[0]));
					Test.TestTrue(TEXT("snow history mode initializes authored"), FMath::IsNearlyEqual(
						MicroComponent->PerInstanceSMCustomData[1], 1.0f));
					Test.TestTrue(TEXT("variation custom data matches artifact"), FMath::IsNearlyEqual(
						MicroComponent->PerInstanceSMCustomData[2],
						Complete->Placements[0].Variation01));
				}
				FTransform LocalTransform;
				Test.TestTrue(TEXT("first local instance transform reads"),
					MicroComponent->GetInstanceTransform(0, LocalTransform, false));
				Test.TestTrue(TEXT("AC X remains positive"), FMath::IsNearlyEqual(
					LocalTransform.GetLocation().X, 1200.0, 0.01));
				Test.TestTrue(TEXT("AC Y reflects into UE"), FMath::IsNearlyEqual(
					LocalTransform.GetLocation().Y, -1600.0, 0.01));
				Test.TestTrue(TEXT("AC Z remains positive"), FMath::IsNearlyEqual(
					LocalTransform.GetLocation().Z, 2800.0, 0.01));
				FTransform WorldTransform;
				Test.TestTrue(TEXT("first world instance transform reads"),
					MicroComponent->GetInstanceTransform(0, WorldTransform, true));
				const FVector BlockOrigin = AcUtil::AcWorldToUe(FVector(
					15.0 * AcUtil::AcLandblockMeters,
					90.0 * AcUtil::AcLandblockMeters, 0.0), World);
				Test.TestTrue(TEXT("instance includes its landblock world origin"),
					WorldTransform.GetLocation().Equals(
						BlockOrigin + FVector(1200.0, -1600.0, 2800.0), 0.01));
			}
		}
	}
	CheckSmallCoverDistance(Test, Domain, Context, Actor);
	Test.TestEqual(TEXT("initial Meso cull plan is ready"),
		static_cast<uint8>(Domain->GetMesoCullReadiness(0x0F5A).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	Test.TestTrue(TEXT("ready Meso is safe for TeleportGate"),
		Domain->IsLandblockRevealSafe(0x0F5A));

	const FAcBiomeDressingPlacement& MesoPlacement = Complete->Placements[1];
	FAcAnimatedObjectPresentationFrameV1 Player;
	Player.Object.object_id = 42;
	Player.Object.flags = AC_OBJ_VISIBLE | AC_OBJ_IS_PLAYER;
	Player.Object.cell_id = 0x0F5A0001u;
	Player.Object.origin.x = static_cast<float>(MesoPlacement.LocalXcm) / AcUtil::AcToUe;
	Player.Object.origin.y = static_cast<float>(MesoPlacement.LocalYcm) / AcUtil::AcToUe;
	Player.Object.origin.z = static_cast<float>(MesoPlacement.LocalZcm) / AcUtil::AcToUe;
	Player.Object.scale = 1.0f;
	Player.ObjectEpoch = 1;
	Presentation.SourceFrameIndex = 2;
	Presentation.PlayerGuid = Player.Object.object_id;
	Presentation.Objects = {Player};
	Presentation.ObjectIndexById = {{Player.Object.object_id, 0}};
	Presentation.bHavePlayerLandblock = true;
	Presentation.PlayerLandblock = 0x0F5A;
	PresentationProvider.Publish(Presentation);
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("local player does not create a Meso keepout"),
		static_cast<uint8>(Domain->GetMesoCullReadiness(0x0F5A).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	Test.TestTrue(TEXT("player-only Meso remains reveal-safe"),
		Domain->IsLandblockRevealSafe(0x0F5A));
	if (Actor)
	{
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components;
		Actor->GetComponents(Components);
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			if (Component->ComponentHasTag(FName(TEXT("layer=2"))))
			{
				FTransform PlayerOnlyTransform;
				Test.TestTrue(TEXT("player-only Meso instance reads"),
					Component->GetInstanceTransform(0, PlayerOnlyTransform, false));
				Test.TestTrue(TEXT("local player does not cull the Meso instance"),
					PlayerOnlyTransform.GetScale3D().Equals(
						MesoPlacement.MakeLocalTransform().GetScale3D(), KINDA_SMALL_NUMBER));
				break;
			}
		}
	}
	FAcAnimatedObjectPresentationFrameV1 Obstacle = Player;
	Obstacle.Object.object_id = 43;
	Obstacle.Object.flags = AC_OBJ_VISIBLE;
	Obstacle.Object.setup_id = 0x02000001u;
	Obstacle.Object.rotation.z = FMath::Sin(FMath::DegreesToRadians(45.0f));
	Obstacle.Object.rotation.w = FMath::Cos(FMath::DegreesToRadians(45.0f));
	Presentation.SourceFrameIndex = 3;
	Presentation.Objects = {Player, Obstacle};
	Presentation.ObjectIndexById = {
		{Player.Object.object_id, 0}, {Obstacle.Object.object_id, 1}};
	PresentationProvider.Publish(Presentation);
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("reviewed dynamic bound reaches Ready atomically"),
		static_cast<uint8>(Domain->GetMesoCullReadiness(0x0F5A).Status),
		static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
	Test.TestTrue(TEXT("culled Meso remains reveal-safe"),
		Domain->IsLandblockRevealSafe(0x0F5A));
	if (Actor)
	{
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components;
		Actor->GetComponents(Components);
		UInstancedStaticMeshComponent* MesoComponent = nullptr;
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			if (Component->ComponentHasTag(FName(TEXT("layer=2"))))
			{
				MesoComponent = Component;
				break;
			}
		}
		Test.TestNotNull(TEXT("Meso component remains committed"), MesoComponent);
		if (MesoComponent)
		{
			FTransform CulledTransform;
			Test.TestTrue(TEXT("culled Meso instance reads"),
				MesoComponent->GetInstanceTransform(0, CulledTransform, false));
			Test.TestTrue(TEXT("rotated exact reviewed bound culls an overlapping Meso instance"),
				CulledTransform.GetScale3D().GetMax() <= 0.001f);
			Presentation.SourceFrameIndex = 4;
			Presentation.Objects[1].Object.origin.x += 10.0f;
			PresentationProvider.Publish(Presentation);
			Domain->TickDomain(Context, 0.016f);
			FTransform ExactMissTransform;
			Test.TestTrue(TEXT("offset exact-bound Meso instance reads"),
				MesoComponent->GetInstanceTransform(0, ExactMissTransform, false));
			Test.TestTrue(TEXT("exact reviewed bound avoids the broader unknown keepout"),
				ExactMissTransform.GetScale3D().Equals(
					MesoPlacement.MakeLocalTransform().GetScale3D(), KINDA_SMALL_NUMBER));
			Presentation.SourceFrameIndex = 5;
			Presentation.Objects[1].Object.rotation.x = FMath::Sin(FMath::DegreesToRadians(22.5f));
			Presentation.Objects[1].Object.rotation.z = 0.0f;
			Presentation.Objects[1].Object.rotation.w = FMath::Cos(FMath::DegreesToRadians(22.5f));
			PresentationProvider.Publish(Presentation);
			Domain->TickDomain(Context, 0.016f);
			FTransform TiltFallbackTransform;
			Test.TestTrue(TEXT("tilted fallback Meso instance reads"),
				MesoComponent->GetInstanceTransform(0, TiltFallbackTransform, false));
			Test.TestTrue(TEXT("tilted reviewed identity uses the conservative fallback"),
				TiltFallbackTransform.GetScale3D().GetMax() <= 0.001f);
			Presentation.SourceFrameIndex = 6;
			Presentation.Objects[1].Object.scale = 1.1f;
			PresentationProvider.Publish(Presentation);
			Domain->TickDomain(Context, 0.016f);
			Test.TestEqual(TEXT("oversized unknown object forces the complete block fail-hidden"),
				static_cast<uint8>(Domain->GetMesoCullReadiness(0x0F5A).Status),
				static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
			Test.TestFalse(TEXT("oversized unknown object hides the Meso component"),
				MesoComponent->IsVisible());
			Test.TestTrue(TEXT("oversized fail-hidden block remains reveal-safe"),
				Domain->IsLandblockRevealSafe(0x0F5A));
			Presentation.bCoherent = false;
			Presentation.SourceFrameIndex = 7;
			PresentationProvider.Publish(Presentation);
			Domain->TickDomain(Context, 0.016f);
			Test.TestFalse(TEXT("incoherent object publication fail-hides Meso"),
				MesoComponent->IsVisible());
			Test.TestTrue(TEXT("fail-hidden Meso lets TeleportGate reveal Classic terrain"),
				Domain->IsLandblockRevealSafe(0x0F5A));

			Presentation = {};
			Presentation.SourceEpoch = {2, 1, 1};
			Presentation.SourceFrameIndex = 8;
			Presentation.bCoherent = true;
			Presentation.bInWorld = true;
			Presentation.bObjectTableComplete = true;
			PresentationProvider.Publish(Presentation);
			Domain->TickDomain(Context, 0.016f);
			FTransform RestoredTransform;
			Test.TestTrue(TEXT("post-teleport Meso instance reads"),
				MesoComponent->GetInstanceTransform(0, RestoredTransform, false));
			Test.TestTrue(TEXT("new full source epoch restores the unculled Meso transform"),
				RestoredTransform.GetScale3D().Equals(
					MesoPlacement.MakeLocalTransform().GetScale3D(), KINDA_SMALL_NUMBER));
			Test.TestTrue(TEXT("new full source epoch reveals current Meso"),
				MesoComponent->IsVisible());

			// Sustained coherent motion above the 128-delta/tick synchronization bound must
			// fail hidden without rebuilding components, then recover on the catch-up frame.
			for (int32 MotionCycle = 0; MotionCycle < 4; ++MotionCycle)
			{
				Presentation.Objects.Reset();
				Presentation.ObjectIndexById.Reset();
				Presentation.PlayerGuid = 0;
				Presentation.SourceFrameIndex++;
				for (int32 MoverIndex = 0; MoverIndex < 129; ++MoverIndex)
				{
					FAcAnimatedObjectPresentationFrameV1 Mover;
					Mover.Object.object_id = 1000u + static_cast<uint32>(MoverIndex);
					Mover.Object.flags = AC_OBJ_VISIBLE;
					Mover.Object.cell_id = 0x0F5A0001u;
					Mover.Object.origin.x = static_cast<float>(MesoPlacement.LocalXcm) /
						AcUtil::AcToUe + 80.0f + static_cast<float>(MotionCycle);
					Mover.Object.origin.y = static_cast<float>(MesoPlacement.LocalYcm) /
						AcUtil::AcToUe + 80.0f;
					Mover.Object.origin.z = static_cast<float>(MesoPlacement.LocalZcm) /
						AcUtil::AcToUe;
					Mover.Object.scale = 1.0f;
					Mover.ObjectEpoch = 1;
					Presentation.ObjectIndexById.Add(Mover.Object.object_id,
						Presentation.Objects.Num());
					Presentation.Objects.Add(Mover);
				}
				PresentationProvider.Publish(Presentation);
				Domain->TickDomain(Context, 0.016f);
				Test.TestEqual(TEXT("over-budget coherent motion fail-hides the complete Meso block"),
					static_cast<uint8>(Domain->GetMesoCullReadiness(0x0F5A).Status),
					static_cast<uint8>(EAcBiomeMesoCullReadiness::RevealWithMesoHidden));
				Test.TestFalse(TEXT("over-budget coherent motion hides the Meso component"),
					MesoComponent->IsVisible());
				Test.TestTrue(TEXT("fail-hidden motion still lets TeleportGate reveal Classic terrain"),
					Domain->IsLandblockRevealSafe(0x0F5A));
				Test.TestEqual(TEXT("motion does not churn biome components"),
					Domain->GetCommittedComponentCount(), 2);
				Test.TestEqual(TEXT("motion does not churn biome instances"),
					Domain->GetCommittedInstanceCount(), 2);

				Domain->TickDomain(Context, 0.016f);
				Test.TestEqual(TEXT("coherent catch-up restores a current atomic Meso plan"),
					static_cast<uint8>(Domain->GetMesoCullReadiness(0x0F5A).Status),
					static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
				Test.TestTrue(TEXT("coherent catch-up reveals the Meso component"),
					MesoComponent->IsVisible());
			}

			Presentation.Objects.Reset();
			Presentation.ObjectIndexById.Reset();
			Presentation.SourceFrameIndex++;
			PresentationProvider.Publish(Presentation);
			Domain->TickDomain(Context, 0.016f);
			Test.TestFalse(TEXT("bounded mover removal remains fail-hidden while incomplete"),
				MesoComponent->IsVisible());
			Domain->TickDomain(Context, 0.016f);
			Test.TestEqual(TEXT("mover removal restores a current atomic Meso plan"),
				static_cast<uint8>(Domain->GetMesoCullReadiness(0x0F5A).Status),
				static_cast<uint8>(EAcBiomeMesoCullReadiness::Ready));
			FTransform MoversGoneTransform;
			Test.TestTrue(TEXT("post-motion Meso instance reads"),
				MesoComponent->GetInstanceTransform(0, MoversGoneTransform, false));
			Test.TestTrue(TEXT("mover removal restores the unculled Meso transform"),
				MoversGoneTransform.GetScale3D().Equals(
					MesoPlacement.MakeLocalTransform().GetScale3D(), KINDA_SMALL_NUMBER));

			FTransform BeforeRebase;
			Test.TestTrue(TEXT("pre-rebase world transform reads"),
				MesoComponent->GetInstanceTransform(0, BeforeRebase, true));
			AbsoluteMesoLocationBeforeRebase = BeforeRebase.GetLocation() +
				FVector(World->OriginLocation);
			const FIntVector RequestedOrigin = World->OriginLocation +
				FIntVector(120000, -70000, 0);
			Test.TestTrue(TEXT("editor world accepts a representative origin rebase"),
				World->SetNewWorldOrigin(RequestedOrigin));
			FTransform AfterRebase;
			Test.TestTrue(TEXT("post-rebase world transform reads"),
				MesoComponent->GetInstanceTransform(0, AfterRebase, true));
			Test.TestTrue(TEXT("rebase preserves the absolute Meso placement"),
				AbsoluteMesoLocationBeforeRebase.IsSet() &&
				(AfterRebase.GetLocation() + FVector(World->OriginLocation)).Equals(
					AbsoluteMesoLocationBeforeRebase.GetValue(), 0.01));
			Test.TestTrue(TEXT("rebase retains current reveal safety"),
				Domain->IsLandblockRevealSafe(0x0F5A));
		}
	}
}

void CheckStreamOutAndRebuild(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain, const FAcFrameContextV2& Context,
	UWorld* World, const TOptional<FVector>& AbsoluteMesoLocationBeforeRebase)
{
	TArray<uint8> BeforeStreamOutContinuity;
	Test.TestTrue(TEXT("committed HISM continuity fingerprint captures"),
		Domain->CaptureRenditionContinuity(BeforeStreamOutContinuity));
	AActor* RetiringActor = Domain->GetCommittedActorForTesting(0x0F5A);
	Domain->SetResidentLandblocksForTesting({});
	Domain->TickDomain(Context, 0.016f);
	Test.TestTrue(TEXT("retired actor hides immediately"), RetiringActor && RetiringActor->IsHidden());
	Test.TestTrue(TEXT("retired actor awaits a later destruction slice"),
		RetiringActor && !RetiringActor->IsActorBeingDestroyed());
	Test.TestEqual(TEXT("stream-out removes the block"), Domain->GetCommittedLandblockCount(), 0);
	Test.TestTrue(TEXT("a block no longer resident cannot hold TeleportGate"),
		Domain->IsLandblockRevealSafe(0x0F5A));
	Test.TestEqual(TEXT("stream-out removes components"), Domain->GetCommittedComponentCount(), 0);
	Test.TestEqual(TEXT("stream-out removes instances"), Domain->GetCommittedInstanceCount(), 0);
	Test.TestEqual(TEXT("stream-out unregisters the Meso planner block"),
		Domain->GetRegisteredMesoLandblockCountForTesting(), 0);
	TArray<uint8> AfterStreamOutContinuity;
	Test.TestTrue(TEXT("stream-out continuity fingerprint captures"),
		Domain->CaptureRenditionContinuity(AfterStreamOutContinuity));
	Test.TestNotEqual(TEXT("stream-out invalidates captured HISM continuity"),
		AfterStreamOutContinuity, BeforeStreamOutContinuity);

	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->TickDomain(Context, 0.016f);
	Test.TestTrue(TEXT("retired actor is destroyed on the next slice"),
		RetiringActor && RetiringActor->IsActorBeingDestroyed());
	Test.TestFalse(TEXT("TeleportGate holds while the resident block plans"),
		Domain->IsLandblockRevealSafe(0x0F5A));
	Test.TestFalse(TEXT("TeleportGate holds for a neighbour block still planning"),
		Domain->IsLandblockRevealSafe(0x0F5B));
	Test.TestTrue(TEXT("replacement planning completes"), Domain->WaitForBlockPlanForTesting());
	Domain->TickDomain(Context, 0.016f);
	AActor* RebuildPending = Domain->GetPendingActorForTesting();
	Test.TestNotNull(TEXT("post-rebase stream-in stages a replacement actor"), RebuildPending);
	Test.TestTrue(TEXT("post-rebase replacement remains hidden while partial"),
		RebuildPending && RebuildPending->IsHidden());
	Test.TestFalse(TEXT("TeleportGate holds while the block is staged but hidden"),
		Domain->IsLandblockRevealSafe(0x0F5A));
	Domain->TickDomain(Context, 0.016f);
	AActor* RebuiltActor = Domain->GetCommittedActorForTesting(0x0F5A);
	Test.TestNotNull(TEXT("post-rebase stream-in commits a replacement actor"), RebuiltActor);
	if (RebuiltActor)
	{
		TInlineComponentArray<UInstancedStaticMeshComponent*> RebuiltComponents;
		RebuiltActor->GetComponents(RebuiltComponents);
		for (UInstancedStaticMeshComponent* Component : RebuiltComponents)
		{
			if (Component->ComponentHasTag(FName(TEXT("layer=2"))))
			{
				FTransform RebuiltTransform;
				Test.TestTrue(TEXT("rebuilt Meso world transform reads"),
					Component->GetInstanceTransform(0, RebuiltTransform, true));
				Test.TestTrue(TEXT("rebuilt Meso has no stale pre-rebase offset"),
					AbsoluteMesoLocationBeforeRebase.IsSet() &&
					(RebuiltTransform.GetLocation() + FVector(World->OriginLocation)).Equals(
						AbsoluteMesoLocationBeforeRebase.GetValue(), 0.01));
				Test.TestTrue(TEXT("coherent post-rebase rebuild reveals current Meso"),
					Component->IsVisible());
				break;
			}
		}
	}
	Test.TestTrue(TEXT("post-rebase rebuild remains TeleportGate reveal-safe"),
		Domain->IsLandblockRevealSafe(0x0F5A));
	Test.TestEqual(TEXT("post-rebase rebuild does not duplicate components"),
		Domain->GetCommittedComponentCount(), 2);
	Test.TestEqual(TEXT("post-rebase rebuild does not duplicate instances"),
		Domain->GetCommittedInstanceCount(), 2);
}

// #10103: at a few frames per second a slice a frame left the arrival without its ground cover. The staging
// budget is still one instance a slice, and the block has two.
void CheckCoveredArrival(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain, const FAcFrameContextV2& Context,
	UAcTeleportGate* CoveringGate)
{
	const auto BuildAgain = [&](UAcTeleportGate* Gate, float FrameSeconds)
	{
		Domain->SetTeleportGateForTesting(nullptr);
		Domain->SetResidentLandblocksForTesting({});
		Domain->TickDomain(Context, 0.016f);
		Domain->SetResidentLandblocksForTesting({0x0F5A});
		Domain->TickDomain(Context, 0.016f);
		Test.TestTrue(TEXT("the block is planned"), Domain->WaitForBlockPlanForTesting());
		Domain->SetTeleportGateForTesting(Gate);
		Domain->TickDomain(Context, FrameSeconds);
		return Domain->GetCommittedInstanceCount();
	};
	Test.TestEqual(TEXT("a frame with no time to share keeps to its slice"), BuildAgain(CoveringGate, 0.0f), 0);
	Test.TestEqual(TEXT("so does a long frame in play"), BuildAgain(nullptr, 1.0f), 0);
	Test.TestEqual(TEXT("a long frame behind the loading picture builds the whole block"),
		BuildAgain(CoveringGate, 1.0f), 2);
	Test.TestNull(TEXT("with nothing left to build"), Domain->GetPendingActorForTesting());
	Domain->SetTeleportGateForTesting(nullptr);
}

void CheckResponseTablePressure(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain, const FAcFrameContextV2& Context)
{
	UAcBiomeResponsePresentationResolver* Resolver = Domain->GetResponsePresentationForTesting();
	if (!Test.TestNotNull(TEXT("response resolver exists"), Resolver))
	{
		return;
	}
	FAcBiomeSurfaceResponseRegistryV1& Registry = Resolver->GetSurfaceResponseRegistryForTesting();
	Domain->SetResidentLandblocksForTesting({});
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("stream-out empties the response table"),
		Registry.GetStatus().RegisteredGroupCount, 0u);

	// One group holding every placement slot leaves no room for the block's own groups: the
	// pressure a dense Ultra window put on the table when it went bare blocks (1,536 groups).
	FBiomeSurfaceResponseRegistrationV1 Filler;
	Filler.Artifact = Resolver->GetResponseArtifactGeneration();
	Filler.StableGroupKey = 0xF111E7ull;
	Filler.LandblockWord = 0x0F5B;
	Filler.StreamGeneration = 1;
	Filler.PresentationGeneration = Registry.GetPresentationGeneration();
	Filler.EnvironmentStateGeneration = Registry.GetEnvironmentStateGeneration();
	Filler.ResponseClass = EAcBiomeResponseClass::Rigid;
	Filler.CustomDataFloatCount = FAcBiomeSurfaceResponseRegistryV1::CustomDataSchemaFloats;
	for (uint32 Index = 0; Index < FAcBiomeSurfaceResponseRegistryV1::MaxRegisteredPlacements; ++Index)
	{
		FAcBiomeDigest& Key = Filler.PlacementKeys.AddDefaulted_GetRef();
		Key.Bytes[0] = 1;
		Key.Bytes[1] = static_cast<uint8>(Index >> 8);
		Key.Bytes[2] = static_cast<uint8>(Index);
	}
	FBiomeSurfaceResponseHandleV1 FillerHandle;
	FString Error;
	if (!Test.TestTrue(TEXT("filler fills the response table"),
			Registry.Register(Filler, FillerHandle, Error)))
	{
		return;
	}

	Domain->SetResidentLandblocksForTesting({0x0F5A});
	for (int32 Tick = 0; Tick < 8 && Domain->GetCommittedLandblockCount() == 0; ++Tick)
	{
		Domain->TickDomain(Context, 0.016f);
		Domain->WaitForBlockPlanForTesting();
	}
	const AActor* Actor = Domain->GetCommittedActorForTesting(0x0F5A);
	Test.TestTrue(TEXT("a full response table still reveals the block"), Actor && !Actor->IsHidden());
	Test.TestEqual(TEXT("the block's groups wait outside the full table"),
		Registry.GetStatus().RegisteredGroupCount, 1u);

	Test.TestTrue(TEXT("filler releases"), Registry.Unregister(FillerHandle));
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("freed capacity registers the waiting groups"),
		Registry.GetStatus().RegisteredGroupCount,
		static_cast<uint32>(Domain->GetCommittedComponentCount()));
}

void CheckQualityAndOwnership(
	FAutomationTestBase& Test, UAcBiomeDressingDomain* Domain,
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe>& Prepared,
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& DynamicBounds,
	const TArray<FAcBiomeSpeciesBinding>& Bindings, const FAcFrameContextV2& Context)
{
	FString Error;
	Domain->SetResidentLandblocksForTesting({});
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("final stream-out removes the rebuilt block"),
		Domain->GetCommittedLandblockCount(), 0);
	Domain->SetBuildInstancesPerTickForTesting(8);
	Domain->SetBiomeDressingQuality(EAcBiomeDressingQuality::Off);
	Test.TestEqual(TEXT("biome Off releases the parsed artifact generation"),
		Domain->GetArtifactGeneration(), static_cast<uint64>(0));
	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("biome Off suppresses all realization"),
		Domain->GetCommittedInstanceCount(), 0);
	Error.Reset();
	Test.TestTrue(TEXT("provider commit restores released dressing after Off"),
		Domain->CommitPreparedArtifactForTesting(
			Prepared, DynamicBounds, Bindings, 2, Error));
	Domain->SetMesoProfileEnabledForTesting(true);
	Domain->SetBiomeDressingQuality(EAcBiomeDressingQuality::Low);
	Domain->TickDomain(Context, 0.016f);
	Test.TestTrue(TEXT("updated profile planning completes"), Domain->WaitForBlockPlanForTesting());
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("Low keeps required Micro and suppresses Meso"),
		Domain->GetCommittedInstanceCount(), 1);
	Test.TestEqual(TEXT("Low commits no Meso instances despite registering the block with the planner"),
		Domain->GetCommittedMesoInstanceCountForTesting(), 0);
	Domain->SetBiomeDressingQuality(EAcBiomeDressingQuality::High);
	Domain->TickDomain(Context, 0.016f);
	Test.TestTrue(TEXT("updated profile planning completes"), Domain->WaitForBlockPlanForTesting());
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("High restores the representative required Meso placement"),
		Domain->GetCommittedInstanceCount(), 2);
	Test.TestEqual(TEXT("High commits the representative Meso instance"),
		Domain->GetCommittedMesoInstanceCountForTesting(), 1);
	Domain->SetMesoProfileEnabledForTesting(false);
	Domain->TickDomain(Context, 0.016f);
	Test.TestTrue(TEXT("updated profile planning completes"), Domain->WaitForBlockPlanForTesting());
	Domain->TickDomain(Context, 0.016f);
	Test.TestEqual(TEXT("Restored profile remains Micro-only even at High quality"),
		Domain->GetCommittedInstanceCount(), 1);
	Test.TestEqual(TEXT("Restored profile commits no Meso instances"),
		Domain->GetCommittedMesoInstanceCountForTesting(), 0);
	Domain->SetMesoProfileEnabledForTesting(true);
	Domain->SetResidentLandblocksForTesting({});
	Domain->TickDomain(Context, 0.016f);
	// A bridge loss keeps the artifact and species bindings, so it keeps the certified motion
	// set derived from them (#2177). Both fixture placements are non-rigid and both species bind
	// the one test mesh. Discarding the artifact discards the set.
	Test.TestEqual(TEXT("commit certifies the fixture's moving mesh"),
		Domain->GetCertifiedMotionMeshCountForTesting(), 1);
	Domain->OnBridgeLost();
	Test.TestEqual(TEXT("bridge loss keeps the committed artifact"),
		Domain->GetArtifactGeneration(), static_cast<uint64>(2));
	Test.TestEqual(TEXT("bridge loss keeps the certified motion set"),
		Domain->GetCertifiedMotionMeshCountForTesting(), 1);
	Domain->ClearPreparedArtifactForTesting();
	Test.TestEqual(TEXT("test clear resets the artifact generation"),
		Domain->GetArtifactGeneration(), static_cast<uint64>(0));
	Test.TestEqual(TEXT("test clear drops the certified motion set"),
		Domain->GetCertifiedMotionMeshCountForTesting(), 0);
	Test.TestFalse(TEXT("test clear restores normal resident collection"),
		Domain->IsUsingTestResidentLandblocksForTesting());
	Test.TestEqual(TEXT("test clear resets the staging budget"),
		Domain->GetBuildInstancesPerTickForTesting(), 0);
	Domain->SetProviderDynamicBoundsForTesting(DynamicBounds);
	Error.Reset();
	Test.TestTrue(TEXT("test artifact can be staged again after clear"),
		Domain->CommitPreparedArtifactForTesting(
			Prepared, DynamicBounds, Bindings, 2, Error));
	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->SetBuildInstancesPerTickForTesting(1);
	Error.Reset();
	Test.TestTrue(TEXT("production commit can replace an injected test artifact"),
		Domain->CommitPreparedArtifact(Prepared, Bindings, 3, Error));
	Test.TestFalse(TEXT("production replacement releases test artifact ownership"),
		Domain->IsTestArtifactInjectedForTesting());
	Test.TestFalse(TEXT("production replacement restores normal resident collection"),
		Domain->IsUsingTestResidentLandblocksForTesting());
	Test.TestEqual(TEXT("production replacement resets the test staging budget"),
		Domain->GetBuildInstancesPerTickForTesting(), 0);
	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->SetBuildInstancesPerTickForTesting(1);
	Error.Reset();
	Test.TestTrue(TEXT("production recommit succeeds after independent dev overrides"),
		Domain->CommitPreparedArtifact(Prepared, Bindings, 4, Error));
	Domain->ClearResolvedCandidateForTesting();
	Test.TestTrue(TEXT("Classic candidate clear retains Local-owned dynamic bounds"),
		Domain->HasDynamicBoundsArtifactForTesting());
	Test.TestEqual(TEXT("Classic candidate clear drops the certified motion set"),
		Domain->GetCertifiedMotionMeshCountForTesting(), 0);
	Error.Reset();
	Test.TestTrue(TEXT("legacy provider can recommit after a Classic candidate clear"),
		Domain->CommitPreparedArtifact(Prepared, Bindings, 5, Error));
	Test.TestFalse(TEXT("production recommit clears independent resident overrides"),
		Domain->IsUsingTestResidentLandblocksForTesting());
	Test.TestEqual(TEXT("production recommit clears the independent staging budget"),
		Domain->GetBuildInstancesPerTickForTesting(), 0);
	Error.Reset();
	Test.TestTrue(TEXT("test artifact stages before rendition-owned replacement"),
		Domain->CommitPreparedArtifactForTesting(
			Prepared, DynamicBounds, Bindings, 6, Error));
	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->SetBuildInstancesPerTickForTesting(1);
	Error.Reset();
	Test.TestTrue(TEXT("rendition-owned bounds replacement succeeds"),
		Domain->CommitPreparedArtifact(Prepared, DynamicBounds, Bindings, 7, Error));
	Test.TestFalse(TEXT("rendition-owned replacement releases test artifact ownership"),
		Domain->IsTestArtifactInjectedForTesting());
	Test.TestFalse(TEXT("rendition-owned replacement restores normal resident collection"),
		Domain->IsUsingTestResidentLandblocksForTesting());
	Test.TestEqual(TEXT("rendition-owned replacement resets the test staging budget"),
		Domain->GetBuildInstancesPerTickForTesting(), 0);
	Error.Reset();
	Test.TestTrue(TEXT("test artifact stages before Classic rendition clear"),
		Domain->CommitPreparedArtifactForTesting(
			Prepared, DynamicBounds, Bindings, 8, Error));
	Domain->SetResidentLandblocksForTesting({0x0F5A});
	Domain->SetBuildInstancesPerTickForTesting(1);
	Domain->ClearResolvedCandidateForTesting();
	Test.TestFalse(TEXT("Classic rendition clear releases test artifact ownership"),
		Domain->IsTestArtifactInjectedForTesting());
	Test.TestFalse(TEXT("Classic rendition clear restores normal resident collection"),
		Domain->IsUsingTestResidentLandblocksForTesting());
	Test.TestEqual(TEXT("Classic rendition clear resets the test staging budget"),
		Domain->GetBuildInstancesPerTickForTesting(), 0);
	Test.TestTrue(TEXT("Classic rendition clear restores provider dynamic bounds"),
		Domain->HasDynamicBoundsArtifactForTesting());
}
}

#endif
