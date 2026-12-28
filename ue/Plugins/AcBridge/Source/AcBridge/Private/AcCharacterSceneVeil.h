#pragma once

#include "UObject/Object.h"
#include "AcCharacterSceneVeil.generated.h"

class ACameraActor;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;

/**
 * The dark that hides a character scene's place until it is whole (#9476), so that the figure can stand in the view
 * before it. It covers all but the meshes that write custom depth, the figure's, and lifts around them: their light,
 * their place in the view and the camera never change.
 */
UCLASS()
class UAcCharacterSceneVeil final : public UObject
{
	GENERATED_BODY()

public:
	/** What of the figure is translucent draws over the veil. */
	static constexpr int32 FigureSortPriority = 1001;

	/** Once a frame, after the camera is placed. Feet: where the figure stands. Amount: 1 hides the place, 0 nothing. */
	void Update(ACameraActor& Camera, const FVector& Feet, float Amount);
	/** True while the veil card is actively hiding part or all of the place. */
	bool IsVisible() const;
	/** The card is drawn when shown. On a new driver cache its pipelines take a moment, and until then nothing hides the place (#10102). */
	bool IsDrawable() const { return QuietFrames >= LeastQuietFrames; }
	/** The scene has ended: nothing is hidden any more. */
	static void Clear();
	/** How much of the place shows: 1 outside a scene. For what draws after the card or would show the place through
	 *  it: luminous particles, blown snow and the season's grade of the sky. Game thread. */
	static float GetPlaceShare();

private:
	/** The camera's, and goes with it. */
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Card;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;
	/** Pipelines are asked for by tasks, and what waited for one is drawn a frame after it is there. */
	static constexpr int32 LeastQuietFrames = 4;
	int32 QuietFrames = 0;
};
