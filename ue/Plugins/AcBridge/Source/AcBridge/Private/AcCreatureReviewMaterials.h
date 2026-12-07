#pragma once

#include "Containers/Array.h"
#include "Math/Color.h"
#include "UObject/GCObject.h"
#include "UObject/WeakObjectPtr.h"

class UMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTexture2D;

/** Component-only overrides, retained through GC and released when a target leaves review. */
class FAcCreatureReviewMaterials final : public FGCObject
{
public:
	void BeginFrame();
	void Color(UMeshComponent& Mesh, int32 Slot, const FLinearColor& Tint);
	bool LoadRegions(const FString& Directory, FString& OutError);
	void Regions(UMeshComponent& Mesh, int32 Slot, float Gain);
	void EndFrame();
	void Restore();
	bool IsAvailable();
	void AddReferencedObjects(FReferenceCollector& Collector) override;
	FString GetReferencerName() const override { return TEXT("CreatureReviewMaterials"); }

private:
	struct FSlot
	{
		TWeakObjectPtr<UMeshComponent> Mesh;
		int32 Index = 0;
		TObjectPtr<UMaterialInterface> Original = nullptr;
		TObjectPtr<UMaterialInstanceDynamic> Debug = nullptr;
		bool bSeen = false;
	};
	static void RestoreSlot(FSlot& Slot);
	UMaterialInstanceDynamic* Override(UMeshComponent& Mesh, int32 Index, UMaterialInterface& Material);
	TArray<FSlot> Slots;
	TObjectPtr<UMaterialInterface> Master = nullptr;
	TObjectPtr<UMaterialInterface> RegionMaster = nullptr;
	TObjectPtr<UTexture2D> RegionTexture = nullptr;
};
