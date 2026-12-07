#include "AcEffectsDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeReader.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcStaticParticles.h"
#include "AcWorldPortalComponent.h"
#include "AcWorldTeardownHelpers.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

static bool IsPlacedParticleProgramOwner(const AcObject& Object)
{
	constexpr uint32 ExcludedKinds = AC_OBJ_IS_PLAYER | AC_OBJ_IS_MISSILE;
	const bool bMobileCreature = (Object.flags & AC_OBJ_IS_CREATURE) &&
		!(Object.flags & AC_OBJ_STATIC_PLACEMENT);
	return Object.cell_id && !(Object.flags & ExcludedKinds) && !bMobileCreature;
}

// Retail plays a Setup's default script when any object is created. The placed path runs it for fixtures and
// stationary creatures; everything else in the world (a mobile creature, a player, a missile) runs it in a session
// program (#7120: an NPC's head emitters and an exploration marker's beacon never started).
static bool IsSessionDefaultParticleOwner(const AcObject& Object)
{
	return Object.cell_id && !IsPlacedParticleProgramOwner(Object);
}

bool UAcEffectsDomain::HasSetupDefaultScript(const AcObject& Object) const
{
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets->GetParticlePrograms();
	const FAcParticleSetupProgram* Setup = Programs ? Programs->Setups.Find(Object.setup_id) : nullptr;
	return Setup && Setup->DefaultScript;
}

bool UAcEffectsDomain::HasPlacedParticleProgram(const AcObject& Object) const
{
	if (SessionParticleOwners.Contains(Object.object_id))
	{
		return false;
	}
	if (!IsPlacedParticleProgramOwner(Object) || Mirror->IsHeld(Object.object_id))
	{
		return false;
	}
	return HasSetupDefaultScript(Object);
}

bool UAcEffectsDomain::HasSessionDefaultProgram(const AcObject& Object) const
{
	return IsSessionDefaultParticleOwner(Object) && !Mirror->IsHeld(Object.object_id) && HasSetupDefaultScript(Object);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPlacedCreatureParticleOwnerTest, "Mattekar.Particles.PlacedCreatureOwner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPlacedCreatureParticleOwnerTest::RunTest(const FString&)
{
	AcObject Object{};
	Object.cell_id = 0xDB550106u;
	Object.flags = AC_OBJ_IS_CREATURE | AC_OBJ_STATIC_PLACEMENT;
	TestTrue(TEXT("A stationary creature can own an installed default program"), IsPlacedParticleProgramOwner(Object));

	Object.flags |= AC_OBJ_IS_PLAYER;
	TestFalse(TEXT("A player is never a placed program owner"), IsPlacedParticleProgramOwner(Object));

	Object.flags = AC_OBJ_IS_MISSILE | AC_OBJ_STATIC_PLACEMENT;
	TestFalse(TEXT("A missile uses its session particle path"), IsPlacedParticleProgramOwner(Object));

	Object.flags = AC_OBJ_IS_CREATURE;
	TestFalse(TEXT("A mobile creature uses its session particle path"), IsPlacedParticleProgramOwner(Object));
	TestTrue(TEXT("A mobile creature runs its Setup default in a session program"), IsSessionDefaultParticleOwner(Object));

	Object.flags = AC_OBJ_IS_MISSILE;
	TestTrue(TEXT("A missile runs its Setup default in a session program"), IsSessionDefaultParticleOwner(Object));

	Object.flags = AC_OBJ_IS_CREATURE | AC_OBJ_STATIC_PLACEMENT;
	TestFalse(TEXT("A stationary creature's default stays on the placed path"), IsSessionDefaultParticleOwner(Object));

	Object.flags = AC_OBJ_IS_CREATURE;
	Object.cell_id = 0;
	TestFalse(TEXT("An object outside the world owns no default program"), IsSessionDefaultParticleOwner(Object));
	return true;
}
#endif

void UAcEffectsDomain::DestroyPlacedParticleProgram(UAcStaticParticleComponent& Program)
{
	if (AActor* Actor = Program.GetOwner())
	{
		if (UAcWorldPortalComponent* Portal = Actor->FindComponentByClass<UAcWorldPortalComponent>())
		{
			Portal->SetNativeAppearance(nullptr);
		}
	}
	Program.DestroyComponent();
}

void UAcEffectsDomain::ClearPlacedParticlePrograms()
{
	for (const TPair<uint32, FPlacedParticleOwner>& Entry : PlacedParticleOwners)
	{
		if (UAcStaticParticleComponent* Program = Entry.Value.Program.Get())
		{
			DestroyPlacedParticleProgram(*Program);
		}
	}
	PlacedParticleOwners.Reset();
	PlacedParticleSource = {};
}

void UAcEffectsDomain::UpdatePlacedParticlePrograms(const FAcFrameContextV2& Context, bool bDrawPrimitives)
{
	if (!Context.bInWorld || !Context.Reader || !Context.Reader->IsNative())
	{
		ClearPlacedParticlePrograms();
		return;
	}
	const FAcCoherentPresentationFrameV1& Presentation = Context.PresentationFrame();
	if (!(PlacedParticleSource == Presentation.SourceEpoch))
	{
		ClearPlacedParticlePrograms();
		PlacedParticleSource = Presentation.SourceEpoch;
	}
	if (!Presentation.bCoherent || !Presentation.bObjectTableComplete)
	{
		return;
	}
	for (auto It = PlacedParticleOwners.CreateIterator(); It; ++It)
	{
		UAcStaticParticleComponent* Program = It.Value().Program.Get();
		const FAcAnimatedObjectPresentationFrameV1* Entry = Presentation.FindObject(It.Key());
		if (Program && Entry && Program->GetSetupId() == Entry->Object.setup_id &&
			It.Value().ObjectEpoch == Entry->ObjectEpoch &&
			It.Value().ActorHostGeneration == Mirror->GetActorHostGeneration(It.Key()) &&
			HasPlacedParticleProgram(Entry->Object))
		{
			continue;
		}
		if (Program)
		{
			DestroyPlacedParticleProgram(*Program);
		}
		It.RemoveCurrent();
	}

	FVector Camera = FVector::ZeroVector;
	const bool bHaveCamera = GetParticleViewCamera(Camera);
	for (const FAcAnimatedObjectPresentationFrameV1& Entry : Presentation.Objects)
	{
		const AcObject& Object = Entry.Object;
		if (!HasPlacedParticleProgram(Object))
		{
			continue;
		}
		AActor* Actor = FindMirroredActor(Object.object_id);
		const uint64 HostGeneration = Mirror->GetActorHostGeneration(Object.object_id);
		if (!Actor || !Actor->GetRootComponent() || !HostGeneration)
		{
			continue;
		}
		const bool bVisible = !(Object.flags & AC_OBJ_NODRAW);
		const FPlacedParticleOwner* Existing = PlacedParticleOwners.Find(Object.object_id);
		UAcStaticParticleComponent* Program = Existing ? Existing->Program.Get() : nullptr;
		if (!Program && bVisible && IsParticleCellEligible(Object.cell_id))
		{
			const USkeletalMeshComponent* Rig = Actor->FindComponentByClass<USkeletalMeshComponent>();
			if (Rig && !Rig->GetSkeletalMeshAsset())
			{
				continue;
			}
			Program = AttachStaticParticleProgram(Actor, Object.setup_id, Object.cell_id,
				/*bExamination*/ false, /*PlacementTransform*/ nullptr, /*bPlacedObject*/ true, Object.object_id);
			if (Program)
			{
				PlacedParticleOwners.Add(Object.object_id, {Program, Entry.ObjectEpoch, HostGeneration});
			}
		}
		if (!Program)
		{
			continue;
		}
		Program->SetPlacedState(Object.cell_id, bVisible, bDrawPrimitives,
			bDrawPrimitives && HasActorParticleReplacement(*Actor));
		if (UAcWorldPortalComponent* Portal = Actor->FindComponentByClass<UAcWorldPortalComponent>())
		{
			UMaterialInterface* Material = nullptr;
			if (bDrawPrimitives && bHaveCamera)
			{
				float BestOpacity = 0.0f;
				Program->VisitPlacedCards(Camera, [&](const FAcParticleCard& Card)
				{
					if (Card.Opacity <= BestOpacity) { return; }
					bool bPending = false;
					const FAcParticleVisual* Visual = Assets->ResolveNativeParticleVisual(Card.GfxId, bPending);
					if (Visual && !Visual->Surfaces.IsEmpty())
					{
						Material = Visual->Surfaces[0].FullOpacity;
						BestOpacity = Card.Opacity;
					}
				});
			}
			Portal->SetNativeAppearance(Material);
		}
	}
}

void UAcEffectsDomain::VisitOriginalViewPlacedParticles(const FPresentationSourceEpochV1& Source,
	const FVector& Camera, TFunctionRef<bool(uint32)> IsVisibleCell,
	TFunctionRef<void(uint32, const FAcParticleCard&)> Visit) const
{
	if (!(Source == PlacedParticleSource))
	{
		return;
	}
	for (const TPair<uint32, FPlacedParticleOwner>& Entry : PlacedParticleOwners)
	{
		const UAcStaticParticleComponent* Program = Entry.Value.Program.Get();
		if (Program && IsVisibleCell(Program->ParentCellId))
		{
			Program->VisitPlacedCards(Camera, [&](const FAcParticleCard& Card) { Visit(Program->ParentCellId, Card); });
		}
	}
}

void UAcEffectsDomain::ClearSkyParticleRoots()
{
	for (const TPair<uint32, FSkyParticleOwner>& Entry : SkyParticleOwners)
	{
		if (AActor* Actor = Entry.Value.Actor.Get())
		{
			AcWorldTeardown::DestroyActorUnlessTearingDown(Actor);
		}
	}
	SkyParticleOwners.Reset();
}

void UAcEffectsDomain::SetOriginalViewSkyRoots(UWorld& World, TConstArrayView<FAcSkyParticleRoot> Roots)
{
	// This first walk only retires invalid owners. The second walk refreshes every surviving root.
	for (auto It = SkyParticleOwners.CreateIterator(); It; ++It)
	{
		const FAcSkyParticleRoot* Root = Roots.FindByPredicate(
			[Slot = It.Key()](const FAcSkyParticleRoot& Candidate) { return Candidate.Slot == Slot; });
		AActor* Actor = It.Value().Actor.Get();
		if (Root && Actor && Actor->GetWorld() == &World && It.Value().Program.IsValid() &&
			It.Value().SetupId == Root->SetupId)
		{
			continue;
		}
		if (Actor)
		{
			Actor->Destroy();
		}
		It.RemoveCurrent();
	}
	for (const FAcSkyParticleRoot& Root : Roots)
	{
		FSkyParticleOwner* Owner = SkyParticleOwners.Find(Root.Slot);
		if (!Owner)
		{
			FActorSpawnParameters Parameters;
			Parameters.ObjectFlags |= RF_Transient;
			AActor* Actor = World.SpawnActor<AActor>(AActor::StaticClass(), Root.Transform, Parameters);
			if (!Actor)
			{
				continue;
			}
			USceneComponent* Frame = NewObject<USceneComponent>(Actor, TEXT("SkyRoot"));
			Actor->SetRootComponent(Frame);
			Frame->RegisterComponent();
			Actor->SetActorTransform(Root.Transform);
			// Retail's sky pass refreshes its roots' viewer distances and draws them wherever the viewer stands: the
			// program runs as an examination (no cell or distance gate, no wind) and never presents in the scene.
			UAcStaticParticleComponent* Program = AttachStaticParticleProgram(Actor, Root.SetupId, /*ParentCellId*/ 0,
				/*bExamination*/ true, /*PlacementTransform*/ nullptr, /*bPlacedObject*/ true);
			if (!Program)
			{
				Actor->Destroy();
				continue;
			}
			Owner = &SkyParticleOwners.Add(Root.Slot, {Actor, Program, Root.SetupId});
		}
		if (AActor* Actor = Owner->Actor.Get())
		{
			Actor->SetActorTransform(Root.Transform);
		}
		Owner->bAfterLandscape = Root.bAfterLandscape;
		Owner->Opacity = Root.Opacity;
	}
}

void UAcEffectsDomain::VisitOriginalViewSkyParticles(const FVector& Camera, bool bAfterLandscape,
	TFunctionRef<void(uint32, const FAcParticleCard&)> Visit) const
{
	TArray<uint32> Slots;
	SkyParticleOwners.GetKeys(Slots);
	// Retail draws the sky objects in increasing slot order.
	Slots.Sort();
	for (const uint32 Slot : Slots)
	{
		const FSkyParticleOwner& Owner = SkyParticleOwners.FindChecked(Slot);
		if (Owner.bAfterLandscape != bAfterLandscape || Owner.Opacity <= 0.0f)
		{
			continue;
		}
		if (const UAcStaticParticleComponent* Program = Owner.Program.Get())
		{
			Program->VisitPlacedCards(Camera, [&](const FAcParticleCard& Card)
			{
				FAcParticleCard Visible = Card;
				Visible.Opacity *= Owner.Opacity;
				Visit(Slot, Visible);
			});
		}
	}
}
