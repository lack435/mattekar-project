#include "AcGroundItemSettle.h"

#include "AcBridgeSubsystem.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcDatRoomSurface.h"
#include "AcHudVisibility.h"
#include "AcNativeDatDirectory.h"
#include "AcRestingPropSettleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Map.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Util/AcFrameMath.h"
#include "Util/AcMeshGeometry.h"

#include <filesystem>
#include <vector>

static TAutoConsoleVariable<bool> CVarItemSettleEnable(TEXT("ac.ItemSettle.Enable"), true,
	TEXT("Draw loose items on the surface under them, outside Classic and the Original View (#10202)."));

const FName AcGroundItemSettle::LooseItemTag(TEXT("AcLooseItem"));
const FName AcGroundItemSettle::LoweredItemTag(TEXT("AcLoweredItem"));

/** An item that hangs higher than this by its own ball is left alone: a cart, a barrel. The placed props' limit. */
static constexpr double GroundItemMaxDropCm = 12.0;
/** On a slope the ball lies a little higher than on level ground. */
static constexpr double GroundItemSlopeCm = 1.0;
/** Less than this is lying already. */
static constexpr double GroundItemToleranceCm = 0.2;

bool AcGroundItemSettle::IsEnabled(const UWorld& World)
{
	return CVarItemSettleEnable.GetValueOnGameThread() && UAcRestingPropSettleComponent::IsWorldArtRedrawn(World) &&
		!AcHudVisibility::IsOriginalViewPresented(&World);
}

static TArray<FSphere> ReadBalls(const FString& DatDirectory, uint32 SetupId)
{
	std::vector<uint8> Bytes;
	AcCore::FDatSetup Setup;
	if (DatDirectory.IsEmpty() ||
		!AcDatRoom::ReadPortalRecord(std::filesystem::path(*(DatDirectory / TEXT("client_portal.dat"))), SetupId, Bytes) ||
		!AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup))
	{
		return {};
	}
	TArray<FSphere> Balls;
	// An object moves on the first two of its balls.
	for (size_t Index = 0; Index < FMath::Min<size_t>(Setup.Spheres.size(), 2); ++Index)
	{
		const AcCore::FDatSphere& Ball = Setup.Spheres[Index];
		Balls.Add(FSphere(FVector(Ball.Center.X, -Ball.Center.Y, Ball.Center.Z) * AcUtil::AcToUe, Ball.Radius * AcUtil::AcToUe));
	}
	return Balls;
}

TOptional<double> AcGroundItemSettle::MeasureBallReach(TConstArrayView<FSphere> Balls, const FTransform& Native)
{
	TOptional<double> Reach;
	for (const FSphere& Ball : Balls)
	{
		Reach = FMath::Max(Reach.Get(-UE_BIG_NUMBER),
			Ball.W * Native.GetScale3D().GetAbsMax() - Native.TransformVector(Ball.Center).Z);
	}
	return Reach;
}

TConstArrayView<FSphere> AcGroundItemSettle::FindBalls(const UAcBridgeSubsystem* Subsystem, uint32 SetupId)
{
	// A server's content can replace a Setup, so the overlay's generation keys the cache too. Game thread only.
	static FString CachedDirectory;
	static uint64 CachedGeneration = 0;
	static TMap<uint32, TArray<FSphere>> Cached;
	const FString Directory = AcResolveSessionDatDirectory(Subsystem);
	const uint64 Generation = AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Portal);
	if (Directory != CachedDirectory || Generation != CachedGeneration)
	{
		CachedDirectory = Directory;
		CachedGeneration = Generation;
		Cached.Reset();
	}
	if (const TArray<FSphere>* Known = Cached.Find(SetupId))
	{
		return *Known;
	}
	return Cached.Add(SetupId, ReadBalls(Directory, SetupId));
}

FBox AcGroundItemSettle::FindDrawnBox(const AActor& Item)
{
	const FTransform& Frame = Item.GetActorTransform();
	FBox Box(ForceInit);
	TInlineComponentArray<UStaticMeshComponent*> Parts(&Item);
	for (const UStaticMeshComponent* Part : Parts)
	{
		// An effect riding on the item casts no shadow and is not its body.
		if (Part->GetStaticMesh() && Part->IsVisible() && (Part == Item.GetRootComponent() || Part->CastShadow))
		{
			Box += AcUtil::Lod0GeometryBox(*Part->GetStaticMesh()).TransformBy(
				Part->GetComponentTransform().GetRelativeTransform(Frame));
		}
	}
	const UStaticMeshComponent* Root = Cast<UStaticMeshComponent>(Item.GetRootComponent());
	return Box.IsValid || !Root || !Root->GetStaticMesh() ? Box : AcUtil::Lod0GeometryBox(*Root->GetStaticMesh());
}

double AcGroundItemSettle::MeasureDrop(const AActor& Item, const FBox& DrawnBox, const FTransform& Native,
	TOptional<double> BallReach, bool bFalling)
{
	const UWorld* World = Item.GetWorld();
	if (!World || !DrawnBox.IsValid)
	{
		return 0.0;
	}
	const FBox Drawn = DrawnBox.TransformBy(Native);
	const double Base = Drawn.Min.Z;
	const TOptional<double> OwnGap = BallReach
		? Base - Native.GetLocation().Z + *BallReach : TOptional<double>();
	if (OwnGap && (*OwnGap <= GroundItemToleranceCm || *OwnGap > GroundItemMaxDropCm))
	{
		return 0.0;
	}
	// Where it falls to is not known yet, only how high it will lie there.
	const TOptional<double> Surface = UAcRestingPropSettleComponent::FindHighestSurface(
		Item, DrawnBox, Native, Base - GroundItemMaxDropCm);
	if (!Surface)
	{
		return bFalling ? OwnGap.Get(0.0) : 0.0;
	}
	const double Gap = Base - *Surface;
	if (Gap <= GroundItemToleranceCm)
	{
		return 0.0;
	}
	return OwnGap && Gap > *OwnGap + (bFalling ? 0.0 : GroundItemSlopeCm) ? *OwnGap : Gap;
}
