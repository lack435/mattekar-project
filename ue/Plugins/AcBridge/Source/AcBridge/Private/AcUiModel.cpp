#include "AcUiModel.h"

#include "AcActionBarDomain.h"
#include "AcChatDomain.h"
#include "AcInventoryDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h" // FAcSelectionState / FAcUiCombatEvent + AC_USE_VERB_* (protocol)
#include "AcBridgeSubsystem.h"
#include "AcFrameRateDomain.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcObjectMirror.h"
#include "AcUiAppraisals.h"
#include "AcUiChat.h"
#include "AcUiInventory.h"
#include "AcUiModDomain.h"
#include "AcUiModHotkeys.h"
#include "AcUiModLogic.h"
#include "AcUiModStorage.h"
#include "AcUiNearby.h"
#include "AcUiPlayer.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformTime.h"

/** v126: the protocol's AcUiVital (1 health, 2 stamina, 3 mana) as the model's; health for anything else. */
static EAcUiVital AcUiVitalFromWire(uint32 Vital)
{
	switch (Vital)
	{
	case AC_UI_VITAL_STAMINA: return EAcUiVital::Stamina;
	case AC_UI_VITAL_MANA: return EAcUiVital::Mana;
	default: return EAcUiVital::Health;
	}
}

/** v156: a protocol AcUiExamineEntryKind as the model's; None for a kind this build does not know. */
static EAcUiExamineKind AcUiExamineKindFromWire(uint8 Kind)
{
	switch (Kind)
	{
	case AC_UI_EXAMINE_TITLE: return EAcUiExamineKind::Title;
	case AC_UI_EXAMINE_HERITAGE: return EAcUiExamineKind::Heritage;
	case AC_UI_EXAMINE_PROFESSION: return EAcUiExamineKind::Profession;
	case AC_UI_EXAMINE_PK_STATUS: return EAcUiExamineKind::PkStatus;
	case AC_UI_EXAMINE_ALLEGIANCE: return EAcUiExamineKind::Allegiance;
	case AC_UI_EXAMINE_SPECIES: return EAcUiExamineKind::Species;
	case AC_UI_EXAMINE_LINE: return EAcUiExamineKind::Line;
	default: return EAcUiExamineKind::None;
	}
}

static EAcUiExamineTone AcUiExamineToneFromWire(uint8 Tone)
{
	switch (Tone)
	{
	case AC_UI_EXAMINE_TONE_OWN_SOCIETY: return EAcUiExamineTone::OwnSociety;
	case AC_UI_EXAMINE_TONE_RIVAL_SOCIETY: return EAcUiExamineTone::RivalSociety;
	default: return EAcUiExamineTone::Plain;
	}
}

/** A copied-out appraisal as the model's; tests reach it through FAcUiModelTestAccess. */
FAcUiAppraisal AcMakeUiAppraisal(const FAcUiAppraisalEvent& E)
{
	FAcUiAppraisal Result;
	Result.Iid = static_cast<int64>(E.Iid);
	Result.Flags = static_cast<int32>(E.Flags);
	Result.bSuccess = (E.Flags & AC_APPRAISAL_SUCCESS) != 0u;
	Result.bHasName = (E.Flags & AC_APPRAISAL_HAS_NAME) != 0u;
	Result.bHasItemType = (E.Flags & AC_APPRAISAL_HAS_ITEM_TYPE) != 0u;
	Result.bHasValue = (E.Flags & AC_APPRAISAL_HAS_VALUE) != 0u;
	Result.bHasEncumbrance = (E.Flags & AC_APPRAISAL_HAS_ENCUMBRANCE) != 0u;
	Result.bHasWorkmanship = (E.Flags & AC_APPRAISAL_HAS_WORKMANSHIP) != 0u;
	Result.bHasArmorLevel = (E.Flags & AC_APPRAISAL_HAS_ARMOR_LEVEL) != 0u;
	Result.bHasArmor = (E.Flags & AC_APPRAISAL_HAS_ARMOR) != 0u;
	Result.bHasWeapon = (E.Flags & AC_APPRAISAL_HAS_WEAPON) != 0u;
	Result.bHasCreature = (E.Flags & AC_APPRAISAL_HAS_CREATURE) != 0u;
	Result.bHasCreatureAttributes = (E.Flags & AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES) != 0u;
	Result.bHasLevel = (E.Flags & AC_APPRAISAL_HAS_LEVEL) != 0u;
	Result.bHasWeaponDefense = (E.Flags & AC_APPRAISAL_HAS_WEAPON_DEFENSE) != 0u;
	Result.Name = E.Name;
	Result.ItemType = static_cast<int64>(E.ItemType);
	Result.Value = E.Value;
	Result.Encumbrance = E.Encumbrance;
	Result.Workmanship = E.Workmanship;
	Result.ArmorLevel = E.ArmorLevel;
	Result.DamageType = static_cast<int32>(E.DamageType);
	Result.WeaponSkill = static_cast<int32>(E.WeaponSkill);
	Result.WeaponDamage = E.WeaponDamage;
	Result.WeaponTime = E.WeaponTime;
	Result.DamageVariance = E.DamageVariance;
	Result.DamageMod = E.DamageMod;
	Result.WeaponOffense = E.WeaponOffense;
	Result.WeaponDefense = E.WeaponDefense;
	Result.CreatureHealth = static_cast<int32>(E.CreatureHealth);
	Result.CreatureHealthMax = static_cast<int32>(E.CreatureHealthMax);
	Result.CreatureStamina = static_cast<int32>(E.CreatureStamina);
	Result.CreatureStaminaMax = static_cast<int32>(E.CreatureStaminaMax);
	Result.CreatureMana = static_cast<int32>(E.CreatureMana);
	Result.CreatureManaMax = static_cast<int32>(E.CreatureManaMax);
	Result.CreatureStrength = static_cast<int64>(E.CreatureStrength);
	Result.CreatureEndurance = static_cast<int64>(E.CreatureEndurance);
	Result.CreatureCoordination = static_cast<int64>(E.CreatureCoordination);
	Result.CreatureQuickness = static_cast<int64>(E.CreatureQuickness);
	Result.CreatureFocus = static_cast<int64>(E.CreatureFocus);
	Result.CreatureSelf = static_cast<int64>(E.CreatureSelf);
	Result.Level = E.CreatureLevel;
	if (Result.bHasArmor)
	{
		Result.ArmorMods.Append(E.ArmorMods, UE_ARRAY_COUNT(E.ArmorMods));
	}
	for (const FAcUiExamineTextEntry& Source : E.Examine)
	{
		const EAcUiExamineKind Kind = AcUiExamineKindFromWire(Source.Kind);
		if (Kind == EAcUiExamineKind::None)
		{
			continue;
		}
		FAcUiExamineEntry& Entry = Result.Examine.AddDefaulted_GetRef();
		Entry.Kind = Kind;
		Entry.Tone = AcUiExamineToneFromWire(Source.Tone);
		Entry.Label = Source.Label;
		Entry.Value = Source.Value;
		// Only the client's character page writes these (the bridge's capture of its fill), as retail picked it.
		Result.bCharacter |= Kind == EAcUiExamineKind::Title || Kind == EAcUiExamineKind::Heritage ||
			Kind == EAcUiExamineKind::Profession || Kind == EAcUiExamineKind::PkStatus ||
			Kind == EAcUiExamineKind::Allegiance;
	}
	Result.bCharacter |= E.bCharacterTitle;
	Result.bExamineTruncated = (E.Flags & AC_APPRAISAL_EXAMINE_TRUNCATED) != 0u;
	return Result;
}

static bool AcIsValidObjectId(int64 ObjectId, bool bAllowZero)
{
	const int64 Minimum = bAllowZero ? 0 : 1;
	return ObjectId >= Minimum && ObjectId <= 0xFFFFFFFFll;
}

static void AcCopyRadarFrame(const AcRadarFrame& Source, FAcUiRadarState& Out)
{
	if ((Source.flags & AC_RADAR_VALID) == 0u)
	{
		Out = FAcUiRadarState();
		return;
	}

	Out.bValid = true;
	Out.bTruncated = (Source.flags & AC_RADAR_TRUNCATED) != 0u;
	Out.bBlankBlips = (Source.flags & AC_RADAR_BLANK_BLIPS) != 0u;
	Out.PlayerIid = static_cast<int64>(Source.player_object_id);
	Out.SourceCount = static_cast<int32>(Source.source_count);
	Out.Range = Source.range;
	Out.HeadingDegrees = Source.heading_degrees;
	Out.bCoordinatesEnabled = (Source.flags & AC_RADAR_COORDINATES_ENABLED) != 0u;
	Out.bCoordinatesValid = (Source.flags & AC_RADAR_COORDINATES_VALID) != 0u;
	Out.CoordinateEastWest = Source.coordinate_east_west;
	Out.CoordinateNorthSouth = Source.coordinate_north_south;
	const uint32 ContactCount = FMath::Min(Source.contact_count, AC_BRIDGE_MAX_RADAR_CONTACTS);
	Out.Contacts.Reset(static_cast<int32>(ContactCount));
	Out.CompassContacts.Reset();
	// #8743: what lies past the game's strict range (retail's (range - 1) clip) is the Compass's alone.
	const double InRangeSquared = FMath::Square(FMath::Max(0.0, static_cast<double>(Source.range) - 1.0));
	for (uint32 Index = 0; Index < ContactCount; ++Index)
	{
		const AcRadarContact& Contact = Source.contacts[Index];
		const FVector Relative(Contact.relative.x, Contact.relative.y, Contact.relative.z);
		FAcUiRadarContact& UiContact = Relative.SizeSquared2D() < InRangeSquared
			? Out.Contacts.AddDefaulted_GetRef() : Out.CompassContacts.AddDefaulted_GetRef();
		UiContact.ObjectIid = static_cast<int64>(Contact.object_id);
		UiContact.Shape = static_cast<int32>(Contact.shape);
		UiContact.RadarBehavior = static_cast<int32>(Contact.radar_behavior);
		UiContact.bSelected = (Contact.flags & AC_RADAR_CONTACT_SELECTED) != 0u;
		UiContact.Relative = Relative;
		UiContact.Color = FLinearColor(Contact.color_rgba[0], Contact.color_rgba[1],
			Contact.color_rgba[2], Contact.color_rgba[3]);
		int32 NameBytes = 0;
		while (NameBytes < static_cast<int32>(AC_RADAR_NAME_MAX) && Contact.name[NameBytes] != '\0')
		{
			++NameBytes;
		}
		const FUTF8ToTCHAR ConvertedName(Contact.name, NameBytes);
		UiContact.Name = FString(ConvertedName.Length(), ConvertedName.Get());
	}
}

static FAcUiActionBarSpell AcMakeUiActionBarSpell(const FAcActionBarSpellState& SourceSpell)
{
	FAcUiActionBarSpell Spell;
	Spell.SpellId = static_cast<int64>(SourceSpell.SpellId);
	Spell.IconId = static_cast<int64>(SourceSpell.IconId);
	Spell.IconPowerLevel = static_cast<int32>(SourceSpell.IconPowerLevel);
	Spell.bSelfTargeted = (SourceSpell.Bitfield & 0x8u) != 0u;
	Spell.bMetadataValid = (SourceSpell.Flags & AC_ACTION_SPELL_METADATA_VALID) != 0u;
	Spell.bCooldownActive = (SourceSpell.Flags & AC_ACTION_SPELL_COOLDOWN_ACTIVE) != 0u;
	Spell.bNameTruncated = (SourceSpell.Flags & AC_ACTION_SPELL_NAME_TRUNCATED) != 0u;
	Spell.bDescriptionTruncated = (SourceSpell.Flags & AC_ACTION_SPELL_DESCRIPTION_TRUNCATED) != 0u;
	Spell.School = static_cast<int32>(SourceSpell.School);
	Spell.Category = static_cast<int32>(SourceSpell.Category);
	Spell.Bitfield = static_cast<int32>(SourceSpell.Bitfield);
	Spell.TargetType = static_cast<int32>(SourceSpell.TargetType);
	Spell.BaseMana = SourceSpell.BaseMana;
	Spell.Power = SourceSpell.Power;
	Spell.DisplayOrder = SourceSpell.DisplayOrder;
	Spell.RecoveryInterval = SourceSpell.RecoveryInterval;
	Spell.CooldownDuration = SourceSpell.CooldownDuration;
	Spell.CooldownRemaining = SourceSpell.CooldownRemaining;
	Spell.Name = SourceSpell.Name;
	Spell.Description = SourceSpell.Description;
	return Spell;
}

static FAcUiSpellEndowment AcMakeUiSpellEndowment(const FAcSpellEndowmentState& Source)
{
	FAcUiSpellEndowment Out;
	if (!Source.bValid || !Source.bPresent)
	{
		return Out;
	}
	Out.bPresent = true;
	Out.ItemIid = static_cast<int64>(Source.ItemIid);
	Out.Spell = AcMakeUiActionBarSpell(Source.Spell);
	Out.SelectedTabs = static_cast<int32>(Source.SelectedTabs);
	return Out;
}

static FAcUiActionBarState AcMakeUiActionBar(const FAcActionBarState& Source)
{
	FAcUiActionBarState Out;
	Out.bValid = Source.bValid;
	Out.bTruncated = Source.bTruncated;
	Out.bSpellsValid = Source.bSpellsValid;
	Out.bCombatValid = Source.bCombatValid;
	Out.CombatMode = static_cast<int32>(Source.CombatMode);
	Out.Presentation = static_cast<EAcUiActionBarPresentation>(Source.Presentation);
	Out.ActiveTab = static_cast<int32>(Source.ActiveTab);
	Out.SourceSpellCount = static_cast<int32>(Source.SourceSpellCount);
	const uint32 CombatFlags = Source.Combat.Flags;
	Out.Combat.bBuilding = (CombatFlags & AC_COMBAT_BAR_BUILDING) != 0u;
	Out.Combat.bAttackInProgress =
		(CombatFlags & AC_COMBAT_BAR_ATTACK_IN_PROGRESS) != 0u;
	Out.Combat.bServerPending = (CombatFlags & AC_COMBAT_BAR_SERVER_PENDING) != 0u;
	Out.Combat.bRequestHeld = (CombatFlags & AC_COMBAT_BAR_REQUEST_HELD) != 0u;
	Out.Combat.bRepeating = (CombatFlags & AC_COMBAT_BAR_REPEATING) != 0u;
	Out.Combat.bAutomatic = (CombatFlags & AC_COMBAT_BAR_AUTOMATIC) != 0u;
	Out.Combat.bQueued = (CombatFlags & AC_COMBAT_BAR_QUEUED) != 0u;
	Out.Combat.bAutoRepeatOption =
		(CombatFlags & AC_COMBAT_BAR_AUTO_REPEAT_OPTION) != 0u;
	Out.Combat.bUseChargeOption =
		(CombatFlags & AC_COMBAT_BAR_USE_CHARGE_OPTION) != 0u;
	Out.Combat.AttackHeight = static_cast<int32>(Source.Combat.AttackHeight);
	Out.Combat.PowerBarMode = static_cast<int32>(Source.Combat.PowerBarMode);
	Out.Combat.DesiredPower = Source.Combat.DesiredPower;
	Out.Combat.ChargePower = Source.Combat.ChargePower;
	Out.Combat.RequestedPower = Source.Combat.RequestedPower;
	Out.Combat.QueuedPower = Source.Combat.QueuedPower;
	Out.Tabs.SetNum(Source.Tabs.Num());
	for (int32 TabIndex = 0; TabIndex < Source.Tabs.Num(); ++TabIndex)
	{
		const FAcActionBarTabState& SourceTab = Source.Tabs[TabIndex];
		FAcUiActionBarTab& Tab = Out.Tabs[TabIndex];
		Tab.SourceCount = static_cast<int32>(SourceTab.SourceCount);
		Tab.SelectedSpellId = static_cast<int64>(SourceTab.SelectedSpellId);
		Tab.Spells.Reserve(SourceTab.Spells.Num());
		for (const FAcActionBarSpellState& SourceSpell : SourceTab.Spells)
		{
			Tab.Spells.Add(AcMakeUiActionBarSpell(SourceSpell));
		}
	}
	return Out;
}

void UAcUiModel::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	SelectionLastSeq = 0;
	VitalsLastSeq = 0;
	UiEventsLastSeq = ~0u; // baseline on the first read; never replay a stale ring on reconnect
	ActionBarLastSeq = 0;
	Selection = FAcUiSelection();
	Vitals = FAcUiVitals();
	LastAppraisal = FAcUiAppraisal();
	KnownCreatureLevels.Reset();
	AppraisedPortals.Reset();
	RecentCombatHits.Reset();
	RecentChatMessages.Reset();
	Radar = FAcUiRadarState();
	Nameplates = FAcNameplateRoster();
	ActionBar = FAcUiActionBarState();
	BridgeActionBar = FAcUiActionBarState();
}

void UAcUiModel::SetAppraisalsInterceptor(UAcUiAppraisals* InAppraisals)
{
	AppraisalsDomain = InAppraisals;
}

void UAcUiModel::IngestAppraisal(const FAcUiAppraisal& Appraisal)
{
	if (UAcUiAppraisals* ModAppraisals = AppraisalsDomain.Get())
	{
		if (ModAppraisals->TryConsumeModOnlyAppraisal(Appraisal))
		{
			return;
		}
	}
	// A creature's answer, a failed one too (its item type still says creature), so it is asked about once.
	constexpr int64 ItemTypeCreature = 0x10;
	if (Appraisal.Iid > 0 && (Appraisal.bHasCreature || (Appraisal.bHasItemType && (Appraisal.ItemType & ItemTypeCreature) != 0)))
	{
		// Bounded: a long session among many creatures starts the cache over rather than grow it.
		constexpr int32 MaxKnownLevels = 2048;
		if (KnownCreatureLevels.Num() >= MaxKnownLevels && !KnownCreatureLevels.Contains(Appraisal.Iid))
		{
			KnownCreatureLevels.Reset();
		}
		// The server can disclose the level even when the appraisal fails its skill check.
		KnownCreatureLevels.Add(Appraisal.Iid, Appraisal.bHasLevel ? FMath::Max(0, Appraisal.Level) : 0);
	}
	// v163: a portal's answer, a failed one too, so the world tooltip asks about it once (its detail record may
	// never be kept for a world object, or may be pruned later).
	constexpr int64 ItemTypePortal = 0x10000;
	if (Appraisal.Iid > 0 && Appraisal.bHasItemType && (Appraisal.ItemType & ItemTypePortal) != 0)
	{
		constexpr int32 MaxAppraisedPortals = 2048;
		if (AppraisedPortals.Num() >= MaxAppraisedPortals && !AppraisedPortals.Contains(Appraisal.Iid))
		{
			AppraisedPortals.Reset();
		}
		AppraisedPortals.Add(Appraisal.Iid);
	}
	// OnAppraisal is the complete event stream, including explicit Examine(ObjectId) requests and delayed
	// replies. The stable getter is narrower: it promises state for the current selection, so never let an
	// unrelated iid poison that cache.
	if (Selection.bValid && Selection.bHasTarget && Appraisal.Iid == Selection.SelectedIid)
	{
		LastAppraisal = Appraisal;
	}
	OnAppraisal.Broadcast(Appraisal);
}

int32 UAcUiModel::FindKnownLevel(int64 Iid) const
{
	const int32* Level = KnownCreatureLevels.Find(Iid);
	return Level != nullptr ? *Level : 0;
}

void UAcUiModel::Deinitialize()
{
	Selection = FAcUiSelection();
	Vitals = FAcUiVitals();
	LastAppraisal = FAcUiAppraisal();
	KnownCreatureLevels.Reset();
	AppraisedPortals.Reset();
	RecentCombatHits.Reset();
	RecentChatMessages.Reset();
	Radar = FAcUiRadarState();
	Nameplates = FAcNameplateRoster();
	ActionBar = FAcUiActionBarState();
	BridgeActionBar = FAcUiActionBarState();
	AppraisalsDomain.Reset();
	Subsystem = nullptr;
}

void UAcUiModel::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	if (Reader == nullptr)
	{
		return;
	}
	if (!Ctx.bInWorld)
	{
		// Out of world this model presents nothing. The subsystem clears it once on leaving the
		// world (OnBridgeLost), so keep it clear: drain and drop UI events so a character-select
		// line never reaches the next login's chat or combat log, and leave the snapshot cursors
		// for the first in-world frame to read fresh.
		Radar = FAcUiRadarState();
		Nameplates = FAcNameplateRoster();
		Reader->DrainUiEventsOutOfWorld(UiEventsLastSeq);
		return;
	}
	if (Ctx.Frame != nullptr)
	{
		AcCopyRadarFrame(Ctx.Frame->radar, Radar);
		if (const UAcObjectMirror* Mirror = Subsystem ? Subsystem->GetDomain<UAcObjectMirror>() : nullptr)
		{
			// Retail's radar passes over an object that has no room (gmRadarUI_DrawObjects, #9343).
			const auto HasNoRoom = [Mirror](const FAcUiRadarContact& Contact)
			{
				return Mirror->IsInUnseenRoom(static_cast<uint32>(Contact.ObjectIid));
			};
			Radar.Contacts.RemoveAll(HasNoRoom);
			Radar.CompassContacts.RemoveAll(HasNoRoom);
		}
		// v128 roster paired with this frame; when the writer has already moved on, keep the
		// last roster for this tick rather than presenting nothing.
		AcNameplateFrame NameplateFrame{};
		if (Reader->ReadNameplates(Ctx.Frame->header.frame_index, NameplateFrame))
		{
			AcNameplateRoster::CopyFrame(NameplateFrame, Nameplates);
		}
	}
	else
	{
		Radar = FAcUiRadarState();
		Nameplates = FAcNameplateRoster();
	}

	FAcVitalsState NewVitals;
	if (Reader->ReadVitals(VitalsLastSeq, NewVitals))
	{
		Vitals.bValid = NewVitals.bValid;
		Vitals.PlayerIid = static_cast<int64>(NewVitals.PlayerIid);
		Vitals.HealthCurrent = static_cast<int32>(NewVitals.HealthCurrent);
		Vitals.HealthMax = static_cast<int32>(NewVitals.HealthMax);
		Vitals.StaminaCurrent = static_cast<int32>(NewVitals.StaminaCurrent);
		Vitals.StaminaMax = static_cast<int32>(NewVitals.StaminaMax);
		Vitals.ManaCurrent = static_cast<int32>(NewVitals.ManaCurrent);
		Vitals.ManaMax = static_cast<int32>(NewVitals.ManaMax);
		OnVitalsChanged.Broadcast(Vitals);
	}
	FAcActionBarState NewActionBar;
	const bool bActionBarChanged = Reader->ReadActionBar(ActionBarLastSeq, NewActionBar);
	if (bActionBarChanged)
	{
		FAcUiActionBarState NextActionBar = AcMakeUiActionBar(NewActionBar);
		// Both channels publish independently. The endowment keeps its last value until its own publication.
		NextActionBar.Endowment = MoveTemp(BridgeActionBar.Endowment);
		BridgeActionBar = MoveTemp(NextActionBar);
	}
	FAcSpellEndowmentState NewEndowment;
	const bool bEndowmentChanged = Reader->ReadSpellEndowment(SpellEndowmentLastSeq, NewEndowment);
	if (bEndowmentChanged)
	{
		BridgeActionBar.Endowment = AcMakeUiSpellEndowment(NewEndowment);
		SpellEndowmentBridgeEpoch = NewEndowment.BridgeEpoch;
	}
	if (bActionBarChanged || bEndowmentChanged)
	{
		// v146 (#3209): the endowment is its own channel, read beside the bar. Retail holds one selection per tab (a
		// favorite's SetSelected clears the endowment's flag, the endowment's click clears the favorite), so while the
		// two snapshots disagree for a frame the endowment wins, as retail's Cast checks it first.
		ActionBar = BridgeActionBar;
		for (int32 Tab = 0; Tab < ActionBar.Tabs.Num(); ++Tab)
		{
			if (ActionBar.Endowment.IsSelectedOn(Tab))
			{
				ActionBar.Tabs[Tab].SelectedSpellId = 0;
			}
		}
		OnActionBarChanged.Broadcast(ActionBar);
	}

	// Selection snapshot: dirty-checked, so this fires only on a real change (new target, health
	// push, deselect, or the logout INVALID publish). Broadcast the UE-native copy.
	FAcSelectionState Sel;
	if (Reader->ReadSelection(SelectionLastSeq, Sel))
	{
		ApplySelection(MoveTemp(Sel));
	}

	// UI events: drain the ring and broadcast one delegate per structured record.
	TArray<FAcUiEvent> Events;
	uint32 Dropped = 0;
	Reader->ReadUiEvents(UiEventsLastSeq, Events, Dropped);
	NoteDroppedUiEvents(Dropped);
	DispatchUiEvents(Events);
}

void UAcUiModel::NoteDroppedUiEvents(uint32 Dropped)
{
	// The game fell far enough behind that the oldest events went: chat the player never saw (#9330).
	UnreportedUiEventDrops += Dropped;
	const double Now = FPlatformTime::Seconds();
	if (UnreportedUiEventDrops > 0 && Now >= NextUiEventDropReport)
	{
		constexpr double ReportSeconds = 10.0;
		UE_LOG(LogAcUi, Warning, TEXT("%u chat or combat event(s) were lost while the game was busy."), UnreportedUiEventDrops);
		UnreportedUiEventDrops = 0;
		NextUiEventDropReport = Now + ReportSeconds;
	}
}

void UAcUiModel::DispatchUiEvents(TConstArrayView<FAcUiEvent> Events)
{
	// Process the one copied-out array in order. Splitting it by kind would reorder interleaved
	// combat/appraisal/chat delegates and make the Blueprint event stream disagree with the shared ring.
	for (const FAcUiEvent& Event : Events)
	{
		const TGuardValue<TOptional<uint32>> SequenceGuard(DispatchRetailSequence, Event.RetailSequence);
		if (Event.Kind == EAcUiEventKind::FrameRateToggle)
		{
			if (UAcFrameRateDomain* FrameRate = Subsystem->GetDomain<UAcFrameRateDomain>())
			{
				FrameRate->Toggle();
			}
		}
		else if (Event.Kind == EAcUiEventKind::DecalRestart)
		{
			if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
			{
				Lobby->RestartDecalHost();
			}
		}
		else if (Event.Kind == EAcUiEventKind::ComponentRestock)
		{
			if (UAcInventoryDomain* Inventory = Subsystem->GetDomain<UAcInventoryDomain>())
			{
				Inventory->QueueComponentRestock(Event.ComponentRestock);
			}
		}
		else if (Event.Kind == EAcUiEventKind::ChatFileRequest)
		{
			if (UAcChatDomain* Chat = Subsystem->GetDomain<UAcChatDomain>())
			{
				Chat->HandleChatFileRequest(Event.ChatFileRequest);
			}
		}
		else if (Event.Kind == EAcUiEventKind::Combat)
		{
			const FAcUiCombatEvent& E = Event.Combat;
			FAcUiCombatHit Hit;
			Hit.bOutgoing = E.bOutgoing;
			Hit.bCritical = E.bCritical;
			Hit.bEvasion = E.bEvasion;
			Hit.bText = E.bText;
		Hit.bChatHidden = E.bChatHidden;
			Hit.OtherIid = static_cast<int64>(E.OtherIid);
			Hit.DamageType = static_cast<int32>(E.DamageType);
			Hit.Amount = E.Amount;
			Hit.HealthFraction = E.DamageFraction;
			Hit.HitPart = E.HitPart;
			Hit.AttackConditions = static_cast<int32>(E.AttackConditions);
			Hit.Name = E.Name;
			Hit.Text = E.Text;
			Hit.Vital = AcUiVitalFromWire(E.Vital);
			RecentCombatHits.Add(Hit);
			constexpr int32 MaxCombatHistory = 100;
			if (RecentCombatHits.Num() > MaxCombatHistory)
			{
				RecentCombatHits.RemoveAt(0, RecentCombatHits.Num() - MaxCombatHistory,
					EAllowShrinking::No);
			}
			OnCombatHit.Broadcast(Hit);
		}
		else if (Event.Kind == EAcUiEventKind::Appraisal)
		{
			IngestAppraisal(AcMakeUiAppraisal(Event.Appraisal));
		}
		else if (Event.Kind == EAcUiEventKind::Chat)
		{
			const FAcUiChatEvent& E = Event.Chat;
			FAcUiChatMessage Message;
			Message.bDirect = E.bDirect;
			Message.bSecret = E.bSecret;
			Message.SenderIid = static_cast<int64>(E.SenderIid);
			Message.TargetIid = static_cast<int64>(E.TargetIid);
			Message.ChatType = static_cast<int32>(E.ChatType);
			Message.SecretFlags = static_cast<int32>(E.SecretFlags);
			Message.SenderName = E.SenderName;
			Message.Text = E.Text;
			RecentChatMessages.Add(Message);
			constexpr int32 MaxChatHistory = 100;
			if (RecentChatMessages.Num() > MaxChatHistory)
			{
				RecentChatMessages.RemoveAt(0, RecentChatMessages.Num() - MaxChatHistory,
					EAllowShrinking::No);
			}
			OnChatMessage.Broadcast(Message);
		}
		else if (Event.Kind == EAcUiEventKind::SystemText)
		{
			FAcUiSystemMessage Message;
			Message.Text = Event.SystemText.Text;
			Message.ChatType = static_cast<int32>(Event.SystemText.ChatType);
			Message.bScreen = Event.SystemText.bScreen;
			Message.bRefusal = Event.SystemText.bRefusal;
			Message.bGiftRefusal = Event.SystemText.bGiftRefusal;
			Message.SpeakerStart = Event.SystemText.SpeakerStart;
			Message.SpeakerLength = Event.SystemText.SpeakerLength;
			Message.SpeakerIid = static_cast<int64>(Event.SystemText.SpeakerIid);
			Message.SpeakerName = Event.SystemText.SpeakerName;
			Message.DecalChatTarget = Event.SystemText.DecalChatTarget;
			Message.bDecalPlugin = Event.SystemText.bDecalPlugin;
			OnSystemMessage.Broadcast(Message);
		}
		else if (Event.Kind == EAcUiEventKind::VitalChange)
		{
			const FAcUiVitalChangeEvent& E = Event.VitalChange;
			if (E.Vital < AC_UI_VITAL_HEALTH || E.Vital > AC_UI_VITAL_MANA)
			{
				continue; // a vital this build does not know
			}
			FAcUiVitalChange Change;
			Change.Vital = AcUiVitalFromWire(E.Vital);
			Change.Amount = E.Amount;
			Change.bOutgoing = E.bOutgoing;
			Change.bRestore = E.bRestore;
			Change.bPeriodic = E.bPeriodic;
			Change.bCritical = E.bCritical;
			Change.Name = E.Name;
			OnVitalChange.Broadcast(Change);
		}
	}
}

void UAcUiModel::ApplySelection(FAcSelectionState&& Sel)
{
	const bool bSelectionIdentityChanged = Selection.bValid != Sel.bValid ||
		Selection.bHasTarget != Sel.bHasTarget ||
		Selection.SelectedIid != static_cast<int64>(Sel.SelectedIid);
	if (bSelectionIdentityChanged)
	{
		LastAppraisal = FAcUiAppraisal();
	}
	Selection.bValid = Sel.bValid;
	Selection.bHasTarget = Sel.bHasTarget;
	Selection.bHealthValid = Sel.bHealthValid;
	Selection.SelectedIid = static_cast<int64>(Sel.SelectedIid);
	Selection.HealthFraction = Sel.HealthFraction;
	Selection.Name = MoveTemp(Sel.Name);
	Selection.bUseMetadataValid = Sel.Use.valid != 0;
	Selection.ItemType = Sel.Use.item_type;
	Selection.Useability = Sel.Use.useability;
	Selection.CombatUse = Sel.Use.combat_use;
	Selection.CastFlags = Sel.CastFlags;
	// The item's mana only for an answer about this selection (RecvNotice_UpdateItemMana ignores any other object's).
	Selection.bItemManaValid = (Sel.Mana.flags & AC_SEL_MANA_VALID) != 0u && Sel.SelectedIid != 0u &&
		Sel.Mana.item_iid == Sel.SelectedIid;
	Selection.ItemManaFraction = Selection.bItemManaValid ? FMath::Clamp(Sel.Mana.mana_fraction, 0.0f, 1.0f) : 0.0f;
	OnSelectionChanged.Broadcast(Selection);
}

void UAcUiModel::OnBridgeLost()
{
	// Writer gone / world teardown: clear the selection so bound panels hide, and re-baseline the
	// cursors so a reconnect doesn't replay a stale ring or miss the first fresh snapshot.
	SelectionLastSeq = 0;
	VitalsLastSeq = 0;
	UiEventsLastSeq = ~0u;
	ActionBarLastSeq = 0;
	SpellEndowmentLastSeq = 0;
	SpellEndowmentBridgeEpoch = 0;
	const bool bWasPresenting = Selection.bValid || Selection.bHasTarget;
	const bool bHadVitals = Vitals.bValid;
	Selection = FAcUiSelection();
	Vitals = FAcUiVitals();
	LastAppraisal = FAcUiAppraisal();
	KnownCreatureLevels.Reset();
	AppraisedPortals.Reset();
	RecentCombatHits.Reset();
	RecentChatMessages.Reset();
	Radar = FAcUiRadarState();
	Nameplates = FAcNameplateRoster();
	const bool bWasActionBarPresent = ActionBar.bValid;
	ActionBar = FAcUiActionBarState();
	BridgeActionBar = FAcUiActionBarState();
	if (bWasPresenting)
	{
		// Broadcast the cleared selection so bound panels hide (only if we were showing one).
		OnSelectionChanged.Broadcast(Selection);
	}
	if (bHadVitals)
	{
		OnVitalsChanged.Broadcast(Vitals);
	}
	if (bWasActionBarPresent)
	{
		OnActionBarChanged.Broadcast(ActionBar);
	}
}

FLinearColor UAcUiModel::ContactAccentColor(const FAcUiRadarContact& Contact)
{
	return FLinearColor(Contact.Color.R, Contact.Color.G, Contact.Color.B, 1.0f);
}

bool UAcUiModel::FindContactAccent(int64 Iid, FLinearColor& OutColor) const
{
	if (Iid != 0 && Radar.bValid)
	{
		for (const FAcUiRadarContact& Contact : Radar.Contacts)
		{
			if (Contact.ObjectIid == Iid)
			{
				OutColor = ContactAccentColor(Contact);
				return true;
			}
		}
	}
	return false;
}

bool UAcUiModel::IsOtherPlayer(uint32 ObjectId) const
{
	if (!ObjectId)
	{
		return false;
	}
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->IsNativeBackend())
	{
		return Lobby->IsNativeOtherPlayer(ObjectId);
	}
	// The bridge roster describes the creatures around the local player and omits that player.
	return Nameplates.bValid && Nameplates.Entries.ContainsByPredicate([ObjectId](const FAcNameplate& Entry)
	{
		return Entry.ObjectIid == ObjectId && Entry.bPlayer;
	});
}

void UAcUiModel::Select(int64 ObjectId)
{
	if (Subsystem != nullptr && AcIsValidObjectId(ObjectId, /*bAllowZero=*/true))
	{
		Subsystem->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(ObjectId));
	}
}

void UAcUiModel::Examine(int64 ObjectId)
{
	if (Subsystem != nullptr && AcIsValidObjectId(ObjectId, /*bAllowZero=*/false))
	{
		Subsystem->SendObjectCommand(AC_USE_VERB_EXAMINE, static_cast<uint32>(ObjectId));
	}
}

void UAcUiModel::ExamineSelected()
{
	if (Selection.bValid && Selection.bHasTarget)
	{
		Examine(Selection.SelectedIid);
	}
}

UAcUiPlayer* UAcUiModel::GetPlayer() const
{
	return Subsystem ? Subsystem->GetDomain<UAcUiPlayer>() : nullptr;
}

bool UAcUiModel::CastSpell(int64 SpellId)
{
	return Subsystem != nullptr && AcIsValidObjectId(SpellId, /*bAllowZero=*/false) &&
		Subsystem->RequestSpellCast(SpellId);
}

bool UAcUiModel::CastActionBarSlot(int32 SlotIndex)
{
	if (!ActionBar.bValid || !ActionBar.bSpellsValid ||
		ActionBar.Presentation != EAcUiActionBarPresentation::Spell ||
		!ActionBar.Tabs.IsValidIndex(ActionBar.ActiveTab))
	{
		return false;
	}
	const FAcUiActionBarTab& Tab = ActionBar.Tabs[ActionBar.ActiveTab];
	if (!Tab.Spells.IsValidIndex(SlotIndex))
	{
		return false;
	}
	// Retail quickslots select the favorite and cast it. The bridge correlates both steps
	// so a stale tab/panel rejection cannot degrade into an unvalidated cast.
	const int64 SpellId = Tab.Spells[SlotIndex].SpellId;
	return Subsystem != nullptr && Subsystem->RequestFavoriteSpellCast(SpellId);
}

bool UAcUiModel::SelectActionBarSlot(int32 SlotIndex)
{
	if (!ActionBar.bValid || !ActionBar.bSpellsValid ||
		ActionBar.Presentation != EAcUiActionBarPresentation::Spell ||
		!ActionBar.Tabs.IsValidIndex(ActionBar.ActiveTab))
	{
		return false;
	}
	const FAcUiActionBarTab& Tab = ActionBar.Tabs[ActionBar.ActiveTab];
	return Tab.Spells.IsValidIndex(SlotIndex) && Subsystem != nullptr &&
		Subsystem->RequestSpellSelection(Tab.Spells[SlotIndex].SpellId);
}

bool UAcUiModel::CastSelectedSpell()
{
	if (!ActionBar.bValid || !ActionBar.bSpellsValid ||
		ActionBar.Presentation != EAcUiActionBarPresentation::Spell ||
		!ActionBar.Tabs.IsValidIndex(ActionBar.ActiveTab))
	{
		return false;
	}
	if (ActionBar.Endowment.IsSelectedOn(ActionBar.ActiveTab))
	{
		// #3209: the open tab's selection is the wielded caster's spell: the caster's use, through the bar's own request.
		UAcActionBarDomain* Bar = Subsystem != nullptr ? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
		return Bar != nullptr && Bar->SendEndowmentCast();
	}
	const FAcUiActionBarTab& Tab = ActionBar.Tabs[ActionBar.ActiveTab];
	if (Tab.SelectedSpellId <= 0)
	{
		return false;
	}
	for (const FAcUiActionBarSpell& Spell : Tab.Spells)
	{
		if (Spell.SpellId == Tab.SelectedSpellId)
		{
			return CastSpell(Tab.SelectedSpellId);
		}
	}
	return false;
}

bool UAcUiModel::SetCombatPower(float Power)
{
	const bool bCombatPresentation = ActionBar.Presentation ==
		EAcUiActionBarPresentation::Melee || ActionBar.Presentation ==
		EAcUiActionBarPresentation::Missile;
	return ActionBar.bValid && ActionBar.bCombatValid && bCombatPresentation &&
		FMath::IsFinite(Power) && Power >= 0.0f && Power <= 1.0f &&
		Subsystem != nullptr && Subsystem->RequestAttackPower(Power);
}

void UAcUiModel::SetCombatHeightHeld(int32 Height, bool bHeld)
{
	if (!bHeld && Subsystem != nullptr)
	{
		Subsystem->SetCombatAttackHeld(Height, false);
		return;
	}
	const bool bCombatPresentation = ActionBar.Presentation ==
		EAcUiActionBarPresentation::Melee || ActionBar.Presentation ==
		EAcUiActionBarPresentation::Missile;
	if (Subsystem != nullptr && ActionBar.bValid && ActionBar.bCombatValid &&
		bCombatPresentation && Height >= AC_ATK_HEIGHT_HIGH && Height <= AC_ATK_HEIGHT_LOW)
	{
		Subsystem->SetCombatAttackHeld(Height, bHeld);
	}
}

FString UAcUiModel::MakeChatCommand(const FString& Text)
{
	const FString Trimmed = Text.TrimStartAndEnd();
	if (Trimmed.IsEmpty() || Trimmed[0] == TEXT('/') || Trimmed[0] == TEXT('@') ||
		Trimmed[0] == TEXT(':') || Trimmed[0] == TEXT(';'))
	{
		return Trimmed;
	}
	return TEXT("/say ") + Trimmed;
}

bool UAcUiModel::ChatCommandFits(const FString& Text)
{
	const FString Command = MakeChatCommand(Text);
	const FTCHARToUTF8 Utf8(*Command);
	return Utf8.Length() < static_cast<int32>(AC_CHAT_COMMAND_MAX);
}

void UAcUiModel::ShowLocalNotice(const FString& Text)
{
	FAcUiSystemMessage Message;
	Message.Text = Text;
	Message.ChatType = 0x1A;
	Message.bScreen = true;
	Message.bLocal = true;
	OnSystemMessage.Broadcast(Message);
}

bool UAcUiModel::SendChat(const FString& Text)
{
	return SendChatWithRecipient(Text, 0);
}

UAcUiNearby* UAcUiModel::GetNearby() const
{
	return Subsystem ? Subsystem->GetDomain<UAcUiNearby>() : nullptr;
}

UAcUiChat* UAcUiModel::GetChat() const
{
	return Subsystem ? Subsystem->GetDomain<UAcUiChat>() : nullptr;
}

UAcUiAppraisals* UAcUiModel::GetAppraisals() const
{
	return Subsystem ? Subsystem->GetDomain<UAcUiAppraisals>() : nullptr;
}

UAcUiInventory* UAcUiModel::GetInventory() const
{
	return Subsystem ? Subsystem->GetDomain<UAcUiInventory>() : nullptr;
}

UAcUiModStorage* UAcUiModel::GetModStorage() const
{
	return Subsystem ? Subsystem->GetDomain<UAcUiModStorage>() : nullptr;
}

UAcUiModHotkeys* UAcUiModel::GetModHotkeys() const
{
	return Subsystem ? Subsystem->GetDomain<UAcUiModHotkeys>() : nullptr;
}

UAcUiModLogic* UAcUiModel::GetModLogic(TSubclassOf<UAcUiModLogic> LogicClass) const
{
	const UAcUiModDomain* Mods = Subsystem ? Subsystem->GetDomain<UAcUiModDomain>() : nullptr;
	return Mods ? Mods->FindLogic(LogicClass) : nullptr;
}

void UAcUiModel::ReleaseModObject(UObject& Object)
{
	if (UAcUiNearby* Nearby = GetNearby())
	{
		Nearby->UnbindObject(&Object);
	}
	if (UAcUiChat* ModChat = GetChat())
	{
		ModChat->UnregisterAllCommands(&Object);
	}
	if (UAcUiAppraisals* Appraisals = GetAppraisals())
	{
		Appraisals->UnbindObject(&Object);
	}
	if (UAcUiInventory* ModInventory = GetInventory())
	{
		ModInventory->UnbindObject(&Object);
	}
	if (UAcUiModHotkeys* Hotkeys = GetModHotkeys())
	{
		Hotkeys->UnbindObject(&Object);
	}
}

bool UAcUiModel::SendChatWithRecipient(const FString& Text, uint32 RecipientId)
{
	const FString Command = MakeChatCommand(Text);
	if (Command.IsEmpty() || Command.Contains(TEXT("\n")) || Command.Contains(TEXT("\r")))
	{
		return false;
	}
	return Subsystem != nullptr && Subsystem->RequestChatCommand(Command, RecipientId);
}
