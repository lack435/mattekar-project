#include "AcHeldView.h"

#include "AcHeldViewPass.h"
#include "CommonRenderResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "ScreenPass.h"
#include "UnrealClient.h"

#include <atomic>

class FAcHeldViewExtension final : public FSceneViewExtensionBase
{
public:
	FAcHeldViewExtension(const FAutoRegister& AutoRegister)
		: FSceneViewExtensionBase(AutoRegister)
	{
	}

	void PostRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& View) override
	{
		// The player's own view alone: scene captures and thumbnails have no eye to hold a frame before.
		if ((!bTake && !bKeepLatest && !Held) || !View.bIsGameView || View.bIsSceneCapture || !View.Family || !View.Family->RenderTarget)
		{
			return;
		}
		const FRDGTextureRef Output = View.Family->RenderTarget->GetRenderTargetTexture(GraphBuilder);
		if (!Output)
		{
			return;
		}
		const FIntRect Rect = View.UnscaledViewRect;
		if (Held && Opacity > 0.0f)
		{
			AcOriginalView::AddHeldViewPass(GraphBuilder, *Output, Rect, *GraphBuilder.RegisterExternalTexture(Held),
				Opacity, Warp, Motion);
		}
		// What is taken is what shows, the last of an earlier frame still over it.
		if (bTake || bKeepLatest)
		{
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(Rect.Size(), Output->Desc.Format, FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_RenderTargetable | (Output->Desc.Flags & TexCreate_SRGB));
			const FRDGTextureRef Copy = GraphBuilder.CreateTexture(Desc, TEXT("AcHeldView"));
			AddDrawTexturePass(GraphBuilder, View, Output, Copy, Rect.Min, FIntPoint::ZeroValue, Rect.Size());
			Held = GraphBuilder.ConvertToExternalTexture(Copy);
			Opacity = bTake ? 1.0f : 0.0f;
			(bTake ? bHeld : bKept) = true;
			bTake = false;
		}
	}

	/** Render thread, but for bHeld and bKept. */
	TRefCountPtr<IPooledRenderTarget> Held;
	float Opacity = 0.0f;
	float Warp = 0.0f;
	FLinearColor Motion{EForceInit::ForceInitToZero};
	bool bTake = false;
	bool bKeepLatest = false;
	std::atomic<bool> bHeld{false};
	/** A frame is kept that does not show (KeepLatest). */
	std::atomic<bool> bKept{false};

protected:
	bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override
	{
		return true;
	}
};

FAcHeldView::FAcHeldView()
	: Extension(FSceneViewExtensions::NewExtension<FAcHeldViewExtension>())
{
}

FAcHeldView::~FAcHeldView()
{
	SetOpacity(0.0f);
}

void FAcHeldView::Take()
{
	Extension->bHeld = false;
	ENQUEUE_RENDER_COMMAND(AcHeldViewTake)([Extension = Extension](FRHICommandListImmediate&)
	{
		Extension->bTake = true;
	});
}

void FAcHeldView::KeepLatest()
{
	ENQUEUE_RENDER_COMMAND(AcHeldViewKeepLatest)([Extension = Extension](FRHICommandListImmediate&)
	{
		Extension->bKeepLatest = true;
	});
}

bool FAcHeldView::ShowLatest()
{
	if (!Extension->bKept.exchange(false))
	{
		return false;
	}
	Extension->bHeld = true;
	ENQUEUE_RENDER_COMMAND(AcHeldViewShowLatest)([Extension = Extension](FRHICommandListImmediate&)
	{
		Extension->bKeepLatest = false;
		Extension->bKept = false;
		Extension->Opacity = 1.0f;
	});
	return true;
}

bool FAcHeldView::IsHeld() const
{
	return Extension->bHeld;
}

void FAcHeldView::SetOpacity(float Opacity)
{
	if (Opacity <= 0.0f)
	{
		Extension->bHeld = false;
		Extension->bKept = false;
	}
	ENQUEUE_RENDER_COMMAND(AcHeldViewOpacity)([Extension = Extension, Opacity](FRHICommandListImmediate&)
	{
		Extension->Opacity = Opacity;
		if (Opacity <= 0.0f)
		{
			Extension->bTake = false;
			Extension->bKeepLatest = false;
			Extension->bHeld = false;
			Extension->bKept = false;
			Extension->Held.SafeRelease();
			Extension->Warp = 0.0f;
			Extension->Motion = FLinearColor{EForceInit::ForceInitToZero};
		}
	});
}

void FAcHeldView::SetPull(float Warp, const FLinearColor& Motion)
{
	ENQUEUE_RENDER_COMMAND(AcHeldViewPull)([Extension = Extension, Warp, Motion](FRHICommandListImmediate&)
	{
		Extension->Warp = Warp;
		Extension->Motion = Motion;
	});
}
