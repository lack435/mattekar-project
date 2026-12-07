#include "AcEffectEstimates.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Util/AcManifest.h"

#include "Algo/BinarySearch.h"

/** The category key of a spell with no category: its own id, marked so it never meets a real category. */
static uint64 AcEstimateKey(const AcEffectEstimates::FSpell& Spell)
{
	return Spell.Category != 0u ? static_cast<uint64>(Spell.Category) : ((uint64{1} << 32) | Spell.SpellId);
}

bool AcEffectEstimates::FSpellTable::LoadFromJson(const FString& Text, FString& OutError)
{
	Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("not JSON");
		return false;
	}
	FString Schema;
	if (!Root->TryGetStringField(TEXT("schema"), Schema) || Schema != TEXT("mattekar.datpipe.spell-effects.v1"))
	{
		OutError = FString::Printf(TEXT("unexpected schema '%s'"), *Schema);
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (!Root->TryGetArrayField(TEXT("spells"), Entries))
	{
		OutError = TEXT("no 'spells'");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Entries)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(Object))
		{
			Reset();
			OutError = TEXT("a spell is not an object");
			return false;
		}
		FSpell Spell;
		double Id = 0.0;
		double Number = 0.0;
		if (!(*Object)->TryGetNumberField(TEXT("id"), Id) || Id <= 0.0 || !(*Object)->TryGetStringField(TEXT("name"), Spell.Name))
		{
			Reset();
			OutError = TEXT("a spell has no id or name");
			return false;
		}
		Spell.SpellId = static_cast<uint32>(Id);
		Spell.Category = (*Object)->TryGetNumberField(TEXT("category"), Number) ? static_cast<uint32>(Number) : 0u;
		Spell.Power = (*Object)->TryGetNumberField(TEXT("power"), Number) ? static_cast<int32>(Number) : 0;
		Spell.DurationSeconds = (*Object)->TryGetNumberField(TEXT("duration"), Number) && FMath::IsFinite(Number) ? Number : 0.0;
		Spell.TargetEffect = (*Object)->TryGetNumberField(TEXT("target_effect"), Number) ? static_cast<uint32>(Number) : 0u;
		Spell.Bitfield = (*Object)->TryGetNumberField(TEXT("bitfield"), Number) ? static_cast<uint32>(Number) : 0u;
		Spell.IconId = (*Object)->TryGetNumberField(TEXT("icon"), Number) ? static_cast<uint32>(Number) : 0u;
		// #2345 S2: an export before these fields knows neither (0: unknown).
		Spell.Speed = (*Object)->TryGetNumberField(TEXT("speed"), Number) && FMath::IsFinite(Number)
			? static_cast<float>(Number) : 0.0f;
		Spell.School = (*Object)->TryGetNumberField(TEXT("school"), Number) ? static_cast<uint32>(Number) : 0u;
		Add(Spell);
	}
	return true;
}

bool AcEffectEstimates::FSpellTable::LoadFromFile(const FString& Path, FString& OutError)
{
	Reset();
	FString Text;
	if (!AcUtil::LoadBoundedJsonText(Path, MaxFileBytes, 8, Text, OutError))
	{
		return false;
	}
	return LoadFromJson(Text, OutError);
}

void AcEffectEstimates::FSpellTable::Add(const FSpell& Spell)
{
	const bool bKnown = Spells.Contains(Spell.SpellId);
	Spells.Add(Spell.SpellId, Spell);
	if (!bKnown && Spell.IsObservable())
	{
		TArray<uint32>& SpellsPlayingIt = ByTargetEffect.FindOrAdd(Spell.TargetEffect);
		SpellsPlayingIt.Insert(Spell.SpellId, Algo::LowerBound(SpellsPlayingIt, Spell.SpellId));
	}
	if (const uint32* Existing = ByName.Find(Spell.Name))
	{
		if (*Existing < Spell.SpellId)
		{
			return; // the first by id keeps the name
		}
	}
	ByName.Add(Spell.Name, Spell.SpellId);
}

void AcEffectEstimates::FSpellTable::Reset()
{
	Spells.Reset();
	ByName.Reset();
	ByTargetEffect.Reset();
}

const AcEffectEstimates::FSpell* AcEffectEstimates::FSpellTable::FindByName(const FString& Name) const
{
	const uint32* Id = ByName.Find(Name);
	return Id ? Spells.Find(*Id) : nullptr;
}

/** "A, B, and C" / "A and B" / "A" as the names; a name holding " and " is split by the book, which knows the spells. */
static TArray<FString> AcSplitDispelList(const FString& List)
{
	TArray<FString> Parts;
	List.ParseIntoArray(Parts, TEXT(", "), true);
	TArray<FString> Names;
	for (FString& Part : Parts)
	{
		Part.TrimStartAndEndInline();
		Part.RemoveFromStart(TEXT("and "));
		if (!Part.IsEmpty())
		{
			Names.Add(Part);
		}
	}
	return Names;
}

AcEffectEstimates::FParsedLine AcEffectEstimates::ParseLine(const FString& Line, TFunctionRef<bool(const FString&)> IsSpellName)
{
	FParsedLine Parsed;
	FString Text = Line.TrimStartAndEnd();
	Text.RemoveFromEnd(TEXT("."));
	if (Text == TEXT("Your spell fizzled"))
	{
		Parsed.Kind = ELineKind::Fizzle;
		return Parsed;
	}
	static const FString ResistsTail = TEXT(" resists your spell");
	if (Text.EndsWith(ResistsTail, ESearchCase::CaseSensitive))
	{
		Parsed.Kind = ELineKind::Resist;
		Parsed.TargetName = Text.LeftChop(ResistsTail.Len());
		return Parsed;
	}
	static const FString CastHead = TEXT("You cast ");
	if (!Text.StartsWith(CastHead, ESearchCase::CaseSensitive))
	{
		return Parsed;
	}
	const FString Rest = Text.Mid(CastHead.Len());
	static const FString On = TEXT(" on ");
	int32 Split = INDEX_NONE;
	for (int32 From = 0;;)
	{
		const int32 At = Rest.Find(On, ESearchCase::CaseSensitive, ESearchDir::FromStart, From);
		if (At == INDEX_NONE)
		{
			break;
		}
		if (IsSpellName(Rest.Left(At)))
		{
			Split = At;
			break;
		}
		From = At + 1;
	}
	if (Split == INDEX_NONE)
	{
		return Parsed; // an unknown spell, or a cast on no one ("You cast Strength Self I")
	}
	Parsed.SpellName = Rest.Left(Split);
	FString After = Rest.Mid(Split + On.Len());
	if (After == TEXT("yourself") || After.StartsWith(TEXT("yourself,"), ESearchCase::CaseSensitive))
	{
		return FParsedLine(); // your own effects are the bridge's, not an estimate
	}
	static const FString Dispel = TEXT(" and dispel: ");
	static const FString SurpassedBy = TEXT(", but it is surpassed by ");
	static const FString Refreshing = TEXT(", refreshing ");
	static const FString Surpassing = TEXT(", surpassing ");
	if (const int32 At = After.Find(Dispel, ESearchCase::CaseSensitive); At != INDEX_NONE)
	{
		Parsed.Dispelled = AcSplitDispelList(After.Mid(At + Dispel.Len()));
		After = After.Left(At);
	}
	struct FTail
	{
		const FString* Marker;
		ECastOutcome Outcome;
	};
	for (const FTail& Tail : {FTail{&SurpassedBy, ECastOutcome::SurpassedBy}, FTail{&Refreshing, ECastOutcome::Refreshing},
		FTail{&Surpassing, ECastOutcome::Surpassing}})
	{
		if (const int32 At = After.Find(*Tail.Marker, ESearchCase::CaseSensitive); At != INDEX_NONE)
		{
			Parsed.Outcome = Tail.Outcome;
			Parsed.OtherSpellName = After.Mid(At + Tail.Marker->Len());
			After = After.Left(At);
			break;
		}
	}
	Parsed.TargetName = After.TrimStartAndEnd();
	if (Parsed.TargetName.IsEmpty())
	{
		return FParsedLine();
	}
	Parsed.Kind = ELineKind::Cast;
	return Parsed;
}

double AcEffectEstimates::DurationFactorFromEffect(const FSpellTable& Table, uint32 SpellId, double EffectDurationSeconds)
{
	const FSpell* Spell = Table.Find(SpellId);
	if (!Spell || Spell->DurationSeconds <= 0.0 || !FMath::IsFinite(EffectDurationSeconds) || EffectDurationSeconds <= 0.0)
	{
		return 0.0;
	}
	const double Ratio = FMath::Clamp(EffectDurationSeconds / Spell->DurationSeconds, 1.0, MaxDurationFactor);
	return FMath::Clamp(1.0 + FMath::RoundToDouble((Ratio - 1.0) / DurationAugmentationStep) * DurationAugmentationStep,
		1.0, MaxDurationFactor);
}

float AcEffectEstimates::FEstimate::Fill(double Now) const
{
	const double Duration = ExpirySeconds - StartSeconds;
	return Duration > 0.0 ? static_cast<float>(FMath::Clamp(RemainingSeconds(Now) / Duration, 0.0, 1.0)) : 0.0f;
}

void AcEffectEstimates::FBook::Apply(uint32 TargetIid, const FParsedLine& Line, const FSpellTable& Table, double Now)
{
	if (TargetIid == 0u || Line.Kind != ELineKind::Cast)
	{
		return; // a resist or a fizzle lands nothing; an unbound cast is dropped
	}
	if (!Line.Dispelled.IsEmpty())
	{
		if (TMap<uint64, FEstimate>* Entries = Targets.Find(TargetIid))
		{
			TSet<uint32> Removed;
			for (const FString& Name : Line.Dispelled)
			{
				if (const FSpell* Spell = Table.FindByName(Name))
				{
					Removed.Add(Spell->SpellId);
					continue;
				}
				// "A and B" with no comma: split it, now the spells are known.
				FString Left;
				FString Right;
				if (Name.Split(TEXT(" and "), &Left, &Right))
				{
					for (const FString& Part : {Left, Right})
					{
						if (const FSpell* Spell = Table.FindByName(Part))
						{
							Removed.Add(Spell->SpellId);
						}
					}
				}
			}
			for (auto It = Entries->CreateIterator(); It; ++It)
			{
				if (Removed.Contains(It.Value().SpellId))
				{
					It.RemoveCurrent();
				}
			}
			if (Entries->IsEmpty())
			{
				Targets.Remove(TargetIid);
			}
		}
	}
	const FSpell* Spell = Table.FindByName(Line.SpellName);
	if (!Spell || Spell->DurationSeconds <= 0.0)
	{
		return; // untimed (a dispel, a bolt): nothing new to estimate
	}
	if (Line.Outcome == ECastOutcome::SurpassedBy)
	{
		// A stronger spell stays on the target. #2345 S3: an estimate of the family weaker than it is stale (another
		// caster surpassed it unseen); it goes, as the stronger one's clock is not known.
		const FSpell* Stronger = Table.FindByName(Line.OtherSpellName);
		TMap<uint64, FEstimate>* Entries = Targets.Find(TargetIid);
		const FEstimate* Existing = Entries ? Entries->Find(AcEstimateKey(*Spell)) : nullptr;
		if (Stronger && Existing && Existing->SpellId != Stronger->SpellId && Existing->Power < Stronger->Power)
		{
			Entries->Remove(AcEstimateKey(*Spell));
			if (Entries->IsEmpty())
			{
				Targets.Remove(TargetIid);
			}
		}
		return;
	}
	// The server applied the stacking rule and the tail says how: a stronger spell surpasses (it replaces the
	// estimate), the same spell refreshes (the clock restarts), a weaker one is "surpassed by" (kept, above). A
	// landed cast with no tail over a stronger estimate means that one is already gone (another's dispel), so the
	// server's word replaces it too.
	FEstimate& Estimate = Targets.FindOrAdd(TargetIid).Add(AcEstimateKey(*Spell));
	Estimate.SpellId = Spell->SpellId;
	Estimate.Category = Spell->Category;
	Estimate.Power = Spell->Power;
	Estimate.bHarmful = Spell->IsHarmful();
	Estimate.StartSeconds = Now;
	// #2345 S3: the player's own cast lasts as long as their augmentations make it.
	Estimate.ExpirySeconds = Now + Spell->DurationSeconds * OwnDurationFactor;
	Estimate.Source = ESource::Own;
}

void AcEffectEstimates::FBook::Expire(double Now)
{
	for (auto Target = Targets.CreateIterator(); Target; ++Target)
	{
		for (auto It = Target.Value().CreateIterator(); It; ++It)
		{
			if (It.Value().ExpirySeconds <= Now)
			{
				It.RemoveCurrent();
			}
		}
		if (Target.Value().IsEmpty())
		{
			Target.RemoveCurrent();
		}
	}
}

void AcEffectEstimates::FBook::RetainTargets(const TSet<int64>& Present)
{
	for (auto It = Targets.CreateIterator(); It; ++It)
	{
		if (!Present.Contains(static_cast<int64>(It.Key())))
		{
			It.RemoveCurrent();
		}
	}
}

TArray<AcEffectEstimates::FEstimate> AcEffectEstimates::FBook::GetSorted(uint32 TargetIid) const
{
	TArray<FEstimate> Sorted;
	if (const TMap<uint64, FEstimate>* Entries = Targets.Find(TargetIid))
	{
		Entries->GenerateValueArray(Sorted);
	}
	Sorted.Sort([](const FEstimate& Left, const FEstimate& Right)
	{
		if (Left.bHarmful != Right.bHarmful)
		{
			return Left.bHarmful; // harmful first (the user's decision)
		}
		if (Left.ExpirySeconds != Right.ExpirySeconds)
		{
			return Left.ExpirySeconds < Right.ExpirySeconds;
		}
		return Left.SpellId < Right.SpellId;
	});
	return Sorted;
}

bool AcEffectEstimates::FBook::HasAny(uint32 TargetIid) const
{
	const TMap<uint64, FEstimate>* Entries = Targets.Find(TargetIid);
	return Entries && !Entries->IsEmpty();
}

int32 AcEffectEstimates::LevelFromSpeed(float Speed)
{
	// The first scarab's scale (re/offsets/chat.md "Estimated effects"): lead I 0.05, iron II 0.2, copper III 0.4,
	// silver IV 0.5, gold V 0.6; pyreal VI, platinum VII and mana VIII all 1.0.
	static constexpr float Speeds[HighestExactLevel] = {0.05f, 0.2f, 0.4f, 0.5f, 0.6f};
	static constexpr float Tolerance = 0.02f;
	for (int32 Index = 0; Index < HighestExactLevel; ++Index)
	{
		if (FMath::Abs(Speed - Speeds[Index]) <= Tolerance)
		{
			return Index + 1;
		}
	}
	return FMath::Abs(Speed - 1.0f) <= Tolerance ? SixOrHigherLevel : 0;
}

AcEffectEstimates::FObservation AcEffectEstimates::ResolveObserved(const FSpellTable& Table, uint32 ScriptType,
	float Speed, bool bHarmfulOnly)
{
	FObservation Observation;
	const TArray<uint32>* Candidates = Table.FindByTargetEffect(ScriptType);
	if (!Candidates)
	{
		return Observation; // not a timed spell's effect (a fizzle, a projectile, an emote)
	}
	Observation.Level = LevelFromSpeed(Speed);
	TSet<uint64> Families;
	const FSpell* Shortest = nullptr;
	for (const uint32 SpellId : *Candidates)
	{
		const FSpell* Spell = Table.Find(SpellId);
		if (!Spell)
		{
			continue;
		}
		// A known speed must match the seen level; an unknown one (an older export) cannot rule the spell out.
		if (Observation.Level != 0 && Spell->Speed > 0.0f && LevelFromSpeed(Spell->Speed) != Observation.Level)
		{
			continue;
		}
		if (bHarmfulOnly && !Spell->IsHarmful())
		{
			// #2345 S3: a buff plays this script too, so on a player it may be a buff, and another's buffs on players
			// stay hidden: no guess at all, rather than a buff shown as a debuff.
			return FObservation();
		}
		Families.Add(AcEstimateKey(*Spell));
		if (!Shortest || Spell->DurationSeconds < Shortest->DurationSeconds ||
			(Spell->DurationSeconds == Shortest->DurationSeconds && Spell->SpellId < Shortest->SpellId))
		{
			Shortest = Spell;
		}
	}
	if (!Shortest)
	{
		return Observation;
	}
	Observation.SpellId = Shortest->SpellId;
	Observation.OtherFamilies = Families.Num() - 1;
	// One family: its own key, so an own cast of it and this meet under the stacking rule. Several: one key for the
	// script, so a second sighting of it refreshes the one guess rather than adding another.
	Observation.Key = Families.Num() == 1 ? AcEstimateKey(*Shortest) : ((uint64{2} << 32) | ScriptType);
	return Observation;
}

void AcEffectEstimates::FBook::ApplyObserved(uint32 TargetIid, const FObservation& Observation, const FSpellTable& Table,
	double Now)
{
	const FSpell* Spell = TargetIid != 0u && Observation.IsValid() ? Table.Find(Observation.SpellId) : nullptr;
	if (!Spell || Spell->DurationSeconds <= 0.0)
	{
		return;
	}
	TMap<uint64, FEstimate>& Entries = Targets.FindOrAdd(TargetIid);
	if (FEstimate* Existing = Entries.Find(Observation.Key))
	{
		if (Existing->Power > Spell->Power)
		{
			return; // a weaker cast: the server kept the stronger, and its script plays all the same
		}
		if (Existing->SpellId == Spell->SpellId && Existing->Source == ESource::Own)
		{
			// The spell the player cast, again: the clock restarts and the estimate keeps its exact name.
			Existing->StartSeconds = Now;
			Existing->ExpirySeconds = Now + Spell->DurationSeconds * OwnDurationFactor;
			return;
		}
	}
	FEstimate& Estimate = Entries.Add(Observation.Key);
	Estimate.SpellId = Spell->SpellId;
	Estimate.Category = Spell->Category;
	Estimate.Power = Spell->Power;
	Estimate.bHarmful = Spell->IsHarmful();
	Estimate.StartSeconds = Now;
	Estimate.ExpirySeconds = Now + Spell->DurationSeconds;
	Estimate.Source = ESource::Observed;
	Estimate.ObservedLevel = Observation.Level;
	Estimate.OtherFamilies = Observation.OtherFamilies;
}

void AcEffectEstimates::FBook::ApplySurpassingSighting(uint32 TargetIid, const FObservation& Observation,
	const FSpellTable& Table)
{
	const FSpell* Spell = Observation.IsValid() ? Table.Find(Observation.SpellId) : nullptr;
	TMap<uint64, FEstimate>* Entries = Spell ? Targets.Find(TargetIid) : nullptr;
	const FEstimate* Existing = Entries ? Entries->Find(Observation.Key) : nullptr;
	if (!Existing || Existing->Source != ESource::Own || Existing->Power >= Spell->Power)
	{
		return; // nothing of the player's there, or a weaker or equal cast (the server kept the player's)
	}
	Entries->Remove(Observation.Key);
	if (Entries->IsEmpty())
	{
		Targets.Remove(TargetIid);
	}
}

void AcEffectEstimates::FBook::ApplyDispelScript(uint32 TargetIid, uint32 ScriptType, const FSpellTable& Table)
{
	uint32 School = 0u;
	if (ScriptType == DispelLifeScript)
	{
		School = LifeSchool;
	}
	else if (ScriptType == DispelCreatureScript)
	{
		School = CreatureSchool;
	}
	else if (ScriptType != DispelAllScript)
	{
		return;
	}
	TMap<uint64, FEstimate>* Entries = Targets.Find(TargetIid);
	if (!Entries)
	{
		return;
	}
	// Which spells went is not on the wire; the estimates of that school go (an own dispel's line names them instead).
	for (auto It = Entries->CreateIterator(); It; ++It)
	{
		const FSpell* Spell = Table.Find(It.Value().SpellId);
		if (School == 0u || (Spell && Spell->School == School))
		{
			It.RemoveCurrent();
		}
	}
	if (Entries->IsEmpty())
	{
		Targets.Remove(TargetIid);
	}
}

void AcEffectEstimates::FCastPairing::AddScript(const FScriptSighting& Script)
{
	if (Scripts.Num() >= MaxScripts)
	{
		Scripts.RemoveAt(0);
	}
	Scripts.Add(Script);
}

void AcEffectEstimates::FCastPairing::Resolve(double Now, TFunctionRef<const FString*(uint32)> NameOf,
	TArray<TPair<uint32, FPendingCast>>& OutCasts, TArray<FScriptSighting>& OutObserved)
{
	for (int32 CastIndex = 0; CastIndex < Casts.Num();)
	{
		const FPendingCast& Cast = Casts[CastIndex];
		// Only a script seen within the window of the line, either side (a line can reach the reader a tick after its
		// script): a sighting held across a stalled tick is someone else's, never this cast's.
		const auto IsCandidate = [&Cast](const FScriptSighting& Script)
		{
			return Cast.TargetEffect != 0u && Script.ScriptType == Cast.TargetEffect &&
				FMath::Abs(Script.ArrivedSeconds - Cast.ArrivedSeconds) <= WindowSeconds;
		};
		int32 Match = INDEX_NONE;
		if (Cast.bNamesCreature)
		{
			Match = Scripts.IndexOfByPredicate([&Cast, &NameOf, &IsCandidate](const FScriptSighting& Script)
			{
				const FString* Name = Script.WielderId == 0u && IsCandidate(Script) ? NameOf(Script.ObjectId) : nullptr;
				return Name && Name->Equals(Cast.Line.TargetName, ESearchCase::CaseSensitive);
			});
		}
		else
		{
			// #2661: an item spell names the item, not the creature: the script on the wielded item of a creature the
			// cast may have been issued on (a recent selection) is the line's, but only when one such creature played
			// it -- two (the player switched targets mid-cast) cannot be told apart, so the line takes neither.
			uint32 Wielder = 0u;
			for (int32 Index = 0; Index < Scripts.Num(); ++Index)
			{
				const FScriptSighting& Script = Scripts[Index];
				if (Script.WielderId == 0u || !IsCandidate(Script) || !Cast.RecentSelections.Contains(Script.WielderId))
				{
					continue;
				}
				if (Wielder != 0u && Wielder != Script.WielderId)
				{
					Match = INDEX_NONE;
					break;
				}
				if (Wielder == 0u)
				{
					Wielder = Script.WielderId;
					Match = Index;
				}
			}
		}
		if (Match != INDEX_NONE)
		{
			OutCasts.Emplace(Scripts[Match].GetTargetId(), Cast);
			Scripts.RemoveAt(Match);
			Casts.RemoveAt(CastIndex);
			continue;
		}
		if (Cast.TargetEffect == 0u || Now - Cast.ArrivedSeconds >= WindowSeconds)
		{
			if (Cast.FallbackIid != 0u)
			{
				OutCasts.Emplace(Cast.FallbackIid, Cast);
			}
			Casts.RemoveAt(CastIndex);
			continue;
		}
		++CastIndex;
	}
	for (int32 ScriptIndex = 0; ScriptIndex < Scripts.Num();)
	{
		if (Now - Scripts[ScriptIndex].ArrivedSeconds >= WindowSeconds)
		{
			OutObserved.Add(Scripts[ScriptIndex]);
			Scripts.RemoveAt(ScriptIndex);
			continue;
		}
		++ScriptIndex;
	}
}

void AcEffectEstimates::FCastPairing::Reset()
{
	Casts.Reset();
	Scripts.Reset();
}

AcEffectEstimates::FIconRow AcEffectEstimates::MakeIconRow(const TArray<FEstimate>& Sorted)
{
	FIconRow Row;
	const int32 Shown = FMath::Min(Sorted.Num(), MaxIcons);
	Row.Shown.Append(Sorted.GetData(), Shown);
	Row.More = Sorted.Num() - Shown;
	return Row;
}

FString AcEffectEstimates::FormatRemaining(double Seconds)
{
	const int64 Whole = FMath::Max<int64>(0, static_cast<int64>(FMath::CeilToDouble(FMath::Max(Seconds, 0.0))));
	const int64 Hours = Whole / 3600;
	const int64 Minutes = (Whole / 60) % 60;
	const int64 Rest = Whole % 60;
	return Hours > 0 ? FString::Printf(TEXT("~%lld:%02lld:%02lld"), Hours, Minutes, Rest)
		: FString::Printf(TEXT("~%lld:%02lld"), Minutes, Rest);
}

FString AcEffectEstimates::TooltipLine(const FString& SpellName, double RemainingSeconds, ESource Source)
{
	FEstimate Estimate;
	Estimate.Source = Source;
	return TooltipLine(SpellName, RemainingSeconds, Estimate);
}

FString AcEffectEstimates::TooltipLine(const FString& SpellName, double RemainingSeconds, const FEstimate& Estimate)
{
	if (Estimate.Source == ESource::Own)
	{
		return FString::Printf(TEXT("%s -- estimated, %s left (from your cast)"), *SpellName,
			*FormatRemaining(RemainingSeconds));
	}
	FString Name = SpellName;
	if (Estimate.ObservedLevel == SixOrHigherLevel)
	{
		Name += TEXT(" or higher");
	}
	else if (Estimate.ObservedLevel == 0)
	{
		Name += TEXT(" (level unknown)");
	}
	if (Estimate.OtherFamilies > 0)
	{
		Name += FString::Printf(TEXT(" or %d other spell line%s"), Estimate.OtherFamilies,
			Estimate.OtherFamilies == 1 ? TEXT("") : TEXT("s"));
	}
	return FString::Printf(TEXT("%s -- estimated from a spell effect; level and time uncertain, %s left"), *Name,
		*FormatRemaining(RemainingSeconds));
}

uint32 AcEffectEstimates::BindTarget(const FString& TargetName, const TArray<uint32>& RecentSelections,
	const TArray<TPair<uint32, FString>>& Roster)
{
	if (TargetName.IsEmpty())
	{
		return 0u;
	}
	const auto NameOf = [&Roster](uint32 Iid) -> const FString*
	{
		const TPair<uint32, FString>* Entry = Roster.FindByPredicate(
			[Iid](const TPair<uint32, FString>& Candidate) { return Candidate.Key == Iid; });
		return Entry ? &Entry->Value : nullptr;
	};
	// The recent selections of that name: one is the cast's target; two or more (the player switched between
	// same-named creatures while the cast was in flight) cannot be told apart from the line, so it is dropped.
	uint32 Selected = 0u;
	for (const uint32 Iid : RecentSelections)
	{
		const FString* Name = Iid != 0u ? NameOf(Iid) : nullptr;
		if (Name && Name->Equals(TargetName, ESearchCase::CaseSensitive))
		{
			if (Selected != 0u && Selected != Iid)
			{
				return 0u;
			}
			Selected = Iid;
		}
	}
	if (Selected != 0u)
	{
		return Selected;
	}
	uint32 Unique = 0u;
	for (const TPair<uint32, FString>& Entry : Roster)
	{
		if (Entry.Value.Equals(TargetName, ESearchCase::CaseSensitive))
		{
			if (Unique != 0u && Unique != Entry.Key)
			{
				return 0u; // two of that name and the selection is neither: never a guess
			}
			Unique = Entry.Key;
		}
	}
	return Unique;
}
