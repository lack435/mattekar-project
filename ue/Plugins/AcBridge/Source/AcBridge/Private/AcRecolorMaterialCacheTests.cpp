#include "AcRecolorMaterialCache.h"

#include "AcTextureBorderClamp.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRecolorMaterialCacheTest,
	"Mattekar.Assets.RuntimeTexture.RecolorMaterialCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRecolorMaterialCacheTest::RunTest(const FString&)
{
	using EKind = UAcRecolorMaterialCache::EKind;
	const TStrongObjectPtr<UAcRecolorMaterialCache> Cache(NewObject<UAcRecolorMaterialCache>());
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("AcRecolorMaterialCacheTest"), GetTransientPackage());
	const TStrongObjectPtr<UWorld> KeepWorld(World);
	const auto MakeWearer = [World]()
	{
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(World);
		Component->RegisterComponentWithWorld(World);
		return TStrongObjectPtr<UStaticMeshComponent>(Component);
	};
	const TStrongObjectPtr<UStaticMeshComponent> Wearer = MakeWearer();
	const TStrongObjectPtr<UStaticMeshComponent> Preview = MakeWearer();

	const FColor Red[] = {FColor::Red, FColor::Red};
	const FColor Mixed[] = {FColor::Red, FColor::Blue};
	const FAcTextureBorderClamp Wrap;
	UTexture2D* RedTexture = Cache->FindOrCreateTexture(2, 1, Red, Wrap);
	if (!TestNotNull(TEXT("a texture is built"), RedTexture))
	{
		return false;
	}
	const TStrongObjectPtr<UTexture2D> KeepTexture(RedTexture);   // a real material holds the texture it draws
	TestTrue(TEXT("the same pixels share it"), Cache->FindOrCreateTexture(2, 1, Red, Wrap) == RedTexture);
	TestTrue(TEXT("another shape does not"), Cache->FindOrCreateTexture(1, 2, Red, Wrap) != RedTexture);
	TestTrue(TEXT("another border does not"), Cache->FindOrCreateTexture(2, 1, Red, {true, false}) != RedTexture);
	TestTrue(TEXT("other pixels do not"), Cache->FindOrCreateTexture(2, 1, Mixed, Wrap) != RedTexture);

	// Three materials: worn, only drawn by something the cache does not know, and drawn by nothing.
	const auto AddMaterial = [&Cache, &Wearer, RedTexture](uint64 Key)
	{
		UMaterialInstanceDynamic* Material =
			UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), GetTransientPackage());
		Cache->Add(EKind::Recolor, Key, *Wearer, Material, RedTexture);
		return Material;
	};
	UMaterialInstanceDynamic* Worn = AddMaterial(1);
	UMaterialInstanceDynamic* Previewed = AddMaterial(2);
	AddMaterial(3);
	Wearer->SetMaterial(0, Worn);
	Preview->SetMaterial(0, Previewed);
	Cache->Add(EKind::Recolor, 4, *Wearer, nullptr, nullptr);

	const auto IsCached = [&Cache, &Wearer](uint64 Key)
	{
		UMaterialInstanceDynamic* Material = nullptr;
		return Cache->Find(EKind::Recolor, Key, *Wearer, Material) && Material;
	};
	const double Now = FPlatformTime::Seconds();
	Cache->Trim(Now + 1000.0, MAX_int64, 300.0);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	TestTrue(TEXT("nothing goes while under budget"), IsCached(3));
	Cache->Trim(Now + 100.0, 0, 300.0);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	TestTrue(TEXT("nothing goes before it was unworn long enough"), IsCached(3));
	Cache->Trim(Now + 1000.0, 0, 300.0);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	TestTrue(TEXT("a worn material stays"), IsCached(1));
	TestTrue(TEXT("a material something else draws stays, and is found again"), IsCached(2));
	TestTrue(TEXT("it is the same one"), Preview->GetMaterial(0) == Previewed);
	TestFalse(TEXT("an unworn material goes"), IsCached(3));
	UMaterialInstanceDynamic* Failed = nullptr;
	TestTrue(TEXT("a failed build is not tried again"), Cache->Find(EKind::Recolor, 4, *Wearer, Failed));
	TestNull(TEXT("a failed build has no material"), Failed);
	UMaterialInstanceDynamic* Other = nullptr;
	TestFalse(TEXT("an override with the same key is another entry"), Cache->Find(EKind::Override, 1, *Wearer, Other));

	Wearer->DestroyComponent();
	Preview->DestroyComponent();
	World->DestroyWorld(false);
	return true;
}

#endif
