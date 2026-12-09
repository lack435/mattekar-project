#pragma once

#include "AcOriginalViewDatSource.h"
#include "AcParticleFacing.h"
#include "AcPresentationFrame.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Sphere.h"
#include "Math/Transform.h"
#include "Misc/SecureHash.h"
#include "Templates/UniquePtr.h"
#include "UObject/StrongObjectPtr.h"
#include "ac_bridge_protocol.h"

class UAcRuntimeContentCacheDomain;
class FAcOriginalViewDatSourceTest;
class UStaticMesh;
class UTexture2D;
struct FAcRuntimeMaterialBindingData;
struct FAcNativeOriginalViewFrame;

namespace AcOriginalView
{
	struct FRoomViews;
	class FNativeEntityParts;

	struct FEntityDraw
	{
		const AcOriginalViewEntityPart* Part = nullptr;
		uint32 Mesh = 0;
		uint32 Variant = 0;
		FTransform Transform = FTransform::Identity;
		uint32 DrawCell = 0;
		bool bActor = false;
		TConstArrayView<uint32> RegisteredRooms;
		float CameraOpacity = 1.0f;
		bool bExteriorDoorInRoom = false;
		bool bRejectWorldPick = false;

		bool UsesWholePartAdmission() const { return !RegisteredRooms.IsEmpty() || bExteriorDoorInRoom; }
	};

	class FEntities final
	{
	public:
		FEntities();
		~FEntities();
		void Prepare(const FAcFrameContextV2& Context, const FVector& Camera, const FVector& Forward,
			const FRoomViews& Views, uint32 ExamineObjectId = 0, bool bLowerEnvironmentDetail = false,
			bool bHoldPlayerRigOpacity = false);
		TConstArrayView<FEntityDraw> GetDraws() const { return Draws; }
		bool FindRootTransform(uint32 ObjectId, const FIntVector& Origin, FTransform& Out) const;
		void RecordDrawSections(uint32 ObjectId, uint32 Sections);
		bool HasFreshSnapshot() const { return bSnapshotFresh; }
		/** Whether the last Prepare had the world's entities to draw, or there is no entity archive to wait for. */
		bool HasEntitySource() const { return !Cache.IsValid() || NativeFrame || bSnapshotFresh; }
		AcOriginalViewEntityFog GetFog() const { return Snapshot ? Snapshot->fog : AcOriginalViewEntityFog{}; }
		UAcRuntimeContentCacheDomain& MeshCache() const { return *Cache.Get(); }
		FSphere WorldDrawingSphere(const FEntityDraw& Draw, const UStaticMesh& Mesh);
		bool BindSurface(UAcRuntimeContentCacheDomain& WorldCache, const FEntityDraw& Draw, int32 Slot,
			FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture, bool& bOutClampTexture, uint32& OutPending);
		FString DescribeSource() const;

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class ::FAcOriginalViewDatSourceTest;
#endif
		void RefreshNativeDatSource(const FDatSource& Source);

		struct FEntityRoot
		{
			uint64 ObjectEpoch = 0;
			uint32 Cell = 0;
			AcVec3 Position{};
			AcQuat Rotation{};
		};

		struct FTextureKey
		{
			uint32 Texture = 0;
			uint32 Variant = 0;
			FSHAHash Palette;
			bool bGenerateLinearMips = false;

			bool operator==(const FTextureKey&) const = default;
			friend uint32 GetTypeHash(const FTextureKey& Key)
			{
				return HashCombineFast(HashCombineFast(Key.Texture, Key.Variant),
					HashCombineFast(GetTypeHash(Key.Palette), static_cast<uint32>(Key.bGenerateLinearMips)));
			}
		};
		void Load();
		const FAcParticleDrawPolicy* FindPolicy(uint32 Mesh);
		const TArray<uint32>& FindSurfaceIds(uint32 Mesh, uint32 Variant);
		uint32 FindOverride(const FEntityDraw& Draw, uint32 SurfaceId);
		void CollectSnapshotInputs(const FAcCoherentPresentationFrameV1& World, const AcBridgeFrame& Frame,
			bool bLowerEnvironmentDetail);

		TUniquePtr<AcOriginalViewEntityFrame> Snapshot;
		TUniquePtr<AcOriginalViewEntityFrame> Scratch;
		FDatSourceTracker DatSourceTracker;
		TUniquePtr<FNativeEntityParts> NativeParts;
		// Borrowed from the reader for the game-thread draw being assembled.
		const FAcNativeOriginalViewFrame* NativeFrame = nullptr;
		FPresentationSourceEpochV1 SnapshotEpoch;
		FAcParticleViewSettings Settings{};
		TMap<uint32, FEntityRoot> Roots;
		TMap<uint32, TArray<uint32, TInlineAllocator<2>>> ActorRooms;
		TMap<uint32, TArray<uint32, TInlineAllocator<2>>> IndoorDoorRooms;
		TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache;
		TMap<uint32, FAcParticleDrawPolicy> Policies;
		TMap<uint64, TArray<uint32>> Surfaces;
		TMap<uint32, FSphere> DrawingSpheres;
		TMap<uint64, uint32> PaletteByPart;
		TMap<uint32, AcPalette> Palettes;
		TMap<uint32, FSHAHash> PaletteHashes;
		TMap<FTextureKey, TStrongObjectPtr<UTexture2D>> PaletteTextures;
		TArray<FEntityDraw> Draws;
		float PlayerRigOpacity = 1.0f;
		uint32 PlayerId = 0;
		uint32 PlayerDraws = 0;
#if WITH_EDITOR
		TSet<uint32> DrawnObjects;
#endif
		bool bPreferStandardDetail = false;
		bool bTriedArchive = false;
		bool bSnapshotFresh = false;
	};
}
