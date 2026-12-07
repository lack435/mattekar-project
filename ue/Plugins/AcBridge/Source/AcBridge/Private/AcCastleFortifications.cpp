#include "AcCastleFortifications.h"
#include "AcFireComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

namespace
{
struct FCastleBundle
{
	uint32 Exterior = 0;
	uint32 Room = 0;
	AcTownDecorationAssets::ESet Set = AcTownDecorationAssets::ESet::CastleWall;
};
}

static constexpr FCastleBundle CastleBundles[] = {
	{0x01002CDE, 0, AcTownDecorationAssets::ESet::CastleWall},
	{0x01002D1B, 0x054F0000, AcTownDecorationAssets::ESet::CastleTower},
	{0x01002D20, 0, AcTownDecorationAssets::ESet::CastleReturnWalls},
	{0x01002D21, 0, AcTownDecorationAssets::ESet::CastleReturnWalls},
	{0x01002D22, 0x05520000, AcTownDecorationAssets::ESet::CastleTallTower},
	{0x01002D23, 0, AcTownDecorationAssets::ESet::CastleRaisedWall},
	{0x01002D24, 0, AcTownDecorationAssets::ESet::CastleGateSurrounds},
	{0x01002D25, 0, AcTownDecorationAssets::ESet::CastleGateSurrounds},
	{0x01002EEC, 0x056F0000, AcTownDecorationAssets::ESet::CastleFourDoorTower},
	{0x01002EED, 0x05700000, AcTownDecorationAssets::ESet::CastleWestArmTower},
	{0x01002EEE, 0x05710000, AcTownDecorationAssets::ESet::CastleSouthArmTower},
	{0x01002EEF, 0, AcTownDecorationAssets::ESet::CastleDiagonalGate},
	// The native setup has already baked its part rotation into the mesh.
	// Routing the upright GfxObj 010000DE would apply the wrong local frame.
	{0x0200088D, 0, AcTownDecorationAssets::ESet::CastlePlatform}
};

TOptional<AcTownDecorationAssets::ESet> AcCastleFortifications::RequiredSet(uint32 ModelOrShape)
{
	for (const FCastleBundle& Bundle : CastleBundles)
	{
		if (ModelOrShape == Bundle.Exterior || (Bundle.Room && ModelOrShape == Bundle.Room))
		{
			return Bundle.Set;
		}
	}
	if (ModelOrShape == 0x01002D1C || ModelOrShape == 0x01002D1E)
	{
		return AcTownDecorationAssets::ESet::CastleRamps;
	}
	return {};
}

bool AcCastleFortifications::IsSupported(uint32 ModelOrShape)
{
	return RequiredSet(ModelOrShape).IsSet();
}

TArray<FSoftObjectPath> AcCastleFortifications::AssetPaths(AcTownDecorationAssets::ESet Set)
{
	TArray<FSoftObjectPath> Paths;
	bool bTower = false;
	for (const FCastleBundle& Bundle : CastleBundles)
	{
		if (Bundle.Set != Set) { continue; }
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSM_%08X"), AssetRoot, Bundle.Exterior)));
		if (Bundle.Room)
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSM_%08X"), AssetRoot, Bundle.Room)));
			bTower = true;
		}
	}
	if (bTower || Set == AcTownDecorationAssets::ESet::CastleRamps)
	{
		for (const TCHAR* Name : {TEXT("01002D1C"), TEXT("01002D1E")})
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
		}
		Paths.Append(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::WallTorch));
	}
	if (Set == AcTownDecorationAssets::ESet::CastleTower)
	{
		for (const TCHAR* Name : {TEXT("banner_cloth"), TEXT("banner_iron")})
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
		}
	}
	return Paths;
}

static FTransform CastleBannerMount(const UStaticMeshComponent& Source)
{
	const FVector Pivot(-850, 850, 0);
	const UWorld* World = Source.GetWorld();
	const FVector Absolute = Source.GetComponentTransform().TransformPosition(Pivot) +
		(World ? FVector(World->OriginLocation) : FVector::ZeroVector);
	// B470's western entrance tower faces a quarter-turn from its eastern twin.
	// Use the absolute authored centre so this survives world-origin rebasing.
	if (Absolute.Equals(FVector(3463550, -2152450, 4200), 1.0))
	{
		const FQuat Rotation(FRotator(0, 90, 0));
		return FTransform(Rotation, Pivot - Rotation.RotateVector(Pivot));
	}
	return FTransform::Identity;
}

/** Whether the source's bundle is prepared and complete. Each tower admits its shell and room together;
 *  shared ramps admit their own small bundle, so they can upgrade even if a tower's room is missing.
 *  Missing required assets preserve native visuals for that source bundle. The torches' fire is optional
 *  (their own flame stands in) and is no mesh. */
static bool IsBundleReady(uint32 ModelOrShape)
{
	const TOptional<AcTownDecorationAssets::ESet> Set = AcCastleFortifications::RequiredSet(ModelOrShape);
	if (!Set) { return false; }
	const TArray<FSoftObjectPath> Fire = UAcFireComponent::AssetPaths();
	for (const FSoftObjectPath& Path : AcCastleFortifications::AssetPaths(Set.GetValue()))
	{
		if (Fire.Contains(Path)) { continue; }
		const UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path.ToString());
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty()) { return false; }
		for (const FStaticMaterial& Finish : Mesh->GetStaticMaterials())
		{
			if (!Finish.MaterialInterface) { return false; }
		}
	}
	return true;
}

void AcCastleFortifications::Attach(UStaticMeshComponent& Source, uint32 ModelOrShape)
{
	if (!Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("CastleFortificationAttached")) ||
		!IsBundleReady(ModelOrShape)) { return; }
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
		FString::Printf(TEXT("%sSM_%08X"), AssetRoot, ModelOrShape));
	UStaticMeshComponent* Shell = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
	if (!Shell) { return; }
	if (ModelOrShape == 0x01002D1B)
	{
		const FTransform Mount = CastleBannerMount(Source);
		for (const TCHAR* Name : {TEXT("banner_cloth"), TEXT("banner_iron")})
		{
			UStaticMesh* Banner = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_") + Name);
			UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Banner, EAcPresentationLighting::RetainSource, NAME_None, Mount);
			// The iron rod keeps its camera body; the hanging cloth lets the camera through.
			if (Addition && FString(Name) == TEXT("banner_cloth"))
			{
				AcUtil::OptOutOfCameraCollision(*Addition);
			}
		}
	}
	for (const FTransform& Mount : TorchMounts(ModelOrShape))
	{
		UAcHoltburgPresentationComponent::AddWallTorch(Source, Mount);
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("CastleFortificationAttached"));
}

TArray<FTransform> AcCastleFortifications::TorchMounts(uint32 ModelOrShape)
{
	if (ModelOrShape != 0x01002D1C) { return {}; }
	// Two mounts per existing repeating support; two supports per tower.
	return {FTransform(FRotator(0, 0, 0), FVector(0, 29.5, -405)), FTransform(FRotator(0, 90, 0), FVector(-29.5, 0, -120))};
}

TArray<FTransform> AcCastleFortifications::ShownTorchMounts(uint32 ModelOrShape)
{
	return IsBundleReady(ModelOrShape) ? TorchMounts(ModelOrShape) : TArray<FTransform>();
}
