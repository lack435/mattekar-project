#include "AcSpireOrbLightComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcEffectsDomain.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerTypes.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpireOrbLightAttachTest,
	"Mattekar.Lighting.SpireOrbLight.Attach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpireOrbLightAttachTest::RunTest(const FString&)
{
	// A spire gallery's orb takes the key only when its crown hangs no beam: a crown with the beam lights the
	// gallery itself (#3281), so 0905 and BC11 must not gain a second key.
	constexpr uint32 Gallery = 0x81790100;
	constexpr uint32 Crown = 0x81790103;
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Orb = World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Orb);
	Orb->SetRootComponent(Root);
	AcWorldStreamerPrivate::TagSourceModel(*Root, 0x020005A8);
	Root->RegisterComponent();
	const TArray<TWeakObjectPtr<AActor>> Actors{Orb};
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	UAcEffectsDomain* Effects = NewObject<UAcEffectsDomain>();

	FAcEnvCell GalleryCell;
	GalleryCell.ShapeKey = 0x03D30000;
	GalleryCell.AcPos = FVector(108.0, 60.0, 12.0);
	FAcEnvCell CrownCell = GalleryCell;
	CrownCell.ShapeKey = 0x03D30003;
	FAcScenePlacement Beam;
	Beam.ModelId = 0x020006B2;
	CrownCell.Statics.Add(Beam);
	auto FindCell = [&CrownCell](uint32 Cell) -> const FAcEnvCell* { return Cell == Crown ? &CrownCell : nullptr; };
	auto HasKey = [Orb]() { return Orb->FindComponentByClass<UAcSpireOrbLightComponent>() != nullptr; };

	UAcSpireOrbLightComponent::Attach(Gallery, GalleryCell, Actors, FindCell, *Assets, *Effects, nullptr);
	TestFalse(TEXT("A crown hanging the beam keeps the key to itself"), HasKey());

	CrownCell.Statics.Reset();
	FAcEnvCell Elsewhere = GalleryCell;
	Elsewhere.ShapeKey = 0x03B10000;
	UAcSpireOrbLightComponent::Attach(Gallery, Elsewhere, Actors, FindCell, *Assets, *Effects, nullptr);
	TestFalse(TEXT("Another family's cell takes no key"), HasKey());

	UAcSpireOrbLightComponent::Attach(Gallery, GalleryCell, Actors, FindCell, *Assets, *Effects, nullptr);
	TestTrue(TEXT("A gallery whose crown hangs no beam fits the key over its orb"), HasKey());

	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
