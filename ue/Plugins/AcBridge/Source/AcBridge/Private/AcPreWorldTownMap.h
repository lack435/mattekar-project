#pragma once

#include "Components/Widget.h"

#include "AcPreWorldTownMap.generated.h"

class UMattekarMapSubsystem;
class UTexture2D;

/**
 * The creator's map of Dereth, drawn from the same tiles as the in-game Map (#10180): sharp at any size, and the land of
 * the world the player's DATs hold, browned like an old chart on the Map's own paper. It draws nothing until those tiles are there, so the picture under it shows.
 */
UCLASS(NotBlueprintable, HideDropdown)
class UAcPreWorldTownMap final : public UWidget
{
	GENERATED_BODY()

public:
	/** Asks for the land's first tile; true once it is there, and the map is drawn. */
	bool HasLand() const;
	/** Where the town of this name stands, as shares of this map from its top left. False with no land, or no such town in it. */
	bool FindTown(const FString& Name, FVector2D& OutShare) const;

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	UMattekarMapSubsystem* FindMap() const;
	int32 PaintLand(FSlateWindowElementList& Elements, const FGeometry& Geometry, int32 Layer, float Opacity) const;

	/** The paper's fibre and edge (AcMapAtlas::FArt). */
	UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> Art;

	friend class SAcPreWorldTownMap;
};
