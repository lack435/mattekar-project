#include "AcFloatingCombatTextModel.h"

#include "AcUiModel.h"
#include "MattekarPlayerSettings.h"

bool AcFloatingCombatText::MakeNumber(const FAcUiCombatHit& Hit, FNumber& OutNumber)
{
	FNumber Number;
	Number.bOutgoing = Hit.bOutgoing;
	Number.Name = Hit.Name;
	Number.OtherIid = Hit.OtherIid;
	if (Hit.bEvasion)
	{
		// The resisted spell's record carries retail's line as prose and no name (v114, #2174); it is
		// always on you. Any other evasion is a dodge, either way.
		Number.Tone = ETone::Miss;
		Number.Text = Hit.bText ? TEXT("Resisted") : TEXT("Evaded");
		Number.bResist = Hit.bText;
		if (Hit.bText)
		{
			Number.bOutgoing = false;
			Number.Name.Reset();
		}
		OutNumber = MoveTemp(Number);
		return true;
	}
	if (Hit.bText || Hit.Amount < 0 || Hit.Vital != EAcUiVital::Health)
	{
		// Victim and death prose carries no amount (the user's 2(a): nothing on the killing blow); a
		// stamina or mana drain is not health (#2376, the user's 3(a)).
		return false;
	}
	Number.bCritical = Hit.bCritical;
	Number.DamageType = Hit.DamageType;
	Number.bNoDamage = Hit.Amount == 0;
	const FString Amount = FString::FromInt(Hit.Amount);
	const TCHAR* const Mark = Hit.bCritical ? TEXT("!") : TEXT("");
	if (Hit.bOutgoing)
	{
		Number.Tone = Hit.bCritical ? ETone::Critical : ETone::Outgoing;
		Number.Text = Amount + Mark;
	}
	else
	{
		// A crit takes the crit colour either way; the minus says whose loss it is.
		Number.Tone = Hit.bCritical ? ETone::Critical : ETone::Incoming;
		Number.Text = (Hit.Amount > 0 ? TEXT("-") : TEXT("")) + Amount + Mark;
	}
	OutNumber = MoveTemp(Number);
	return true;
}

bool AcFloatingCombatText::MakeNumber(const FAcUiVitalChange& Change, FNumber& OutNumber)
{
	if (Change.Vital != EAcUiVital::Health || Change.Amount <= 0)
	{
		return false;
	}
	FNumber Number;
	Number.bOutgoing = Change.bOutgoing;
	Number.Name = Change.Name;
	Number.bPeriodic = Change.bPeriodic;
	Number.bCritical = Change.bCritical && !Change.bPeriodic;
	const FString Amount = FString::FromInt(Change.Amount);
	const TCHAR* const Mark = Number.bCritical ? TEXT("!") : TEXT("");
	if (Change.bRestore)
	{
		// Healing others is outgoing (over them), being healed incoming (over you): the direction setting
		// covers heals the way it covers hits.
		Number.Tone = ETone::Heal;
		Number.Text = TEXT("+") + Amount + Mark;
	}
	else if (Change.bOutgoing)
	{
		Number.Tone = ETone::Outgoing;
		Number.Text = Amount;
	}
	else
	{
		Number.Tone = ETone::Incoming;
		Number.Text = TEXT("-") + Amount;
	}
	OutNumber = MoveTemp(Number);
	return true;
}

bool AcFloatingCombatText::MakeNumber(const FAcUiSystemMessage& Message, FNumber& OutNumber)
{
	static constexpr int32 MagicChatType = 0x07;
	if (Message.ChatType != MagicChatType)
	{
		return false;
	}
	FString Text = Message.Text.TrimStartAndEnd();
	Text.RemoveFromEnd(TEXT("."));
	static const FString ResistsTail = TEXT(" resists your spell");
	if (!Text.EndsWith(ResistsTail, ESearchCase::CaseSensitive) || Text.Len() == ResistsTail.Len())
	{
		return false;
	}
	FNumber Number;
	Number.bOutgoing = true;
	Number.bResist = true;
	Number.Tone = ETone::Miss;
	Number.Text = TEXT("Resisted");
	Number.Name = Text.LeftChop(ResistsTail.Len());
	OutNumber = MoveTemp(Number);
	return true;
}

bool AcFloatingCombatText::MakeKill(const FAcUiCombatHit& Hit, TArrayView<const FString> Candidates,
	FNumber& OutNumber)
{
	// Only the killer's line: prose from you (the victim's line, "The force of X's assault flattens you!", is
	// not outgoing), never a resist.
	if (!Hit.bText || !Hit.bOutgoing || Hit.bEvasion || Hit.Text.IsEmpty())
	{
		return false;
	}
	// v129 (#2409): a spell's killing blow names its creature (the projectile that struck it); the name is
	// then only what the line holds, if any.
	// The longest name the line holds, so "Drudge" never wins over "Drudge Skulker".
	const FString* Best = nullptr;
	for (const FString& Candidate : Candidates)
	{
		if (!Candidate.IsEmpty() && (!Best || Candidate.Len() > Best->Len()) &&
			Hit.Text.Contains(Candidate, ESearchCase::CaseSensitive))
		{
			Best = &Candidate;
		}
	}
	if (!Best && Hit.OtherIid == 0)
	{
		return false;
	}
	FNumber Number;
	Number.bOutgoing = true;
	Number.bKill = true;
	Number.OtherIid = Hit.OtherIid;
	if (Best)
	{
		Number.Name = *Best;
	}
	OutNumber = MoveTemp(Number);
	return true;
}

bool AcFloatingCombatText::IsShown(const FNumber& Number, const FFilters& Filters)
{
	if (Number.Tone == ETone::Miss && !Filters.bShowMisses)
	{
		return false;
	}
	// #2409 on you, #7374 over your target: each side's evades, hits for nothing and resists.
	const bool bHideEvades = Number.bOutgoing ? Filters.bHideEvadesOnTarget : Filters.bHideEvadesOnYou;
	const bool bHideResists = Number.bOutgoing ? Filters.bHideResistsOnTarget : Filters.bHideResistsOnYou;
	const bool bHideNoDamage = Number.bOutgoing ? Filters.bHideNoDamageOnTarget : Filters.bHideNoDamageOnYou;
	if (Number.Tone == ETone::Miss && (Number.bResist ? bHideResists : bHideEvades))
	{
		return false;
	}
	if (Number.bNoDamage && bHideNoDamage)
	{
		return false;
	}
	switch (Filters.Direction)
	{
	case EAcFloatingCombatText::OutgoingOnly: return Number.bOutgoing;
	case EAcFloatingCombatText::IncomingOnly: return !Number.bOutgoing;
	case EAcFloatingCombatText::Off: return false;
	case EAcFloatingCombatText::Both:
	default: return true;
	}
}

FName AcFloatingCombatText::ColorToken(ETone Tone, int32 DamageType)
{
	switch (Tone)
	{
	case ETone::Critical: return TEXT("color.accentStrong");
	case ETone::Incoming: return TEXT("chat.combatIncoming");
	case ETone::Miss: return TEXT("color.textMuted");
	case ETone::Heal: return TEXT("color.positive");
	case ETone::Outgoing:
	default: break;
	}
	// DAMAGE_TYPE (AcChatTabs' names): one type each; a mixed mask or a vital (health 0x80, stamina, mana)
	// has no colour of its own.
	switch (DamageType)
	{
	case 0x01: return TEXT("damage.slashing");
	case 0x02: return TEXT("damage.piercing");
	case 0x04: return TEXT("damage.bludgeoning");
	case 0x08: return TEXT("damage.cold");
	case 0x10: return TEXT("damage.fire");
	case 0x20: return TEXT("damage.acid");
	case 0x40: return TEXT("damage.lightning");
	case 0x400: return TEXT("damage.nether");
	default: return TEXT("damage.unknown");
	}
}

int64 AcFloatingCombatText::ResolveAnchor(const FNumber& Number, int64 PlayerIid, bool bFirstPerson,
	const FAcUiSelection& Selection, const FAcUiRadarState& Radar)
{
	if (!Number.bOutgoing)
	{
		return bFirstPerson ? 0 : PlayerIid;
	}
	if (Number.OtherIid > 0 && Number.OtherIid != PlayerIid)
	{
		return Number.OtherIid; // v129: the creature the spell struck, whatever is selected
	}
	if (Number.Name.IsEmpty())
	{
		return 0;
	}
	if (Selection.bValid && Selection.bHasTarget && Selection.SelectedIid != 0 &&
		Selection.Name.Equals(Number.Name, ESearchCase::CaseSensitive))
	{
		return Selection.SelectedIid;
	}
	if (!Radar.bValid)
	{
		return 0;
	}
	int64 Nearest = 0;
	double NearestDistanceSquared = 0.0;
	for (const FAcUiRadarContact& Contact : Radar.Contacts)
	{
		if (Contact.ObjectIid == 0 || Contact.ObjectIid == PlayerIid ||
			!Contact.Name.Equals(Number.Name, ESearchCase::CaseSensitive))
		{
			continue;
		}
		const double DistanceSquared = Contact.Relative.SizeSquared();
		if (Nearest == 0 || DistanceSquared < NearestDistanceSquared)
		{
			Nearest = Contact.ObjectIid;
			NearestDistanceSquared = DistanceSquared;
		}
	}
	return Nearest;
}

void AcFloatingCombatText::NoteRecentTarget(TArray<FRecentTarget>& Recent, const FString& Name, int64 Iid,
	double Seconds)
{
	if (Name.IsEmpty() || Iid == 0)
	{
		return;
	}
	Recent.RemoveAll([Iid](const FRecentTarget& Each)
	{
		return Each.Iid == Iid;
	});
	FRecentTarget Target;
	Target.Name = Name;
	Target.Iid = Iid;
	Target.Seconds = Seconds;
	Recent.Insert(MoveTemp(Target), 0);
	if (Recent.Num() > MaxRecentTargets)
	{
		Recent.SetNum(MaxRecentTargets);
	}
}

void AcFloatingCombatText::ExpireRecentTargets(TArray<FRecentTarget>& Recent, double Seconds)
{
	Recent.RemoveAll([Seconds](const FRecentTarget& Each)
	{
		return Seconds - Each.Seconds > RecentTargetSeconds;
	});
}

int64 AcFloatingCombatText::ResolveKillAnchor(const FNumber& Number, TArrayView<const FRecentTarget> Recent,
	const FRecentTarget* LastSelection, int64 PlayerIid, const FAcUiSelection& Selection,
	const FAcUiRadarState& Radar)
{
	if (Number.OtherIid > 0 && Number.OtherIid != PlayerIid)
	{
		return Number.OtherIid;
	}
	for (const FRecentTarget& Target : Recent)
	{
		if (Target.Iid != PlayerIid && Target.Name.Equals(Number.Name, ESearchCase::CaseSensitive))
		{
			return Target.Iid;
		}
	}
	if (LastSelection && LastSelection->Iid != 0 && LastSelection->Iid != PlayerIid &&
		LastSelection->Name.Equals(Number.Name, ESearchCase::CaseSensitive))
	{
		return LastSelection->Iid;
	}
	FNumber Outgoing = Number;
	Outgoing.bOutgoing = true;
	return ResolveAnchor(Outgoing, PlayerIid, false, Selection, Radar);
}

void FAcFloatingCombatTextModel::Spawn(int64 AnchorIid, const FVector& AnchorOffset,
	const AcFloatingCombatText::FNumber& Number)
{
	if (AnchorIid == 0)
	{
		return;
	}
	// Stack: a number landing while a younger one on its anchor is still near its start takes the
	// slot above the highest of them; otherwise it starts at the bottom again.
	int32 Slot = 0;
	int32 OnAnchor = 0;
	for (const FAcFloatingCombatTextEntry& Entry : Entries)
	{
		if (Entry.AnchorIid != AnchorIid)
		{
			continue;
		}
		++OnAnchor;
		if (Entry.Age < StackWindowSeconds)
		{
			Slot = FMath::Max(Slot, Entry.Slot + 1);
		}
	}
	if (OnAnchor >= MaxPerAnchor)
	{
		const int32 Oldest = Entries.IndexOfByPredicate([AnchorIid](const FAcFloatingCombatTextEntry& Entry)
		{
			return Entry.AnchorIid == AnchorIid;
		});
		Entries.RemoveAt(Oldest);
	}
	if (Entries.Num() >= MaxTotal)
	{
		Entries.RemoveAt(0);
	}
	// The slot never climbs past the cap's worth of rows.
	Slot = FMath::Min(Slot, MaxPerAnchor - 1);

	FAcFloatingCombatTextEntry& Entry = Entries.AddDefaulted_GetRef();
	Entry.AnchorIid = AnchorIid;
	Entry.bOutgoing = Number.bOutgoing;
	Entry.AnchorOffset = AnchorOffset;
	Entry.Text = Number.Text;
	Entry.Tone = Number.Tone;
	Entry.DamageType = Number.DamageType;
	Entry.bKill = Number.bKill;
	Entry.bCritical = Number.bCritical;
	Entry.bPeriodic = Number.bPeriodic;
	Entry.Life = Number.bKill ? KillLife : Number.bCritical ? CriticalLife : Life;
	Entry.Slot = Slot;
	Entry.JitterX = bJitterRight ? JitterUnits : -JitterUnits;
	bJitterRight = !bJitterRight;
}

void FAcFloatingCombatTextModel::Advance(float Seconds, float NumberTimeScale)
{
	if (Seconds <= 0.0f)
	{
		return;
	}
	ClockSeconds += Seconds;
	AcFloatingCombatText::ExpireRecentTargets(RecentTargets, ClockSeconds);
	AcFloatingCombatText::ExpireRecentTargets(RecentSelections, ClockSeconds);
	const float NumberSeconds = Seconds * FMath::Max(0.0f, NumberTimeScale);
	for (FAcFloatingCombatTextEntry& Entry : Entries)
	{
		Entry.Age += NumberSeconds;
	}
	Entries.RemoveAll([](const FAcFloatingCombatTextEntry& Entry)
	{
		return Entry.Age >= Entry.Life;
	});
}

void FAcFloatingCombatTextModel::Clear()
{
	Entries.Reset();
	RecentTargets.Reset();
	RecentSelections.Reset();
	ClockSeconds = 0.0;
	bJitterRight = true;
}

void FAcFloatingCombatTextModel::NoteTarget(const FString& Name, int64 Iid)
{
	// Keep where it was last seen across the re-note (NoteRecentTarget replaces the entry).
	const AcFloatingCombatText::FRecentTarget* Known = FindRecentTarget(Iid);
	const FVector WorldHead = Known ? Known->WorldHead : FVector::ZeroVector;
	const bool bHasWorldHead = Known && Known->bHasWorldHead;
	AcFloatingCombatText::NoteRecentTarget(RecentTargets, Name, Iid, ClockSeconds);
	if (bHasWorldHead)
	{
		SetTargetHead(Iid, WorldHead);
	}
}

void FAcFloatingCombatTextModel::SetTargetHead(int64 Iid, const FVector& WorldHead)
{
	for (AcFloatingCombatText::FRecentTarget& Target : RecentTargets)
	{
		if (Target.Iid == Iid)
		{
			Target.WorldHead = WorldHead;
			Target.bHasWorldHead = true;
		}
	}
}

const AcFloatingCombatText::FRecentTarget* FAcFloatingCombatTextModel::FindRecentTarget(int64 Iid) const
{
	return RecentTargets.FindByPredicate([Iid](const AcFloatingCombatText::FRecentTarget& Target)
	{
		return Target.Iid == Iid;
	});
}

void FAcFloatingCombatTextModel::NoteSelection(const FString& Name, int64 Iid, const FVector& WorldHead)
{
	if (Name.IsEmpty() || Iid == 0)
	{
		return;
	}
	AcFloatingCombatText::NoteRecentTarget(RecentSelections, Name, Iid, ClockSeconds);
	RecentSelections[0].WorldHead = WorldHead;
	RecentSelections[0].bHasWorldHead = true;
}

const AcFloatingCombatText::FRecentTarget* FAcFloatingCombatTextModel::FindKnownTarget(int64 Iid) const
{
	if (const AcFloatingCombatText::FRecentTarget* Hit = FindRecentTarget(Iid))
	{
		return Hit;
	}
	return RecentSelections.FindByPredicate([Iid](const AcFloatingCombatText::FRecentTarget& Target)
	{
		return Target.Iid == Iid;
	});
}

const AcFloatingCombatText::FRecentTarget* FAcFloatingCombatTextModel::GetLastSelection() const
{
	return RecentSelections.IsEmpty() ? nullptr : &RecentSelections[0];
}

void FAcFloatingCombatTextModel::SpawnAtWorld(int64 AnchorIid, const FVector& WorldPoint,
	const AcFloatingCombatText::FNumber& Number)
{
	if (AnchorIid == 0)
	{
		return;
	}
	Spawn(AnchorIid, WorldPoint, Number); // always appends
	Entries.Last().bWorldFixed = true;
}

FAcFloatingCombatTextPose FAcFloatingCombatTextModel::PoseFor(const FAcFloatingCombatTextEntry& Entry)
{
	FAcFloatingCombatTextPose Pose;
	const float Progress = Entry.Life > 0.0f ? FMath::Clamp(Entry.Age / Entry.Life, 0.0f, 1.0f) : 1.0f;
	// Ease-out: quick off its start, slowing as it fades.
	const float Rise = 1.0f - FMath::Square(1.0f - Progress);
	if (Entry.bKill)
	{
		// A skull stands centred over the head, over its nameplate, and drifts up a little.
		Pose.Offset = FVector2f(0.0f, -(KillLiftUnits + Rise * KillRiseUnits));
	}
	else if (Entry.bOutgoing)
	{
		Pose.Offset = FVector2f(Entry.JitterX, -(static_cast<float>(Entry.Slot) * SlotUnits + Rise * RiseUnits));
	}
	else
	{
		// #2409 (review 25): a number on you hangs from your legs and falls, its stack growing downward, so it
		// never meets the numbers you deal over the target's head.
		Pose.Offset = FVector2f(Entry.JitterX, static_cast<float>(Entry.Slot) * SlotUnits + Rise * RiseUnits);
		Pose.bBelowAnchor = true;
	}
	const float FadeStart = 1.0f - FadeShare;
	Pose.Opacity = Progress <= FadeStart ? 1.0f : FMath::Clamp((1.0f - Progress) / FadeShare, 0.0f, 1.0f);
	if ((Entry.bCritical || Entry.bKill) && !Entry.bPeriodic && Entry.Age < CriticalPopSeconds)
	{
		Pose.Scale = FMath::Lerp(CriticalPopScale, 1.0f, Entry.Age / CriticalPopSeconds);
	}
	return Pose;
}
