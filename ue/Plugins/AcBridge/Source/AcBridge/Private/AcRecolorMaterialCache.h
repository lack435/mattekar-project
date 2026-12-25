#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Hash/xxhash.h"
#include "Math/Color.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcRecolorMaterialCache.generated.h"

class UMaterialInstanceDynamic;
class UMeshComponent;
class UTexture2D;
struct FAcTextureBorderClamp;

/**
 * The materials that draw an original texture recoloured to a live palette, or replaced by another, and the textures
 * they draw (#9608). Materials are kept per surface; surfaces whose pixels come out the same share one texture.
 *
 * The cache holds a material while a mesh wears it and for some minutes after, so running between two towns rebuilds
 * nothing. Past that, and only while the textures together are over budget, it lets the longest unworn go. Letting go
 * leaves a weak reference: whatever else still draws the material (a preview, a corpse, a figure at character select)
 * keeps it, and the cache finds it again. Game thread only.
 */
UCLASS()
class UAcRecolorMaterialCache final : public UObject
{
	GENERATED_BODY()

public:
	enum class EKind : uint8
	{
		Recolor,
		Override
	};

	struct FStats
	{
		int32 Materials = 0;
		int32 Textures = 0;
		int64 TextureBytes = 0;
		int64 SharedBytes = 0;
	};

	/** True when Key was built before; OutMaterial is then null for a build that failed. Wearer is about to wear it. */
	bool Find(EKind Kind, uint64 Key, UMeshComponent& Wearer, UMaterialInstanceDynamic*& OutMaterial);
	/** Material is null for a build that failed, which is not tried again. Texture is the one FindOrCreateTexture
	 *  returned for it, null when it draws a texture another cache owns. */
	void Add(EKind Kind, uint64 Key, UMeshComponent& Wearer, UMaterialInstanceDynamic* Material, const UTexture2D* Texture);
	/** The texture holding exactly these pixels, sRGB with one mip: one still drawn, else a new one. */
	UTexture2D* FindOrCreateTexture(int32 Width, int32 Height, TConstArrayView<FColor> Pixels,
		const FAcTextureBorderClamp& BorderClamp);
	/** Look at some of the entries, and let go of what is over budget once all were seen. */
	void Tick(double NowSeconds);
	/** Look at every entry now. */
	void Trim(double NowSeconds, int64 BudgetBytes, double IdleSeconds);
	void Reset();
	FStats GetStats() const;

	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

private:
	struct FEntry
	{
		/** Null once let go. */
		TObjectPtr<UMaterialInstanceDynamic> Held = nullptr;
		TWeakObjectPtr<UMaterialInstanceDynamic> Material;
		TWeakObjectPtr<const UTexture2D> Texture;
		TArray<TWeakObjectPtr<UMeshComponent>> Wearers;
		double LastWornSeconds = 0.0;
		bool bFailed = false;
	};
	struct FTextureKey
	{
		FXxHash128 Pixels;
		int32 Width = 0;
		int32 Height = 0;
		uint32 BorderClamp = 0;

		bool operator==(const FTextureKey& Other) const
		{
			return Pixels == Other.Pixels && Width == Other.Width && Height == Other.Height && BorderClamp == Other.BorderClamp;
		}
		friend uint32 GetTypeHash(const FTextureKey& Key) { return GetTypeHash(Key.Pixels); }
	};
	using FKey = TPair<EKind, uint64>;

	static void NoteWearer(FEntry& Entry, UMeshComponent& Wearer);
	static void UpdateWorn(FEntry& Entry, double NowSeconds);
	void LetGo(double NowSeconds, int64 BudgetBytes, double IdleSeconds);

	TMap<FKey, FEntry> Entries;
	TMap<FTextureKey, TWeakObjectPtr<UTexture2D>> Textures;
	TArray<FKey> SweepKeys;
	double NextSweepSeconds = 0.0;
	/** What sharing has saved building since the last Reset. */
	int64 SharedBytes = 0;
};
