#pragma once

#include "AcParticleFacing.h"
#include "AcRuntimeRigidAnimation.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/IntVector.h"
#include "Math/Transform.h"
#include "Misc/Optional.h"
#include "UObject/StrongObjectPtr.h"

class UAcRuntimeContentCacheDomain;
class UTexture2D;
struct FAcFrameContextV2;
struct AcParticleRenderPolicy;

namespace AcOriginalView
{
	bool DecodeDegradePolicy(TArray<uint8>& Bytes, FAcParticleDrawPolicy& OutPolicy);
	FAcParticleViewSettings OrdinaryDegradeSettings(const AcParticleRenderPolicy& Source);
	TOptional<FVector> FindFarSceneryCellViewerOffset(const FVector& AbsolutePlacement, const FVector& AbsoluteViewer);

	struct FSceneryDraw
	{
		uint32 Model = 0;
		FTransform Transform = FTransform::Identity;
	};

	using FSceneryDraws = TArray<FSceneryDraw, TInlineAllocator<4>>;

	class FScenery final
	{
	public:
		~FScenery();
		void Prepare(const FAcFrameContextV2& Context);
		bool Resolve(uint32 Model, const FTransform& Placement, const FVector& Viewer,
			const FIntVector& WorldOrigin, bool bBuilding, FSceneryDraws& OutDraws) const;
		UAcRuntimeContentCacheDomain& MeshCache() const;
		// An object image's Original View texture: the indexed expansion (BGRA8, with the chain retail's automatic
		// mipmaps build) when the source is indexed, else the authored BC1 chain. Null while loading or absent.
		UTexture2D* FindObjectTexture(uint32 Source, uint32& OutPending) const;

	private:
		void Load();
		void AddDraw(uint32 Model, const FTransform& Placement, const FVector& Origin,
			const FVector& Viewer, bool bUsePartCenter, const FVector* SharedCellViewerOffset,
			FSceneryDraws& OutDraws) const;

		TMap<uint32, FAcRuntimeRigidRigData> Setups;
		TMap<uint32, FAcParticleDrawPolicy> Policies;
		TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache;
		FAcParticleViewSettings Settings{};
		bool bTriedArchive = false;
	};
}
