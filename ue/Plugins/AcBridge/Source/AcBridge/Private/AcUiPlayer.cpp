#include "AcUiPlayer.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterModel.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcMagicModel.h"
#include "AcNativeSessionTypes.h"
#include "AcTargetedUseDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "HAL/PlatformTime.h"

/** Two snapshots of one countdown differ by less than this; a renewed effect by more. */
static constexpr double AcEffectRenewedSeconds = 2.0;

template <typename StructType>
static bool AcIsSameList(const TArray<StructType>& Left, const TArray<StructType>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Left.Num(); ++Index)
	{
		if (!StructType::StaticStruct()->CompareScriptStruct(&Left[Index], &Right[Index], PPF_None))
		{
			return false;
		}
	}
	return true;
}

static EAcUiCombatMode AcUiCombatModeOf(uint32 RetailMode)
{
	switch (RetailMode)
	{
	case 1u: return EAcUiCombatMode::Peace;
	case 2u: return EAcUiCombatMode::Melee;
	case 4u: return EAcUiCombatMode::Missile;
	case 8u: return EAcUiCombatMode::Magic;
	default: return EAcUiCombatMode::Unknown;
	}
}

static uint32 AcRetailCombatModeOf(EAcUiCombatMode Mode)
{
	switch (Mode)
	{
	case EAcUiCombatMode::Peace: return 1u;
	case EAcUiCombatMode::Melee: return 2u;
	case EAcUiCombatMode::Missile: return 4u;
	case EAcUiCombatMode::Magic: return 8u;
	default: return 0u;
	}
}

static EAcUiCastOutcome AcUiCastOutcomeOf(EAcNativeCastEnd End)
{
	switch (End)
	{
	case EAcNativeCastEnd::Succeeded: return EAcUiCastOutcome::Succeeded;
	case EAcNativeCastEnd::Fizzled: return EAcUiCastOutcome::Fizzled;
	case EAcNativeCastEnd::Refused: return EAcUiCastOutcome::Refused;
	default: return EAcUiCastOutcome::Unknown;
	}
}

void UAcUiPlayer::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Bind(Owner.GetMagicModel(), Owner.GetCharacterModel(), Owner.GetInventoryModel());
}

void UAcUiPlayer::Deinitialize()
{
	Unbind();
	Subsystem = nullptr;
}

void UAcUiPlayer::Bind(UAcMagicModel* InMagic, UAcCharacterModel* InCharacter, UAcUiInventoryModel* InInventory)
{
	Unbind();
	Magic = InMagic;
	Character = InCharacter;
	Inventory = InInventory;
	if (Magic)
	{
		Magic->OnMagicChanged.AddUniqueDynamic(this, &UAcUiPlayer::HandleMagicChanged);
	}
	if (Character)
	{
		Character->OnCharacterChanged.AddUniqueDynamic(this, &UAcUiPlayer::HandleCharacterChanged);
	}
	if (Inventory)
	{
		Inventory->OnInventoryChanged.AddUniqueDynamic(this, &UAcUiPlayer::HandleInventoryChanged);
	}
}

void UAcUiPlayer::Unbind()
{
	if (Magic)
	{
		Magic->OnMagicChanged.RemoveAll(this);
	}
	if (Character)
	{
		Character->OnCharacterChanged.RemoveAll(this);
	}
	if (Inventory)
	{
		Inventory->OnInventoryChanged.RemoveAll(this);
	}
	Magic = nullptr;
	Character = nullptr;
	Inventory = nullptr;
}

void UAcUiPlayer::HandleMagicChanged() { bMagicDirty = true; }
void UAcUiPlayer::HandleCharacterChanged() { bCharacterDirty = true; }
void UAcUiPlayer::HandleInventoryChanged() { bInventoryDirty = true; }

void UAcUiPlayer::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Ctx.bInWorld)
	{
		Clear();
		return;
	}
	Refresh();
	FAcUiPlayerActivity Current;
	FAcNativeCastSnapshot Casts;
	if (ReadActivity(Current, Casts))
	{
		ApplyActivity(Current, Current.bCastingKnown ? &Casts : nullptr);
	}
}

void UAcUiPlayer::OnBridgeLost()
{
	Clear();
}

void UAcUiPlayer::Refresh()
{
	bInWorld = true;
	// Each flag is cleared first: a mod told of the change may cause the next one.
	const bool bMagic = bMagicDirty;
	bMagicDirty = false;
	if (Magic && (bMagic || Magic->GetObservedSeconds() != EffectsObservedSeconds))
	{
		RefreshEffects();
	}
	if (Magic && bMagic)
	{
		RefreshKnownSpells();
	}
	if (Character && bCharacterDirty)
	{
		bCharacterDirty = false;
		RefreshStats();
	}
	if (Inventory && bInventoryDirty)
	{
		bInventoryDirty = false;
		RefreshItems();
	}
}

void UAcUiPlayer::RefreshEffects()
{
	EffectsObservedSeconds = Magic->GetObservedSeconds();
	TOptional<TArray<FEffect>> Now;
	if (Magic->IsValid() && Magic->AreEffectsAvailable())
	{
		TArray<FEffect>& List = Now.Emplace();
		for (const FAcMagicEffectValue& Effect : Magic->GetEffectValues())
		{
			FEffect& Entry = List.AddDefaulted_GetRef();
			Entry.Value.EffectId = Effect.RawEnchantmentId;
			Entry.Value.SpellId = Effect.SpellId;
			Entry.Value.SourceIid = Effect.SourceObjectId;
			Entry.Value.Name = Effect.Name;
			Entry.Value.Category = Effect.Category;
			Entry.Value.Power = Effect.PowerLevel;
			Entry.Value.bHelpful = Effect.Classification == EAcMagicEffectClassification::Beneficial;
			Entry.Value.bHarmful = Effect.Classification == EAcMagicEffectClassification::Harmful;
			Entry.Value.bSustained = Effect.Lifetime == EAcMagicEffectLifetime::SourceSustained;
			if (Effect.Lifetime == EAcMagicEffectLifetime::Timed)
			{
				Entry.Value.bTimed = true;
				Entry.Value.DurationSeconds = Effect.DurationSeconds;
				Entry.ExpiresAt = EffectsObservedSeconds + Effect.RemainingSeconds;
			}
		}
		// Their order in a snapshot says nothing, so another order is no change.
		List.StableSort([](const FEffect& Left, const FEffect& Right) { return Left.Value.EffectId < Right.Value.EffectId; });
	}
	bool bChanged = Now.IsSet() != Effects.IsSet() || (Now && Now->Num() != Effects->Num());
	for (int32 Index = 0; !bChanged && Now && Index < Now->Num(); ++Index)
	{
		const FEffect& New = (*Now)[Index];
		const FEffect& Old = (*Effects)[Index];
		bChanged = FMath::Abs(New.ExpiresAt - Old.ExpiresAt) > AcEffectRenewedSeconds ||
			!FAcUiEffect::StaticStruct()->CompareScriptStruct(&New.Value, &Old.Value, PPF_None);
	}
	Effects = MoveTemp(Now);
	if (bChanged)
	{
		OnEffectsChanged.Broadcast();
	}
}

void UAcUiPlayer::RefreshKnownSpells()
{
	TOptional<TArray<int64>> Now;
	if (Magic->IsValid())
	{
		TArray<int64>& Ids = Now.Emplace();
		for (const FAcMagicSpellValue& Spell : Magic->GetSpellValues())
		{
			if (Spell.bLearned)
			{
				Ids.Add(Spell.SpellId);
			}
		}
		Ids.Sort();
	}
	const bool bChanged = Now != KnownSpellIds;
	KnownSpellIds = MoveTemp(Now);
	if (bChanged)
	{
		OnKnownSpellsChanged.Broadcast();
	}
}

void UAcUiPlayer::RefreshStats()
{
	const bool bLoaded = Character->IsValid() && Character->IsComplete();
	TArray<FAcUiStat> NewAttributes;
	TArray<FAcUiStat> NewVitals;
	TArray<FAcUiSkill> NewSkills;
	if (bLoaded)
	{
		const auto Copy = [](const TArray<FAcCharacterStatValue>& From, TArray<FAcUiStat>& OutStats)
		{
			for (const FAcCharacterStatValue& Stat : From)
			{
				OutStats.Add({Stat.Id, Stat.Name, Stat.BaseValue, Stat.EffectiveValue});
			}
		};
		Copy(Character->GetPrimaries(), NewAttributes);
		Copy(Character->GetVitals(), NewVitals);
		for (const FAcCharacterSkillValue& Skill : Character->GetSkills())
		{
			EAcUiSkillTraining Training = EAcUiSkillTraining::Unusable;
			switch (Skill.GetListedClass())
			{
			case EAcCharacterAdvancementClass::Untrained: Training = EAcUiSkillTraining::Untrained; break;
			case EAcCharacterAdvancementClass::Trained: Training = EAcUiSkillTraining::Trained; break;
			case EAcCharacterAdvancementClass::Specialized: Training = EAcUiSkillTraining::Specialized; break;
			default: break;
			}
			NewSkills.Add({Skill.Id, Skill.Name, Skill.BaseValue, Skill.EffectiveValue, Training});
		}
	}
	const bool bChanged = bLoaded != bStatsLoaded || !AcIsSameList(NewAttributes, Attributes) ||
		!AcIsSameList(NewVitals, MaximumVitals) || !AcIsSameList(NewSkills, Skills);
	bStatsLoaded = bLoaded;
	Attributes = MoveTemp(NewAttributes);
	MaximumVitals = MoveTemp(NewVitals);
	Skills = MoveTemp(NewSkills);
	if (bChanged)
	{
		OnStatsChanged.Broadcast();
	}
}

void UAcUiPlayer::RefreshItems()
{
	TOptional<TArray<FAcUiItem>> Now;
	if (Inventory->IsValid() && Inventory->IsComplete())
	{
		TArray<FAcUiItem>& List = Now.Emplace();
		for (const FAcUiInventoryItem& Item : Inventory->GetItems())
		{
			FAcUiItem& Entry = List.AddDefaulted_GetRef();
			Entry.Iid = Item.Iid;
			Entry.Wcid = Item.Wcid;
			Entry.Name = Item.Name;
			Entry.ItemType = Item.ItemType;
			Entry.ContainerIid = Item.ParentIid;
			Entry.bContainer = Item.bContainerSlot;
			Entry.bEquipped = Item.bWielded;
			Entry.EquippedLocation = Item.CurrentWieldLocation;
			Entry.EquipLocations = Item.ValidWieldLocations;
			Entry.StackSize = FMath::Max(1, Item.StackSize);
			Entry.MaxStackSize = FMath::Max(1, Item.MaxStackSize);
			Entry.Uses = Item.Structure;
			Entry.MaxUses = Item.MaxStructure;
		}
	}
	const bool bChanged = Now.IsSet() != Items.IsSet() || (Now && !AcIsSameList(*Now, *Items));
	Items = MoveTemp(Now);
	if (bChanged)
	{
		OnItemsChanged.Broadcast();
	}
}

bool UAcUiPlayer::ReadActivity(FAcUiPlayerActivity& OutActivity, FAcNativeCastSnapshot& OutCasts) const
{
	OutActivity = FAcUiPlayerActivity{};
	const UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (!bInWorld || !UiModel)
	{
		return false;
	}
	const FAcUiActionBarState& ActionBar = UiModel->GetActionBar();
	OutActivity.CombatMode = ActionBar.bValid ? AcUiCombatModeOf(static_cast<uint32>(ActionBar.CombatMode)) :
		EAcUiCombatMode::Unknown;
	OutActivity.bItemActionPending = Inventory && Inventory->IsOperationPending();
	if (const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
	{
		OutActivity.RequestedCombatMode = AcUiCombatModeOf(Lobby->ReadNativeRequestedCombatMode());
		OutActivity.bCastingKnown = Lobby->CopyNativeCasts(OutCasts);
		OutActivity.CastingSpellId = OutCasts.CastingSpellId;
		OutActivity.bCasting = OutCasts.CastingSpellId != 0u;
	}
	return true;
}

void UAcUiPlayer::ApplyActivity(const FAcUiPlayerActivity& Current, const FAcNativeCastSnapshot* Casts)
{
	const bool bChanged = !Activity ||
		!FAcUiPlayerActivity::StaticStruct()->CompareScriptStruct(&Current, &*Activity, PPF_None);
	Activity = Current;
	const TOptional<uint32> Handled = LastCastSequence;
	LastCastSequence = Casts ? TOptional<uint32>(Casts->LastSequence) : TOptional<uint32>();
	if (bChanged)
	{
		OnActivityChanged.Broadcast();
	}
	if (!Casts || !Handled)
	{
		return;
	}
	for (const FAcNativeCastResult& Result : Casts->Results)
	{
		if (Result.Sequence > *Handled)
		{
			OnCastEnded.Broadcast({static_cast<int64>(Result.SpellId), AcUiCastOutcomeOf(Result.End), Result.Reason});
		}
	}
}

void UAcUiPlayer::Clear()
{
	if (!bInWorld)
	{
		return;
	}
	bInWorld = false;
	bMagicDirty = true;
	bCharacterDirty = true;
	bInventoryDirty = true;
	LastCastSequence.Reset();
	const bool bHadEffects = Effects.IsSet();
	const bool bHadSpells = KnownSpellIds.IsSet();
	const bool bHadStats = bStatsLoaded;
	const bool bHadItems = Items.IsSet();
	const bool bHadActivity = Activity.IsSet();
	Effects.Reset();
	KnownSpellIds.Reset();
	bStatsLoaded = false;
	Attributes.Reset();
	MaximumVitals.Reset();
	Skills.Reset();
	Items.Reset();
	Activity.Reset();
	// Told only now, so that a mod asking about any of them hears that it is gone.
	if (bHadEffects)
	{
		OnEffectsChanged.Broadcast();
	}
	if (bHadSpells)
	{
		OnKnownSpellsChanged.Broadcast();
	}
	if (bHadStats)
	{
		OnStatsChanged.Broadcast();
	}
	if (bHadItems)
	{
		OnItemsChanged.Broadcast();
	}
	if (bHadActivity)
	{
		OnActivityChanged.Broadcast();
	}
}

bool UAcUiPlayer::GetActiveEffects(TArray<FAcUiEffect>& OutEffects) const
{
	OutEffects.Reset();
	if (!Effects)
	{
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	for (const FEffect& Effect : *Effects)
	{
		FAcUiEffect& Entry = OutEffects.Add_GetRef(Effect.Value);
		if (Entry.bTimed)
		{
			Entry.RemainingSeconds = static_cast<float>(FMath::Max(0.0, Effect.ExpiresAt - Now));
		}
	}
	return true;
}

FAcUiSpell UAcUiPlayer::MakeSpell(const FAcMagicSpellValue& Spell)
{
	constexpr int32 SelfTargeted = 0x8;
	FAcUiSpell Result;
	Result.SpellId = Spell.SpellId;
	Result.Name = Spell.Name;
	Result.Description = Spell.Description;
	Result.bKnown = Spell.bLearned;
	Result.bHelpful = Spell.bHelpful;
	Result.bSelfTargeted = (Spell.Bitfield & SelfTargeted) != 0;
	Result.Level = Spell.Level;
	Result.School = Spell.School;
	Result.Category = Spell.Category;
	Result.Power = Spell.Power;
	Result.BaseMana = Spell.BaseMana;
	Result.DurationSeconds = FMath::Max(0.0f, Spell.DurationSeconds);
	Result.TargetType = static_cast<uint32>(Spell.TargetType);
	return Result;
}

bool UAcUiPlayer::GetKnownSpells(TArray<FAcUiSpell>& OutSpells) const
{
	OutSpells.Reset();
	if (!KnownSpellIds || !Magic || !Magic->IsValid())
	{
		return false;
	}
	OutSpells.Reserve(KnownSpellIds->Num());
	for (const int64 SpellId : *KnownSpellIds)
	{
		if (const FAcMagicSpellValue* Spell = Magic->FindSpell(SpellId))
		{
			OutSpells.Add(MakeSpell(*Spell));
		}
	}
	return true;
}

bool UAcUiPlayer::FindSpell(int64 SpellId, FAcUiSpell& OutSpell) const
{
	const FAcMagicSpellValue* Spell = KnownSpellIds && Magic && Magic->IsValid() ? Magic->FindSpell(SpellId) : nullptr;
	OutSpell = Spell ? MakeSpell(*Spell) : FAcUiSpell{};
	return Spell != nullptr;
}

bool UAcUiPlayer::GetAttributes(TArray<FAcUiStat>& OutAttributes) const
{
	OutAttributes = Attributes;
	return bStatsLoaded;
}

bool UAcUiPlayer::GetMaximumVitals(TArray<FAcUiStat>& OutVitals) const
{
	OutVitals = MaximumVitals;
	return bStatsLoaded;
}

bool UAcUiPlayer::GetSkills(TArray<FAcUiSkill>& OutSkills) const
{
	OutSkills = Skills;
	return bStatsLoaded;
}

bool UAcUiPlayer::GetItems(TArray<FAcUiItem>& OutItems) const
{
	OutItems = Items.Get(TArray<FAcUiItem>());
	return Items.IsSet();
}

bool UAcUiPlayer::FindItem(int64 Iid, FAcUiItem& OutItem) const
{
	const FAcUiItem* Item = Items ? Items->FindByPredicate([Iid](const FAcUiItem& Entry) { return Entry.Iid == Iid; }) : nullptr;
	OutItem = Item ? *Item : FAcUiItem{};
	return Item != nullptr;
}

bool UAcUiPlayer::GetActivity(FAcUiPlayerActivity& OutActivity) const
{
	FAcNativeCastSnapshot Casts;
	return ReadActivity(OutActivity, Casts);
}

UAcInventoryDomain* UAcUiPlayer::FindInventoryFor(int64 Iid, FAcUiItem& OutItem) const
{
	return bInWorld && Inventory && FindItem(Iid, OutItem) ? Inventory->GetTypedOuter<UAcInventoryDomain>() : nullptr;
}

bool UAcUiPlayer::EquipItem(int64 Iid)
{
	FAcUiItem Item;
	UAcInventoryDomain* Domain = FindInventoryFor(Iid, Item);
	return Domain && !Item.bEquipped && Domain->EquipItemAutomatic(Iid);
}

bool UAcUiPlayer::UnequipItem(int64 Iid)
{
	FAcUiItem Item;
	UAcInventoryDomain* Domain = FindInventoryFor(Iid, Item);
	return Domain && Item.bEquipped && Domain->StowItem(Iid);
}

bool UAcUiPlayer::UseItem(int64 Iid)
{
	FAcUiItem Item;
	UAcInventoryDomain* Domain = FindInventoryFor(Iid, Item);
	// In target mode a used item is the target the player picks, which is not a mod's to answer.
	const UAcTargetedUseDomain* TargetedUse = Domain ? Domain->GetTargetedUse() : nullptr;
	return Domain && !(TargetedUse && (TargetedUse->IsArmed() || TargetedUse->IsBusy())) && Domain->UseItem(Iid);
}

bool UAcUiPlayer::RequestCombatMode(EAcUiCombatMode Mode)
{
	const uint32 RetailMode = AcRetailCombatModeOf(Mode);
	UAcBridgeInput* Input = bInWorld && RetailMode != 0u && Subsystem ? Subsystem->GetInputSource() : nullptr;
	return Input && Input->RequestCombatMode(RetailMode);
}
