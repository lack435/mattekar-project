#include "AcBridgeReader.h"

#include "AcLobbyDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeReaderScratch.h"
#include "AcCoreCharacterProjection.h"
#include "AcNativeActorExamine.h"
#include "AcNativeCharacterData.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcNativeSession.h"
#include "AcNativeUiEvent.h"
#include "AcRetailCharacterText.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

const FString* FAcBridgeReader::FindNativeDatDirectory() const
{
	const FAcNativeSession* Session = NativeLobby ? NativeLobby->FindNativeInWorldSession() : nullptr;
	return Session ? &Session->GetDatDirectory() : nullptr;
}

static bool CanRepresentAppraisalFloat(double Value)
{
	return FMath::IsFinite(Value) && FMath::Abs(Value) <= MAX_flt;
}

static void ProjectNativeAppraisal(const FAcNativeAppraisal& Source, int32 ViewerSocietyMembership, FAcUiAppraisalEvent& Out)
{
	// Assessment property keys shared with the retail appraisal snapshot.
	constexpr uint32 EncumbranceProperty = 5;
	constexpr uint32 ValueProperty = 19;
	constexpr uint32 LevelProperty = 25;
	constexpr uint32 ArmorLevelProperty = 28;
	constexpr uint32 WeaponDefenseProperty = 29;
	constexpr uint32 WorkmanshipProperty = 105;
	constexpr uint32 CreatureAttributes = 0x08;

	const AcCore::FAppraisalProfile& Profile = Source.Profile;
	Out.Iid = Source.ObjectId;
	if (Profile.WireSuccess)
	{
		Out.Flags |= AC_APPRAISAL_SUCCESS;
	}
	if (!Source.Name.IsEmpty())
	{
		Out.Name = Source.Name;
		Out.Flags |= AC_APPRAISAL_HAS_NAME;
	}
	if (Source.ItemType.IsSet())
	{
		Out.ItemType = Source.ItemType.GetValue();
		Out.Flags |= AC_APPRAISAL_HAS_ITEM_TYPE;
	}

	const auto CopyInteger = [&Profile, &Out](uint32 Property, int32& OutValue, uint32 Flag)
	{
		const auto Found = Profile.Integers.Entries.find(Property);
		if (Found != Profile.Integers.Entries.end())
		{
			OutValue = Found->second;
			Out.Flags |= Flag;
		}
	};
	CopyInteger(EncumbranceProperty, Out.Encumbrance, AC_APPRAISAL_HAS_ENCUMBRANCE);
	CopyInteger(ValueProperty, Out.Value, AC_APPRAISAL_HAS_VALUE);
	CopyInteger(LevelProperty, Out.CreatureLevel, AC_APPRAISAL_HAS_LEVEL);
	CopyInteger(ArmorLevelProperty, Out.ArmorLevel, AC_APPRAISAL_HAS_ARMOR_LEVEL);
	CopyInteger(WorkmanshipProperty, Out.Workmanship, AC_APPRAISAL_HAS_WORKMANSHIP);
	if (const auto Defense = Profile.Floats.Entries.find(WeaponDefenseProperty);
		Defense != Profile.Floats.Entries.end() && CanRepresentAppraisalFloat(Defense->second))
	{
		Out.WeaponDefense = static_cast<float>(Defense->second);
		Out.Flags |= AC_APPRAISAL_HAS_WEAPON_DEFENSE;
	}
	if (Profile.Creature)
	{
		const AcCore::FAppraisalCreatureProfile& Creature = *Profile.Creature;
		Out.CreatureHealth = Creature.Health;
		Out.CreatureHealthMax = Creature.MaxHealth;
		Out.Flags |= AC_APPRAISAL_HAS_CREATURE;
		if (Creature.WireFlags & CreatureAttributes)
		{
			Out.CreatureStamina = Creature.Stamina;
			Out.CreatureStaminaMax = Creature.MaxStamina;
			Out.CreatureMana = Creature.Mana;
			Out.CreatureManaMax = Creature.MaxMana;
			Out.CreatureStrength = Creature.Strength;
			Out.CreatureEndurance = Creature.Endurance;
			Out.CreatureCoordination = Creature.Coordination;
			Out.CreatureQuickness = Creature.Quickness;
			Out.CreatureFocus = Creature.Focus;
			Out.CreatureSelf = Creature.Self;
			Out.Flags |= AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES;
		}
		AcProjectNativeActorExamine(Source, ViewerSocietyMembership, Out);
	}
	if (Profile.Weapon)
	{
		const AcCore::FAppraisalWeaponProfile& Weapon = *Profile.Weapon;
		if (CanRepresentAppraisalFloat(Weapon.DamageVariance) &&
			CanRepresentAppraisalFloat(Weapon.DamageModifier) && CanRepresentAppraisalFloat(Weapon.Offense))
		{
			Out.DamageType = Weapon.DamageType;
			Out.WeaponSkill = Weapon.Skill;
			Out.WeaponDamage = Weapon.Damage;
			Out.WeaponTime = Weapon.WeaponTime;
			Out.DamageVariance = static_cast<float>(Weapon.DamageVariance);
			Out.DamageMod = static_cast<float>(Weapon.DamageModifier);
			Out.WeaponOffense = static_cast<float>(Weapon.Offense);
			Out.Flags |= AC_APPRAISAL_HAS_WEAPON;
		}
	}
	if (Profile.Armor)
	{
		const AcCore::FAppraisalArmorProfile& Armor = *Profile.Armor;
		// The HUD array uses semantic order, with Electric before Nether.
		const float Mods[] = {Armor.Slash, Armor.Pierce, Armor.Bludgeon, Armor.Cold, Armor.Fire, Armor.Acid,
			Armor.Electric, Armor.Nether};
		for (float Mod : Mods)
		{
			if (!FMath::IsFinite(Mod))
			{
				return;
			}
		}
		FMemory::Memcpy(Out.ArmorMods, Mods, sizeof(Mods));
		Out.Flags |= AC_APPRAISAL_HAS_ARMOR;
	}
}

void FAcBridgeReader::RefreshNativeFrame(bool bIncludeOriginalViewForEntry)
{
	check(IsInGameThread() && NativeLobby);
	if (!NativeFrame)
	{
		NativeFrame = MakeUnique<AcBridgeFrame>();
		NativeNameplates = MakeUnique<AcNameplateFrame>();
		NativeAttachments = MakeUnique<AcAttachmentFrame>();
		NativeTranslucency = MakeUnique<AcTranslucencyFrame>();
		NativeParts = MakeUnique<AcAnimationPartFrame>();
	}
	const uint64 FrameIndex = NativeFrame->header.frame_index + 1;
	const uint32 PreviousEpoch = NativeEpoch;
	if (!NativeOriginalView)
	{
		NativeOriginalView = MakeUnique<FAcNativeOriginalViewFrame>();
	}
	NativeOriginalView->bIncludeOriginalView = bNativeOriginalViewRequested || bIncludeOriginalViewForEntry;
	uint32 SoundSequence = 0;
	NativeEpoch = NativeLobby->CopyNativeWorldFrame(*NativeFrame, NativeTeleportStamp, NativeNameplates.Get(),
		NativeOriginalView.Get(), NativeTranslucency.Get(), NativeAttachments.Get(),
		NativeParts.Get(), &SoundSequence);
	// The session's sounds this frame's copy holds, for stamping each with the frame that first held it (#5819). A
	// session's sound ring is its own, so a new session starts a new history.
	if (NativeEpoch != PreviousEpoch)
	{
		NativeFrameCopies.Reset();
		bNativeFrameCopiesTruncated = false;
	}
	if (NativeEpoch)
	{
		if (NativeFrameCopies.Num() == NativeFrameCopyHistory)
		{
			NativeFrameCopies.RemoveAt(0, 1, EAllowShrinking::No);
			bNativeFrameCopiesTruncated = true;
		}
		NativeFrameCopies.Add({FrameIndex, SoundSequence});
	}
	NativeOriginalView->FrameIndex = NativeEpoch ? FrameIndex : 0;
	bNativeOriginalViewRequested = false;
	if (!NativeEpoch)
	{
		if (const FString* DatDirectory = NativeLobby->FindNativeSessionDatDirectory())
		{
			PrefetchNativeCharacterTables(*DatDirectory);
		}
		NativeFrame->header = {};
		NativeTeleportStamp = 0;
		*NativeNameplates = {};
		*NativeAttachments = {};
		NativeTranslucency->count = 0;
		NativeTranslucency->flags = 0;
		NativeParts->object_count = 0;
		NativeParts->pose_count = 0;
	}
	NativeFrame->header.frame_index = FrameIndex;
	NativeNameplates->frame_index = FrameIndex;
	NativeTranslucency->frame_index = FrameIndex;
	NativeAttachments->frame_index = FrameIndex;
	NativeParts->frame_index = FrameIndex;
	AcVitals SnapshotVitals{};
	FAcVitalsState NextVitals;
	if (NativeEpoch && NativeLobby->CopyNativeVitals(SnapshotVitals) &&
		SnapshotVitals.player_iid == NativeFrame->header.player_object_id)
	{
		NextVitals = {true, SnapshotVitals.player_iid, SnapshotVitals.health.current, SnapshotVitals.health.max,
			SnapshotVitals.stamina.current, SnapshotVitals.stamina.max, SnapshotVitals.mana.current, SnapshotVitals.mana.max};
	}
	if (NativeEpoch != PreviousEpoch || !(NextVitals == NativeVitals))
	{
		NativeVitals = NextVitals;
		if (++NativeVitalsSequence == 0)
		{
			++NativeVitalsSequence;
		}
	}
	if (NativeEpoch != PreviousEpoch)
	{
		if (NativeEpoch)
		{
			NativeLobby->ObserveNativeFramePublished(NativeEpoch);
		}
		NativeInventoryRevision = 0;
		NativeCharacterRevision = 0;
		NativeCharacterData.Reset();
		if (!NativeCharacterTables)
		{
			// Tables that failed to load are read again for a new session.
			NativeCharacterTableDirectory.Reset();
		}
		ClearCoreCharacter();
		NativeTitleRevision = 0;
		ClearCoreTitles();
		NativeSpellTab = 0;
		bNativeSpellBarChanged = true;
		NativeSpellTabs.Reset();
		NativeSpellEndowment = {};
		NativeEndowmentSelectedTabs = 0;
		++NativeEndowmentSequence;
		ClearCoreInventory();
		UE_LOG(LogAcBridge, Log, TEXT("Native world source %s (session epoch %u)"),
			NativeEpoch ? TEXT("ready") : TEXT("cleared"), NativeEpoch ? NativeEpoch : PreviousEpoch);
	}
	if (NativeEpoch)
	{
		RefreshNativeCharacter();
		RefreshNativeTitles();
		AcInventorySnapshot& Snapshot = *GetScratch().GetInventory();
		if (NativeLobby->CopyNativeInventory(NativeInventoryRevision, Snapshot))
		{
			Snapshot.header.player_epoch = NativeEpoch;
			PublishCoreInventorySnapshot(Snapshot, NativeEpoch);
		}
	}
}

void FAcBridgeReader::PrefetchNativeCharacterTables(const FString& DatDirectory)
{
	if ((NativeCharacterTables && NativeCharacterTableDirectory == DatDirectory) ||
		(NativeCharacterTableLoad.IsValid() && NativeCharacterTableLoadDirectory == DatDirectory))
	{
		return;
	}
	NativeCharacterTableLoadDirectory = DatDirectory;
	NativeCharacterTableLoad = UE::Tasks::Launch(UE_SOURCE_LOCATION, [DatDirectory]()
	{
		TSharedPtr<FAcCoreCharacterTables> Tables = MakeShared<FAcCoreCharacterTables>();
		return AcLoadCoreCharacterTables(*Tables, DatDirectory) ? Tables : TSharedPtr<FAcCoreCharacterTables>();
	});
}

void FAcBridgeReader::RefreshNativeCharacter()
{
	FAcNativeCharacterData Data;
	uint32 Revision = NativeCharacterRevision;
	if (!NativeLobby->CopyNativeCharacter(Revision, Data) ||
		Data.PlayerId != NativeFrame->header.player_object_id)
	{
		return;
	}
	NativeCharacterRevision = Revision;
	NativeCharacterData = MakeUnique<FAcNativeCharacterData>(MoveTemp(Data));
	const FString* DatDirectory = FindNativeDatDirectory();
	if (DatDirectory && *DatDirectory != NativeCharacterTableDirectory)
	{
		NativeCharacterTables.Reset();
		PrefetchNativeCharacterTables(*DatDirectory);
		NativeCharacterTableDirectory = *DatDirectory;
		// Started at character select it is usually done; otherwise this waits as the synchronous read did.
		NativeCharacterTables = NativeCharacterTableLoad.GetResult();
		NativeCharacterTableLoad = {};
		NativeCharacterTableLoadDirectory.Reset();
		if (!NativeCharacterTables)
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Native character formula tables unavailable."));
		}
	}
	if (!NativeCharacterTables ||
		!AcProjectNativeCharacter(*NativeCharacterData, *NativeCharacterTables, NativeEpoch, NativeCharacterRevision,
			CoreCharacter, CoreCharacterSplit, NativeLobby->GetNativeClientRules().Vitae))
	{
		ClearCoreCharacter();
		return;
	}
	CoreCharacterSequence += 2;
	if (!CoreCharacterSequence)
	{
		CoreCharacterSequence = 2;
	}
}

const AcCore::FPlayerDescriptionQualities* FAcBridgeReader::FindNativePlayerQualities(uint32 PlayerId) const
{
	return NativeEpoch && NativeFrame && NativeFrame->header.player_object_id == PlayerId &&
		NativeCharacterData && NativeCharacterData->PlayerId == PlayerId ? &NativeCharacterData->Qualities : nullptr;
}

const FAcNativeOriginalViewFrame* FAcBridgeReader::ReadNativeOriginalView(uint64 FrameIndex) const
{
	check(IsInGameThread() && NativeLobby);
	bNativeOriginalViewRequested = true;
	const FAcNativeOriginalViewFrame* Frame = ReadNativePresentation(FrameIndex);
	return Frame && Frame->bIncludeOriginalView ? Frame : nullptr;
}

const FAcNativeOriginalViewFrame* FAcBridgeReader::ReadNativePresentation(uint64 FrameIndex) const
{
	check(IsInGameThread());
	return NativeEpoch && NativeOriginalView && NativeOriginalView->FrameIndex == FrameIndex
		? NativeOriginalView.Get() : nullptr;
}

TConstArrayView<AcCore::FTextureMapChange> FAcBridgeReader::ReadNativePartTextureChanges(
	uint64 FrameIndex, uint32 ObjectId) const
{
	check(IsInGameThread());
	if (NativeEpoch && NativeOriginalView && NativeOriginalView->FrameIndex == FrameIndex)
	{
		if (const FAcNativeOriginalViewAppearance* Appearance = NativeOriginalView->Appearance.Find(ObjectId))
		{
			return MakeArrayView(Appearance->Textures.data(), static_cast<int32>(Appearance->Textures.size()));
		}
	}
	return {};
}

uint32 FAcBridgeReader::ReadNativeUiEvents(uint32& InOutLastSeq, TArray<FAcUiEvent>& OutEvents,
	uint32& OutDropped) const
{
	check(IsInGameThread() && NativeLobby);
	TArray<FAcNativeUiEvent> NativeEvents;
	NativeLobby->ReadNativeUiEvents(InOutLastSeq, NativeEvents, OutDropped);
	int32 ViewerSocietyMembership = 0;
	if (NativeCharacterData)
	{
		const auto& Integers = NativeCharacterData->Qualities.Properties.Integers.Entries;
		if (const auto Membership = Integers.find(AcRetailCharacter::SocietyMembershipProperty); Membership != Integers.end())
		{
			ViewerSocietyMembership = Membership->second;
		}
	}
	ProjectNativeUiEvents(NativeEvents, OutEvents, ViewerSocietyMembership);
	return static_cast<uint32>(NativeEvents.Num());
}

void FAcBridgeReader::ProjectNativeUiEvents(TArrayView<FAcNativeUiEvent> NativeEvents, TArray<FAcUiEvent>& OutEvents,
	int32 ViewerSocietyMembership)
{
	for (FAcNativeUiEvent& NativeEvent : NativeEvents)
	{
		FAcUiEvent& Event = OutEvents.AddDefaulted_GetRef();
		if (std::holds_alternative<FAcNativeFrameRateToggle>(NativeEvent.Payload))
		{
			Event.Kind = EAcUiEventKind::FrameRateToggle;
			continue;
		}
		if (std::holds_alternative<FAcNativeDecalRestart>(NativeEvent.Payload))
		{
			Event.Kind = EAcUiEventKind::DecalRestart;
			continue;
		}
		if (const FAcNativeComponentRestockRef* Restock = std::get_if<FAcNativeComponentRestockRef>(&NativeEvent.Payload))
		{
			Event.Kind = EAcUiEventKind::ComponentRestock;
			Event.ComponentRestock = *Restock;
			continue;
		}
		if (FAcNativeChatFileRequest* FileRequest = std::get_if<FAcNativeChatFileRequest>(&NativeEvent.Payload))
		{
			Event.Kind = EAcUiEventKind::ChatFileRequest;
			Event.ChatFileRequest.Kind = FileRequest->Kind == EAcNativeChatFileRequest::Log
				? EAcUiChatFileRequest::Log : EAcUiChatFileRequest::LoadFile;
			Event.ChatFileRequest.Argument = MoveTemp(FileRequest->Argument);
			continue;
		}
		if (const FAcNativeAppraisalRef* Appraisal = std::get_if<FAcNativeAppraisalRef>(&NativeEvent.Payload))
		{
			Event.Kind = EAcUiEventKind::Appraisal;
			ProjectNativeAppraisal(Appraisal->Get(), ViewerSocietyMembership, Event.Appraisal);
			continue;
		}
		if (FAcNativeCombatFeedback* Feedback = std::get_if<FAcNativeCombatFeedback>(&NativeEvent.Payload))
		{
			Event.Kind = EAcUiEventKind::Combat;
			FAcUiCombatEvent& Combat = Event.Combat;
			Combat.bOutgoing = (Feedback->Flags & AC_UI_COMBAT_OUTGOING) != 0u;
			Combat.bCritical = (Feedback->Flags & AC_UI_COMBAT_CRITICAL) != 0u;
			Combat.bEvasion = (Feedback->Flags & AC_UI_COMBAT_EVASION) != 0u;
			Combat.bText = (Feedback->Flags & AC_UI_COMBAT_TEXT) != 0u;
			Combat.bChatHidden = Feedback->bChatHidden;
			Combat.DamageType = Feedback->DamageType;
			Combat.Amount = Feedback->Amount;
			Combat.DamageFraction = Feedback->DamageFraction;
			Combat.HitPart = Feedback->HitPart;
			Combat.AttackConditions = Feedback->AttackConditions;
			Combat.Vital = Feedback->Vital;
			Combat.OtherIid = Feedback->OtherId;
			Combat.Name = MoveTemp(Feedback->Name);
			Combat.Text = MoveTemp(Feedback->Text);
			continue;
		}
		FAcNativeGameplayText& Text = std::get<FAcNativeGameplayText>(NativeEvent.Payload);
		if (Text.bSpeech && Text.Emote == EAcNativeEmote::None)
		{
			Event.Kind = EAcUiEventKind::Chat;
			Event.Chat.Text = MoveTemp(Text.Text);
			Event.Chat.SenderName = MoveTemp(Text.SpeakerName);
			Event.Chat.ChatType = Text.ChatType;
			Event.Chat.SenderIid = Text.SpeakerId;
			Event.Chat.TargetIid = Text.TargetId;
			Event.Chat.bDirect = Text.bDirect;
			Event.Chat.bSecret = Text.SecretFlags != 0;
			Event.Chat.SecretFlags = Text.SecretFlags;
		}
		else
		{
			Event.Kind = EAcUiEventKind::SystemText;
			Event.SystemText.ChatType = Text.ChatType;
			Event.SystemText.bScreen = Text.bScreen;
			Event.SystemText.bRefusal = Text.bRefusal;
			Event.SystemText.bGiftRefusal = Text.bGiftRefusal;
			Event.SystemText.Text = MoveTemp(Text.Text);
			Event.SystemText.DecalChatTarget = Text.DecalChatTarget;
			Event.SystemText.bDecalPlugin = Text.bDecalPlugin;
			if (Text.SpeakerStart != INDEX_NONE)
			{
				Event.SystemText.SpeakerStart = Text.SpeakerStart;
				Event.SystemText.SpeakerLength = Text.SpeakerName.Len();
				Event.SystemText.SpeakerIid = Text.SpeakerId;
				Event.SystemText.SpeakerName = MoveTemp(Text.SpeakerName);
			}
		}
	}
}
