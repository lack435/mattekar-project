// Live GBuffer diagnostics for the shared-wall problem (issue #1425), all read back through a
// SceneCapture at the player camera with anti-aliasing off:
//
//   ac.EnvCellDepthProbe <cellA> <cellB>   depth delta + shading normals of two shells' shared wall
//   ac.EnvCellDepthScan                    every coincident shell pair in view, with screen boxes
//   ac.EnvCellShell <cell> dump|faces|hide|show|showonly   one shell's state, mesh winding, split
//   ac.ActorNormalProbe <name>             fraction of any actor's pixels shading away from the camera
//
// What they established (re/offsets/render-depth-state.md has the tables): the two authored copies
// of a shared wall land 0-25 um apart (0-25 float32 LSBs), not the ~0.1 mm assumed, and tie exactly
// on same-rotation placements; the visible lit/dark rectangles came from a shading normal frozen to
// the authored direction, not from depth; the runtime shrink stops working below ~0.2 mm on
// same-mesh placements. Keep these around: every one of those was a confident, wrong assumption
// until it was measured.
//
// Method: a SceneCapture2D at the player camera's pose/FOV renders SceneDepth (float32 linear
// depth, cm) into an R32F target three times -- cell A's shell alone, cell B's shell alone, and
// both together -- through PRM_UseShowOnlyList, with anti-aliasing (and its sub-pixel jitter)
// off so the three views share one exact projection. Pixels where A and B both land within
// CoincidentCm are the shared wall; their per-pixel depth difference is the delta. It is reported
// in micrometres, in float32 depth-buffer LSBs at that pixel (the remaster's D32F reversed-Z,
// DeviceZ = Near / Depth), and in retail's D24 fixed-point LSBs at the same pixel
// (quantum ~ z^2 / near / 2^24, standard-range projection, near 0.1 m) -- so the retail-vs-
// remaster resolution argument can be checked directly. The third capture, both shells drawn,
// tells which copy took each pixel where their depths DIFFER and how patchy that is; an exactly
// tied pixel's winner cannot be told from depth alone and is reported as a tie.
//
// Run with ac.EnvCellDepthNudgeMm 0 for the raw authored delta; with the nudge on, the number
// includes the shrink and is a sanity check that the probe sees the separation the fix claims.

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcWorldStreamer.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "PrimitiveSceneProxy.h"
#include "Rendering/PositionVertexBuffer.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/MeshComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "TextureResource.h"
#include "UnrealClient.h"
#include <cmath>
#include <limits>

namespace
{
	UAcWorldStreamer* FindStreamerForProbe(UWorld* World)
	{
		UAcBridgeSubsystem* Sub = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Sub ? Sub->GetDomain<UAcWorldStreamer>() : nullptr;
	}

	bool ReadDepth(USceneCaptureComponent2D& Cap, UTextureRenderTarget2D& RT,
		const TArray<AActor*>& ShowOnly, TArray<float>& OutDepthCm)
	{
		Cap.ShowOnlyActors = ShowOnly;
		Cap.CaptureScene();
		FlushRenderingCommands();
		FRenderTarget* Res = RT.GameThread_GetRenderTargetResource();
		if (Res == nullptr) { return false; }
		TArray<FLinearColor> Pixels;
		if (!Res->ReadLinearColorPixels(Pixels)) { return false; }
		OutDepthCm.SetNumUninitialized(Pixels.Num());
		for (int32 i = 0; i < Pixels.Num(); ++i) { OutDepthCm[i] = Pixels[i].R; }
		return true;
	}

	bool ValidDepth(float D) { return std::isfinite(D) && D > 1.0f && D < 1.0e7f; }

	// Read the GBuffer world normal for the show-only set. SCS_Normal is the SHADING normal the
	// material finally wrote (after any flip the material or the engine applied), i.e. what the
	// lights see.
	bool ReadNormals(USceneCaptureComponent2D& Cap, UTextureRenderTarget2D& RT,
		const TArray<AActor*>& ShowOnly, TArray<FVector3f>& OutNormals)
	{
		Cap.CaptureSource = ESceneCaptureSource::SCS_Normal;
		Cap.ShowOnlyActors = ShowOnly;
		Cap.CaptureScene();
		FlushRenderingCommands();
		Cap.CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
		FRenderTarget* Res = RT.GameThread_GetRenderTargetResource();
		if (Res == nullptr) { return false; }
		TArray<FLinearColor> Pixels;
		if (!Res->ReadLinearColorPixels(Pixels)) { return false; }
		OutNormals.SetNumUninitialized(Pixels.Num());
		for (int32 i = 0; i < Pixels.Num(); ++i)
		{
			// A float target receives the raw [-1, 1] world normal (measured: a -X wall read back as
			// (-1, 0, 0), not the 0..1 encoding an LDR target would carry).
			OutNormals[i] = FVector3f(Pixels[i].R, Pixels[i].G, Pixels[i].B);
		}
		return true;
	}

	struct FProbeView
	{
		FVector Location;
		FMatrix CamToWorld;
		double TanHalfFov = 1.0;
		double Aspect = 1.0;
		FIntPoint Size;
		FProbeView(const FMinimalViewInfo& View, FIntPoint InSize)
			: Location(View.Location), CamToWorld(FRotationMatrix(View.Rotation)),
			  TanHalfFov(FMath::Tan(FMath::DegreesToRadians(View.FOV) * 0.5)),
			  Aspect((double)InSize.X / (double)InSize.Y), Size(InSize) {}
		// SceneDepth is view-space Z: world point = Cam + Z * R * (1, sx*tan, sy*tan/aspect).
		FVector PixelWorld(int32 i, float DepthCm) const
		{
			const double Sx = ((i % Size.X) + 0.5) / Size.X * 2.0 - 1.0;
			const double Sy = 1.0 - ((i / Size.X) + 0.5) / Size.Y * 2.0;
			const FVector Dir = CamToWorld.TransformVector(FVector(1.0, Sx * TanHalfFov, Sy * TanHalfFov / Aspect));
			return Location + Dir * DepthCm;
		}
		// True when the shading normal at pixel i points away from the camera position.
		bool FacesAway(int32 i, float DepthCm, const FVector3f& Normal) const
		{
			const FVector ToCamera = (Location - PixelWorld(i, DepthCm)).GetSafeNormal();
			return FVector::DotProduct(FVector(Normal), ToCamera) < 0.0;
		}
	};

	// The transient capture rig the three commands share. Every allocation is checked: a console
	// command can run during world teardown, when SpawnActor returns null.
	struct FCaptureRig
	{
		AActor* Actor = nullptr;
		USceneCaptureComponent2D* Cap = nullptr;
		UTextureRenderTarget2D* Depth = nullptr;
		UTextureRenderTarget2D* Normal = nullptr;
		bool IsValid() const { return Actor && Cap && Depth && Normal; }
		void Destroy() { if (Actor) { Actor->Destroy(); Actor = nullptr; } }
	};

	FCaptureRig MakeCaptureRig(UWorld* World, const FMinimalViewInfo& View, FIntPoint Size)
	{
		FCaptureRig Rig;
		Rig.Actor = World ? World->SpawnActor<AActor>() : nullptr;
		if (Rig.Actor == nullptr) { return Rig; }
		Rig.Cap = NewObject<USceneCaptureComponent2D>(Rig.Actor);
		Rig.Depth = NewObject<UTextureRenderTarget2D>(Rig.Actor);
		Rig.Normal = NewObject<UTextureRenderTarget2D>(Rig.Actor);
		if (!Rig.IsValid()) { Rig.Destroy(); return Rig; }
		Rig.Actor->SetRootComponent(Rig.Cap);
		Rig.Cap->RegisterComponentWithWorld(World);
		Rig.Cap->SetWorldLocationAndRotation(View.Location, View.Rotation);
		Rig.Cap->FOVAngle = View.FOV;
		Rig.Cap->ProjectionType = ECameraProjectionMode::Perspective;
		Rig.Cap->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
		Rig.Cap->bCaptureEveryFrame = false;
		Rig.Cap->bCaptureOnMovement = false;
		Rig.Cap->bAlwaysPersistRenderingState = true;
		Rig.Cap->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		Rig.Cap->ShowFlags.SetAntiAliasing(false);
		Rig.Cap->ShowFlags.SetTemporalAA(false);
		Rig.Cap->ShowFlags.SetMotionBlur(false);
		Rig.Cap->ShowFlags.SetPostProcessing(false);
		// SceneDepth lands in R of an R32F target; the normal capture needs RGB, so it has its own
		// RGBA target at the same size and projection.
		Rig.Depth->RenderTargetFormat = ETextureRenderTargetFormat::RTF_R32f;
		Rig.Depth->ClearColor = FLinearColor::Black;
		Rig.Depth->InitAutoFormat(Size.X, Size.Y);
		Rig.Depth->UpdateResourceImmediate(true);
		Rig.Normal->RenderTargetFormat = ETextureRenderTargetFormat::RTF_RGBA32f;
		Rig.Normal->ClearColor = FLinearColor::Black;
		Rig.Normal->InitAutoFormat(Size.X, Size.Y);
		Rig.Normal->UpdateResourceImmediate(true);
		Rig.Cap->TextureTarget = Rig.Depth;
		return Rig;
	}

	FIntPoint ViewportSizeOrDefault()
	{
		FIntPoint Size(1024, 768);
		if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
		{
			const FIntPoint V = GEngine->GameViewport->Viewport->GetSizeXY();
			if (V.X > 0 && V.Y > 0) { Size = V; }
		}
		return Size;
	}

	float Percentile(TArray<float>& Sorted, double P)
	{
		if (Sorted.Num() == 0) { return 0.0f; }
		const int32 Idx = FMath::Clamp(static_cast<int32>(P * (Sorted.Num() - 1)), 0, Sorted.Num() - 1);
		return Sorted[Idx];
	}

	// One float32 LSB of the remaster's depth buffer at this pixel. Reversed-Z, infinite far:
	// DeviceZ = Near / Depth, stored as float32.
	float RemasterLsbCm(float DepthCm)
	{
		const float Dz = GNearClippingPlane / DepthCm;
	const float Ulp = std::nextafterf(Dz, std::numeric_limits<float>::infinity()) - Dz;
		// dDz/dDepth = -Near / Depth^2  ->  dDepth = Ulp * Depth^2 / Near
		return Ulp * DepthCm * DepthCm / GNearClippingPlane;
	}

	// One LSB of retail's D24 fixed-point buffer at this pixel: standard projection, near 0.1 m,
	// far 3994.7 m (re/offsets/render-depth-state.md). z_ndc = f/(f-n) - f*n/((f-n) z), so
	// dz/dndc = z^2 (f-n)/(f n); one LSB is 2^-24 of the [0,1] range.
	float RetailLsbCm(float DepthCm)
	{
		const double N = 10.0, F = 399470.0; // cm
		const double Slope = (DepthCm * (double)DepthCm) * (F - N) / (F * N);
		return static_cast<float>(Slope / 16777216.0);
	}

	void RunProbe(const TArray<FString>& Args, UWorld* World, FOutputDevice& Out)
	{
		UAcWorldStreamer* S = FindStreamerForProbe(World);
		if (S == nullptr) { Out.Logf(TEXT("ac.EnvCellDepthProbe: no AcBridge streamer in this world")); return; }
		if (Args.Num() < 2)
		{
			Out.Logf(TEXT("usage: ac.EnvCellDepthProbe <cellA hex> <cellB hex> [coincidentCm=2]  e.g. 545A010B 545A0111"));
			return;
		}
		const uint32 CellA = static_cast<uint32>(FCString::Strtoui64(*Args[0], nullptr, 16));
		const uint32 CellB = static_cast<uint32>(FCString::Strtoui64(*Args[1], nullptr, 16));
		const float CoincidentCm = Args.Num() > 2 ? FCString::Atof(*Args[2]) : 2.0f;
		AActor* A = S->FindEnvCellShellActor(CellA);
		AActor* B = S->FindEnvCellShellActor(CellB);
		if (A == nullptr || B == nullptr)
		{
			Out.Logf(TEXT("ac.EnvCellDepthProbe: shell not streamed -- A 0x%08X %s, B 0x%08X %s"),
				CellA, A ? TEXT("ok") : TEXT("MISSING"), CellB, B ? TEXT("ok") : TEXT("MISSING"));
			return;
		}

		APlayerController* PC = World->GetFirstPlayerController();
		APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager : nullptr;
		if (Cam == nullptr) { Out.Logf(TEXT("ac.EnvCellDepthProbe: no player camera")); return; }
		const FMinimalViewInfo View = Cam->GetCameraCacheView();
		const FIntPoint Size = ViewportSizeOrDefault();
		FCaptureRig Rig = MakeCaptureRig(World, View, Size);
		if (!Rig.IsValid()) { Out.Logf(TEXT("ac.EnvCellDepthProbe: could not create the capture rig")); return; }

		TArray<float> DA, DB, DAB;
		TArray<FVector3f> NA, NB;
		bool bOk = ReadDepth(*Rig.Cap, *Rig.Depth, {A}, DA) && ReadDepth(*Rig.Cap, *Rig.Depth, {B}, DB)
			&& ReadDepth(*Rig.Cap, *Rig.Depth, {A, B}, DAB);
		if (bOk)
		{
			Rig.Cap->TextureTarget = Rig.Normal;
			bOk = ReadNormals(*Rig.Cap, *Rig.Normal, {A}, NA) && ReadNormals(*Rig.Cap, *Rig.Normal, {B}, NB);
			Rig.Cap->TextureTarget = Rig.Depth;
		}
		const FProbeView Probe(View, Size);
		Rig.Destroy();
		if (!bOk || DA.Num() != DB.Num() || DA.Num() != DAB.Num())
		{
			Out.Logf(TEXT("ac.EnvCellDepthProbe: capture/readback failed"));
			return;
		}

		FVector SumPos = FVector::ZeroVector;
		FVector3f SumNA = FVector3f::ZeroVector, SumNB = FVector3f::ZeroVector;
		int32 NormalDisagree = 0, AFacesAway = 0, BFacesAway = 0;
		int32 VisA = 0, VisB = 0, Both = 0, Coincident = 0, ANearer = 0, BNearer = 0, Exact = 0;
		int32 WinA = 0, WinB = 0, WinTie = 0, Transitions = 0, Neighbours = 0;
		TArray<float> DeltaUm, OurLsb, RetailLsb, Depths;
		TArray<uint8> Winner; Winner.SetNumZeroed(DA.Num()); // 0 none, 1 A, 2 B, 3 tie
		for (int32 i = 0; i < DA.Num(); ++i)
		{
			const bool bA = ValidDepth(DA[i]), bB = ValidDepth(DB[i]);
			VisA += bA; VisB += bB;
			if (!(bA && bB)) { continue; }
			++Both;
			const float Delta = DA[i] - DB[i];
			if (FMath::Abs(Delta) > CoincidentCm) { continue; }
			++Coincident;
			if (Delta < 0.0f) { ++ANearer; } else if (Delta > 0.0f) { ++BNearer; } else { ++Exact; }
			if (NA.IsValidIndex(i) && NB.IsValidIndex(i))
			{
				const FVector3f na = NA[i].GetSafeNormal(), nb = NB[i].GetSafeNormal();
				SumNA += na; SumNB += nb;
				if (FVector3f::DotProduct(na, nb) < 0.0f) { ++NormalDisagree; }
				// A shading normal pointing AWAY from the viewer (along the view direction) means the
				// wall is lit as if seen from the other room: every light on the viewer's side reads
				// N.L < 0 and contributes nothing.
				if (Probe.FacesAway(i, DA[i], na)) { ++AFacesAway; }
				if (Probe.FacesAway(i, DB[i], nb)) { ++BFacesAway; }
			}
			SumPos += Probe.PixelWorld(i, DA[i]);
			DeltaUm.Add(FMath::Abs(Delta) * 10000.0f);
			OurLsb.Add(FMath::Abs(Delta) / RemasterLsbCm(DA[i]));
			RetailLsb.Add(FMath::Abs(Delta) / RetailLsbCm(DA[i]));
			Depths.Add(DA[i]);
			if (ValidDepth(DAB[i]))
			{
				const float EA = FMath::Abs(DAB[i] - DA[i]), EB = FMath::Abs(DAB[i] - DB[i]);
				if (Delta == 0.0f) { ++WinTie; Winner[i] = 3; }
				else if (EA < EB) { ++WinA; Winner[i] = 1; }
				else { ++WinB; Winner[i] = 2; }
			}
		}
		// Patchiness: how often the winner flips between horizontally adjacent coincident pixels.
		for (int32 i = 1; i < Winner.Num(); ++i)
		{
			if (i % Size.X == 0) { continue; }
			if (Winner[i] == 0 || Winner[i - 1] == 0) { continue; }
			++Neighbours;
			if (Winner[i] != Winner[i - 1]) { ++Transitions; }
		}
		DeltaUm.Sort(); OurLsb.Sort(); RetailLsb.Sort(); Depths.Sort();

		UStaticMeshComponent* MA = A->FindComponentByClass<UStaticMeshComponent>();
		UStaticMeshComponent* MB = B->FindComponentByClass<UStaticMeshComponent>();
		Out.Logf(TEXT("ac.EnvCellDepthProbe A=0x%08X (%s) B=0x%08X (%s)  cam=(%.1f, %.1f, %.1f) fov=%.1f  %dx%d  near=%.2f cm"),
			CellA, MA && MA->GetStaticMesh() ? *MA->GetStaticMesh()->GetName() : TEXT("?"),
			CellB, MB && MB->GetStaticMesh() ? *MB->GetStaticMesh()->GetName() : TEXT("?"),
			View.Location.X, View.Location.Y, View.Location.Z, View.FOV, Size.X, Size.Y, GNearClippingPlane);
		Out.Logf(TEXT("  scaleA=(%.6f) scaleB=(%.6f)"), A->GetActorScale3D().X, B->GetActorScale3D().X);
		Out.Logf(TEXT("  pixels: A visible %d, B visible %d, both %d, coincident (|dA-dB| <= %.1f cm) %d"),
			VisA, VisB, Both, CoincidentCm, Coincident);
		if (Coincident == 0) { Out.Logf(TEXT("  no shared wall in view from this camera")); return; }
		Out.Logf(TEXT("  depth of shared pixels: %.0f .. %.0f cm (median %.0f)"),
			Depths[0], Depths.Last(), Percentile(Depths, 0.5));
		const FVector MeanPos = SumPos / Coincident;
		Out.Logf(TEXT("  shared wall centroid (UE world) ~ (%.0f, %.0f, %.0f); actor A at (%.0f, %.0f, %.0f), B at (%.0f, %.0f, %.0f)"),
			MeanPos.X, MeanPos.Y, MeanPos.Z,
			A->GetActorLocation().X, A->GetActorLocation().Y, A->GetActorLocation().Z,
			B->GetActorLocation().X, B->GetActorLocation().Y, B->GetActorLocation().Z);
		Out.Logf(TEXT("  |delta|  um     : median %.2f  p95 %.2f  max %.2f   (exact ties %d = %.1f%%)"),
			Percentile(DeltaUm, 0.5), Percentile(DeltaUm, 0.95), DeltaUm.Last(), Exact, 100.0 * Exact / Coincident);
		Out.Logf(TEXT("  |delta|  D32F LSB: median %.1f  p95 %.1f  max %.1f   (remaster reversed-Z float32 at that pixel)"),
			Percentile(OurLsb, 0.5), Percentile(OurLsb, 0.95), OurLsb.Last());
		Out.Logf(TEXT("  |delta|  D24 LSB : median %.3f  p95 %.3f  max %.3f   (retail fixed-point at that pixel)"),
			Percentile(RetailLsb, 0.5), Percentile(RetailLsb, 0.95), RetailLsb.Last());
		Out.Logf(TEXT("  sign: A nearer %d (%.1f%%), B nearer %d (%.1f%%)"),
			ANearer, 100.0 * ANearer / Coincident, BNearer, 100.0 * BNearer / Coincident);
		Out.Logf(TEXT("  both drawn: A wins %d, B wins %d, exact ties %d (a tied pixel's winner is not identifiable from depth alone); winner flips between %d of %d adjacent pixel pairs (%.1f%%)"),
			WinA, WinB, WinTie, Transitions, Neighbours, Neighbours ? 100.0 * Transitions / Neighbours : 0.0);
		const FVector3f MeanNA = SumNA.GetSafeNormal(), MeanNB = SumNB.GetSafeNormal();
		Out.Logf(TEXT("  shading normal (GBuffer, as the material wrote it): A mean (%.2f, %.2f, %.2f)  B mean (%.2f, %.2f, %.2f)  dot %.2f"),
			MeanNA.X, MeanNA.Y, MeanNA.Z, MeanNB.X, MeanNB.Y, MeanNB.Z, FVector3f::DotProduct(MeanNA, MeanNB));
		Out.Logf(TEXT("  normals disagree on %d of %d shared pixels (%.1f%%); facing AWAY from the camera: A %d (%.1f%%), B %d (%.1f%%)"),
			NormalDisagree, Coincident, 100.0 * NormalDisagree / Coincident,
			AFacesAway, 100.0 * AFacesAway / Coincident, BFacesAway, 100.0 * BFacesAway / Coincident);
	}

	// ac.EnvCellDepthScan -- find every pair of streamed shells that share screen pixels at the
	// same depth from the current camera, so the probe can be pointed at what is actually in view.
	// One depth capture per shell, then pairwise coincidence with a screen bounding box, so a
	// visible anomaly (screen region) can be matched to the two cells behind it.
	void RunScan(const TArray<FString>& Args, UWorld* World, FOutputDevice& Out)
	{
		UAcWorldStreamer* S = FindStreamerForProbe(World);
		if (S == nullptr) { Out.Logf(TEXT("ac.EnvCellDepthScan: no AcBridge streamer in this world")); return; }
		const float CoincidentCm = Args.Num() > 0 ? FCString::Atof(*Args[0]) : 2.0f;
		const int32 MinPixels = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 200;
		TArray<uint32> Cells; TArray<AActor*> Shells;
		S->GetEnvCellShellActors(Cells, Shells);

		APlayerController* PC = World->GetFirstPlayerController();
		APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager : nullptr;
		if (Cam == nullptr) { Out.Logf(TEXT("ac.EnvCellDepthScan: no player camera")); return; }
		const FMinimalViewInfo View = Cam->GetCameraCacheView();
		// Half resolution keeps 200 captures cheap; coincidence is judged in depth, not position.
		const FIntPoint Size = ViewportSizeOrDefault() / 2;
		FCaptureRig Rig = MakeCaptureRig(World, View, Size);
		if (!Rig.IsValid()) { Out.Logf(TEXT("ac.EnvCellDepthScan: could not create the capture rig")); return; }

		TArray<TArray<float>> Depths; Depths.SetNum(Shells.Num());
		TArray<TArray<FVector3f>> Normals; Normals.SetNum(Shells.Num());
		TArray<int32> Visible; Visible.SetNumZeroed(Shells.Num());
		for (int32 i = 0; i < Shells.Num(); ++i)
		{
			if (Shells[i] == nullptr || !ReadDepth(*Rig.Cap, *Rig.Depth, {Shells[i]}, Depths[i])) { continue; }
			for (float D : Depths[i]) { Visible[i] += ValidDepth(D); }
			if (Visible[i] > 0)
			{
				Rig.Cap->TextureTarget = Rig.Normal;
				ReadNormals(*Rig.Cap, *Rig.Normal, {Shells[i]}, Normals[i]);
				Rig.Cap->TextureTarget = Rig.Depth;
			}
		}
		const FProbeView Probe(View, Size);
		Rig.Destroy();

		Out.Logf(TEXT("ac.EnvCellDepthScan: %d shells, cam=(%.1f, %.1f, %.1f) fov=%.1f, %dx%d (half res), coincident <= %.1f cm, min %d px"),
			Shells.Num(), View.Location.X, View.Location.Y, View.Location.Z, View.FOV, Size.X, Size.Y, CoincidentCm, MinPixels);
		int32 Reported = 0;
		for (int32 a = 0; a < Shells.Num(); ++a)
		{
			if (Visible[a] == 0) { continue; }
			for (int32 b = a + 1; b < Shells.Num(); ++b)
			{
				if (Visible[b] == 0 || Depths[a].Num() != Depths[b].Num()) { continue; }
				int32 N = 0, Ties = 0, ANearer = 0, Disagree = 0, AAway = 0, BAway = 0;
				FIntRect Box(INT_MAX, INT_MAX, INT_MIN, INT_MIN);
				double SumDepth = 0.0, MaxDelta = 0.0;
				const bool bNormals = Normals[a].Num() == Depths[a].Num() && Normals[b].Num() == Depths[b].Num();
				for (int32 i = 0; i < Depths[a].Num(); ++i)
				{
					const float DA = Depths[a][i], DB = Depths[b][i];
					if (!ValidDepth(DA) || !ValidDepth(DB) || FMath::Abs(DA - DB) > CoincidentCm) { continue; }
					++N; SumDepth += DA; MaxDelta = FMath::Max(MaxDelta, (double)FMath::Abs(DA - DB));
					if (bNormals)
					{
						const FVector3f na = Normals[a][i].GetSafeNormal(), nb = Normals[b][i].GetSafeNormal();
						Disagree += FVector3f::DotProduct(na, nb) < 0.0f;
						AAway += Probe.FacesAway(i, DA, na);
						BAway += Probe.FacesAway(i, DB, nb);
					}
					Ties += (DA == DB); ANearer += (DA < DB);
					const int32 X = i % Size.X, Y = i / Size.X;
					Box.Min.X = FMath::Min(Box.Min.X, X); Box.Min.Y = FMath::Min(Box.Min.Y, Y);
					Box.Max.X = FMath::Max(Box.Max.X, X); Box.Max.Y = FMath::Max(Box.Max.Y, Y);
				}
				if (N < MinPixels) { continue; }
				++Reported;
				Out.Logf(TEXT("  0x%08X <-> 0x%08X : %d px, screen x %d..%d y %d..%d (full-res), depth ~%.0f cm, ties %.0f%%, A nearer %.0f%%, max |delta| %.1f um | normals disagree %.0f%%, facing away: A %.0f%% B %.0f%%"),
					Cells[a], Cells[b], N, Box.Min.X * 2, Box.Max.X * 2, Box.Min.Y * 2, Box.Max.Y * 2,
					SumDepth / N, 100.0 * Ties / N, 100.0 * ANearer / N, MaxDelta * 10000.0,
					100.0 * Disagree / N, 100.0 * AAway / N, 100.0 * BAway / N);
			}
		}
		if (Reported == 0) { Out.Logf(TEXT("  no coincident shell pairs in view")); }
	}

	// ac.EnvCellShell <cell hex>|all hide|show|showonly|dump -- split a frame by cell for a
	// screenshot A/B, and print the render state that could make two copies of one wall look
	// different (materials per slot, custom primitive data, mobility, shadow flags).
	void RunShell(const TArray<FString>& Args, UWorld* World, FOutputDevice& Out)
	{
		UAcWorldStreamer* S = FindStreamerForProbe(World);
		if (S == nullptr) { Out.Logf(TEXT("ac.EnvCellShell: no AcBridge streamer in this world")); return; }
		if (Args.Num() < 1) { Out.Logf(TEXT("usage: ac.EnvCellShell <cell hex>|all hide|show|dump|showonly")); return; }
		const FString Verb = Args.Num() > 1 ? Args[1].ToLower() : TEXT("dump");
		TArray<uint32> Cells; TArray<AActor*> Shells;
		S->GetEnvCellShellActors(Cells, Shells);
		if (Args[0].Equals(TEXT("all"), ESearchCase::IgnoreCase))
		{
			const bool bHide = Verb == TEXT("hide");
			for (AActor* Shell : Shells) { if (Shell) { Shell->SetActorHiddenInGame(bHide); } }
			Out.Logf(TEXT("ac.EnvCellShell: %d shells %s"), Shells.Num(), bHide ? TEXT("hidden") : TEXT("shown"));
			return;
		}
		const uint32 Cell = static_cast<uint32>(FCString::Strtoui64(*Args[0], nullptr, 16));
		AActor* A = S->FindEnvCellShellActor(Cell);
		if (A == nullptr) { Out.Logf(TEXT("ac.EnvCellShell: 0x%08X not streamed"), Cell); return; }
		if (Verb == TEXT("hide")) { A->SetActorHiddenInGame(true); Out.Logf(TEXT("0x%08X hidden"), Cell); return; }
		if (Verb == TEXT("show")) { A->SetActorHiddenInGame(false); Out.Logf(TEXT("0x%08X shown"), Cell); return; }
		if (Verb == TEXT("faces"))
		{
			UStaticMeshComponent* MC = A->FindComponentByClass<UStaticMeshComponent>();
			UStaticMesh* SM = MC ? MC->GetStaticMesh() : nullptr;
			const FStaticMeshRenderData* RD = SM ? SM->GetRenderData() : nullptr;
			if (RD == nullptr || RD->LODResources.Num() == 0) { Out.Logf(TEXT("0x%08X: no render data"), Cell); return; }
			const FStaticMeshLODResources& LOD = RD->LODResources[0];
			const FPositionVertexBuffer& Pos = LOD.VertexBuffers.PositionVertexBuffer;
			const FStaticMeshVertexBuffer& Vtx = LOD.VertexBuffers.StaticMeshVertexBuffer;
			TArray<uint32> Indices; LOD.IndexBuffer.GetCopy(Indices);
			if (Pos.GetNumVertices() == 0 || Indices.Num() == 0) { Out.Logf(TEXT("0x%08X: LOD0 has no CPU-accessible vertex data"), Cell); return; }
			const FTransform T = A->GetActorTransform();
			const bool bHavePlane = Args.Num() > 2;
			const double PlaneX = bHavePlane ? FCString::Atod(*Args[2]) : 0.0;
			int32 Tris = 0, Agree = 0, Invert = 0, Listed = 0;
			for (int32 t = 0; t + 2 < Indices.Num(); t += 3)
			{
				const uint32 I0 = Indices[t], I1 = Indices[t + 1], I2 = Indices[t + 2];
				if (I0 >= Pos.GetNumVertices() || I1 >= Pos.GetNumVertices() || I2 >= Pos.GetNumVertices()) { continue; }
				const FVector P0 = T.TransformPosition(FVector(Pos.VertexPosition(I0)));
				const FVector P1 = T.TransformPosition(FVector(Pos.VertexPosition(I1)));
				const FVector P2 = T.TransformPosition(FVector(Pos.VertexPosition(I2)));
				// UE's own triangle normal (FStaticMeshOperations::ComputeTriangleTangentsAndNormals).
				const FVector WindingN = FVector::CrossProduct(P1 - P2, P0 - P2).GetSafeNormal();
				const FVector VN = (T.TransformVectorNoScale(FVector(Vtx.VertexTangentZ(I0))) +
					T.TransformVectorNoScale(FVector(Vtx.VertexTangentZ(I1))) +
					T.TransformVectorNoScale(FVector(Vtx.VertexTangentZ(I2)))).GetSafeNormal();
				if (WindingN.IsNearlyZero()) { continue; }
				++Tris;
				const double Dot = FVector::DotProduct(WindingN, VN);
				if (Dot >= 0.0) { ++Agree; } else { ++Invert; }
				if (bHavePlane && FMath::Abs(P0.X - PlaneX) < 2.0 && FMath::Abs(P1.X - PlaneX) < 2.0 && FMath::Abs(P2.X - PlaneX) < 2.0 && Listed < 12)
				{
					++Listed;
					Out.Logf(TEXT("    tri %d on x=%.0f: winding normal (%.2f, %.2f, %.2f)  vertex normal (%.2f, %.2f, %.2f)  dot %.2f  P0=(%.4f,%.1f,%.1f) P1=(%.4f,%.1f,%.1f) P2=(%.4f,%.1f,%.1f)"),
						t / 3, PlaneX, WindingN.X, WindingN.Y, WindingN.Z, VN.X, VN.Y, VN.Z, Dot,
						P0.X, P0.Y, P0.Z, P1.X, P1.Y, P1.Z, P2.X, P2.Y, P2.Z);
				}
			}
			// Tangent-basis handedness, the other half of issue #1426. The corner order feeds
			// MikkTSpace, so a claim that the corner order does NOT move the stored binormal sign
			// has to be measurable rather than argued: sign(dot(cross(N, T), B)) per vertex is that
			// measurement, and unlike the wet-normal it carries no lighting confound.
			int32 RightHanded = 0, LeftHanded = 0;
			for (uint32 V = 0; V < Pos.GetNumVertices(); ++V)
			{
				const FVector VertexN(Vtx.VertexTangentZ(V));
				const FVector VertexT(Vtx.VertexTangentX(V));
				const FVector VertexB(Vtx.VertexTangentY(V));
				if (VertexN.IsNearlyZero() || VertexT.IsNearlyZero() || VertexB.IsNearlyZero()) { continue; }
				if (FVector::DotProduct(FVector::CrossProduct(VertexN, VertexT), VertexB) < 0.0)
				{
					++LeftHanded;
				}
				else
				{
					++RightHanded;
				}
			}
			Out.Logf(TEXT("0x%08X %s: %d triangles; winding (UE rule) agrees with vertex normal on %d, INVERTED on %d"),
				Cell, SM ? *SM->GetName() : TEXT("?"), Tris, Agree, Invert);
			Out.Logf(TEXT("    tangent basis: %d vertices right-handed (+1 binormal sign), %d left-handed (-1)"),
				RightHanded, LeftHanded);
			return;
		}
		if (Verb == TEXT("showonly"))
		{
			for (AActor* Shell : Shells) { if (Shell) { Shell->SetActorHiddenInGame(Shell != A); } }
			Out.Logf(TEXT("0x%08X shown, %d other shells hidden"), Cell, Shells.Num() - 1);
			return;
		}
		UStaticMeshComponent* M = A->FindComponentByClass<UStaticMeshComponent>();
		if (M == nullptr) { Out.Logf(TEXT("0x%08X: no static mesh component"), Cell); return; }
		const FTransform T = A->GetActorTransform();
		Out.Logf(TEXT("0x%08X %s mesh=%s hidden=%d mobility=%d loc=(%.2f, %.2f, %.2f) rot=(%.2f, %.2f, %.2f) scale=%.6f"),
			Cell, *A->GetName(), M->GetStaticMesh() ? *M->GetStaticMesh()->GetPathName() : TEXT("null"),
			(int32)A->IsHidden(), (int32)M->Mobility, T.GetLocation().X, T.GetLocation().Y, T.GetLocation().Z,
			T.Rotator().Pitch, T.Rotator().Yaw, T.Rotator().Roll, T.GetScale3D().X);
		if (M->SceneProxy)
		{
			// The render-side transform. The proxy is render-thread owned, so read it there and
			// wait: if the game thread has the shrink and this does not, the update was dropped
			// in between (that is what this line exists to catch).
			FMatrix L2W = FMatrix::Identity;
			bool bHaveProxy = false;
			FPrimitiveSceneProxy* Proxy = M->SceneProxy;
			ENQUEUE_RENDER_COMMAND(AcEnvCellShellReadProxyTransform)(
				[Proxy, &L2W, &bHaveProxy](FRHICommandListImmediate&)
				{
					if (Proxy) { L2W = Proxy->GetLocalToWorld(); bHaveProxy = true; }
				});
			FlushRenderingCommands();
			if (bHaveProxy)
			{
				Out.Logf(TEXT("  scene proxy LocalToWorld: axis scale (%.7f, %.7f, %.7f) origin (%.4f, %.4f, %.4f)"),
					L2W.GetScaledAxis(EAxis::X).Size(), L2W.GetScaledAxis(EAxis::Y).Size(), L2W.GetScaledAxis(EAxis::Z).Size(),
					L2W.GetOrigin().X, L2W.GetOrigin().Y, L2W.GetOrigin().Z);
			}
		}
		Out.Logf(TEXT("  game thread transform: scale %.7f origin (%.4f, %.4f, %.4f)"),
			T.GetScale3D().X, T.GetLocation().X, T.GetLocation().Y, T.GetLocation().Z);
		Out.Logf(TEXT("  castShadow=%d shadowTwoSided=%d affectDynamicIndirect=%d bounds centre=(%.1f, %.1f, %.1f) r=%.1f"),
			(int32)M->CastShadow, (int32)M->bCastShadowAsTwoSided, (int32)M->bAffectDynamicIndirectLighting,
			M->Bounds.Origin.X, M->Bounds.Origin.Y, M->Bounds.Origin.Z, M->Bounds.SphereRadius);
		if (const FAcEnvCell* Data = S->FindEnvCellData(Cell))
		{
			// Bounds centre back in AC landblock-local metres: UE world -> AC is the inverse of the
			// C=(x,-y,z) placement, so (World - ActorLoc) maps to AC as (dx, -dy, dz)/100 + AcPos.
			const FVector D = (M->Bounds.Origin - T.GetLocation()) * 0.01;
			Out.Logf(TEXT("  AC placement: pos=(%.3f, %.3f, %.3f) m  rot=(%.3f, %.3f, %.3f, %.3f)  visible=%d  seenOutside=%d; bounds centre in AC ~ (%.2f, %.2f, %.2f)"),
				Data->AcPos.X, Data->AcPos.Y, Data->AcPos.Z, Data->AcRot.X, Data->AcRot.Y, Data->AcRot.Z, Data->AcRot.W,
				Data->Visible.Num(), (int32)Data->bSeenOutside,
				Data->AcPos.X + D.X, Data->AcPos.Y - D.Y, Data->AcPos.Z + D.Z);
		}
		const TArray<float>& Cpd = M->GetCustomPrimitiveData().Data;
		FString CpdStr;
		for (float V : Cpd) { CpdStr += FString::Printf(TEXT("%.3f "), V); }
		Out.Logf(TEXT("  custom primitive data [%d]: %s"), Cpd.Num(), *CpdStr);
		const TArray<FName> SlotNames = M->GetMaterialSlotNames();
		for (int32 i = 0; i < M->GetNumMaterials(); ++i)
		{
			UMaterialInterface* Mat = M->GetMaterial(i);
			const UMaterial* Base = Mat ? Mat->GetMaterial() : nullptr;
			const FString SlotName = SlotNames.IsValidIndex(i) ? SlotNames[i].ToString() : FString(TEXT("?"));
			Out.Logf(TEXT("  slot %d (%s): %s  (base %s, twoSided=%d, blend=%d)"), i, *SlotName,
				Mat ? *Mat->GetPathName() : TEXT("null"), Base ? *Base->GetName() : TEXT("?"),
				Mat ? (int32)Mat->IsTwoSided() : -1, Mat ? (int32)Mat->GetBlendMode() : -1);
		}
	}

	// ac.ActorNormalProbe <actor name substring> -- the GBuffer shading normal of ONE actor (any
	// mesh: a creature's skeletal mesh, a placed object, a shell) from the current camera: what
	// fraction of its pixels carry a normal pointing AWAY from the viewer. A closed, correctly wound
	// mesh seen from outside reads ~0%; a mesh whose winding is inverted relative to its normals
	// reads ~100% once the material relies on the engine's back-face flip.
	void RunActorNormalProbe(const TArray<FString>& Args, UWorld* World, FOutputDevice& Out)
	{
		if (Args.Num() < 1) { Out.Logf(TEXT("usage: ac.ActorNormalProbe <actor name substring>")); return; }
		TArray<AActor*> Matches;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->GetName().Contains(Args[0]) && It->FindComponentByClass<UMeshComponent>()) { Matches.Add(*It); }
		}
		if (Matches.Num() == 0) { Out.Logf(TEXT("ac.ActorNormalProbe: no actor with a mesh matches '%s'"), *Args[0]); return; }
		APlayerController* PC = World->GetFirstPlayerController();
		APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager : nullptr;
		if (Cam == nullptr) { Out.Logf(TEXT("ac.ActorNormalProbe: no player camera")); return; }
		const FMinimalViewInfo View = Cam->GetCameraCacheView();
		const FIntPoint Size = ViewportSizeOrDefault();
		FCaptureRig Rig = MakeCaptureRig(World, View, Size);
		if (!Rig.IsValid()) { Out.Logf(TEXT("ac.ActorNormalProbe: could not create the capture rig")); return; }
		const FProbeView Probe(View, Size);
		for (AActor* Actor : Matches)
		{
			TArray<float> D; TArray<FVector3f> N;
			Rig.Cap->TextureTarget = Rig.Depth;
			if (!ReadDepth(*Rig.Cap, *Rig.Depth, {Actor}, D)) { continue; }
			Rig.Cap->TextureTarget = Rig.Normal;
			if (!ReadNormals(*Rig.Cap, *Rig.Normal, {Actor}, N)) { continue; }
			int32 Visible = 0, Away = 0; FVector3f Sum = FVector3f::ZeroVector;
			for (int32 i = 0; i < D.Num() && i < N.Num(); ++i)
			{
				if (!ValidDepth(D[i])) { continue; }
				++Visible;
				const FVector3f n = N[i].GetSafeNormal();
				Sum += n;
				Away += Probe.FacesAway(i, D[i], n);
			}
			UMeshComponent* MC = Actor->FindComponentByClass<UMeshComponent>();
			FString Masters;
			if (MC)
			{
				TSet<FString> Seen;
				for (int32 i = 0; i < MC->GetNumMaterials(); ++i)
				{
					UMaterialInterface* Mat = MC->GetMaterial(i);
					const UMaterial* Base = Mat ? Mat->GetMaterial() : nullptr;
					const FString Name = Base ? Base->GetName() : TEXT("null");
					if (!Seen.Contains(Name)) { Seen.Add(Name); Masters += (Masters.IsEmpty() ? TEXT("") : TEXT(", ")) + Name; }
				}
			}
			Out.Logf(TEXT("  %s (%s): %d px visible, shading normal facing AWAY on %d (%.1f%%), mean (%.2f, %.2f, %.2f); masters: %s"),
				*Actor->GetName(), MC ? *MC->GetClass()->GetName() : TEXT("?"), Visible, Away,
				Visible ? 100.0 * Away / Visible : 0.0, Sum.GetSafeNormal().X, Sum.GetSafeNormal().Y, Sum.GetSafeNormal().Z, *Masters);
		}
		Rig.Destroy();
	}

	// ac.MeshBasisProbe <actor name substring> -- the same winding + tangent-handedness readout
	// ac.EnvCellShell <cell> faces gives, but for ANY actor carrying a static mesh. EnvCell shells
	// are only one of the things built from an ACSM payload (particle meshes, bound object meshes
	// and the rig corpus's per-part meshes share FAcRuntimeStaticMesh::CreateTransient), and issue
	// #1426 showed that reasoning about the basis instead of reading it gets the sign wrong.
	void RunMeshBasisProbe(const TArray<FString>& Args, UWorld* World, FOutputDevice& Out)
	{
		if (Args.Num() < 1) { Out.Logf(TEXT("usage: ac.MeshBasisProbe <actor name substring>")); return; }
		int32 Reported = 0;
		int64 TotalAgree = 0, TotalInvert = 0, TotalRight = 0, TotalLeft = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (!It->GetName().Contains(Args[0])) { continue; }
			UStaticMeshComponent* MC = It->FindComponentByClass<UStaticMeshComponent>();
			UStaticMesh* SM = MC ? MC->GetStaticMesh() : nullptr;
			const FStaticMeshRenderData* RD = SM ? SM->GetRenderData() : nullptr;
			if (RD == nullptr || RD->LODResources.Num() == 0) { continue; }
			const FStaticMeshLODResources& LOD = RD->LODResources[0];
			const FPositionVertexBuffer& Pos = LOD.VertexBuffers.PositionVertexBuffer;
			const FStaticMeshVertexBuffer& Vtx = LOD.VertexBuffers.StaticMeshVertexBuffer;
			if (Pos.GetNumVertices() == 0 || Vtx.GetNumVertices() == 0) { continue; }
			TArray<uint32> Indices; LOD.IndexBuffer.GetCopy(Indices);
			if (Indices.Num() == 0) { continue; }
			int32 Agree = 0, Invert = 0;
			for (int32 t = 0; t + 2 < Indices.Num(); t += 3)
			{
				const uint32 I0 = Indices[t], I1 = Indices[t + 1], I2 = Indices[t + 2];
				if (I0 >= Pos.GetNumVertices() || I1 >= Pos.GetNumVertices() || I2 >= Pos.GetNumVertices()) { continue; }
				const FVector P0(Pos.VertexPosition(I0)), P1(Pos.VertexPosition(I1)), P2(Pos.VertexPosition(I2));
				// UE's own triangle normal, in local space (the actor transform is a rigid
				// positive-scale placement here, so it cannot change agreement).
				const FVector WindingN = FVector::CrossProduct(P1 - P2, P0 - P2).GetSafeNormal();
				if (WindingN.IsNearlyZero()) { continue; }
				const FVector VN = (FVector(Vtx.VertexTangentZ(I0)) + FVector(Vtx.VertexTangentZ(I1)) +
					FVector(Vtx.VertexTangentZ(I2))).GetSafeNormal();
				if (FVector::DotProduct(WindingN, VN) >= 0.0) { ++Agree; } else { ++Invert; }
			}
			int32 RightHanded = 0, LeftHanded = 0;
			for (uint32 V = 0; V < Vtx.GetNumVertices(); ++V)
			{
				const FVector VertexN(Vtx.VertexTangentZ(V));
				const FVector VertexT(Vtx.VertexTangentX(V));
				const FVector VertexB(Vtx.VertexTangentY(V));
				if (VertexN.IsNearlyZero() || VertexT.IsNearlyZero() || VertexB.IsNearlyZero()) { continue; }
				if (FVector::DotProduct(FVector::CrossProduct(VertexN, VertexT), VertexB) < 0.0) { ++LeftHanded; }
				else { ++RightHanded; }
			}
			++Reported;
			TotalAgree += Agree; TotalInvert += Invert;
			TotalRight += RightHanded; TotalLeft += LeftHanded;
			if (Reported <= 20)
			{
				Out.Logf(TEXT("  %s (%s): %d tris, winding agrees %d / INVERTED %d; basis %d right-handed / %d left-handed"),
					*It->GetName(), *SM->GetName(), Agree + Invert, Agree, Invert, RightHanded, LeftHanded);
			}
		}
		Out.Logf(TEXT("ac.MeshBasisProbe '%s': %d meshes; winding agrees on %lld, INVERTED on %lld; basis %lld right-handed, %lld left-handed"),
			*Args[0], Reported, TotalAgree, TotalInvert, TotalRight, TotalLeft);
	}

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GActorNormalProbeCmd(
		TEXT("ac.ActorNormalProbe"),
		TEXT("Fraction of an actor's visible pixels whose GBuffer shading normal points away from the camera position. Args: <actor name substring>."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunActorNormalProbe));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GEnvCellDepthScanCmd(
		TEXT("ac.EnvCellDepthScan"),
		TEXT("List every pair of streamed EnvCell shells sharing same-depth screen pixels from the current camera, with screen bounding boxes. Args: [coincidentCm=2] [minPixels=200]."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunScan));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GEnvCellShellCmd(
		TEXT("ac.EnvCellShell"),
		TEXT("Per-cell shell diagnostics: ac.EnvCellShell <cell hex>|all hide|show|showonly|dump|faces [worldX]."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunShell));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GEnvCellDepthProbeCmd(
		TEXT("ac.EnvCellDepthProbe"),
		TEXT("Measure the live rasterised depth delta between two EnvCell shells' coincident walls. "
		     "Args: <cellA hex> <cellB hex> [coincidentCm]. Run with ac.EnvCellDepthNudgeMm 0 for the raw value."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunProbe));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GMeshBasisProbeCmd(
		TEXT("ac.MeshBasisProbe"),
		TEXT("Triangle winding (UE front face vs authored normal) and tangent-basis handedness of any "
		     "actor's static mesh LOD0. Args: <actor name substring>."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunMeshBasisProbe));
}
