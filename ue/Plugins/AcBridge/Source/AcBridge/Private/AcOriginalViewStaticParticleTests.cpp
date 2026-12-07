#include "AcStaticParticles.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcParticleTestWorld.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewStaticParticleTest,
	"Mattekar.Particles.Program.OriginalViewStaticCards",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewStaticParticleTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.GfxId = 0x01000001;
	Spec.ParticleType = static_cast<int32>(EAcParticleType::LocalVelocity);
	Spec.StartScale = 1.0f;
	Spec.FinalScale = 2.0f;
	Spec.StartTrans = 0.25f;
	Spec.FinalTrans = 0.75f;
	Spec.Lifespan = 2.0;
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("registered changing flame card"), Emitter))
	{
		return false;
	}
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Emitter->GetOwner());
	constexpr uint32 Cell = 0x019E0114;
	Program->ParentCellId = Cell;
	FAcStaticParticleEmitter& Entry = Program->Emitters.Add(1);
	Entry.Component = Emitter;
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 1.0f);
	TArray<FAcParticleCard> Cards;
	const auto Visit = [&](uint32 CellId, const FAcParticleCard& Card)
	{
		TestEqual(TEXT("static card retains its owning cell"), CellId, Cell);
		Cards.Add(Card);
	};
	const auto IsVisibleCell = [](uint32 CellId) { return CellId == Cell; };
	Program->VisitOriginalViewCards(FVector::ZeroVector, IsVisibleCell, Visit);
	TestEqual(TEXT("moving fading flame is not restricted to steady glow sprites"), Cards.Num(), 1);
	if (!Cards.IsEmpty())
	{
		TestEqual(TEXT("current alpha reaches Original View"), Cards[0].Opacity, 0.5f);
		TestEqual(TEXT("current scale reaches Original View"), Cards[0].Transform.GetScale3D().Z, 1.5);
	}
	Cards.Reset();
	Program->VisitOriginalViewCards(FVector::ZeroVector, [](uint32) { return false; }, Visit);
	TestTrue(TEXT("unadmitted cell has no cards"), Cards.IsEmpty());
	Program->bPlacedObject = true;
	Program->VisitOriginalViewCards(FVector::ZeroVector, IsVisibleCell, Visit);
	TestTrue(TEXT("server-owned programs are not duplicated as EnvCell statics"), Cards.IsEmpty());
	Program->bPlacedObject = false;
	Program->MarkRemasteredOnly();
	Program->VisitOriginalViewCards(FVector::ZeroVector, IsVisibleCell, Visit);
	TestTrue(TEXT("a Mattekar-only fixture's flame stays out of Original View"), Cards.IsEmpty());
	Program->bRemasteredOnly = false;
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 1.1f);
	Program->VisitOriginalViewCards(FVector::ZeroVector, IsVisibleCell, Visit);
	TestTrue(TEXT("expired flame is not manufactured by the view"), Cards.IsEmpty());
	return true;
}

#endif
