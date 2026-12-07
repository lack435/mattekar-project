#include "AcGharundimTent.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

static const TCHAR* TentPart(uint32 Identity)
{
	switch (Identity)
	{
	case AcGharundimTent::ExteriorId: return TEXT("exterior");
	case 0x03C30000: return TEXT("front");
	case 0x03C30001: return TEXT("interior");
	case 0x03C30002: return TEXT("back");
	case AcGharundimTent::VariantAExteriorId: return TEXT("exterior");
	case 0x03BF0000: return TEXT("entry");
	case 0x03BF0001: return TEXT("interior");
	default: return nullptr;
	}
}

AcGharundimTent::EVariant AcGharundimTent::VariantFor(uint32 Identity)
{
	if (!TentPart(Identity)) { return EVariant::None; }
	return Identity == VariantAExteriorId || (Identity >> 16) == 0x03BF ? EVariant::A : EVariant::B;
}

static const TCHAR* TentRoot(AcGharundimTent::EVariant Variant)
{
	return Variant == AcGharundimTent::EVariant::A
		? TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TentEDC/") : AcGharundimTent::AssetRoot;
}

bool AcGharundimTent::IsSupported(uint32 Identity)
{
	return !!TentPart(Identity);
}

bool AcGharundimTent::IsExterior(uint32 Identity)
{
	return Identity == ExteriorId || Identity == VariantAExteriorId;
}

TArray<FSoftObjectPath> AcGharundimTent::AssetPaths(EVariant Variant)
{
	TArray<FSoftObjectPath> Result;
	if (Variant == EVariant::None) { return Result; }
	const TArray<const TCHAR*> Names = Variant == EVariant::A
		? TArray<const TCHAR*>{TEXT("exterior"), TEXT("entry"), TEXT("interior")}
		: TArray<const TCHAR*>{TEXT("exterior"), TEXT("front"), TEXT("interior"), TEXT("back")};
	for (const TCHAR* Name : Names)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(TentRoot(Variant)) + TEXT("SM_") + Name));
	}
	return Result;
}

UStaticMeshComponent* AcGharundimTent::Attach(UStaticMeshComponent& Source, uint32 Identity)
{
	const TCHAR* Part = TentPart(Identity);
	if (!Part || !Source.GetOwner() || !Source.GetStaticMesh() ||
		Source.ComponentHasTag(TEXT("GharundimTentAttached")))
	{
		return nullptr;
	}
	const EVariant Variant = VariantFor(Identity);
	for (const FSoftObjectPath& Path : AssetPaths(Variant))
	{
		const UStaticMesh* Mesh = Cast<UStaticMesh>(Path.ResolveObject());
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return nullptr;
		}
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(TentRoot(Variant)) + TEXT("SM_") + Part);
	UStaticMeshComponent* Visual = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
	if (!Visual) { return nullptr; }
	Visual->ComponentTags.Add(TEXT("GharundimTentAuthored"));
	Visual->SetEvaluateWorldPositionOffset(true);
	// The canvas keeps AddMesh's camera body (#3682): the hidden source hands the camera over, so
	// the tent's walls and roof are all that can stop it. The body keeps the rest pose the pinned
	// billow only sways around.
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("GharundimTentAttached"));
	return Visual;
}
