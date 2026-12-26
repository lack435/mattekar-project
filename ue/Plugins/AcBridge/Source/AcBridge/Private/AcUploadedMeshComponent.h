#pragma once

#include "Components/MeshComponent.h"
#include "Math/Box.h"
#include "RHIFeatureLevel.h"
#include "Templates/SharedPointer.h"
#include "AcUploadedMeshComponent.generated.h"

struct FProcMeshSection;

/** One section's buffers on the card. Its RAM copy is freed once they are uploaded. */
struct FAcUploadedMeshSection;

/**
 * A section laid out for the card, which is nearly all the work of giving it to a component. Packed on any thread;
 * a component then uploads it (SetSection), once.
 */
struct FAcPackedMeshSection
{
	/** An empty section packs to an empty one, which draws nothing. */
	static FAcPackedMeshSection Pack(const FProcMeshSection& Source, ERHIFeatureLevel::Type FeatureLevel);
	bool IsEmpty() const { return !Section.IsValid(); }

private:
	friend class UAcUploadedMeshComponent;
	TSharedPtr<FAcUploadedMeshSection> Section;
	FBox LocalBox{ForceInit};
	bool bVisible = true;
};

/**
 * Draws sections as UProceduralMeshComponent does, but keeps no vertices in RAM. That component
 * keeps every vertex twice there, 152 bytes in the component and a packed copy in its scene proxy,
 * which came to hundreds of MB for the water around a coastal town (#9608).
 *
 * The buffers outlive the scene proxy, so a visibility or material change uploads nothing.
 * For presentation only: there is no collision, and nothing can read the vertices back.
 */
UCLASS(NotBlueprintable)
class UAcUploadedMeshComponent final : public UMeshComponent
{
	GENERATED_BODY()

public:
	UAcUploadedMeshComponent();

	/** Replace a section. An empty one draws nothing. */
	void SetSection(int32 Index, const FProcMeshSection& Section);
	void SetSection(int32 Index, FAcPackedMeshSection&& Section);
	void ClearSection(int32 Index);
	void SetSectionVisible(int32 Index, bool bInVisible);

	/** The section's box in component space; invalid when it draws nothing. */
	FBox GetSectionBox(int32 Index) const;
	int32 GetSectionTriangleCount(int32 Index) const;

	FPrimitiveSceneProxy* CreateSceneProxy() override;
	FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	int32 GetNumMaterials() const override;

private:
	struct FSectionSlot
	{
		TSharedPtr<FAcUploadedMeshSection> Uploaded;
		FBox LocalBox{ForceInit};
		int32 TriangleCount = 0;
		bool bVisible = true;
	};

	void UpdateLocalBounds();

	TArray<FSectionSlot> Sections;
	FBoxSphereBounds LocalBounds{ForceInit};
};
