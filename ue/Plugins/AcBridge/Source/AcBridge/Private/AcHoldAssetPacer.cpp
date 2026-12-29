#include "AcHoldAssetPacer.h"

#include "AcAheadAllowance.h"
#include "AcHoldPacing.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProperties.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "RenderingThread.h"
#include "StaticMeshResources.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"

#include <atomic>

// One step of loading. A finished mesh costs the game thread about 0.04 ms, so a step brings in a few,
// which is how far a frame may overrun its allowance.
static constexpr double StepSeconds = 0.0001;
// In view one mesh at a time, so that two big ones never share a frame.
static constexpr double InViewStepSeconds = 0.00003;
// What the engine's own slice, which runs before any domain ticks, may still do in a hold.
static constexpr float HeldEngineSliceMs = 0.05f;
// However dear uploads are, a hold must end: this takes a big dungeon's 1.2 GB in at most 150 frames. It only
// overrides the time budget above 3 ms a megabyte, several times the cost on the slowest machine measured.
static constexpr double MinimumMegabytesPerFrame = 8.0;
// The least of it in view of the player, where nobody waits for the load to end.
static constexpr double MinimumInViewMegabytes = 1.0;
// The first big batch of a hold can cost several times what the last one did (new GPU heaps), so the
// allowance stays bounded however cheap uploads have measured.
static constexpr double MaximumMegabytesPerFrame = 48.0;
// Every mesh has a cost of its own besides its bytes, about that of half a megabyte.
static constexpr double MegabytesPerMesh = 0.5;

static TAutoConsoleVariable<int32> CVarHoldPaceUploads(TEXT("ac.hold.PaceUploads"), 1,
	TEXT("Spread the mesh uploads of streaming over frames (1 = on; for comparison, 2 = all but play: ")
	TEXT("portal holds and character scenes, 0 = as fast as the loader finishes them)."));

static IConsoleVariable* LoadingSliceVariable()
{
	static IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("s.AsyncLoadingTimeLimit"));
	return Variable;
}

// The portal gate and a character scene each have a pacer, and one can take the slice before the other returns
// it: the first saves the engine's own s.AsyncLoadingTimeLimit (ms) and the last puts it back.
static int32 SliceHolders = 0;
static float EngineSliceMs = 0.0f;

static double GetUploadMegabytes(const UStaticMesh& Mesh)
{
	int64 Bytes = 0;
	if (const FStaticMeshRenderData* const RenderData = Mesh.GetRenderData())
	{
		for (const FStaticMeshLODResources& Lod : RenderData->LODResources)
		{
			Bytes += Lod.BuffersSize;
		}
	}
	return MegabytesPerMesh + static_cast<double>(Bytes) / 1.0e6;
}

// Adds up the static meshes whose uploads have been handed to the render thread. UStaticMesh::PostLoad does
// that, well before the mesh's package finishes and object iterators show it, so this notes each mesh as
// the loader creates it (on any thread) and looks for the end of its PostLoad.
class FAcMeshArrivals final : public FUObjectArray::FUObjectCreateListener, public FUObjectArray::FUObjectDeleteListener
{
public:
	FAcMeshArrivals()
	{
		// Deletions first (and last in StopListening), so every mesh noted here is also removed.
		GUObjectArray.AddUObjectDeleteListener(this);
		GUObjectArray.AddUObjectCreateListener(this);
	}

	~FAcMeshArrivals()
	{
		StopListening();
	}

	void NotifyUObjectCreated(const UObjectBase* Object, int32 Index) override
	{
		if (Object->GetClass() == UStaticMesh::StaticClass())
		{
			FScopeLock Lock(&PendingLock);
			Pending.Add(Index, Object);
			bAnyPending.store(true);
		}
	}

	// A failed load destroys its objects on the loading thread. Waiting here for the lock keeps a mesh alive
	// while TakeArrivedMegabytes reads it.
	void NotifyUObjectDeleted(const UObjectBase* Object, int32 Index) override
	{
		// In play this hears of every object garbage collection frees; a mesh noted here set the flag long ago.
		if (!bAnyPending.load())
		{
			return;
		}
		FScopeLock Lock(&PendingLock);
		Pending.Remove(Index);
	}

	void OnUObjectArrayShutdown() override
	{
		StopListening();
	}

	/** Game thread: the upload size of the meshes that have gone through PostLoad since the last call. */
	double TakeArrivedMegabytes()
	{
		FScopeLock Lock(&PendingLock);
		double Megabytes = 0.0;
		for (TMap<int32, const UObjectBase*>::TIterator Mesh = Pending.CreateIterator(); Mesh; ++Mesh)
		{
			// A mesh a failed load destroys never gets past these flags, so its render data is not read.
			if ((Mesh.Value()->GetFlags() & (RF_NeedLoad | RF_NeedPostLoad)) == 0)
			{
				Megabytes += GetUploadMegabytes(*static_cast<const UStaticMesh*>(Mesh.Value()));
				Mesh.RemoveCurrent();
			}
		}
		bAnyPending.store(!Pending.IsEmpty());
		return Megabytes;
	}

private:
	void StopListening()
	{
		if (bListening)
		{
			GUObjectArray.RemoveUObjectCreateListener(this);
			GUObjectArray.RemoveUObjectDeleteListener(this);
			bListening = false;
		}
	}

	FCriticalSection PendingLock;
	/** By index in the object array. */
	TMap<int32, const UObjectBase*> Pending;
	/** Written under the lock. */
	std::atomic<bool> bAnyPending = false;
	bool bListening = true;
};

FAcHoldAssetPacer::FAcHoldAssetPacer()
	: FAcHoldAssetPacer(FPlatformProperties::RequiresCookedData())
{
}

FAcHoldAssetPacer::FAcHoldAssetPacer(bool bInPaceUploads)
	: bPaceUploads(bInPaceUploads)
{
}

FAcHoldAssetPacer::~FAcHoldAssetPacer()
{
	ReturnLoadingSlice();
}

double FAcHoldAssetPacer::GetMegabytesPerFrame(double SecondsPerMegabyte, double BudgetScale, bool bInView)
{
	if (bInView)
	{
		return FMath::Clamp(InViewUploadSeconds / FMath::Max(SecondsPerMegabyte, UE_DOUBLE_SMALL_NUMBER),
			MinimumInViewMegabytes, MinimumMegabytesPerFrame);
	}
	// A Frame Rate Limit leaves most of a frame idle: three quarters of its period may go to uploads.
	const double Budget = FMath::Max(UploadBudgetSeconds, 0.75 * BudgetScale / AcHoldPacing::ReferenceFramesPerSecond);
	return FMath::Clamp(Budget / FMath::Max(SecondsPerMegabyte, UE_DOUBLE_SMALL_NUMBER), MinimumMegabytesPerFrame,
		MaximumMegabytesPerFrame * FMath::Max(1.0, BudgetScale));
}

void FAcHoldAssetPacer::TakeOverLoadingSlice()
{
	IConsoleVariable* const Variable = LoadingSliceVariable();
	if (MeshArrivals || !Variable)
	{
		return;
	}
	if (SliceHolders++ == 0)
	{
		EngineSliceMs = FMath::Max(0.0f, Variable->GetFloat());
		Variable->SetWithCurrentPriority(HeldEngineSliceMs);
	}
	MeshArrivals = MakeUnique<FAcMeshArrivals>();
	SecondsPerMegabyte = InitialSecondsPerMegabyte;
}

void FAcHoldAssetPacer::ReturnLoadingSlice()
{
	if (!MeshArrivals)
	{
		return;
	}
	MeshArrivals.Reset();
	IConsoleVariable* const Variable = LoadingSliceVariable();
	if (--SliceHolders == 0 && Variable)
	{
		Variable->SetWithCurrentPriority(EngineSliceMs);
	}
}

void FAcHoldAssetPacer::MeasureUploads()
{
	double Megabytes = 0.0;
	double Seconds = 0.0;
	{
		FScopeLock Lock(&Uploads->Lock);
		Swap(Megabytes, Uploads->Megabytes);
		Swap(Seconds, Uploads->Seconds);
	}
	if (Megabytes > 0.0)
	{
		// Follow a dearer batch at once and a cheaper one slowly.
		const double Measured = Seconds / Megabytes;
		SecondsPerMegabyte = Measured > SecondsPerMegabyte ? Measured : FMath::Lerp(SecondsPerMegabyte, Measured, 0.25);
	}
}

void FAcHoldAssetPacer::LoadRestOfScaledSlice(double BudgetScale)
{
	const IConsoleVariable* const Variable = LoadingSliceVariable();
	const double ExtraSeconds = Variable ? FMath::Max(0.0f, Variable->GetFloat()) / 1000.0 * (BudgetScale - 1.0) : 0.0;
	if (ExtraSeconds > 0.0 && IsAsyncLoading())
	{
		ProcessAsyncLoading(true, false, ExtraSeconds);
	}
}

bool FAcHoldAssetPacer::PacesUploads() const
{
	return bPaceUploads && CVarHoldPaceUploads.GetValueOnGameThread() != 0;
}

bool FAcHoldAssetPacer::PacesPlay()
{
	return CVarHoldPaceUploads.GetValueOnGameThread() == 1;
}

void FAcHoldAssetPacer::BeginHold()
{
	if (PacesUploads())
	{
		TakeOverLoadingSlice();
		// What play measured is mostly small meshes; a destination starts from the same assumption every time.
		SecondsPerMegabyte = InitialSecondsPerMegabyte;
	}
}

void FAcHoldAssetPacer::Tick(bool bLoads, double BudgetScale, bool bInView)
{
	if (!bLoads)
	{
		ReturnLoadingSlice();
		return;
	}
	if (!PacesUploads())
	{
		ReturnLoadingSlice();
		LoadRestOfScaledSlice(bPaceUploads || bInView ? BudgetScale : FMath::Max(BudgetScale, UncookedLoadScale));
		return;
	}
	TakeOverLoadingSlice();
	MeasureUploads();
	if (!MeshArrivals || !IsAsyncLoading())
	{
		return;
	}
	const FAcAheadAllowance::FSpend Spend;
	const double Deadline = FPlatformTime::Seconds() +
		FMath::Min(AcHoldPacing::ScaleSeconds(EngineSliceMs / 1000.0, BudgetScale), FAcAheadAllowance::GetSecondsLeft());
	// What the engine's own sliver of loading finished has used some of this frame's allowance.
	double MegabytesLeft = GetMegabytesPerFrame(SecondsPerMegabyte, BudgetScale, bInView) - MeshArrivals->TakeArrivedMegabytes();
	while (MegabytesLeft > 0.0 && FPlatformTime::Seconds() < Deadline)
	{
		TSharedRef<double, ESPMode::ThreadSafe> Start = MakeShared<double, ESPMode::ThreadSafe>(0.0);
		ENQUEUE_RENDER_COMMAND(AcHoldUploadsBegin)([Start](FRHICommandListImmediate&)
		{
			*Start = FPlatformTime::Seconds();
		});
		const EAsyncPackageState::Type State = ProcessAsyncLoading(true, false, bInView ? InViewStepSeconds : StepSeconds);
		const double Megabytes = MeshArrivals->TakeArrivedMegabytes();
		if (Megabytes > 0.0)
		{
			ENQUEUE_RENDER_COMMAND(AcHoldUploadsEnd)([Start, Megabytes, Uploads = Uploads](FRHICommandListImmediate&)
			{
				FScopeLock Lock(&Uploads->Lock);
				Uploads->Seconds += FPlatformTime::Seconds() - *Start;
				Uploads->Megabytes += Megabytes;
			});
		}
		MegabytesLeft -= Megabytes;
		if (State == EAsyncPackageState::Complete)
		{
			break;
		}
	}
}
