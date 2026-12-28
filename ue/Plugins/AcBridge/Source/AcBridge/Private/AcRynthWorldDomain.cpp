#include "AcRynthWorldDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcHudVisibility.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"
#include "AcPresentationFrame.h"
#include "AcRynthWorldGeometry.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "PSOPrecache.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "UnrealClient.h"
#include "Util/AcMeshPipelines.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcRynthWorld, Log, All);

/** Built by ue/Tools/build_rynth_shape_material.py. */
static const TCHAR* ShapeMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/M_RynthShape.M_RynthShape");

static TAutoConsoleVariable<bool> CVarRynthShapes(
	TEXT("ac.Rynth.Shapes"),
	true,
	TEXT("Draw Rynth's shapes in the world (RynthLink's \"draw3d\": route lines and rings, RynthVision's overlay).\n")
	TEXT("Native backend with ac.Native.RynthLink."),
	ECVF_Default);

void UAcRynthWorldDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Lobby = Owner.GetDomain<UAcLobbyDomain>();
}

void UAcRynthWorldDomain::Deinitialize()
{
	ClearShapes();
	if (ShapeMesh)
	{
		ShapeMesh->DestroyComponent();
		ShapeMesh = nullptr;
	}
	Shapes.Reset();
	Lobby = nullptr;
}

void UAcRynthWorldDomain::OnBridgeLost()
{
	// Out of the world: nothing is drawn. The last set stays, as Rynth sends shapes only when they change.
	ClearShapes();
}

void UAcRynthWorldDomain::TickDomain(const FAcFrameContextV2& Context, float)
{
	FAcNativeSession* Session = Lobby && Context.bInWorld ? Lobby->FindNativeInWorldSession() : nullptr;
	if (!Session || !Context.World)
	{
		OnBridgeLost();
		return;
	}
	if (Lobby->GetNativeSessionEpoch() != SessionEpoch)
	{
		SessionEpoch = Lobby->GetNativeSessionEpoch();
		Revision = MAX_uint32;
	}
	if (Session->IsRynthUiReady())
	{
		RequestShapePipelines();
	}
	bool bChanged = Session->TakeRynthShapes(Revision, Shapes);
	const bool bShow = CVarRynthShapes.GetValueOnGameThread() && Shapes && !Shapes->Shapes.empty()
		&& !AcHudVisibility::IsCleanFeedActive(Context.World);
	bChanged |= bShow != bDrawn || (bShow && Context.World->OriginLocation != DrawnOrigin)
		|| (ShapeMesh && ShapeMesh->GetWorld() != Context.World);
	if (bChanged)
	{
		if (bShow)
		{
			Redraw(*Context.World);
		}
		else
		{
			ClearShapes();
		}
	}
	// Only a connected Rynth gets the camera: with RynthLink off nothing is sampled.
	if (Session->IsRynthUiReady())
	{
		SendCamera(*Session, *Context.World);
	}
}

void UAcRynthWorldDomain::RequestShapePipelines()
{
	if (bPipelinesRequested)
	{
		return;
	}
	// Resident since the roster (AcWorldEntryAssets).
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, ShapeMaterialPath);
	if (Material && !Material->IsComplete())
	{
		return; // The editor is still compiling its shaders, and a request would do nothing: ask again next tick.
	}
	bPipelinesRequested = true;
	if (Material)
	{
		FPSOPrecacheParams Params;
		Params.bCastShadow = false;
		Params.SetMobility(EComponentMobility::Movable);
		AcUtil::RequestMeshPipelines(*Material, Params, EPSOPrecachePriority::Medium);
	}
}

void UAcRynthWorldDomain::Redraw(UWorld& World)
{
	if (ShapeMesh && ShapeMesh->GetWorld() != &World)
	{
		ShapeMesh->DestroyComponent();
		ShapeMesh = nullptr;
	}
	if (!ShapeMesh)
	{
		ShapeMesh = NewObject<UProceduralMeshComponent>(&World, NAME_None, RF_Transient);
		ShapeMesh->SetMobility(EComponentMobility::Movable);
		ShapeMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ShapeMesh->SetCastShadow(false);
		ShapeMesh->RegisterComponentWithWorld(&World);
	}
	const int32 MeshCount = AcRynthWorld::FillShapeMesh(*ShapeMesh, *Shapes, World.OriginLocation);
	ShapeMesh->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, ShapeMaterialPath));
	UE_LOG(LogAcRynthWorld, Verbose, TEXT("Rynth shapes: %d in landblock 0x%08X as %d meshes, bounds %s."),
		static_cast<int32>(Shapes->Shapes.size()), Shapes->Landblock, MeshCount, *ShapeMesh->Bounds.GetBox().ToString());
	DrawnOrigin = World.OriginLocation;
	bDrawn = true;
}

void UAcRynthWorldDomain::ClearShapes()
{
	if (bDrawn && ShapeMesh)
	{
		ShapeMesh->ClearAllMeshSections();
	}
	bDrawn = false;
}

void UAcRynthWorldDomain::SendCamera(FAcNativeSession& Session, UWorld& World)
{
	ULocalPlayer* Player = World.GetFirstLocalPlayerFromController();
	FViewport* Viewport = Player && Player->ViewportClient ? Player->ViewportClient->Viewport : nullptr;
	FSceneViewProjectionData Projection;
	if (!Viewport || !Player->GetProjectionData(Viewport, Projection))
	{
		return;
	}
	const FIntRect View = Projection.GetConstrainedViewRect();
	if (View.Width() <= 0 || View.Height() <= 0)
	{
		return;
	}
	Session.SetRynthCamera(AcRynthWorld::MakeCamera(Projection.ComputeViewProjectionMatrix(), Projection.ViewOrigin,
		World.OriginLocation, static_cast<float>(View.Width()), static_cast<float>(View.Height())));
}
