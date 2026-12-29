#include "AcHoltburgPresentationComponent.h"

#include "AcAuthoredPropCatalog.h"
#include "AcAuthoredPropPolicy.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureLightProfile.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

// The accepted beam mount, in the cottage room's native local centimetres. The hanging ring seats one
// centimetre into the timber; the housing clears the floor.
static const FVector AcCottageBeamMount(205.007966, -0.003963, 295.086605);
// A retail lantern this near the mount lights the same spot.
static constexpr double AcCottageLanternReachCm = 150.0;

bool UAcHoltburgPresentationComponent::NeedsCottageLantern(const FAcEnvCell& Room, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Room.ShapeKey != 0x03480000 ||
		Room.Statics.ContainsByPredicate([](const FAcScenePlacement& Static) { return Static.ModelId == 0x020001BC; }))
	{
		return false;
	}
	// AC metres are right-handed: the mount's Y turns over.
	const FVector Mount = Room.AcPos +
		Room.AcRot.RotateVector(FVector(AcCottageBeamMount.X, -AcCottageBeamMount.Y, AcCottageBeamMount.Z) / 100.0);
	const auto HasLanternNear = [&Mount](const FAcEnvCell& Cell)
	{
		return Cell.Statics.ContainsByPredicate([&Mount](const FAcScenePlacement& Static)
		{
			return AcAuthoredProp::Role(Static.ModelId) == AcAuthoredProp::ERole::WallLantern &&
				FVector::Dist(Static.AcPos, Mount) * 100.0 <= AcCottageLanternReachCm;
		});
	};
	if (HasLanternNear(Room)) { return false; }
	for (const int32 Index : Room.Visible)
	{
		const FAcEnvCell* Cell = FindCell(static_cast<uint16>(Index));
		if (Cell && HasLanternNear(*Cell)) { return false; }
	}
	return true;
}

void UAcHoltburgPresentationComponent::AddCottageLantern(UStaticMeshComponent& SourceMesh)
{
	// Dressing for the cottage rooms without a lamp, never part of the shared prefab. The caller chooses the room.
	AActor* Actor = SourceMesh.GetOwner();
	if (!Actor || !SourceMesh.GetStaticMesh() ||
		SourceMesh.ComponentHasTag(TEXT("CottageInstanceLanternAttached")))
	{
		return;
	}
	if (const UAcHoltburgPresentationComponent* Existing = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		Existing && Existing->Source != &SourceMesh)
	{
		return;
	}
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::CottageLantern))
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Path.ResolveObject());
		if (!Mesh) { return; }
		Meshes.Add(Mesh);
	}
	const FTransform Mount(FQuat::Identity, AcCottageBeamMount, FVector(1.000046));
	for (UStaticMesh* Mesh : Meshes)
	{
		UStaticMeshComponent* Part = AddMesh(SourceMesh, SourceMesh, Mesh, EAcPresentationLighting::RetainSource, NAME_None, Mount);
		if (!Part) { return; }
		Part->SetCastShadow(false);
		// A lamp hanging at head height must not catch the camera.
		AcUtil::OptOutOfCameraCollision(*Part);
		Part->ComponentTags.Add(TEXT("CottageInstanceLantern"));
		Part->ComponentTags.Add(TEXT("MattekarLampGlow"));
	}
	UAcHoltburgPresentationComponent* Component = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	// The accepted 020001BD lantern has linear RGB 250/215/156, base intensity
	// 100 and a 7.5 m scaled range, shared with authored interior torches. The native
	// service supplies live exposure compensation, falloff, source radius and flicker.
	Component->LanternLight = Component->AddFixtureLight(SourceMesh,
		Mount.TransformPosition(FVector(0, 0, -36)), FLinearColor(250.0f / 255.0f, 215.0f / 255.0f, 156.0f / 255.0f));
	Component->LanternLight->ComponentTags.Add(TEXT("CottageInstanceLantern"));
	// The shared lantern's housing shades it: the profile's zero is along the light, so the light looks straight down.
	Component->LanternLight->SetRelativeRotation(Mount.GetRotation() * FRotator(-90.0, 0.0, 0.0).Quaternion());
	Component->LanternLight->SetIESTexture(AcTownDecorationAssets::Resolve<UTextureLightProfile>(
		AcAuthoredPropCatalog::LightProfilePath(AcAuthoredProp::ERole::WallLantern)));
	SourceMesh.ComponentTags.Add(TEXT("CottageInstanceLanternAttached"));
}
