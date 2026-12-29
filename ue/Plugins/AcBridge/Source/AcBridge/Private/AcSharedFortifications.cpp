#include "AcSharedFortifications.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

static constexpr uint32 FortIdentities[] = {
	0x01001124, 0x01001117, 0x01001126, 0x01001128, 0x01001127,
	0x03E60000, 0x03E60001, 0x03E60002, 0x03E60003, 0x020003F2,
	0x0100115E, 0x01001161, 0x03EB0000, 0x03EB0001, 0x03EB0002,
	0x03EB0003, 0x01001130, 0x020003FB, 0x01000E2A, 0x01001201};

bool AcSharedFortifications::IsSupported(uint32 ModelOrShape)
{
	for (uint32 Identity : FortIdentities)
	{
		if (Identity == ModelOrShape) { return true; }
	}
	return false;
}

bool AcSharedFortifications::IsDetail(uint32 ModelOrShape)
{
	return ModelOrShape == 0x01001126 || ModelOrShape == 0x01001127 || ModelOrShape == 0x01001128 ||
		ModelOrShape == 0x020003F2 || ModelOrShape == 0x020003FB || ModelOrShape == 0x01000E2A;
}

TArray<FSoftObjectPath> AcSharedFortifications::AssetPaths(bool bDetails)
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Identity : FortIdentities)
	{
		if (IsDetail(Identity) != bDetails) { continue; }
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSM_%08X"), AssetRoot, Identity)));
		if (Identity == 0x01000E2A)
		{
			for (uint32 Variant = 1; Variant < 6; ++Variant)
			{
				Paths.Add(AcTownDecorationAssets::ObjectPath(
					FString::Printf(TEXT("%sSM_%08X_V%u"), AssetRoot, Identity, Variant)));
			}
		}
	}
	if (bDetails) { return Paths; }
	for (const TCHAR* Name : {TEXT("banner_cloth"), TEXT("banner_iron")})
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
	}
	return Paths;
}

void AcSharedFortifications::Attach(UStaticMeshComponent& Source, uint32 ModelOrShape)
{
	if (!IsSupported(ModelOrShape) || !Source.GetOwner() || !Source.GetStaticMesh() ||
		Source.ComponentHasTag(TEXT("SharedFortificationAttached"))) { return; }
	// Validate the appropriate bundle before hiding a source. Common floor panels
	// and stakes do not load the large tower meshes. Failed or
	// missing optional content remains native, including its existing collision.
	for (const FSoftObjectPath& Path : AssetPaths(IsDetail(ModelOrShape)))
	{
		const UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path.ToString());
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty()) { return; }
		for (const FStaticMaterial& Finish : Mesh->GetStaticMaterials())
		{
			if (!Finish.MaterialInterface) { return; }
		}
	}
	FTransform PanelMount = FTransform::Identity;
	FString AssetPath = FString::Printf(TEXT("%sSM_%08X"), AssetRoot, ModelOrShape);
	if (ModelOrShape == 0x01000E2A)
	{
		// Deterministic placement selection across 6 shared-row variants x 0/180 deg flip
		// (12 orientations, symmetric about X=0 so floor rows continue through 2 m seams; #9888).
		const FVector Absolute = Source.GetWorld()
			? Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation)
			: Source.GetComponentLocation();
		const uint32 Hash = GetTypeHash(FIntVector(Absolute.GridSnap(1.0)));
		const uint32 Variant = Hash % 6u;
		if (Variant > 0u)
		{
			AssetPath = FString::Printf(TEXT("%sSM_%08X_V%u"), AssetRoot, ModelOrShape, Variant);
		}
		if (((Hash / 6u) & 1u) != 0u)
		{
			PanelMount = FTransform(FRotator(0.0, 180.0, 0.0));
		}
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(AssetPath);
	UStaticMeshComponent* Shell = UAcHoltburgPresentationComponent::AddMesh(
		Source, Source, Mesh, EAcPresentationLighting::RetainSource, NAME_None, PanelMount);
	if (!Shell) { return; }
	if (ModelOrShape == 0x01001117 || ModelOrShape == 0x01001161)
	{
		const FTransform Mount(FRotator(0, ModelOrShape == 0x01001161 ? 90 : 0, 0));
		for (const TCHAR* Name : {TEXT("banner_cloth"), TEXT("banner_iron")})
		{
			UStaticMesh* Banner = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_") + Name);
			if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Banner, EAcPresentationLighting::RetainSource, NAME_None, Mount))
			{
				if (FString(Name) == TEXT("banner_cloth")) { AcUtil::OptOutOfCameraCollision(*Addition); }
			}
		}
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("SharedFortificationAttached"));
}
