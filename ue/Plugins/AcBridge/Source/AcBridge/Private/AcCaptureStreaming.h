#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UPrimitiveComponent;
class USceneCaptureComponent2D;
class USkinnedMeshComponent;

/**
 * Full-resolution textures for a review capture (#4323). A scene capture is not a view the texture streamer
 * plans for, so a close-up of an object the game camera sees from afar renders whatever low mip that distance
 * wanted; a packed atlas then bleeds neighbouring islands into each other and the shot shows flakes the asset does
 * not have. These force every streamed texture the components draw to stay fully resident for a while and, with
 * bWait, stream each one that is short in with the engine's per-asset wait (only these textures' own requests;
 * false, logged, for a texture the streamer caps below full resolution). A capture that runs over several frames
 * waits before its first and passes bWait false before the rest, which only keeps the textures forced.
 */
bool AcStreamInCaptureTextures(TConstArrayView<UPrimitiveComponent*> Components, bool bWait = true);

/** As above, for every component on Capture's show-only list. */
bool AcStreamInCaptureTextures(const USceneCaptureComponent2D& Capture, bool bWait = true);

/**
 * Full-detail meshes for a review capture (#10272). The crowd LOD domain forces each character to the level the play
 * camera's distance asks for, and a scene capture draws that level however close it stands. While this lives, every
 * skinned mesh among the components draws its finest level; after, the level it was forced to. Nothing is held while
 * ac.CharacterLod.Force picks the level. Game thread, around the captures of one frame.
 */
class FAcCaptureDetailScope final
{
public:
	explicit FAcCaptureDetailScope(TConstArrayView<UPrimitiveComponent*> Components);
	~FAcCaptureDetailScope();
	UE_NONCOPYABLE(FAcCaptureDetailScope);

private:
	struct FHeld
	{
		TWeakObjectPtr<USkinnedMeshComponent> Component;
		int32 ForcedLevel = 0;
	};
	/** Puts the forced levels just set into effect. */
	void Apply() const;
	TArray<FHeld> Held;
};

/**
 * Wait for background graphics pipeline precaching (#9327, #9836) before a synchronous editor-preview
 * capture or rendered test reads pixels, so primitives are not held back or drawn with a fallback
 * while their pipelines compile. Returns false on timeout so callers can fail rather than read back
 * an unfinished frame. A no-op (returns true) for live game/PIE worlds so it never stalls gameplay.
 */
bool AcWaitForCapturePipelines(TConstArrayView<UPrimitiveComponent*> Components, double TimeoutSeconds = 20.0);

/** As above, for every component on Capture's show-only list. */
bool AcWaitForCapturePipelines(const USceneCaptureComponent2D& Capture, double TimeoutSeconds = 20.0);
