#include "AcRenditionCommandletLog.h"
#include "AcRenditionP1DEditorStatus.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "Tests/AutomationEditorCommon.h"

namespace
{
	struct FCompositionLifecycleState
	{
		UMattekarRenditionSubsystem::FPrepareDeadlineHoldForTesting DeadlineHold;
		TWeakObjectPtr<UMattekarRenditionSubsystem> Rendition;
		uint64 DeinitializeCountBefore = 0;
		uint64 CleanDeinitializeCountBefore = 0;
		uint64 BeginFrameInvocationCountBefore = 0;
		uint64 FrameCounterBefore = 0;
		uint64 CommittedGenerationBefore = 0;
		AcRenditionP1DEditorStatus::FLatentWait PIEStartWait;
		AcRenditionP1DEditorStatus::FLatentWait InitialSettleWait;
		AcRenditionP1DEditorStatus::FLatentWait FrameFenceWait;
		AcRenditionP1DEditorStatus::FLatentWait PIEEndWait;
		int32 ParticipantCount = 0;
		int32 FamilyCount = 0;
		int32 ConsistentFamilies = 0;
		int32 BeginFrameCallbackCount = 0;
		int32 ElapsedFrameCount = 0;
		int32 GenerationCommitDelta = 0;
		int32 RetiringGenerationCount = 0;
		int32 SettingsOwnerCount = 0;
		int32 RenditionOwnerCount = 0;
		bool bPrecommitGenerationUnchanged = false;
		bool bTeardownClean = false;
	};

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionP1DCompositionLifecycleTest,
	"Mattekar.Rendition.P1D.Editor.CompositionGameInstanceLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionP1DCompositionLifecycleTest::RunTest(const FString&)
{
	const TSharedRef<FCompositionLifecycleState> State =
		MakeShared<FCompositionLifecycleState>();

	AddCommand(new FEditorLoadMap(TEXT("/Game/Maps/Startup")));
	AddCommand(new FStartPIECommand(false));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		if (GEditor == nullptr || GEditor->PlayWorld == nullptr)
		{
			if (State->PIEStartWait.HasExpired())
			{
				AddError(TEXT("timed out waiting for PIE to start"));
				return true;
			}
			return false;
		}
		UGameInstance* GameInstance = GEditor->PlayWorld->GetGameInstance();
		if (GameInstance == nullptr)
		{
			AddError(TEXT("PIE world has no GameInstance"));
			return true;
		}
		UMattekarSettingsSubsystem* Settings =
			GameInstance->GetSubsystem<UMattekarSettingsSubsystem>();
		UMattekarRenditionSubsystem* Rendition =
			GameInstance->GetSubsystem<UMattekarRenditionSubsystem>();
		if (Settings == nullptr || Rendition == nullptr)
		{
			AddError(TEXT("real GameInstance does not own both composed subsystems"));
			return true;
		}
		// Startup requests its own generation; measure from a settled one.
		const EMattekarRenditionTransitionState InitialState = Rendition->GetStatusSnapshot().State;
		if (InitialState == EMattekarRenditionTransitionState::Preparing ||
			InitialState == EMattekarRenditionTransitionState::ReadyToCommit ||
			InitialState == EMattekarRenditionTransitionState::WaitingForAbort)
		{
			if (State->InitialSettleWait.HasExpired())
			{
				AddError(TEXT("initial rendition transition did not settle"));
				return true;
			}
			return false;
		}
		if (GEngine == nullptr)
		{
			AddError(TEXT("engine is unavailable while enumerating GameInstances"));
			return true;
		}
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UGameInstance* Candidate = Context.OwningGameInstance;
			// Count every live GameInstance owner, not only the current PIE identity.
			if (Candidate != nullptr &&
				Candidate->GetSubsystem<UMattekarSettingsSubsystem>() != nullptr)
			{
				++State->SettingsOwnerCount;
			}
			if (Candidate != nullptr &&
				Candidate->GetSubsystem<UMattekarRenditionSubsystem>() != nullptr)
			{
				++State->RenditionOwnerCount;
			}
		}
		TestEqual(TEXT("exactly one GameInstance owns the settings subsystem"),
			State->SettingsOwnerCount, 1);
		TestEqual(TEXT("exactly one GameInstance owns the rendition subsystem"),
			State->RenditionOwnerCount, 1);
		State->Rendition = Rendition;
		State->DeinitializeCountBefore =
			UMattekarRenditionSubsystem::GetDeinitializeCountForTesting();
		State->CleanDeinitializeCountBefore =
			UMattekarRenditionSubsystem::GetCleanDeinitializeCountForTesting();
		State->BeginFrameInvocationCountBefore =
			Rendition->GetBeginFrameInvocationCountForTesting();
		State->FrameCounterBefore = GFrameCounter;
		TestTrue(TEXT("rendition coordinator exists"),
			Rendition->HasCoordinatorForTesting());
		TestTrue(TEXT("exactly one begin-frame path is bound"),
			Rendition->IsBeginFrameBoundForTesting());

		const FMattekarRenditionStatusSnapshot Before =
			Rendition->GetStatusSnapshot();
		// Eight built-in family no-ops plus the production owners; how many owners register
		// depends on the domains and content in play, so only their presence is fixed.
		TestTrue(FString::Printf(TEXT("built-in participants and production owners registered (%d)"),
			Before.ParticipantCount), Before.ParticipantCount > 8);
		TestEqual(TEXT("all eight family statuses exist"), Before.Families.Num(), 8);
		State->ParticipantCount = Before.ParticipantCount;
		State->FamilyCount = Before.Families.Num();
		State->CommittedGenerationBefore = Before.CommittedGeneration;

		// Remastered trees stand in several shapes and retail in one. A change of rendition while some of the
		// other shapes are resident must skip them, not fail for want of a retail mesh (#10550).
		UAcBridgeSubsystem* Bridge = GEditor->PlayWorld->GetSubsystem<UAcBridgeSubsystem>();
		UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
		if (TestNotNull(TEXT("the asset library runs in PIE"), Assets))
		{
			for (const uint32 Tree : {0x02000240u, 0x02000246u, 0x02000256u, 0x020003EEu})
			{
				Assets->SetSetupMeshProofResidency(Tree, true, TOptional<uint32>(1u));
			}
		}

		FString Error;
		TestTrue(TEXT("uniform Restored transition accepted"),
			Rendition->RequestTransition(
				FMattekarRenditionRequestVector::Uniform(
					EMattekarRenditionChoiceV1::Restored),
				EMattekarRenditionCause::Rendition, Error));
		TestTrue(TEXT("accepted transition has no error"), Error.IsEmpty());
		const FMattekarRenditionStatusSnapshot Ready =
			Rendition->GetStatusSnapshot();
		TestEqual(TEXT("generation stays committed before frame fence"),
			Ready.CommittedGeneration, Before.CommittedGeneration);
		State->bPrecommitGenerationUnchanged =
			Ready.CommittedGeneration == Before.CommittedGeneration;
		TestTrue(TEXT("whole generation is preparing or ready before commit"),
			Ready.State == EMattekarRenditionTransitionState::Preparing ||
			Ready.State == EMattekarRenditionTransitionState::ReadyToCommit);

		return true;
	}));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
		if (Rendition == nullptr)
		{
			AddError(TEXT("rendition subsystem disappeared before frame fence"));
			return true;
		}
		const uint64 CallbackDelta =
			Rendition->GetBeginFrameInvocationCountForTesting()
			- State->BeginFrameInvocationCountBefore;
		const FMattekarRenditionStatusSnapshot Committed =
			Rendition->GetStatusSnapshot();
		if (CallbackDelta == 0 ||
			Committed.CommittedGeneration == State->CommittedGenerationBefore)
		{
			if (AcRenditionP1DEditorStatus::HasTransitionFailed(Committed) ||
				State->FrameFenceWait.HasExpired())
			{
				AddError(TEXT("the generation did not commit at the real begin-frame fence: ") +
					AcRenditionP1DEditorStatus::DescribeTransition(Committed));
				return true;
			}
			return false;
		}
		const uint64 ElapsedFrames = GFrameCounter - State->FrameCounterBefore;
		TestTrue(TEXT("one real begin-frame callback ran per elapsed frame"),
			CallbackDelta == ElapsedFrames);
		State->BeginFrameCallbackCount = static_cast<int32>(CallbackDelta);
		State->ElapsedFrameCount = static_cast<int32>(ElapsedFrames);
		const int64 GenerationBefore = static_cast<int64>(State->CommittedGenerationBefore);
		TestEqual(TEXT("one whole generation commits at the frame fence"),
			Committed.CommittedGeneration, GenerationBefore + 1);
		TestEqual(TEXT("one frame leaves exactly one retiring generation"),
			Committed.RetiringGeneration, GenerationBefore);
		TestTrue(TEXT("the committed generation is the requested one"),
			AcRenditionP1DEditorStatus::IsRequestedGenerationCommitted(Committed));
		TestEqual(TEXT("no owner fails to prepare the requested rendition"), Committed.AttemptIndex, 0);
		TestEqual(TEXT("participant count remains complete after commit"),
			Committed.ParticipantCount, State->ParticipantCount);
		State->GenerationCommitDelta = static_cast<int32>(
			Committed.CommittedGeneration - State->CommittedGenerationBefore);
		State->RetiringGenerationCount =
			Committed.RetiringGeneration == State->CommittedGenerationBefore ? 1 : 0;
		for (const FMattekarRenditionFamilyStatus& Family : Committed.Families)
		{
			TestTrue(TEXT("requested family is Restored"),
				Family.Requested == EMattekarRenditionChoiceV1::Restored);
			TestTrue(FString::Printf(TEXT("family %d resolves by the family contract (effective %d, %s)"),
				static_cast<int32>(Family.Family), static_cast<int32>(Family.Effective),
				*Family.FallbackReason.ToString()),
				AcRenditionP1DEditorStatus::IsFamilyResolutionConsistent(Family));
		}
		State->ConsistentFamilies = AcRenditionP1DEditorStatus::CountConsistentFamilies(Committed);
		return true;
	}));
	AddCommand(new FEndPlayMapCommand());
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		if (GEditor != nullptr && GEditor->PlayWorld != nullptr)
		{
			if (State->PIEEndWait.HasExpired())
			{
				AddError(TEXT("timed out waiting for PIE to end"));
				return true;
			}
			return false;
		}
		TestEqual(TEXT("real PIE teardown deinitializes rendition once"),
			UMattekarRenditionSubsystem::GetDeinitializeCountForTesting(),
			State->DeinitializeCountBefore + 1);
		TestEqual(TEXT("teardown removes binding and releases coordinator"),
			UMattekarRenditionSubsystem::GetCleanDeinitializeCountForTesting(),
			State->CleanDeinitializeCountBefore + 1);
		State->bTeardownClean =
			UMattekarRenditionSubsystem::GetCleanDeinitializeCountForTesting()
			== State->CleanDeinitializeCountBefore + 1;
		if (!HasAnyErrors())
		{
			UE_LOG(LogAcRenditionCommandlet, Display,
				TEXT("MATTEKAR_P1D_COMPOSITION PASS participants=%d families=%d consistent=%d ")
				TEXT("begin_frame_callbacks=%d elapsed_frames=%d generation_delta=%d ")
				TEXT("retiring=%d ")
				TEXT("teardown_delta=%llu teardown_clean=%d settings_owners=%d ")
				TEXT("rendition_owners=%d ")
				TEXT("precommit_unchanged=%d"),
				State->ParticipantCount, State->FamilyCount, State->ConsistentFamilies,
				State->BeginFrameCallbackCount, State->ElapsedFrameCount,
				State->GenerationCommitDelta,
				State->RetiringGenerationCount,
				UMattekarRenditionSubsystem::GetDeinitializeCountForTesting()
					- State->DeinitializeCountBefore,
				State->bTeardownClean ? 1 : 0,
				State->SettingsOwnerCount,
				State->RenditionOwnerCount,
				State->bPrecommitGenerationUnchanged ? 1 : 0);
		}
		return true;
	}));
	return true;
}

#endif
