#include "AcCharacterDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderCharacterTypes.h"
#include "AcCharacterModel.h"
#include "AcUiModelTestAccess.h"
#include "Misc/AutomationTest.h"
#include "Templates/Function.h"

static FAcCharacterSnapshotState MakeCharacterTrainRefreshSnapshot()
{
	FAcCharacterSnapshotState Snapshot;
	Snapshot.bValid = true;
	Snapshot.bComplete = true;
	Snapshot.BridgeEpoch = 1;
	Snapshot.PlayerEpoch = 2;
	Snapshot.PlayerIid = 42;
	Snapshot.Generation = 10;
	Snapshot.TotalXp = 20000;
	Snapshot.AvailableXp = 10000;
	Snapshot.Level = 10;
	Snapshot.AvailableSkillCredits = 3;
	FAcCharacterSkillState& Skill = Snapshot.Skills.AddDefaulted_GetRef();
	Skill.Id = 18;
	Skill.Flags = AC_CHARACTER_RECORD_TRAINABLE;
	Skill.AdvancementClass = AC_CHARACTER_CLASS_UNTRAINED;
	Skill.BaseValue = 70;
	Skill.EffectiveValue = 80;
	Skill.TrainCreditCost = 2;
	FAcCharacterStatState& Vital = Snapshot.Vitals.AddDefaulted_GetRef();
	Vital.Id = 1;
	Vital.Kind = AC_CHARACTER_STAT_VITAL;
	Vital.CurrentValue = 62;
	Vital.EffectiveValue = 65;
	return Snapshot;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterTrainSnapshotRefreshTest,
	"Mattekar.UI.CharacterSheet.TrainSnapshotRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterTrainSnapshotRefreshTest::RunTest(const FString& Parameters)
{
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	FAcCharacterSnapshotState Snapshot = MakeCharacterTrainRefreshSnapshot();
	FAcUiModelTestAccess::ApplyCharacterSnapshot(*Domain, Snapshot, {});
	TestTrue(TEXT("a proposal is bound to the current quote"),
		FAcUiModelTestAccess::PlantCurrentTrainProposal(*Domain, 18, 30.0));
	++Snapshot.Generation;
	++Snapshot.Vitals[0].CurrentValue;
	Snapshot.AvailableXp += 100;
	FAcUiModelTestAccess::ApplyCharacterSnapshot(*Domain, Snapshot, {});
	TestTrue(TEXT("unrelated regeneration and XP leave the question pending"), Domain->IsTrainConfirmationPending());
	FString Reason;
	TestTrue(TEXT("the retained quote is current at the replacement generation"),
		FAcUiModelTestAccess::IsCurrentTrainProposal(*Domain, Reason));
	TestEqual(TEXT("refresh spends no credits"), Domain->GetModel()->GetAvailableSkillCredits(), 3);
	TestEqual(TEXT("refresh does not dispatch an operation"), Domain->GetModel()->GetOperationStatus(),
		EAcCharacterOperationStatus::AwaitingConfirmation);
	FAcUiModelTestAccess::CancelTrainProposal(*Domain, FString());
	TestEqual(TEXT("cancel still spends no credits"), Domain->GetModel()->GetAvailableSkillCredits(), 3);

	const auto RejectChange = [&](const TCHAR* Label, TFunctionRef<void(FAcCharacterSnapshotState&)> Change)
	{
		UAcCharacterDomain* Changed = FAcUiModelTestAccess::MakeCharacterDomain();
		FAcCharacterSnapshotState Next = MakeCharacterTrainRefreshSnapshot();
		FAcUiModelTestAccess::ApplyCharacterSnapshot(*Changed, Next, {});
		TestTrue(TEXT("changed-quote fixture starts pending"),
			FAcUiModelTestAccess::PlantCurrentTrainProposal(*Changed, 18, 30.0));
		++Next.Generation;
		Change(Next);
		FAcUiModelTestAccess::ApplyCharacterSnapshot(*Changed, Next, {});
		TestFalse(Label, Changed->IsTrainConfirmationPending());
	};
	RejectChange(TEXT("cost changes cancel"), [](FAcCharacterSnapshotState& Next) { ++Next.Skills[0].TrainCreditCost; });
	RejectChange(TEXT("credit changes cancel"), [](FAcCharacterSnapshotState& Next) { ++Next.AvailableSkillCredits; });
	RejectChange(TEXT("training class changes cancel"), [](FAcCharacterSnapshotState& Next)
	{
		Next.Skills[0].AdvancementClass = AC_CHARACTER_CLASS_TRAINED;
	});
	RejectChange(TEXT("identity changes cancel"), [](FAcCharacterSnapshotState& Next) { ++Next.PlayerIid; });
	RejectChange(TEXT("an older generation cannot renew the quote"), [](FAcCharacterSnapshotState& Next)
	{
		Next.Generation = 9;
	});
	TestTrue(TEXT("an expired proposal is planted without dispatch"),
		FAcUiModelTestAccess::PlantCurrentTrainProposal(*Domain, 18, -1.0));
	++Snapshot.Generation;
	FAcUiModelTestAccess::ApplyCharacterSnapshot(*Domain, Snapshot, {});
	TestFalse(TEXT("a new snapshot cannot extend the original deadline"), Domain->IsTrainConfirmationPending());
	return true;
}

#endif
