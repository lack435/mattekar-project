#include "AcHoltburgPresentationComponent.h"
#include "AcRemasterSourceMaterials.h"
#include "AcTownDecorationAssets.h"
#include "AcBridgeLog.h"
#include "AcDungeonAmbientChannels.h"
#include "AcFittedSigns.h"
#include "AcWorldStreamer.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

// The oak rig's default notices and shop overrides share one frame.
// Each face keeps its own painting (docs/remastered-signs.md).
static constexpr uint32 ShopSignFaces[] = {
	0x0500136F, // Generic pinned notices (the rig's unmodified face)
	0x05000EF2, // Grocer
	0x05000EED, // Healer
	0x05001374, // Tavern
	0x05000EF3, // Fletcher
	0x05000EF0, // Armorer
	0x05000EF5, // Jeweler
	0x05000EEB, // Tailor
	0x05000EC1, // Archmage
	0x05000EF1, // Scribe
	0x05000EF6, // Ten Ox House
	0x05000EF4, // The Leaping Stallion
	0x05001C34, // Danby's Outpost (a hand-lettered name board, not an emblem)
};
static const TCHAR* const ShopSignMeshRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/");
static const TCHAR* const ShopSignHidden = TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/M_Hidden");
static constexpr uint32 NoticeBoardFace = 0x0500136F;
static const TCHAR* const NoticeBoardPaint = TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/NoticeBoard/M_NoticeBoard");
// The paint master's texture parameter; each sign binds its face's painting to it.
static const FName ShopSignPaintingParameter(TEXT("Painting"));

static bool IsShopSignFace(uint32 FaceTexture)
{
	for (const uint32 Face : ShopSignFaces)
	{
		if (Face == FaceTexture) { return true; }
	}
	return false;
}

static FString ShopSignPainting(uint32 FaceTexture)
{
	if (FaceTexture == NoticeBoardFace)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/NoticeBoard/T_Notices");
	}
	return FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/ShopSigns/T_%08X"), FaceTexture);
}

void UAcHoltburgPresentationComponent::AttachShopSign(UMeshComponent& SourceMesh, uint32 SetupId,
	uint32 FaceTexture, FName Socket)
{
	AActor* Actor = SourceMesh.GetOwner();
	if (!Actor) { return; }
	const FSoftObjectPath* Model = AcFittedSigns::ShopModel(FaceTexture);
	const uint32 DefaultFace = AcFittedSigns::DefaultFace(SetupId);
	const bool bFitted = Model && Model == AcFittedSigns::ShopModel(DefaultFace);
	const bool bSupported = SourceMesh.GetNumMaterials() > 0 &&
		(bFitted || (SetupId == 0x02000290 && IsShopSignFace(FaceTexture)));
	if (auto* Existing = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		if (!Existing->ShopSignTexture) { return; }
		if (bSupported && Existing->Source == &SourceMesh && Existing->ShopSignTexture == FaceTexture) { return; }
		// Rebuilt parts and changed sign faces must release the prior presentation.
		Existing->DestroyComponent();
	}
	if (!bSupported) { return; }
	UAcHoltburgPresentationComponent* Component = NewObject<UAcHoltburgPresentationComponent>(Actor);
	Component->Source = &SourceMesh;
	Component->ShopSignTexture = FaceTexture;
	Component->GrocerSignSocket = Socket;
	Component->bGrocerSignPending = true;
	Component->SetComponentTickEnabled(true);
	TArray<FSoftObjectPath> Paths;
	Paths.Add(AcTownDecorationAssets::ObjectPath(ShopSignPainting(FaceTexture)));
	Paths.Add(AcTownDecorationAssets::ObjectPath(ShopSignHidden));
	if (FaceTexture == NoticeBoardFace)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(NoticeBoardPaint));
	}
	if (Model)
	{
		Paths.Add(*Model);
		if (const FSoftObjectPath Relief = AcFittedSigns::ShopRelief(FaceTexture); Relief.IsValid())
		{
			Paths.Add(Relief);
		}
	}
	else
	{
		for (const TCHAR* Name : {TEXT("SM_Sign_wood"), TEXT("SM_Sign_paint"), TEXT("SM_Sign_iron")})
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(FString(ShopSignMeshRoot) + Name));
		}
	}
	Component->FixtureLoad.Request(Paths);
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

void UAcHoltburgPresentationComponent::FinishGrocerSign()
{
	if (!bGrocerSignPending || !FixtureLoad.IsComplete()) { return; }
	bGrocerSignPending = false;
	if (!IsValid(Source)) { return; }
	// Sample the local winter cap before the addition copies the primitive data.
	UAcWorldStreamer* Weather = GetWeatherStreamer();
	if (UStaticMeshComponent* SourceStatic = Cast<UStaticMeshComponent>(Source);
		Weather && SourceStatic && !AcDungeonAmbientChannels::IsInDungeonCell(*SourceStatic))
	{
		Weather->BindWinterCapAffinity(*SourceStatic);
	}
	if (const FSoftObjectPath* Model = AcFittedSigns::ShopModel(ShopSignTexture))
	{
		UTexture* Emblem = AcTownDecorationAssets::Resolve<UTexture>(ShopSignPainting(ShopSignTexture));
		if (Emblem && AcFittedSigns::Mount(*Source, GrocerSignSocket,
			*Model, *Emblem, 0, Cast<UTexture>(AcFittedSigns::ShopRelief(ShopSignTexture).ResolveObject())))
		{
			bAdditionsVisible = false;
			LastPrimitiveData.Reset();
		}
		return;
	}
	auto* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(ShopSignHidden);
	TArray<UStaticMesh*> Meshes;
	for (const TCHAR* Role : {TEXT("wood"), TEXT("paint"), TEXT("iron")})
	{
		const FString Path = FString::Printf(TEXT("%sSM_Sign_%s"), ShopSignMeshRoot, Role);
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path);
		if (!Mesh)
		{
			UE_LOG(LogAcObjectMirror, Warning, TEXT("Shop sign: missing authored mesh %s; retaining retail sign"), *Path);
			return;
		}
		Meshes.Add(Mesh);
	}
	if (!Hidden)
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("Shop sign: missing hiding material; retaining retail sign"));
		return;
	}
	const FString PaintingPath = ShopSignPainting(ShopSignTexture);
	UTexture* Painting = AcTownDecorationAssets::Resolve<UTexture>(PaintingPath);
	UMaterialInterface* PaintMaster = ShopSignTexture == NoticeBoardFace
		? AcTownDecorationAssets::Resolve<UMaterialInterface>(NoticeBoardPaint) : Meshes[1]->GetMaterial(0);
	UTexture* DefaultPainting = nullptr;
	if (!Painting || !PaintMaster ||
		!PaintMaster->GetTextureParameterValue(FMaterialParameterInfo(ShopSignPaintingParameter), DefaultPainting))
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("Shop sign: no painting %s or no %s parameter on %s; retaining retail sign"),
			*PaintingPath, *ShopSignPaintingParameter.ToString(), *GetNameSafe(PaintMaster));
		return;
	}
	// Outered to the actor, not a component: the mirrored object's weather pass wraps only materials
	// it does not consider component-owned, and the wrapper copies the painting with the parameters.
	UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(PaintMaster, GetOwner());
	Paint->SetTextureParameterValue(ShopSignPaintingParameter, Painting);
	// The sign's parts join the mirrored object, whose weather pass wraps them in its coverage (#2770).
	for (int32 Index = 0; Index < Meshes.Num(); ++Index)
	{
		UStaticMeshComponent* Visual = AddMesh(*Source, *Source, Meshes[Index], EAcPresentationLighting::RetainSource, GrocerSignSocket);
		if (!Visual) { continue; }
		if (Index == 1) { Visual->SetMaterial(0, Paint); }
		// The sign swings on its rig, which never stopped the camera either.
		AcUtil::OptOutOfCameraCollision(*Visual);
	}
	AcRemasterSourceMaterials::Visit(*Source, [this, Hidden](int32 Slot)
	{
		AddSurface(*Source, Slot, Hidden);
	});
	// Pending ticks may already have cached the visible source. The new meshes
	// start hidden and need their first visibility and primitive-data update.
	bAdditionsVisible = false;
	LastPrimitiveData.Reset();
}
