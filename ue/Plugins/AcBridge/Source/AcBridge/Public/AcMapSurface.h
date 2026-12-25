#pragma once

#include "CoreMinimal.h"
#include "Components/Widget.h"
#include "Misc/Optional.h"

#include "AcMapSurface.generated.h"

class SAcMapSurface;
class UAcMapModel;
class UMattekarMapSubsystem;
class UTexture2D;
struct FMattekarMapPoiFeature;

/**
 * A right-click asks for the Map's context menu: the spot in map coordinates (east-west, north-south), the location or
 * marker under the pointer (an empty Id when none), and where the pointer is on screen (absolute).
 */
DECLARE_DELEGATE_FourParams(FAcMapContextMenuRequest, double /*EastWest*/, double /*NorthSouth*/,
	const FMattekarMapPoiFeature& /*Under*/, const FVector2D& /*ScreenPosition*/);

/** UMG host for the bounded native Slate cartographic paint surface. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcMapSurface final : public UWidget
{
	GENERATED_BODY()

public:
	UAcMapSurface(const FObjectInitializer& ObjectInitializer);
	/** The map this surface shows (the window's); unset, the game instance's. */
	void SetMapSubsystem(UMattekarMapSubsystem* InMapSubsystem) { MapSubsystem = InMapSubsystem; }
	UMattekarMapSubsystem* GetMapSubsystem() const;
	UAcMapModel* GetMapModel() const;
	void ResetPointerGesture();
	/** Moves the map Way under its middle, in absolute pixels (X right, Y down), and stops following the player. */
	void MoveView(const FVector2D& Way);
	/** How far from its middle the location or marker lies that FAcGamepadView::FFindPlace asks for. */
	TOptional<FVector2D> FindPlace(const FVector2D& Way, double Least, const FVector2D& Within) const;
	/** How far from it the location or marker of that id is drawn, while it is near. */
	TOptional<FVector2D> FindKept(const FString& Id) const;
	/** The player's arrow is drawn in its middle, or almost. */
	bool IsPlayerInMiddle() const;
	/** On its way to another zoom or place. */
	bool IsViewMoving() const;
	/**
	 * A right-click here: the window opens its context menu for the spot and what is under it; with nobody bound,
	 * a gold pin named "Marker" is placed on the spot.
	 */
	void RequestContextMenu(double EastWest, double NorthSouth, const FMattekarMapPoiFeature& Under,
		const FVector2D& ScreenPosition);
	FAcMapContextMenuRequest& OnContextMenuRequested() { return ContextMenuRequested; }
	/** The atlas look's textures, indexed by EAcMapAtlasArt (AcMapAtlas::LoadArt); a missing one is null. */
	const TArray<TObjectPtr<UTexture2D>>& GetAtlasArt() const { return AtlasArt; }
#if WITH_EDITOR
	/** Drive the real Slate press/move/release handlers for the P5 acceptance harness. */
	bool RunPointerAcceptanceProbe(FString& OutResult);
#endif

	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual void SynchronizeProperties() override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** The view as it is drawn, on its way to the model's or there; false with nothing drawn. */
	bool GetShownView(FVector2D& OutCenter, double& OutZoom) const;
	/** Each location and marker drawn within Within of the middle, in absolute pixels, and how far off it is. */
	void ForEachPlace(const FVector2D& Within, TFunctionRef<void(const FMattekarMapPoiFeature&, const FVector2D& Off)> Visit) const;
	/** The view moves under a pointer that stays: what comes under it is hovered. */
	void ReleaseHover();

	TSharedPtr<SAcMapSurface> MapSlate;
	UPROPERTY(Transient)
	TObjectPtr<UMattekarMapSubsystem> MapSubsystem = nullptr;
	/** Held here so the garbage collector keeps them while the map can draw. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> AtlasArt;
	FAcMapContextMenuRequest ContextMenuRequested;
};
