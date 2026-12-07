#pragma once

// Automation-test fixtures shared by the HUD layout and window manager tests: a bare world,
// and a game-preview world whose game viewport overlay the test owns.

#if WITH_DEV_AUTOMATION_TESTS

#include "AcRetailBackendTestScope.h"
#include "Blueprint/UserWidget.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWidget.h"

/** A bare world with no game viewport of its own, destroyed when the test returns. */
inline UWorld* CreateHudLayoutTestWorld(EWorldType::Type WorldType = EWorldType::EditorPreview)
{
	UWorld::InitializationValues Initialization;
	// Slate's offscreen renderer does not use the world's render scene. A scene here
	// reserves GPUScene buffers until GC, exhausting the RHI budget in a test batch.
	Initialization.InitializeScenes(false).AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	// The fixtures assert against the retail bridge path; a test that wants native binds a lobby itself.
	const FAcRetailBackendTestScope RetailBackend;
	UWorld* World = UWorld::CreateWorld(WorldType, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(WorldType).SetCurrentWorld(World);
	return World;
}

inline void DestroyHudLayoutTestWorld(UWorld* World)
{
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
}

/**
 * A world whose viewport overlay the test owns. UGameViewportSubsystem hosts panels on it as
 * in play. Use a game world only for tests that need the real AcBridge subsystem.
 */
struct FHudLayoutTestViewport
{
	UWorld* World = nullptr;
	TSharedRef<SOverlay> Layer = SNew(SOverlay);

	explicit FHudLayoutTestViewport(TSubclassOf<UGameViewportClient> ClientClass = UGameViewportClient::StaticClass(),
		EWorldType::Type WorldType = EWorldType::GamePreview)
		: World(CreateHudLayoutTestWorld(WorldType))
	{
		UGameViewportClient* Client = NewObject<UGameViewportClient>(GEngine, ClientClass);
		Client->SetViewportOverlayWidget(nullptr, Layer);
		GEngine->GetWorldContextFromWorldChecked(World).GameViewport = Client;
	}

	~FHudLayoutTestViewport()
	{
		FWorldContext& Context = GEngine->GetWorldContextFromWorldChecked(World);
		Context.GameViewport->RemoveAllViewportWidgets();
		Layer->ClearChildren();
		Context.GameViewport = nullptr;
		DestroyHudLayoutTestWorld(World);
	}
};

/** Where Child paints among the overlay's children (a later index paints on top). */
inline int32 FindOverlayChild(SOverlay& Layer, const TSharedPtr<SWidget>& Child)
{
	FChildren* Children = Layer.GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
	{
		if (&Children->GetChildAt(Index).Get() == Child.Get())
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

inline int32 ReadOverlayZOrder(SOverlay& Layer, const TSharedPtr<SWidget>& Child)
{
	const int32 Index = FindOverlayChild(Layer, Child);
	return Index == INDEX_NONE ? INDEX_NONE : static_cast<const SOverlay::FOverlaySlot&>(
		Layer.GetChildren()->GetSlotAt(Index)).GetZOrder();
}

/** The z-order of the viewport host a presented panel sits in, or INDEX_NONE. */
inline int32 ReadPanelHostZOrder(SOverlay& Layer, const UUserWidget& Panel)
{
	const TSharedPtr<SWidget> Slate = Panel.GetCachedWidget();
	return ReadOverlayZOrder(Layer, Slate.IsValid() ? Slate->GetParentWidget() : nullptr);
}

/**
 * Paint the owned overlay offscreen once at Size (FWidgetRenderer), as a frame in play would:
 * every shown panel then has real geometry. With OutPixels, the frame is read back (one colour
 * per pixel, row major). Scale is the frame's DPI scale (a UI Scale): Size is in pixels, so the
 * layout is Size / Scale units. Needs a renderer (FApp::CanEverRender).
 */
inline bool PaintHudLayoutTestViewport(const FHudLayoutTestViewport& Viewport, const FIntPoint& Size,
	TArray<FColor>* OutPixels = nullptr, float Scale = 1.0f)
{
	FWidgetRenderer* Renderer = new FWidgetRenderer(true);
	UTextureRenderTarget2D* Target = nullptr;
	if (FMath::IsNearlyEqual(Scale, 1.0f))
	{
		Target = Renderer->DrawWidget(Viewport.Layer, FVector2D(Size));
	}
	else if (FApp::CanEverRender())
	{
		Target = FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, true);
		Renderer->DrawWidget(Target, Viewport.Layer, Scale, FVector2D(Size), 0.0f);
	}
	FlushRenderingCommands();
	bool bRead = OutPixels == nullptr;
	if (OutPixels != nullptr && Target != nullptr)
	{
		if (FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource())
		{
			bRead = Resource->ReadPixels(*OutPixels);
		}
	}
	if (Target)
	{
		// The pixels and geometry are the result; no caller keeps this per-paint target.
		Target->ReleaseResource();
	}
	BeginCleanup(Renderer);
	return Target != nullptr && bRead;
}

#endif // WITH_DEV_AUTOMATION_TESTS
