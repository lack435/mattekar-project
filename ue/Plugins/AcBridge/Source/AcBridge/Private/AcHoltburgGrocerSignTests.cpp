#include "AcHoltburgPresentationComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcDungeonAmbientChannels.h"
#include "AcWorldStreamer.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGrocerSignAttachmentTest,
	"Mattekar.Rendering.GrocerSignAttachment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The remastered shop faces (docs/remastered-signs.md): grocer, healer, tavern, fletcher, armorer,
// jeweler, tailor, archmage, scribe, Ten Ox House, The Leaping Stallion.
static constexpr uint32 RemasteredShopFaces[] = {0x0500136F, 0x05000EF2, 0x05000EED, 0x05001374, 0x05000EF3, 0x05000EF0,
	0x05000EF5, 0x05000EEB, 0x05000EC1, 0x05000EF1, 0x05000EF6, 0x05000EF4, 0x05001C34};

/** The painting bound to the oak sign's paint face on Actor, or null when there is none. */
static UTexture* FindSignPainting(AActor& Actor, int32& OutOakParts)
{
	OutOakParts = 0;
	UTexture* Painting = nullptr;
	for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(&Actor))
	{
		const UStaticMesh* Mesh = Part->GetStaticMesh();
		if (!Mesh || !Mesh->GetPathName().StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/SM_Sign_"))) { continue; }
		++OutOakParts;
		if (Mesh->GetName() == TEXT("SM_Sign_paint") && Part->GetMaterial(0))
		{
			Part->GetMaterial(0)->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Painting")), Painting);
		}
	}
	return Painting;
}

bool FAcGrocerSignAttachmentTest::RunTest(const FString&)
{
	UMaterial* Hidden = LoadObject<UMaterial>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/M_Hidden.M_Hidden"));
	if (!TestNotNull(TEXT("Retail hiding material"), Hidden)) { return false; }
	TestTrue(TEXT("Hiding material supports the base skeletal rig in cooked builds"),
		Hidden->GetUsageByFlag(MATUSAGE_SkeletalMesh));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	auto* Base = NewObject<USkeletalMeshComponent>(Actor);
	Actor->SetRootComponent(Base);
	auto* Rig = NewObject<USkeletalMesh>(Base);
	UMaterial* Original = UMaterial::GetDefaultMaterial(MD_Surface);
	Rig->GetMaterials().Add(FSkeletalMaterial(Original));
	Rig->GetMaterials().Add(FSkeletalMaterial(Original));
	Base->SetSkeletalMeshAsset(Rig);
	Base->RegisterComponent();
	// Reproduce the live sign: two base-rig materials, no swapped part follower.
	UAcHoltburgPresentationComponent::AttachShopSign(*Base, 0x02000290, 0x05000EF2, TEXT("Part00"));
	auto* Presentation = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Base rig gets authored presentation"), Presentation))
	{
		World->DestroyWorld(false);
		return false;
	}
	// Exercise the same visible-source update as a Remastered tick while no
	// additions exist yet, even if another test left the requested assets resident.
	Base->SetCustomPrimitiveDataFloat(0, 0.375f);
	Presentation->UpdateAdditions(true);
	TestTrue(TEXT("Retail sign remains while additions are pending"), Base->GetMaterial(0) == Original);
	FlushAsyncLoading();
	Presentation->FinishGrocerSign();
	Presentation->UpdateAdditions(true);
	TInlineComponentArray<UStaticMeshComponent*> Added(Actor);
	TestEqual(TEXT("All three authored meshes attached without a follower"), Added.Num(), 3);
	for (UStaticMeshComponent* Mesh : Added)
	{
		TestTrue(TEXT("Base-rig geometry follows the sign part"),
			Mesh->GetAttachParent() == Base && Mesh->GetAttachSocketName() == TEXT("Part00"));
		TestTrue(TEXT("Authored geometry has no gameplay collision"),
			Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
		TestTrue(TEXT("Late additions become visible without a source visibility toggle"), Mesh->IsVisible());
		TestTrue(TEXT("Late additions inherit unchanged source primitive data"),
			Mesh->GetCustomPrimitiveData().Data == Base->GetCustomPrimitiveData().Data);
		if (Mesh->GetStaticMesh() && Mesh->GetStaticMesh()->GetName() == TEXT("SM_Sign_paint"))
		{
			// The mirrored object's weather pass wraps only materials no component claims (#2770).
			TestFalse(TEXT("The painted face is left to the object's weather pass"),
				UAcWorldStreamer::IsComponentOwnedMaterial(Mesh->GetMaterial(0)));
		}
	}
	ExpectCameraBodies(*this, *Actor, Base);
	// World Art = Classic hides the oak sign and gives the rig its retail materials back.
	Presentation->Present(true);
	TestTrue(TEXT("Remastered hides the retail sign"), Base->GetMaterial(0) == Hidden && Base->GetMaterial(1) == Hidden);
	Presentation->Present(false);
	TestTrue(TEXT("Classic restores the retail sign"), Base->GetMaterial(0) == Original && Base->GetMaterial(1) == Original);
	for (UStaticMeshComponent* Mesh : TInlineComponentArray<UStaticMeshComponent*>(Actor))
	{
		TestFalse(TEXT("Classic hides the oak sign"), Mesh->IsVisible());
	}
	Presentation->Present(true);
	UAcHoltburgPresentationComponent::AttachShopSign(*Base, 0x02000290, 0x05000EF2, TEXT("Part00"));
	TestEqual(TEXT("Repeated attach adds no duplicate geometry"),
		TInlineComponentArray<UStaticMeshComponent*>(Actor).Num(), 3);
	// A later part swap replaces the source while keeping one owner and three pieces.
	auto* Follower = NewObject<UStaticMeshComponent>(Actor);
	Follower->SetupAttachment(Base);
	auto* Mesh = NewObject<UStaticMesh>(Follower);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Original));
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Original));
	Follower->SetStaticMesh(Mesh);
	Follower->RegisterComponent();
	UAcHoltburgPresentationComponent::AttachShopSign(*Follower, 0x02000290, 0x05000EF2);
	FlushAsyncLoading();
	Actor->FindComponentByClass<UAcHoltburgPresentationComponent>()->TickComponent(0.f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("Source change keeps one owner"),
		TInlineComponentArray<UAcHoltburgPresentationComponent*>(Actor).Num(), 1);
	TestEqual(TEXT("Old additions removed when source changes"),
		TInlineComponentArray<UStaticMeshComponent*>(Actor).Num(), 4);
	Actor->FindComponentByClass<UAcHoltburgPresentationComponent>()->DestroyComponent();
	// Every remastered shop, in any town, shows the oak sign with its own painting.
	for (const uint32 Face : RemasteredShopFaces)
	{
		const bool bNoticeBoard = Face == 0x0500136F;
		const FString Expected = bNoticeBoard
			? TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/NoticeBoard/T_Notices.T_Notices")
			: FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/ShopSigns/T_%08X.T_%08X"), Face, Face);
		UAcHoltburgPresentationComponent::AttachShopSign(*Base, 0x02000290, Face, TEXT("Part00"));
		FlushAsyncLoading();
		Presentation = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(*FString::Printf(TEXT("Face %08X receives the oak sign"), Face), Presentation)) { continue; }
		Presentation->FinishGrocerSign();
		int32 OakParts = 0;
		const UTexture* Painting = FindSignPainting(*Actor, OakParts);
		TestEqual(*FString::Printf(TEXT("Face %08X attaches the three oak sign parts"), Face), OakParts, 3);
		TestEqual(*FString::Printf(TEXT("Face %08X paints its own painting"), Face),
			Painting ? Painting->GetPathName() : FString(), Expected);
		for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Actor))
		{
			if (Part == Follower) { continue; }
			TestEqual(TEXT("Shop sign adds no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			// Nobody paints the back of a sign: every face, the notice board's included, has plain boards behind.
			if (Part->GetStaticMesh() && Part->GetStaticMesh()->GetName() == TEXT("SM_Sign_paint"))
			{
				UTexture* BackPainting = nullptr;
				TestTrue(*FString::Printf(TEXT("Face %08X has a separate plain wooden back"), Face), Part->GetMaterial(0)->GetTextureParameterValue(
					FMaterialParameterInfo(TEXT("BackPainting")), BackPainting) && BackPainting && BackPainting != Painting);
			}
		}
		if (bNoticeBoard)
		{
			Presentation->Present(true);
			TestTrue(TEXT("Notice board hides the native face under Remastered"), Base->GetMaterial(0) == Hidden);
			Presentation->Present(false);
			TestTrue(TEXT("Notice board restores the native face under Classic"), Base->GetMaterial(0) == Original);
		}
	}
	// Changing faces while a load is pending replaces the old art with the new face's painting.
	UAcHoltburgPresentationComponent::AttachShopSign(*Base, 0x02000290, 0x05000EF3, TEXT("Part00"));
	UAcHoltburgPresentationComponent::AttachShopSign(*Base, 0x02000290, 0x05001374, TEXT("Part00"));
	TestEqual(TEXT("A changed face keeps one owner"),
		TInlineComponentArray<UAcHoltburgPresentationComponent*>(Actor).Num(), 1);
	FlushAsyncLoading();
	Actor->FindComponentByClass<UAcHoltburgPresentationComponent>()->FinishGrocerSign();
	int32 OakParts = 0;
	const UTexture* Painting = FindSignPainting(*Actor, OakParts);
	TestEqual(TEXT("A changed face attaches one oak sign"), OakParts, 3);
	TestTrue(TEXT("A changed face paints the new face"), Painting && Painting->GetName() == TEXT("T_05001374"));
	Actor->FindComponentByClass<UAcHoltburgPresentationComponent>()->Present(true);
	TestTrue(TEXT("The tavern face hides the retail sign"), Base->GetMaterial(0) == Hidden);
	// A face without a remastered painting keeps the retail sign, and changing to one releases ours.
	UAcHoltburgPresentationComponent::AttachShopSign(*Base, 0x02000290, 0x0500FFFF, TEXT("Part00"));
	TestNull(TEXT("Changing to an unknown face releases the replacement"),
		Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Releasing restores the retail sign"), Base->GetMaterial(0) == Original);
	FindSignPainting(*Actor, OakParts);
	TestEqual(TEXT("Releasing removes the oak sign"), OakParts, 0);
	UAcHoltburgPresentationComponent::AttachShopSign(*Base, 0x02000290, 0x0500FFFF, TEXT("Part00"));
	TestNull(TEXT("An unknown face keeps the retail sign"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	// The round wall sign is static. The healer eye must replace the master's default wheat.
	AActor* Shop = World->SpawnActor<AActor>();
	UStaticMeshComponent* Board = NewObject<UStaticMeshComponent>(Shop);
	Shop->SetRootComponent(Board);
	Board->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Board->SetMaterial(0, Original);
	Board->RegisterComponent();
	UAcHoltburgPresentationComponent::AttachShopSign(*Board, 0x020005C5, 0x050017DA);
	FlushAsyncLoading();
	Presentation = Shop->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Round shop sign owner"), Presentation))
	{
		Presentation->FinishGrocerSign();
		Presentation->Present(true);
		TestTrue(TEXT("Round sign masks native board"), Board->GetMaterial(0) == Hidden);
		UTexture* Face = nullptr;
		UTexture* Relief = nullptr;
		for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Shop))
		{
			if (Part == Board) { continue; }
			if (UMaterialInterface* Plaque = Part->GetMaterial(Part->GetMaterialIndex(TEXT("Plaque"))))
			{
				Plaque->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Painting")), Face);
				Plaque->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Relief")), Relief);
			}
			TestTrue(TEXT("Round sign takes the full native ambient"),
				GetLightingChannelMaskForStruct(Part->LightingChannels) == AcDungeonAmbientChannels::Native);
		}
		TestTrue(TEXT("Healer eye replaces the default wheat"), Face && Face->GetName() == TEXT("T_050017DA"));
		TestTrue(TEXT("Healer cracks follow its own painting"),
			Relief && Relief->GetName() == TEXT("T_050017DA_Relief"));
		Presentation->Present(false);
		TestTrue(TEXT("Round sign restores native board"), Board->GetMaterial(0) == Original);
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
