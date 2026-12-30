#pragma once

#include "AcOriginalViewEntities.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "RenderCommandFence.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <atomic>
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRuntimeContentCacheDomain;
class UTextureRenderTarget2D;
struct FAcFrameContextV2;
struct FAcOriginalViewDollPose;
#if WITH_DEV_AUTOMATION_TESTS
class FAcOriginalViewViewportOwnershipTest;
class FAcOriginalViewExamineFigureBindsTexturesTest;
#endif

namespace AcOriginalView
{
	struct FFrame;
	struct FFrameTexturePins;
#if WITH_DEV_AUTOMATION_TESTS
	void AppendUnexpectedPaperDollAssets(const UTextureRenderTarget2D* Figure, const TCHAR* Owner,
		TArray<FString>& OutAssets);
#endif

	/**
	 * Retail's paper doll (gmPaperDollUI; re/wire/ui-paperdoll.md) through the Original View entity path: the
	 * player's own parts and appearance held in the pose animation's frame at the doll's fixed heading, seen by the
	 * doll's camera under its one light, and drawn over the window art behind the viewport element, as retail draws
	 * it into the back buffer during the UI pass.
	 */
	class FPaperDoll final
	{
	public:
		FPaperDoll();
		~FPaperDoll();

		/** Keeps the last complete inventory figure until a replacement can be drawn. */
		UTextureRenderTarget2D* UpdateInventory(const FAcFrameContextV2& Context, UAcRuntimeContentCacheDomain& WorldCache,
			const FAcOriginalViewDollPose& Pose, const FIntPoint& Size, uint32 FlashRegions, bool bBrightFlash,
			bool bPrewarmOnly);
		/** Holds the appraised actor and its attached gear in one pose, refitting it when the viewport changes size. */
		bool UpdateExamine(const FAcFrameContextV2& Context, UAcRuntimeContentCacheDomain& WorldCache,
			uint32 ActorId, const FIntPoint& Size);
		UTextureRenderTarget2D* GetTarget() const { return Target.Get(); }
		FString Describe() const;

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class ::FAcOriginalViewViewportOwnershipTest;
		friend class ::FAcOriginalViewExamineFigureBindsTexturesTest;
		static void RecordAssetSources(const UTextureRenderTarget2D& Figure, const FFrame& Frame);
#endif
		struct FExaminePose;
		UTextureRenderTarget2D* FindReadyInventoryTarget(const FIntPoint& Size) const;
		bool PresentExaminePose(const FIntPoint& Size);
		bool Submit(FFrame&& Frame, FFrameTexturePins&& TexturePins);
		/** The last figure drawn sampled a texture before the RHI bound it, so its parts read black (#6642). */
		bool DrewUnboundTextures() const;
		FEntities Entities;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
		/** The render thread's count for the last submission; SubmissionInFlight until it has drawn. */
		TSharedPtr<std::atomic<uint32>, ESPMode::ThreadSafe> SubmittedUnboundTextures;
		TWeakObjectPtr<UTextureRenderTarget2D> SubmittedInventoryTarget;
		FRenderCommandFence InventoryTargetFence;
		bool bInventoryFrameFlashed = false;
		TUniquePtr<FExaminePose> ExaminePose;
		uint32 PartDraws = 0;
		uint32 Pending = 0;
		uint32 Missing = 0;
	};
}
