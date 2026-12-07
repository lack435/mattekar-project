#include "AcRuntimeContentRouteProof.h"

#include "AcBridgeLog.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeAnimSequence.h"
#include "AcCharacterPresentationDomain.h"
#include "AcActionBarDomain.h"
#include "AcInventoryDomain.h"
#include "AcPreWorldArt.h"
#include "AcAudioDomain.h"
#include "MattekarCursorSubsystem.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "Animation/Skeleton.h"
#include "Animation/SkeletalMeshActor.h"
#include "Engine/SkeletalMesh.h"
#include "MattekarRenditionSubsystem.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformMisc.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Optional.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace AcRuntimeContentPackageProofPrivate
{
	static bool bProductionRuntimeRouteProof = false;
	static bool bExpectProductionRuntimeRoute = true;
	static bool bProductionRouteExitOnComplete = true;
	static int32 ProductionRouteWaitFrames = 0;
	static bool bSkeletalRouteProof = false;
	static bool bExpectSkeletalRuntimeRoute = true;
	static bool bExpectSkeletalLocalSet = false;
	static bool bSkeletalRouteExitOnComplete = true;
	static int32 SkeletalRouteWaitFrames = 0;
	static bool bEnvCellRouteProof = false;
	static bool bExpectEnvCellRuntimeRoute = true;
	static bool bExpectEnvCellLocalSet = false;
	static bool bEnvCellRouteExitOnComplete = true;
	static int32 EnvCellRouteWaitFrames = 0;
	static uint32 EnvCellProofShape = 0;
	static bool bParticleRouteProof = false;
	static bool bExpectParticleRuntimeRoute = true;
	static bool bExpectParticleLocalSet = false;
	static bool bParticleRouteExitOnComplete = true;
	static int32 ParticleRouteWaitFrames = 0;
	static uint32 ParticleProofGfx = 0;
	static bool bSoundRouteProof = false;
	static bool bExpectSoundRuntimeRoute = true;
	static bool bExpectSoundLocalSet = false;
	static bool bSoundRouteExitOnComplete = true;
	static int32 SoundRouteWaitFrames = 0;
	static uint32 SoundProofWaveDid = 0x0A000002;
	static bool bSpellIconRouteProof = false;
	static bool bExpectSpellIconRuntimeRoute = true;
	static bool bExpectSpellIconLocalSet = false;
	static bool bSpellIconRouteExitOnComplete = true;
	static int32 SpellIconRouteWaitFrames = 0;
	static uint32 SpellIconProofDid = 0;
	static bool bItemIconRouteProof = false;
	static bool bExpectItemIconRuntimeRoute = true;
	static bool bExpectItemIconLocalSet = false;
	static bool bItemIconRouteExitOnComplete = true;
	static int32 ItemIconRouteWaitFrames = 0;
	static uint32 ItemIconProofDid = 0;
	static bool bPreWorldArtRouteProof = false;
	static bool bExpectPreWorldArtRuntimeRoute = true;
	static bool bExpectPreWorldArtLocalSet = false;
	static bool bPreWorldArtRouteExitOnComplete = true;
	static int32 PreWorldArtRouteWaitFrames = 0;
	static uint32 PreWorldArtProofDid = 0;
	static bool bCursorRouteProof = false;
	static bool bExpectCursorRuntimeRoute = true;
	static bool bExpectCursorLocalSet = false;
	static bool bCursorRouteExitOnComplete = true;
	static int32 CursorRouteWaitFrames = 0;

	static TOptional<bool> TickEnvCellRoute()
	{
		if (bEnvCellRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UAcBridgeSubsystem* Bridge = World
				? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
			if (Assets == nullptr)
			{
				if (++EnvCellRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_ENVCELL_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bEnvCellRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bEnvCellRouteProof = false;
				return false;
			}
			bool bPending = false;
			UStaticMesh* Mesh = Assets->ResolveEnvCellMesh(EnvCellProofShape, &bPending);
			const bool bReady = Assets->IsEnvCellRuntimeReady();
			const bool bFailed = Assets->IsEnvCellRuntimeShapeFailed(EnvCellProofShape);
			const bool bLocalSet = Assets->IsEnvCellRuntimeProvenanceLocalSet();
			// Runtime: wait for the worker build. Budget: wait until the typed failure lands.
			if (bExpectEnvCellRuntimeRoute)
			{
				if ((bPending || Mesh == nullptr) && ++EnvCellRouteWaitFrames < 600) { return true; }
			}
			else if (!bFailed && ++EnvCellRouteWaitFrames < 600)
			{
				return true;
			}
			bool bPassed;
			if (bExpectEnvCellRuntimeRoute)
			{
				// The runtime shape mesh is constructed from the ACSM corpus (keyed by shapeKey)
				// in a game target -- the geometry win with no cook. When an installed set is
				// expected (Milestone C), the corpus must have been admitted by an accepted Local
				// set rather than a command-line override or project-content fallback.
				bPassed = Mesh != nullptr && !bPending && bReady && !bFailed &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectEnvCellLocalSet || bLocalSet);
			}
			else
			{
				// The one-byte budget forces the typed cooked fallback: no runtime mesh, the shape is
				// marked failed, and no cooked envcell asset exists in the base-only package. The
				// Local-set provenance signal is orthogonal to the budget retreat and still holds.
				bPassed = Mesh == nullptr && bReady && bFailed && RuntimeContentHasEditorData == 0 &&
					(!bExpectEnvCellLocalSet || bLocalSet);
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_ENVCELL_ROUTE_PACKAGE %s expected_runtime=%d shape=0x%08X ")
				TEXT("mesh=%d ready=%d failed=%d local_set=%d pending=%d is_editor=%d ")
				TEXT("is_commandlet=%d has_editor_data=%d"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"), bExpectEnvCellRuntimeRoute ? 1 : 0,
				EnvCellProofShape, Mesh != nullptr ? 1 : 0, bReady ? 1 : 0, bFailed ? 1 : 0,
				bLocalSet ? 1 : 0, bPending ? 1 : 0, GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0,
				RuntimeContentHasEditorData);
			if (bEnvCellRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bEnvCellRouteProof = false;
			return false;
		}
		return {};
	}

	static TOptional<bool> TickParticleRoute()
	{
		if (bParticleRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UAcBridgeSubsystem* Bridge = World
				? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
			if (Assets == nullptr)
			{
				if (++ParticleRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_PARTICLE_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bParticleRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bParticleRouteProof = false;
				return false;
			}
			bool bMeshRuntime = false, bMidBuilt = false, bTexRuntime = false, bPending = false;
			Assets->ResolveRuntimeParticleForProof(
				ParticleProofGfx, bMeshRuntime, bMidBuilt, bTexRuntime, bPending);
			const bool bReady = Assets->IsParticleRuntimeReady();
			const bool bFailed = Assets->IsParticleRuntimeGfxFailed(ParticleProofGfx);
			const bool bLocalSet = Assets->IsParticleRuntimeProvenanceLocalSet();
			// Runtime: wait for the worker build. Budget: wait until the typed failure lands.
			if (bExpectParticleRuntimeRoute)
			{
				if ((bPending || !bMeshRuntime) && ++ParticleRouteWaitFrames < 600) { return true; }
			}
			else if (!bFailed && ++ParticleRouteWaitFrames < 600)
			{
				return true;
			}
			bool bPassed;
			if (bExpectParticleRuntimeRoute)
			{
				// The runtime particle mesh is built from the ACSM corpus (keyed by GfxId) and the
				// M_AcParticle MID is textured from the runtime primary section texture -- the geometry
				// AND texture win with no cook, in a game target. When an installed set is expected
				// (Milestone C), the corpus must have been admitted by an accepted Local set.
				bPassed = bMeshRuntime && bMidBuilt && bTexRuntime && bReady && !bFailed && !bPending &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectParticleLocalSet || bLocalSet);
			}
			else
			{
				// The one-byte budget forces a typed runtime failure, which is terminal: no runtime
				// mesh, the gfx is marked failed, and there is no imported particle mesh to fall back to.
				bPassed = !bMeshRuntime && bReady && bFailed && RuntimeContentHasEditorData == 0 &&
					(!bExpectParticleLocalSet || bLocalSet);
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_PARTICLE_ROUTE_PACKAGE %s expected_runtime=%d gfx=0x%08X ")
				TEXT("mesh_runtime=%d mid=%d tex_runtime=%d ready=%d failed=%d local_set=%d ")
				TEXT("pending=%d is_editor=%d is_commandlet=%d has_editor_data=%d"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"), bExpectParticleRuntimeRoute ? 1 : 0,
				ParticleProofGfx, bMeshRuntime ? 1 : 0, bMidBuilt ? 1 : 0, bTexRuntime ? 1 : 0,
				bReady ? 1 : 0, bFailed ? 1 : 0, bLocalSet ? 1 : 0, bPending ? 1 : 0,
				GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0, RuntimeContentHasEditorData);
			if (bParticleRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bParticleRouteProof = false;
			return false;
		}
		return {};
	}

	static TOptional<bool> TickSpellIconRoute()
	{
		if (bSpellIconRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UAcBridgeSubsystem* Bridge = World
				? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
			if (Assets == nullptr)
			{
				if (++SpellIconRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_SPELL_ICON_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bSpellIconRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bSpellIconRouteProof = false;
				return false;
			}
			bool bRuntime = false, bPending = false, bBudgetFailure = false;
			UTexture2D* RuntimeTexture = nullptr;
			Assets->ResolveRuntimeSpellIconForProof(
				SpellIconProofDid, bRuntime, bPending, bBudgetFailure, RuntimeTexture);
			const bool bReady = Assets->IsSpellIconRuntimeReady();
			const bool bFailed = Assets->IsSpellIconRuntimeFailed(SpellIconProofDid);
			const bool bLocalSet = Assets->IsSpellIconRuntimeProvenanceLocalSet();
			// Runtime: wait for the worker build. Budget: wait until the typed failure lands.
			if (bExpectSpellIconRuntimeRoute)
			{
				if ((bPending || !bRuntime) && ++SpellIconRouteWaitFrames < 600) { return true; }
			}
			else if (!bFailed && ++SpellIconRouteWaitFrames < 600)
			{
				return true;
			}
			// Exercise the real production consumer: UAcActionBarDomain::ResolveSpellIcon must hand back
			// the exact resident runtime texture (its runtime prefix), proving the ActionBar path -- not
			// just the AssetLibrary resolver -- reaches the runtime icon.
			bool bLiveActionBar = false;
			if (bRuntime && RuntimeTexture != nullptr)
			{
				if (UAcActionBarDomain* ActionBar = Bridge->GetDomain<UAcActionBarDomain>())
				{
					bLiveActionBar = ActionBar->ResolveSpellIcon(SpellIconProofDid) == RuntimeTexture;
				}
			}
			bool bPassed;
			if (bExpectSpellIconRuntimeRoute)
			{
				// The UI icon texture is built from the ACTX corpus (keyed by icon DID) through the new
				// standalone by-key texture route, pinned, and handed back by the real ActionBar resolver
				// -- with no cook, in a game target. When an installed set is expected (Milestone C), the
				// corpus must have been admitted by an accepted Local set.
				bPassed = bRuntime && bReady && !bFailed && !bPending && bLiveActionBar &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectSpellIconLocalSet || bLocalSet);
			}
			else
			{
				// The one-byte budget forces the typed cooked fallback: no runtime texture and the icon
				// is marked failed SPECIFICALLY by budget pressure (not a missing record or construction
				// error). In the base-only package the cooked soft path is absent too.
				bPassed = !bRuntime && bReady && bFailed && bBudgetFailure &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectSpellIconLocalSet || bLocalSet);
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_SPELL_ICON_ROUTE_PACKAGE %s expected_runtime=%d icon=0x%08X ")
				TEXT("tex_runtime=%d live_actionbar=%d ready=%d failed=%d budget_failure=%d ")
				TEXT("local_set=%d pending=%d is_editor=%d is_commandlet=%d has_editor_data=%d"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"), bExpectSpellIconRuntimeRoute ? 1 : 0,
				SpellIconProofDid, bRuntime ? 1 : 0, bLiveActionBar ? 1 : 0, bReady ? 1 : 0,
				bFailed ? 1 : 0, bBudgetFailure ? 1 : 0, bLocalSet ? 1 : 0, bPending ? 1 : 0,
				GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0, RuntimeContentHasEditorData);
			if (bSpellIconRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bSpellIconRouteProof = false;
			return false;
		}
		return {};
	}

	static TOptional<bool> TickItemIconRoute()
	{
		if (bItemIconRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UAcBridgeSubsystem* Bridge = World
				? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
			if (Assets == nullptr)
			{
				if (++ItemIconRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_ITEM_ICON_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bItemIconRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bItemIconRouteProof = false;
				return false;
			}
			bool bRuntime = false, bPending = false, bBudgetFailure = false;
			UTexture2D* RuntimeTexture = nullptr;
			Assets->ResolveRuntimeItemIconForProof(
				ItemIconProofDid, bRuntime, bPending, bBudgetFailure, RuntimeTexture);
			const bool bReady = Assets->IsItemIconRuntimeReady();
			const bool bFailed = Assets->IsItemIconRuntimeFailed(ItemIconProofDid);
			const bool bLocalSet = Assets->IsItemIconRuntimeProvenanceLocalSet();
			if (bExpectItemIconRuntimeRoute)
			{
				if ((bPending || !bRuntime) && ++ItemIconRouteWaitFrames < 600) { return true; }
			}
			else if (!bFailed && ++ItemIconRouteWaitFrames < 600)
			{
				return true;
			}
			// Exercise the real production consumer: UAcInventoryDomain::ResolveItemIcon must hand back
			// the exact resident runtime texture (its runtime prefix).
			bool bLiveConsumer = false;
			if (bRuntime && RuntimeTexture != nullptr)
			{
				if (UAcInventoryDomain* Inventory = Bridge->GetDomain<UAcInventoryDomain>())
				{
					bLiveConsumer = Inventory->ResolveItemIcon(ItemIconProofDid, false) == RuntimeTexture;
				}
			}
			bool bPassed;
			if (bExpectItemIconRuntimeRoute)
			{
				bPassed = bRuntime && bReady && !bFailed && !bPending && bLiveConsumer &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectItemIconLocalSet || bLocalSet);
			}
			else
			{
				bPassed = !bRuntime && bReady && bFailed && bBudgetFailure &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectItemIconLocalSet || bLocalSet);
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_ITEM_ICON_ROUTE_PACKAGE %s expected_runtime=%d icon=0x%08X ")
				TEXT("tex_runtime=%d live_consumer=%d ready=%d failed=%d budget_failure=%d ")
				TEXT("local_set=%d pending=%d is_editor=%d is_commandlet=%d has_editor_data=%d"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"), bExpectItemIconRuntimeRoute ? 1 : 0,
				ItemIconProofDid, bRuntime ? 1 : 0, bLiveConsumer ? 1 : 0, bReady ? 1 : 0,
				bFailed ? 1 : 0, bBudgetFailure ? 1 : 0, bLocalSet ? 1 : 0, bPending ? 1 : 0,
				GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0, RuntimeContentHasEditorData);
			if (bItemIconRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bItemIconRouteProof = false;
			return false;
		}
		return {};
	}

	static TOptional<bool> TickPreWorldArtRoute()
	{
		if (bPreWorldArtRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
			UAcPreWorldArtSubsystem* PreWorld = GameInstance
				? GameInstance->GetSubsystem<UAcPreWorldArtSubsystem>() : nullptr;
			if (PreWorld == nullptr)
			{
				if (++PreWorldArtRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_PREWORLD_ART_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bPreWorldArtRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bPreWorldArtRouteProof = false;
				return false;
			}
			// Synthesize a pre-world asset whose legacy path names the corpus DID. Its dummy pointer
			// hash never matches the rendition catalog, so BuildTexturePlan falls back to that legacy
			// path -- exercising the exact DID-from-path parse the runtime prefix uses, without needing
			// the pre-world manifest staged.
			FAcPreWorldArtAsset Asset;
			Asset.PointerHash = FString::ChrN(64, TEXT('0'));
			Asset.LegacyPath = FSoftObjectPath(FString::Printf(
				TEXT("/Game/AcAssets/UI/PreWorld/%08X.%08X"), PreWorldArtProofDid, PreWorldArtProofDid));
			bool bRuntime = false, bPending = false, bBudgetFailure = false;
			UTexture2D* RuntimeTexture = nullptr;
			PreWorld->ResolveRuntimePreWorldForProof(
				Asset, bRuntime, bPending, bBudgetFailure, RuntimeTexture);
			const bool bReady = PreWorld->IsRuntimeArtReady();
			const bool bLocalSet = PreWorld->IsRuntimeArtProvenanceLocalSet();
			if (bExpectPreWorldArtRuntimeRoute)
			{
				// Wait for the worker build AND for any in-flight rendition transition to settle:
				// ResolveTexture defers runtime adoption during a transition (re-adopting on
				// ArtChanged once it commits), so a live_consumer check taken before the initial boot
				// transition commits is premature -- the corpus texture can build a frame or two ahead
				// of that commit, which raced the proof to a false live_consumer=0.
				if ((bPending || !bRuntime || PreWorld->IsRenditionTransitionActive()) &&
					++PreWorldArtRouteWaitFrames < 600)
				{
					return true;
				}
			}
			else if (!bBudgetFailure && ++PreWorldArtRouteWaitFrames < 600)
			{
				return true;
			}
			// Exercise the real consumer: UAcPreWorldArtSubsystem::ResolveTexture must hand back the
			// exact resident runtime texture through its runtime prefix.
			bool bLiveConsumer = false;
			if (bRuntime && RuntimeTexture != nullptr)
			{
				bLiveConsumer = PreWorld->ResolveTexture(Asset) == RuntimeTexture;
			}
			bool bPassed;
			if (bExpectPreWorldArtRuntimeRoute)
			{
				bPassed = bRuntime && bReady && !bPending && bLiveConsumer &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectPreWorldArtLocalSet || bLocalSet);
			}
			else
			{
				bPassed = !bRuntime && bReady && bBudgetFailure &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectPreWorldArtLocalSet || bLocalSet);
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_PREWORLD_ART_ROUTE_PACKAGE %s expected_runtime=%d did=0x%08X ")
				TEXT("tex_runtime=%d live_consumer=%d ready=%d budget_failure=%d local_set=%d ")
				TEXT("pending=%d is_editor=%d is_commandlet=%d has_editor_data=%d"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"), bExpectPreWorldArtRuntimeRoute ? 1 : 0,
				PreWorldArtProofDid, bRuntime ? 1 : 0, bLiveConsumer ? 1 : 0, bReady ? 1 : 0,
				bBudgetFailure ? 1 : 0, bLocalSet ? 1 : 0, bPending ? 1 : 0, GIsEditor ? 1 : 0,
				IsRunningCommandlet() ? 1 : 0, RuntimeContentHasEditorData);
			if (bPreWorldArtRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bPreWorldArtRouteProof = false;
			return false;
		}
		return {};
	}

	static TOptional<bool> TickCursorRoute()
	{
		if (bCursorRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
			UMattekarCursorSubsystem* Cursor = GameInstance
				? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr;
			if (Cursor == nullptr)
			{
				if (++CursorRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_CURSOR_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bCursorRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bCursorRouteProof = false;
				return false;
			}
			// The subsystem mounts its corpus at Initialize (no worker build), so the runtime arm only
			// waits for the game instance/subsystem to come up. Representative variant: the authored
			// default arrow (the fallback mapping), always present at 96 DPI / 100% scale.
			const bool bReady = Cursor->IsRuntimeCursorsReady();
			const bool bLocalSet = Cursor->IsRuntimeCursorProvenanceLocalSet();
			if (bExpectCursorRuntimeRoute && !bReady && ++CursorRouteWaitFrames < 600) { return true; }
			FMattekarCursorResourceKey Key;
			Key.SourceDid = 0x06004D68u;
			Key.Role = AC_CURSOR_ROLE_ARROW;
			Key.Mode = AC_CURSOR_MODE_DEFAULT;
			Key.Dpi = 96;
			Key.ScalePercent = 100;
			bool bRuntime = false, bPixelsValid = false, bHandle = false;
			Cursor->ResolveRuntimeCursorForProof(Key, bRuntime, bPixelsValid, bHandle);
			bool bPassed;
			if (bExpectCursorRuntimeRoute)
			{
				// Runtime arm: pixels sourced from the ACTX corpus, dimensionally valid, no editor data.
				bPassed = bRuntime && bReady && bPixelsValid &&
					RuntimeContentHasEditorData == 0 &&
					(!bExpectCursorLocalSet || bLocalSet);
			}
			else
			{
				// Cooked arm: the runtime path stays disengaged (no corpus mounted) and the retained
				// cooked path produces valid pixels. has_editor_data==0 confirms a base-only game target.
				bPassed = !bRuntime && !bReady && bPixelsValid && RuntimeContentHasEditorData == 0;
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_CURSOR_ROUTE_PACKAGE %s expected_runtime=%d ")
				TEXT("runtime=%d pixels_valid=%d handle=%d ready=%d local_set=%d ")
				TEXT("is_editor=%d is_commandlet=%d has_editor_data=%d"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"), bExpectCursorRuntimeRoute ? 1 : 0,
				bRuntime ? 1 : 0, bPixelsValid ? 1 : 0, bHandle ? 1 : 0, bReady ? 1 : 0,
				bLocalSet ? 1 : 0, GIsEditor ? 1 : 0,
				IsRunningCommandlet() ? 1 : 0, RuntimeContentHasEditorData);
			if (bCursorRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bCursorRouteProof = false;
			return false;
		}
		return {};
	}

	static TOptional<bool> TickSkeletalRoute()
	{
		if (bSkeletalRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UAcBridgeSubsystem* Bridge = World
				? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcCharacterPresentationDomain* Characters = Bridge
				? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
			UAcRuntimeSkeletalCacheDomain* Cache = Bridge
				? Bridge->GetDomain<UAcRuntimeSkeletalCacheDomain>() : nullptr;
			if (Characters == nullptr || Cache == nullptr)
			{
				if (++SkeletalRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_SKELETAL_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bSkeletalRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bSkeletalRouteProof = false;
				return false;
			}
			constexpr uint32 ProofSetupId = 0x02000001;
			// The normalized idle-alias key (reserved 0xFFFF0003; matches RuntimeSkeletalMotionKey /
			// datpipe RuntimeSkeletalCorpusIdleKey) -- the motion ApplyRuntimeSkeletalRigForProof applies
			// for anim_state 0, so the proof's resolved mesh matches the applied one.
			constexpr uint32 ProofMotionKey = 0xFFFF0003;
			bool bPending = false;
			FMattekarRenditionAssetResolution Resolution;
			USkeletalMesh* Mesh = Characters->ResolveRuntimeSkeletalMesh(
				ProofSetupId, ProofMotionKey, &bPending, &Resolution);
			// Give the worker build (runtime) or the plan settling time before the verdict.
			if ((bPending || (bExpectSkeletalRuntimeRoute && Mesh == nullptr)) &&
				++SkeletalRouteWaitFrames < 600)
			{
				return true;
			}
			const bool bRuntimeSelected = Resolution.PlannedRepresentation ==
				EMattekarRepresentationKind::RuntimeArchive;
			const int32 ExpectedReason = static_cast<int32>(bExpectSkeletalRuntimeRoute
				? EMattekarRepresentationFallbackReason::Selected
				: EMattekarRepresentationFallbackReason::RuntimeBudgetPressure);
			UAcRuntimeAnimSequence* Sequence =
				Cache->FindBoundSkeletalSequence(ProofSetupId, ProofMotionKey);
			USkeleton* Skeleton = Mesh != nullptr ? Mesh->GetSkeleton() : nullptr;
			const float PlayLength = Sequence != nullptr ? Sequence->GetPlayLength() : 0.0f;
			// Drive the real live-presentation entry point (ApplyCommittedCharacterRig) against a
			// throwaway actor so the proof exercises the PRODUCTION caller, not just the resolver.
			bool bLiveRigApplied = false;
			bool bLiveMeshMatches = false;
			if (bExpectSkeletalRuntimeRoute && Mesh != nullptr)
			{
				if (ASkeletalMeshActor* ProofActor =
					World->SpawnActor<ASkeletalMeshActor>())
				{
					USkeletalMesh* AppliedMesh = nullptr;
					bLiveRigApplied = Characters->ApplyRuntimeSkeletalRigForProof(
						*ProofActor, AppliedMesh);
					bLiveMeshMatches = AppliedMesh == Mesh;
					ProofActor->Destroy();
				}
			}
			// Milestone C: when asserted, the route must be bound to an accepted Local set
			// (installed-set provenance) rather than the self-contained command-line archive.
			const bool bLocalSetProvenance = Characters->IsRuntimeSkeletalProvenanceLocalSet();
			bool bPassed;
			if (bExpectSkeletalRuntimeRoute)
			{
				// The runtime route must build a real USkeletalMesh with a bound USkeleton and a
				// non-identity UAnimSequence (positive play length) in a game target -- the exact
				// extraction path the editor cannot verify -- with a complete plan identity, and
				// the live presentation entry point must apply that exact mesh as the runtime rig.
				bPassed = Mesh != nullptr && !bPending && bRuntimeSelected &&
					static_cast<int32>(Resolution.RepresentationReason) == ExpectedReason &&
					Sequence != nullptr && Skeleton != nullptr && PlayLength > 0.0f &&
					bLiveRigApplied && bLiveMeshMatches &&
					(!bExpectSkeletalLocalSet || bLocalSetProvenance) &&
					!Resolution.AttemptedRuntimeRouteId.IsEmpty() &&
					!Resolution.RepresentationRouteId.IsEmpty() &&
					!Resolution.RepresentationPlanHash.IsEmpty() &&
					RuntimeContentHasEditorData == 0;
			}
			else
			{
				// The one-byte budget forces the typed runtime-budget fallback; the runtime route
				// is not selected and no runtime mesh is pinned. The archive is still bound to the
				// installed set when that provenance is expected.
				bPassed = Mesh == nullptr && !bRuntimeSelected &&
					static_cast<int32>(Resolution.RepresentationReason) == ExpectedReason &&
					(!bExpectSkeletalLocalSet || bLocalSetProvenance) &&
					RuntimeContentHasEditorData == 0;
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_SKELETAL_ROUTE_PACKAGE %s expected_runtime=%d runtime=%d ")
				TEXT("mesh=%d skeleton=%d sequence=%d play_length=%.3f live_rig=%d live_mesh=%d ")
				TEXT("local_set=%d pending=%d reason=%d is_editor=%d is_commandlet=%d has_editor_data=%d ")
				TEXT("attempted=%s route=%s plan=%s"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"),
				bExpectSkeletalRuntimeRoute ? 1 : 0, bRuntimeSelected ? 1 : 0,
				Mesh != nullptr ? 1 : 0, Skeleton != nullptr ? 1 : 0, Sequence != nullptr ? 1 : 0,
				PlayLength, bLiveRigApplied ? 1 : 0, bLiveMeshMatches ? 1 : 0,
				bLocalSetProvenance ? 1 : 0,
				bPending ? 1 : 0, static_cast<int32>(Resolution.RepresentationReason),
				GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0, RuntimeContentHasEditorData,
				*Resolution.AttemptedRuntimeRouteId, *Resolution.RepresentationRouteId,
				*Resolution.RepresentationPlanHash);
			if (!bPassed)
			{
				const FAcRuntimeContentCacheStats CacheStats = Cache->GetStats();
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_SKELETAL_ROUTE_PACKAGE FAIL reason=route-verdict ")
					TEXT("queued=%d active=%d prepared=%d resident=%d commits=%llu failures=%llu ")
					TEXT("rejections=%llu request_errors=%llu last_error=%s"),
					CacheStats.QueuedCount, CacheStats.ActiveTasks, CacheStats.PreparedCount,
					CacheStats.ResidentCount,
					static_cast<unsigned long long>(CacheStats.CommitCount),
					static_cast<unsigned long long>(CacheStats.LoadFailures),
					static_cast<unsigned long long>(CacheStats.Rejections),
					static_cast<unsigned long long>(CacheStats.RequestErrors),
					*Cache->GetLastError());
			}
			if (bSkeletalRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bSkeletalRouteProof = false;
			return false;
		}
		return {};
	}

	static TOptional<bool> TickSoundRoute()
	{
		if (bSoundRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UAcBridgeSubsystem* Bridge = World
				? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcAudioDomain* Audio = Bridge
				? Bridge->GetDomain<UAcAudioDomain>() : nullptr;
			UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
			UMattekarRenditionSubsystem* Rendition = GameInstance
				? GameInstance->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
			if (Audio == nullptr || Rendition == nullptr)
			{
				if (++SoundRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_SOUND_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bSoundRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bSoundRouteProof = false;
				return false;
			}
			// Let any boot rendition transition settle: the live ResolveSound path is gated behind an
			// active transition (it serves only already-resident waves during a cut), so a runtime
			// build cannot land while one is in flight.
			if (Rendition->IsTransitionActive() && ++SoundRouteWaitFrames < 600)
			{
				return true;
			}
			FMattekarRenditionAssetResolution Resolution;
			bool bRuntimeBuilt = false;
			bool bLiveRuntime = false;
			bool bLiveMissing = false;
			Audio->ResolveRuntimeSoundForProof(
				SoundProofWaveDid, Resolution, bRuntimeBuilt, bLiveRuntime, bLiveMissing);
			const bool bRuntimeSelected = Resolution.PlannedRepresentation ==
				EMattekarRepresentationKind::RuntimeArchive;
			// Milestone C: an accepted Local set that lists the sound corpus binds the route's
			// exact-artifact identity; -MattekarSoundRouteExpectLocalSet asserts that installed-set
			// provenance. The command-line/override gate leaves it clear.
			const bool bLocalSet = Audio->IsRuntimeSoundProvenanceLocalSet();
			const int32 ExpectedReason = static_cast<int32>(bExpectSoundRuntimeRoute
				? EMattekarRepresentationFallbackReason::Selected
				: EMattekarRepresentationFallbackReason::RuntimeBudgetPressure);
			bool bPassed;
			if (bExpectSoundRuntimeRoute)
			{
				// The runtime route must build a UAcRuntimeSoundWave through the rendition resolver
				// with a complete plan identity, and the live ResolveSound path must return that
				// exact runtime wave class -- in a game target (has_editor_data=0).
				bPassed = bRuntimeBuilt && bRuntimeSelected && bLiveRuntime && !bLiveMissing &&
					static_cast<int32>(Resolution.RepresentationReason) == ExpectedReason &&
					!Resolution.AttemptedRuntimeRouteId.IsEmpty() &&
					!Resolution.RepresentationRouteId.IsEmpty() &&
					!Resolution.RepresentationPlanHash.IsEmpty() &&
					(!bExpectSoundLocalSet || bLocalSet) &&
					RuntimeContentHasEditorData == 0;
			}
			else
			{
				// The one-byte budget forces the typed runtime-budget fallback: no runtime wave is
				// built, the runtime route is not selected, and the LIVE ResolveSound path terminates
				// missing without a cooked Classic fallback.
				bPassed = !bRuntimeBuilt && !bRuntimeSelected && !bLiveRuntime && bLiveMissing &&
					static_cast<int32>(Resolution.RepresentationReason) == ExpectedReason &&
					(!bExpectSoundLocalSet || bLocalSet) &&
					RuntimeContentHasEditorData == 0;
			}
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_SOUND_ROUTE_PACKAGE %s expected_runtime=%d runtime=%d ")
				TEXT("built=%d live_runtime=%d live_missing=%d local_set=%d transition=%d wave=0x%08X ")
				TEXT("reason=%d is_editor=%d is_commandlet=%d has_editor_data=%d attempted=%s ")
				TEXT("route=%s plan=%s"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"),
				bExpectSoundRuntimeRoute ? 1 : 0, bRuntimeSelected ? 1 : 0,
				bRuntimeBuilt ? 1 : 0, bLiveRuntime ? 1 : 0, bLiveMissing ? 1 : 0,
				bLocalSet ? 1 : 0,
				Rendition->IsTransitionActive() ? 1 : 0, SoundProofWaveDid,
				static_cast<int32>(Resolution.RepresentationReason),
				GIsEditor ? 1 : 0, IsRunningCommandlet() ? 1 : 0, RuntimeContentHasEditorData,
				*Resolution.AttemptedRuntimeRouteId, *Resolution.RepresentationRouteId,
				*Resolution.RepresentationPlanHash);
			if (bSoundRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bSoundRouteProof = false;
			return false;
		}
		return {};
	}

	static TOptional<bool> TickProductionRuntimeRoute()
	{
		if (bProductionRuntimeRouteProof)
		{
			UWorld* World = GEngine != nullptr && GEngine->GameViewport != nullptr
				? GEngine->GameViewport->GetWorld() : nullptr;
			UAcBridgeSubsystem* Bridge = World
				? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
			UMattekarRenditionSubsystem* Rendition = World && World->GetGameInstance()
				? World->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
			if (!Assets || !Rendition)
			{
				if (++ProductionRouteWaitFrames < 600) { return true; }
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_ROUTE_PACKAGE FAIL reason=owners-unavailable"));
				if (bProductionRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
				bProductionRuntimeRouteProof = false;
				return false;
			}
			// The proof is not the world streamer. Keep its synthetic consumer independent so
			// bridge-loss cleanup cannot erase the request between construction and owner commit.
			Assets->SetSetupMeshProofResidency(0x02000001, true);
			bool bPending = false;
			FString CandidateIdentity;
			FMattekarRenditionAssetResolution Resolution;
			UStaticMesh* Mesh = Assets->ResolveStreamedMesh(
				0x02000001, &bPending, &CandidateIdentity, &Resolution);
			if ((bPending || Mesh == nullptr) && ++ProductionRouteWaitFrames < 600)
			{
				return true;
			}
			// The verdict below uses the target-specific resolution. The global snapshot
			// remains useful only for broader discovery diagnostics when that verdict fails.
			const FMattekarRenditionStatusSnapshot Status = Rendition->GetStatusSnapshot();
			const bool bRuntimeSelected = CandidateIdentity.Contains(TEXT("|runtime:"));
			const int32 ExpectedReason = static_cast<int32>(
				bExpectProductionRuntimeRoute
					? EMattekarRepresentationFallbackReason::Selected
					: EMattekarRepresentationFallbackReason::RuntimeBudgetPressure);
			const bool bPassed = Mesh != nullptr && !bPending &&
				bRuntimeSelected == bExpectProductionRuntimeRoute &&
				static_cast<int32>(Resolution.RepresentationReason) == ExpectedReason &&
				!Resolution.AttemptedRuntimeRouteId.IsEmpty() &&
				!Resolution.RepresentationPlanHash.IsEmpty() &&
				!Resolution.RepresentationRouteId.IsEmpty();
			UE_LOG(LogAcRuntimeContent, Display,
				TEXT("MATTEKAR_RUNTIME_ROUTE_PACKAGE %s expected_runtime=%d runtime=%d ")
				TEXT("mesh=%d pending=%d reason=%d attempted=%s route=%s plan=%s candidate=%s"),
				bPassed ? TEXT("PASS") : TEXT("FAIL"),
				bExpectProductionRuntimeRoute ? 1 : 0, bRuntimeSelected ? 1 : 0,
				Mesh ? 1 : 0, bPending ? 1 : 0,
				static_cast<int32>(Resolution.RepresentationReason),
				*Resolution.AttemptedRuntimeRouteId,
				*Resolution.RepresentationRouteId, *Resolution.RepresentationPlanHash,
				*CandidateIdentity);
			if (!bPassed)
			{
				UAcRuntimeContentCacheDomain* Cache =
					Bridge->GetDomain<UAcRuntimeContentCacheDomain>();
				const FAcRuntimeContentCacheStats CacheStats = Cache
					? Cache->GetStats() : FAcRuntimeContentCacheStats();
				UStaticMesh* CacheMesh = Cache
					? Cache->FindBoundStaticMesh(0x02000001) : nullptr;
				UE_LOG(LogAcRuntimeContent, Error,
					TEXT("MATTEKAR_RUNTIME_ROUTE_PACKAGE FAIL reason=route-verdict discovery=%s ")
					TEXT("state=%d token=%lld attempt=%d terminals=%d/%d stale=%d cache=%d cache_mesh=%d ")
					TEXT("queued=%d active=%d prepared=%d resident=%d commits=%llu ")
					TEXT("failures=%llu rejections=%llu request_errors=%llu last_error=%s"),
					*Status.FailureReason, static_cast<int32>(Status.State),
					static_cast<long long>(Status.TransactionToken), Status.AttemptIndex,
					Status.TerminalCallbacks, Status.ParticipantCount, Status.StaleCallbacks,
					Cache ? 1 : 0, CacheMesh ? 1 : 0,
					CacheStats.QueuedCount, CacheStats.ActiveTasks,
					CacheStats.PreparedCount, CacheStats.ResidentCount,
					static_cast<unsigned long long>(CacheStats.CommitCount),
					static_cast<unsigned long long>(CacheStats.LoadFailures),
					static_cast<unsigned long long>(CacheStats.Rejections),
					static_cast<unsigned long long>(CacheStats.RequestErrors),
					Cache ? *Cache->GetLastError() : TEXT("cache-unavailable"));
				for (const FMattekarRenditionPackStatus& Pack : Status.Packs)
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("MATTEKAR_RUNTIME_ROUTE_PACKAGE PACK role=%u state=%u failure=%s root=%s"),
						static_cast<uint8>(Pack.Role), static_cast<uint8>(Pack.State),
						*Pack.FailureReason, *Pack.Root);
				}
			}
			Assets->SetSetupMeshProofResidency(0x02000001, false);
			if (bProductionRouteExitOnComplete) { FPlatformMisc::RequestExit(false); }
			bProductionRuntimeRouteProof = false;
			return false;
		}
		return {};
	}

	TOptional<bool> TickRouteProofs()
	{
		if (const TOptional<bool> RouteResult = TickEnvCellRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickParticleRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickSpellIconRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickItemIconRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickPreWorldArtRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickCursorRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickSkeletalRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickSoundRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		if (const TOptional<bool> RouteResult = TickProductionRuntimeRoute(); RouteResult.IsSet())
		{
			return RouteResult.GetValue();
		}
		return {};
	}

	static FAutoConsoleCommand RuntimeRouteProofCommand(
		TEXT("ac.RuntimeRouteProof"),
		TEXT("Run the ADR 0033 P1 production route proof; pass 'cooked' to expect fallback."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (bProductionRuntimeRouteProof) { return; }
			bProductionRuntimeRouteProof = true;
			bProductionRouteExitOnComplete = false;
			bExpectProductionRuntimeRoute = Args.IsEmpty() ||
				!Args[0].Equals(TEXT("cooked"), ESearchCase::IgnoreCase);
			ProductionRouteWaitFrames = 0;
			RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		}));

	static FAutoConsoleCommand SkeletalRouteProofCommand(
		TEXT("ac.RuntimeSkeletalRouteProof"),
		TEXT("Run the ADR 0033 P3 runtime-skeletal route proof; pass 'cooked' to expect fallback."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (bSkeletalRouteProof) { return; }
			bSkeletalRouteProof = true;
			bSkeletalRouteExitOnComplete = false;
			bExpectSkeletalRuntimeRoute = Args.IsEmpty() ||
				!Args[0].Equals(TEXT("cooked"), ESearchCase::IgnoreCase);
			SkeletalRouteWaitFrames = 0;
			RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		}));

	static FAutoConsoleCommand SoundRouteProofCommand(
		TEXT("ac.RuntimeSoundRouteProof"),
		TEXT("Run the ADR 0033 P3 runtime-sound route proof; pass 'cooked' to expect fallback."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (bSoundRouteProof) { return; }
			bSoundRouteProof = true;
			bSoundRouteExitOnComplete = false;
			bExpectSoundRuntimeRoute = Args.IsEmpty() ||
				!Args[0].Equals(TEXT("cooked"), ESearchCase::IgnoreCase);
			SoundRouteWaitFrames = 0;
			RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		}));
}

bool AcRuntimeContentPackageProofPrivate::StartRouteProofIfRequested()
{
	bProductionRuntimeRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarRuntimeRouteProof"));
	if (bProductionRuntimeRouteProof)
	{
		bProductionRouteExitOnComplete = true;
		bExpectProductionRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarRuntimeRouteExpectCooked"));
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	bSkeletalRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarSkeletalRouteProof"));
	if (bSkeletalRouteProof)
	{
		bSkeletalRouteExitOnComplete = true;
		bExpectSkeletalRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarSkeletalRouteExpectCooked"));
		bExpectSkeletalLocalSet = FParse::Param(
			FCommandLine::Get(), TEXT("MattekarSkeletalRouteExpectLocalSet"));
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	bSoundRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarSoundRouteProof"));
	if (bSoundRouteProof)
	{
		bSoundRouteExitOnComplete = true;
		bExpectSoundRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarSoundRouteExpectCooked"));
		bExpectSoundLocalSet = FParse::Param(
			FCommandLine::Get(), TEXT("MattekarSoundRouteExpectLocalSet"));
		FString WaveText;
		if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeSoundRouteWave="), WaveText))
		{
			WaveText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
			SoundProofWaveDid = static_cast<uint32>(FCString::Strtoui64(*WaveText, nullptr, 16));
		}
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	bEnvCellRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarEnvCellRouteProof"));
	if (bEnvCellRouteProof)
	{
		bEnvCellRouteExitOnComplete = true;
		bExpectEnvCellRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarEnvCellRouteExpectCooked"));
		bExpectEnvCellLocalSet = FParse::Param(
			FCommandLine::Get(), TEXT("MattekarEnvCellRouteExpectLocalSet"));
		FString ShapeText;
		if (!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeEnvCellShape="), ShapeText))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("MATTEKAR_RUNTIME_ENVCELL_ROUTE_PACKAGE FAIL reason=missing-shape"));
			FPlatformMisc::RequestExit(false);
			return true;
		}
		ShapeText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
		EnvCellProofShape = static_cast<uint32>(FCString::Strtoui64(*ShapeText, nullptr, 16));
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	bParticleRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarParticleRouteProof"));
	if (bParticleRouteProof)
	{
		bParticleRouteExitOnComplete = true;
		bExpectParticleRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarParticleRouteExpectCooked"));
		bExpectParticleLocalSet = FParse::Param(
			FCommandLine::Get(), TEXT("MattekarParticleRouteExpectLocalSet"));
		FString GfxText;
		if (!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeParticleProofGfx="), GfxText))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("MATTEKAR_RUNTIME_PARTICLE_ROUTE_PACKAGE FAIL reason=missing-gfx"));
			FPlatformMisc::RequestExit(false);
			return true;
		}
		GfxText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
		ParticleProofGfx = static_cast<uint32>(FCString::Strtoui64(*GfxText, nullptr, 16));
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	bSpellIconRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarSpellIconRouteProof"));
	if (bSpellIconRouteProof)
	{
		bSpellIconRouteExitOnComplete = true;
		bExpectSpellIconRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarSpellIconRouteExpectCooked"));
		bExpectSpellIconLocalSet = FParse::Param(
			FCommandLine::Get(), TEXT("MattekarSpellIconRouteExpectLocalSet"));
		FString IconText;
		if (!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeSpellIconProofDid="), IconText))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("MATTEKAR_RUNTIME_SPELL_ICON_ROUTE_PACKAGE FAIL reason=missing-icon"));
			FPlatformMisc::RequestExit(false);
			return true;
		}
		IconText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
		SpellIconProofDid = static_cast<uint32>(FCString::Strtoui64(*IconText, nullptr, 16));
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	bItemIconRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarItemIconRouteProof"));
	if (bItemIconRouteProof)
	{
		bItemIconRouteExitOnComplete = true;
		bExpectItemIconRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarItemIconRouteExpectCooked"));
		bExpectItemIconLocalSet = FParse::Param(
			FCommandLine::Get(), TEXT("MattekarItemIconRouteExpectLocalSet"));
		FString ItemIconText;
		if (!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeItemIconProofDid="), ItemIconText))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("MATTEKAR_RUNTIME_ITEM_ICON_ROUTE_PACKAGE FAIL reason=missing-icon"));
			FPlatformMisc::RequestExit(false);
			return true;
		}
		ItemIconText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
		ItemIconProofDid = static_cast<uint32>(FCString::Strtoui64(*ItemIconText, nullptr, 16));
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	bPreWorldArtRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarPreWorldArtRouteProof"));
	if (bPreWorldArtRouteProof)
	{
		bPreWorldArtRouteExitOnComplete = true;
		bExpectPreWorldArtRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarPreWorldArtRouteExpectCooked"));
		bExpectPreWorldArtLocalSet = FParse::Param(
			FCommandLine::Get(), TEXT("MattekarPreWorldArtRouteExpectLocalSet"));
		FString PreWorldText;
		if (!FParse::Value(FCommandLine::Get(), TEXT("AcRuntimePreWorldArtProofDid="), PreWorldText))
		{
			UE_LOG(LogAcRuntimeContent, Error,
				TEXT("MATTEKAR_RUNTIME_PREWORLD_ART_ROUTE_PACKAGE FAIL reason=missing-did"));
			FPlatformMisc::RequestExit(false);
			return true;
		}
		PreWorldText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
		PreWorldArtProofDid = static_cast<uint32>(FCString::Strtoui64(*PreWorldText, nullptr, 16));
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	bCursorRouteProof =
		FParse::Param(FCommandLine::Get(), TEXT("MattekarCursorRouteProof"));
	if (bCursorRouteProof)
	{
		bCursorRouteExitOnComplete = true;
		bExpectCursorRuntimeRoute = !FParse::Param(
			FCommandLine::Get(), TEXT("MattekarCursorRouteExpectCooked"));
		bExpectCursorLocalSet = FParse::Param(
			FCommandLine::Get(), TEXT("MattekarCursorRouteExpectLocalSet"));
		RuntimeContentProofTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRuntimeContentProof));
		return true;
	}
	return false;
}
#endif
