// What the character creator's draft starts with (#9476): the arms its figure holds and the gear its pages list.

#include "AcPreWorldDomain.h"

#include "AcCharacterCreateGear.h"
#include "AcCharacterLookDomain.h"
#include "AcCharacterLooks.h"
#include "AcCharacterSceneFigure.h"
#include "AcCharacterStartingArms.h"
#include "AcCore/AcStartingGear.h"
#include "AcBridgeSubsystem.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeCharacterLook.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldNativeCreation.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

static constexpr uint32 TrainedLevel = 2;
static constexpr uint32 SpecializedLevel = 3;

static std::vector<uint32_t> ListSkillsAt(const AcPreWorldCreationProposal& Draft, uint32 Level)
{
	std::vector<uint32_t> Skills;
	for (uint32_t Skill = 0; Skill < AC_PREWORLD_CREATION_MAX_SKILLS; ++Skill)
	{
		if (Draft.skill_levels[Skill] == Level)
		{
			Skills.push_back(Skill);
		}
	}
	return Skills;
}

AcCore::FStartingArms UAcPreWorldDomain::FindCreationArms() const
{
	const AcPreWorldCreationProposal& Draft = Model->GetCreationState().Echo;
	return AcCore::ChooseStartingArms(
		Draft.heritage_key, ListSkillsAt(Draft, TrainedLevel), ListSkillsAt(Draft, SpecializedLevel));
}

void UAcPreWorldDomain::ArmCreationFigure(const AcCore::FStartingArms& Arms, FAcComposedLook& Look,
	FAcCharacterSceneStance& Stance) const
{
	FAcNativeCharacterLook Wanted;
	Wanted.Body.SetupId = Look.Body.SetupId;
	Wanted.Held = AcCharacterStartingArms::MakeHeld(Arms);
	FAcNativeCharacterAppearance Composed;
	if (!Wanted.Held.IsEmpty() && Lobby && Lobby->ComposeNativeCharacterLook(Wanted, Composed) &&
		Composed.Held.Num() == Wanted.Held.Num())
	{
		Look.Held = FAcComposedLook::Make(MoveTemp(Composed)).Held;
		Stance.bMirrored = AcCharacterLooks::IsLeftHanded(Wanted.Held);
		return;
	}
	// The player's DATs lack the weapon: no fighting stance without it.
	Stance = FAcCharacterSceneStance();
}

bool UAcPreWorldDomain::KnowsStartingGear() const
{
	return NativeCreation && Lobby && Lobby->IsSessionServerAce() && !NativeCreation->OffersOlderWeaponSkills();
}

TArray<FAcCharacterCreateGearItem> UAcPreWorldDomain::ListCreationGear() const
{
	TArray<FAcCharacterCreateGearItem> Gear;
	if (!KnowsStartingGear())
	{
		return Gear;
	}
	const AcPreWorldCreationProposal& Draft = GetPresentedCreation();
	std::vector<uint32_t> Skills = ListSkillsAt(Draft, TrainedLevel);
	const std::vector<uint32_t> Specialized = ListSkillsAt(Draft, SpecializedLevel);
	Skills.insert(Skills.end(), Specialized.begin(), Specialized.end());
	UAcInventoryDomain* Icons = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	for (const AcCore::FStartingItem& Item : AcCore::ListStartingGear(Draft.heritage_key, Skills))
	{
		const FText Name = FText::FromString(UTF8_TO_TCHAR(Item.Name));
		Gear.Add({Item.Count > 1 ? FText::Format(LOCTEXT("CreateGearCount", "{0} {1}"), Item.Count, Name) : Name,
			Icons ? Icons->ResolveItemIcon(Item.IconId, false) : nullptr});
	}
	return Gear;
}

FText UAcPreWorldDomain::DescribeSkillGear(int32 SkillId) const
{
	return KnowsStartingGear() ? FText::FromString(UTF8_TO_TCHAR(AcCore::DescribeSkillGear(
		GetPresentedCreation().heritage_key, static_cast<uint32_t>(SkillId)).c_str())) : FText();
}

#undef LOCTEXT_NAMESPACE
