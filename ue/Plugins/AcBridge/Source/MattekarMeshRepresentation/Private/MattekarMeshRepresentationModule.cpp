#include "MattekarMeshRepresentation.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CoreDelegates.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogMattekarMeshRepresentation, Log, All);

// Runtime distance-field generation for the DAT-derived static corpus (issue #1009, ADR 0041).
// Default ON since the 2026-09-02 raster retirement (ADR 0041 s7 item 3, issue #1139): the
// shipped renderer profile is the Lumen remaster, and software Lumen needs every runtime static
// mesh to carry a signed distance field. 0 is a developer diagnostic (the ADR 0033 planner then
// retreats runtime static meshes that require distance fields), not a product mode.
static TAutoConsoleVariable<int32> CVarRuntimeDistanceFields(
	TEXT("ac.RuntimeDistanceFields"),
	1,
	TEXT("Issue #1009 / ADR 0041. 1 = generate mesh distance fields at runtime (no cooker) for\n")
	TEXT("DAT static corpus meshes (default; the shipped Lumen remaster profile needs them).\n")
	TEXT("0 = developer diagnostic only: no runtime distance fields."),
	ECVF_Default);

// Card texel density the runtime Lumen-card path applies while enabled (issue #1009). The engine
// default is 100 texels/world-distance. AC's DAT world is authored at a scale where 100 makes the
// fast-built cards request a projected resolution below the surface-cache minimum (MaxSnappedRes=1
// < MinCardResolution=2), so their pages are NEVER captured and the meshes render black under Lumen
// even though generation, registration, and capture all work. Raising it lets near cards clear the
// minimum and capture at their natural (distance-based) resolution. It overrides every scalability
// tier (SetByCode) and only sizes cards past the 0.2 texel/cm near cap, so it is the surface
// cache's distant-card budget: 250 keeps the densest measured scene (the Remastered Arwic castle,
// C6A9) inside the High/Medium 3584 atlas with ~10% to spare and keeps small props captured; 400
// oversubscribed it at every tier, and 200 drops small props at mid range (issue #2609).
static TAutoConsoleVariable<float> CVarRuntimeLumenCardTexelDensityScale(
	TEXT("ac.RuntimeLumenCardTexelDensityScale"),
	250.0f,
	TEXT("Issue #1009. Value applied to r.LumenScene.SurfaceCache.CardTexelDensityScale while\n")
	TEXT("ac.RuntimeLumenCards is on (engine default 100 is too low for AC's world scale, so\n")
	TEXT("the runtime cards never clear the surface-cache minimum resolution and render black)."),
	ECVF_Default);

// Threads for the shared representation build pool (GetRepresentationBuildPool). Every runtime
// distance-field / Lumen-card build runs on this pool, and since each build is single-threaded
// inside (MkDistanceFieldBuilder / MkCardBuilder), this count IS the number of cores a cold
// first visit can occupy -- at the pool's lowest thread priority, so the game, render and
// streaming threads, and everything else on a developer's machine, run first. 0 = a quarter of
// the hardware threads. Read once, when the pool is created on its first build (a change takes
// effect on the next launch).
static TAutoConsoleVariable<int32> CVarRuntimeMeshRepBuildThreads(
	TEXT("ac.RuntimeMeshRepBuildThreads"),
	0,
	TEXT("ADR 0041 s4. Worker threads for runtime distance-field / Lumen-card builds; each build\n")
	TEXT("occupies one core at lowest priority, so this bounds the cores a cold first visit uses.\n")
	TEXT("0 = hardware threads / 4 (default). Applied when the pool is first created (next launch)."),
	ECVF_Default);

// The ENGINE-side render settings the Lumen remaster needs (issue #1009, ADR 0041). Since the
// 2026-09-02 raster retirement (ADR 0041 s7 item 3, issue #1139) the remaster is the only shipped
// renderer profile: DefaultEngine.ini ships Lumen GI / Lumen reflections / mesh distance fields,
// every ac.* lighting value is the DEFAULT of its own cvar (declared next to the code that reads
// it: AcLightingController, AcObjectMirrorEffects, AcWorldStreamerEnvCells, AcWeatherDomain,
// AcSurfaceResponseDomain, AcWaterDomain -- issue #1139 item 5 moved them out of this table), and
// the four exposed lighting anchors (ac.ExposureEV / ac.SunLux / ac.WorldAmbientScale /
// ac.LightIntensityScale) are Project Settings (UAcBridgeSettings + DefaultGame.ini). What is
// left here is the handful of engine cvars with no project-side home. They are applied once at
// startup (OnPostEngineInit) and again whenever ac.RuntimeLumenCards is switched on, gated on
// Lumen GI being the ACTIVE method. There is no restore path any more: raster is a developer
// diagnostic reached through the ini flip, this table simply does not apply under it, and
// nothing promises how that looks. Each row stays live-tunable afterwards.
namespace
{
	struct FRemasterCVarSetting
	{
		const TCHAR* Name;
		const TCHAR* Value;
	};

	static const FRemasterCVarSetting GRemasterProfile[] = {
		// Lumen short-range AO OFF: its screen-probe bent-normal AO goes blotchy on AC's thin
		// skeletal meshes. SSAO stays on for ground/prop contact depth.
		{ TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO"), TEXT("0") },
		// Surface-cache capture throughput: the engine's 300 card captures/frame is too slow for
		// AC's mesh density (a town streams in hundreds of small card-bearing meshes at once), so
		// the surface cache visibly trails stream-in and freshly streamed geometry sits dark until
		// captured. 1000 was hand-set in every validated spike session and never lived in this
		// table (ADR 0041 s7 item 2) -- a default-on build would have run 300.
		{ TEXT("r.LumenScene.SurfaceCache.CardCapturesPerFrame"), TEXT("1000") },
		// Virtual shadow maps. DoesPlatformSupportVirtualShadowMaps() requires
		// DoesPlatformSupportNanite(), which DefaultEngine.ini satisfies with
		// r.Nanite.ProjectEnabled=1 while r.Nanite=0 keeps mesh rendering on the classic path.
		// Under r.Nanite=0 every caster renders VSM pages through the non-Nanite path;
		// only with runtime Nanite on (r.Nanite=1) does a Nanite-enabled mesh render them through
		// Nanite instead. Nothing here depends on which path a mesh takes.
		{ TEXT("r.Shadow.Virtual.Enable"), TEXT("1") },
	};

	void ApplyRemasterProfile()
	{
		// Only touch the render settings when Lumen GI is the ACTIVE method.
		// r.DynamicGlobalIlluminationMethod is an enum, not a bool: 0 = None (raster),
		// 1 = Lumen, 2 = ScreenSpace. Gate on == 1 so a ScreenSpace-GI session is never
		// mistaken for Lumen. The shipped path sets the GI method at startup from the ini, so
		// there is no live GI-method sink; a raster ini is the developer diagnostic and gets
		// the untuned engine defaults, which is all it is promised.
		const IConsoleVariable* GIMethod =
			IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicGlobalIlluminationMethod"));
		if (!(GIMethod && GIMethod->GetInt() == 1))
		{
			UE_LOG(LogMattekarMeshRepresentation, Warning,
				TEXT("ac.RuntimeLumenCards is on but r.DynamicGlobalIlluminationMethod is %d, not ")
				TEXT("1 (Lumen); the remaster render profile was NOT applied. The shipped ")
				TEXT("DefaultEngine.ini sets Lumen GI; a raster session is a developer diagnostic."),
				GIMethod ? GIMethod->GetInt() : -1);
			return;
		}
		int32 Applied = 0;
		int32 Blocked = 0;
		int32 Missing = 0;
		for (const FRemasterCVarSetting& Setting : GRemasterProfile)
		{
			IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Setting.Name);
			if (Var == nullptr)
			{
				++Missing;
				continue;
			}
			Var->Set(Setting.Value, ECVF_SetByCode);
			// A console, command-line or hotfix value outranks SetByCode and the Set is silently
			// ignored; the flags tell which writer holds the row, so count the rows we actually own.
			if ((Var->GetFlags() & ECVF_SetByMask) == ECVF_SetByCode)
			{
				++Applied;
			}
			else
			{
				++Blocked;
				UE_LOG(LogMattekarMeshRepresentation, Warning,
					TEXT("remaster render profile: %s is held by a higher-priority setter (now %s); ")
					TEXT("the profile value %s was not applied"),
					Setting.Name, *Var->GetString(), Setting.Value);
			}
		}
		UE_LOG(LogMattekarMeshRepresentation, Display,
			TEXT("remaster render profile applied: %d of %d rows applied, %d blocked by a higher-priority setter, %d cvars missing"),
			Applied, static_cast<int32>(UE_ARRAY_COUNT(GRemasterProfile)), Blocked, Missing);
	}

	// Everything the ac.RuntimeLumenCards flag switches, in one place: the surface-cache card texel
	// density AC's world scale needs, the companion ac.RuntimeDistanceFields flag, and the engine-side
	// remaster render settings. Called from the flag's change delegate AND once at startup (the
	// delegate does not fire for a default value, and the flag ships on).
	void ApplyRuntimeLumenCardsState(int32 CardsEnabled);

	// Issue #1181: the shared representation build pool (see GetRepresentationBuildPool).
	FCriticalSection GRepresentationBuildPoolMutex;
	FQueuedThreadPool* GRepresentationBuildPool = nullptr;
	// #7307: see StopRepresentationBuildsForExit.
	std::atomic<bool> GRepresentationBuildsStoppedForExit{false};

	void DestroyRepresentationBuildPool()
	{
		FQueuedThreadPool* Pool = nullptr;
		{
			FScopeLock Lock(&GRepresentationBuildPoolMutex);
			Pool = GRepresentationBuildPool;
			GRepresentationBuildPool = nullptr;
		}
		if (Pool != nullptr)
		{
			Pool->Destroy();
			delete Pool;
		}
	}
}

// Companion to ac.RuntimeDistanceFields for the Lumen surface-cache representation (issue #1009).
// Default ON since the 2026-09-02 raster retirement (ADR 0041 s7 item 3, issue #1139): this flag
// IS the shipped remaster switch. Cards share the embree module with the distance-field builder;
// the flag drives ac.RuntimeDistanceFields too, raises the engine card texel density (see
// CVarRuntimeLumenCardTexelDensityScale) so the runtime cards clear the surface-cache minimum
// resolution -- without that they are generated + registered but never captured, and the meshes
// render black under Lumen -- and applies GRemasterProfile. 0 is a developer diagnostic only: it
// switches the runtime representations off and leaves every lighting cvar alone (their defaults
// ARE the remaster since issue #1139 item 5; there is no raster rig to restore).
static TAutoConsoleVariable<int32> CVarRuntimeLumenCards(
	TEXT("ac.RuntimeLumenCards"),
	1,
	TEXT("Issue #1009 / ADR 0041. 1 = the shipped Lumen remaster (default): runtime Lumen mesh\n")
	TEXT("cards + distance fields for DAT static corpus meshes and the engine-side remaster\n")
	TEXT("render settings. 0 = developer diagnostic only: no runtime cards / distance fields\n")
	TEXT("(the lighting cvars keep their defaults; not a product mode)."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Var)
	{
		ApplyRuntimeLumenCardsState(Var->GetInt());
	}),
	ECVF_Default);

namespace
{
	void ApplyRuntimeLumenCardsState(int32 CardsEnabled)
	{
		// Apply (on enable) / restore (on disable) the card texel density the surface cache needs
		// for AC's world scale.
		if (IConsoleVariable* TexelDensity =
			IConsoleManager::Get().FindConsoleVariable(TEXT("r.LumenScene.SurfaceCache.CardTexelDensityScale")))
		{
			const float NewScale = CardsEnabled != 0
				? CVarRuntimeLumenCardTexelDensityScale.GetValueOnAnyThread()
				: 100.0f; // engine default
			TexelDensity->Set(*FString::SanitizeFloat(NewScale), ECVF_SetByCode);
		}
		// The Lumen remaster needs BOTH runtime representations: cards feed the surface cache, and
		// the distance field feeds software Lumen / the global DF and -- crucially -- the renderer-
		// capability predicate that keeps runtime static meshes from retreating to (absent) cooked
		// geometry. Cards alone would advertise LumenCards but not DistanceFields, and the planner
		// would retreat those meshes -> missing. So this flag also drives ac.RuntimeDistanceFields,
		// making it a complete single switch. (Independent DF-only cost measurement, the original
		// spike use, still sets ac.RuntimeDistanceFields directly with cards off.)
		if (IConsoleVariable* RuntimeDistanceFields =
			IConsoleManager::Get().FindConsoleVariable(TEXT("ac.RuntimeDistanceFields")))
		{
			RuntimeDistanceFields->Set(CardsEnabled != 0 ? TEXT("1") : TEXT("0"), ECVF_SetByCode);
		}
		// The engine-side render settings ride the cards: once at startup, again on a re-enable.
		// Switching the cards off leaves them (and every lighting cvar) alone -- there is no
		// raster rig to restore since issue #1139 item 5.
		if (CardsEnabled != 0)
		{
			ApplyRemasterProfile();
		}
	}
}

// The module applies the shipped state once at startup. The flag's change delegate only fires on
// a SET, never for the default, so a default-on flag would otherwise ship without the card texel
// density or the render settings. PostEngineInit runs after every Default-phase module (the
// ac.* cvars the profile writes live in AcBridge) and after URendererSettings has pushed the ini's
// r.DynamicGlobalIlluminationMethod into its cvar, which ApplyRemasterProfile gates on. If the
// module is (re)loaded after that one-shot event already fired (hot reload, a late manual load),
// apply immediately instead of registering for an event that will never come.
class FMattekarMeshRepresentationModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (GIsRunning)
		{
			ApplyStartupState();
			return;
		}
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(&ApplyStartupState);
	}

	virtual void ShutdownModule() override
	{
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}
		// A running build would hold the pool's shutdown until it finished (#7307).
		MattekarMeshRepresentation::StopRepresentationBuildsForExit();
		DestroyRepresentationBuildPool();
	}

private:
	static void ApplyStartupState()
	{
		ApplyRuntimeLumenCardsState(CVarRuntimeLumenCards.GetValueOnGameThread());
	}

	FDelegateHandle PostEngineInitHandle;
};

IMPLEMENT_MODULE(FMattekarMeshRepresentationModule, MattekarMeshRepresentation);

namespace MattekarMeshRepresentation
{
	bool IsRuntimeDistanceFieldGenerationEnabled()
	{
		return CVarRuntimeDistanceFields.GetValueOnAnyThread() != 0;
	}

	bool IsRuntimeLumenCardGenerationEnabled()
	{
		return CVarRuntimeLumenCards.GetValueOnAnyThread() != 0;
	}

	FQueuedThreadPool& GetRepresentationBuildPool()
	{
		FScopeLock Lock(&GRepresentationBuildPoolMutex);
		if (GRepresentationBuildPool == nullptr)
		{
			// ac.RuntimeMeshRepBuildThreads, default a quarter of the hardware threads, at the
			// lowest thread priority: the builds are pure background work and must never crowd
			// the game, render, or streaming threads -- nor anything else a developer is doing.
			// Each build is single-threaded inside its builders, so this count bounds the cores
			// the whole first-visit backlog can occupy. The stack size covers embree's recursion
			// on the densest EnvCell shells.
			const int32 Requested = CVarRuntimeMeshRepBuildThreads.GetValueOnAnyThread();
			const int32 NumThreads = FMath::Max(1, Requested > 0 ? Requested
				: FPlatformMisc::NumberOfCoresIncludingHyperthreads() / 4);
			GRepresentationBuildPool = FQueuedThreadPool::Allocate();
			GRepresentationBuildPool->Create(NumThreads, 128 * 1024, TPri_Lowest,
				TEXT("MattekarMeshRepresentation"));
			UE_LOG(LogMattekarMeshRepresentation, Log,
				TEXT("meshrep build pool: %d thread(s) at lowest priority (ac.RuntimeMeshRepBuildThreads=%d)"),
				NumThreads, Requested);
		}
		return *GRepresentationBuildPool;
	}

	void StopRepresentationBuildsForExit()
	{
		GRepresentationBuildsStoppedForExit.store(true, std::memory_order_release);
	}

	bool AreRepresentationBuildsStoppedForExit()
	{
		return GRepresentationBuildsStoppedForExit.load(std::memory_order_acquire);
	}

	// GenerateStaticMeshDistanceField is implemented in MkDistanceFieldBuilder.cpp, alongside the
	// vendored embree signed-distance-field builder.
}
