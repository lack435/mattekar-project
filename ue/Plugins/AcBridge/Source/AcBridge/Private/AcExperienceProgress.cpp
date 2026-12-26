#include "AcExperienceProgress.h"

#include "AcShellGamepad.h"
#include "AcUiNumberFormat.h"
#include "Internationalization/Internationalization.h"

#define LOCTEXT_NAMESPACE "MattekarExperience"

FAcExperienceProgress AcExperienceProgress::Compute(int32 Level, int64 TotalXp, int64 AvailableXp,
	TConstArrayView<int64> Thresholds)
{
	FAcExperienceProgress Progress;
	Progress.Level = Level;
	Progress.TotalXp = TotalXp;
	Progress.AvailableXp = AvailableXp;
	if (Level < 0 || !Thresholds.IsValidIndex(Level))
	{
		return Progress;
	}
	if (Level == Thresholds.Num() - 1)
	{
		Progress.State = EAcExperienceState::HighestLevel;
		Progress.Fraction = 1.0;
		return Progress;
	}
	const int64 CurrentThreshold = Thresholds[Level];
	const int64 NextThreshold = Thresholds[Level + 1];
	if (NextThreshold <= CurrentThreshold)
	{
		// A table that does not rise here cannot say how far along the level is.
		return Progress;
	}
	Progress.State = EAcExperienceState::Progress;
	Progress.RequiredThisLevel = NextThreshold - CurrentThreshold;
	Progress.EarnedThisLevel = FMath::Clamp<int64>(TotalXp - CurrentThreshold, 0, Progress.RequiredThisLevel);
	Progress.Remaining = FMath::Max<int64>(NextThreshold - TotalXp, 0);
	Progress.Fraction = static_cast<double>(Progress.EarnedThisLevel) / static_cast<double>(Progress.RequiredThisLevel);
	return Progress;
}

FText AcExperienceProgress::FormatPercent(double Fraction)
{
	FNumberFormattingOptions Options;
	Options.SetMinimumFractionalDigits(1).SetMaximumFractionalDigits(1).SetRoundingMode(ERoundingMode::ToZero);
	return FText::AsPercent(FMath::Clamp(Fraction, 0.0, 1.0), &Options);
}

FAcUiRichTooltipContent AcExperienceProgress::BuildTooltip(const FAcExperienceProgress& Progress)
{
	const auto Exact = [](int64 Value) { return FText::FromString(AcUiNumberFormat::Exact(Value)); };
	FAcUiRichTooltipContent Content;
	Content.AddTitle(FText::Format(LOCTEXT("Level", "Level {0}"), FText::AsNumber(Progress.Level)));
	switch (Progress.State)
	{
	case EAcExperienceState::Progress:
		Content.AddRow(LOCTEXT("EarnedThisLevel", "Earned this level"),
			FText::Format(LOCTEXT("EarnedOf", "{0} of {1} ({2})"), Exact(Progress.EarnedThisLevel),
				Exact(Progress.RequiredThisLevel), FormatPercent(Progress.Fraction)));
		Content.AddRow(FText::Format(LOCTEXT("ToNextLevel", "XP to level {0}"), FText::AsNumber(Progress.Level + 1)),
			Exact(Progress.Remaining));
		break;
	case EAcExperienceState::HighestLevel:
		Content.AddNote(LOCTEXT("HighestLevel", "Highest level reached"), EAcUiTone::Positive);
		break;
	default:
		Content.AddNote(LOCTEXT("Unknown", "XP to the next level isn't known."), EAcUiTone::Warning);
		break;
	}
	Content.AddSeparator();
	Content.AddRow(LOCTEXT("TotalXp", "Total XP"), Exact(Progress.TotalXp));
	Content.AddRow(LOCTEXT("UnassignedXp", "Unassigned XP"), Exact(Progress.AvailableXp));
	return Content;
}

FAcLuminanceProgress AcExperienceProgress::ComputeLuminance(int64 Available, int64 Maximum)
{
	FAcLuminanceProgress Luminance;
	Luminance.bUnlocked = Maximum > 0;
	Luminance.Available = FMath::Max<int64>(0, Available);
	Luminance.Maximum = FMath::Max<int64>(0, Maximum);
	if (Luminance.bUnlocked)
	{
		Luminance.Fraction = FMath::Clamp(static_cast<double>(Luminance.Available) / static_cast<double>(Luminance.Maximum),
			0.0, 1.0);
	}
	return Luminance;
}

FAcExperienceBarShape AcExperienceProgress::ResolveShape(EAcExperienceBarMode Mode, const FAcExperienceProgress& Xp,
	const FAcLuminanceProgress& Luminance)
{
	FAcExperienceBarShape Shape;
	switch (Mode)
	{
	case EAcExperienceBarMode::Experience:
		Shape.bShowXp = true;
		Shape.bShowLuminance = false;
		break;
	case EAcExperienceBarMode::Luminance:
		Shape.bShowXp = false;
		Shape.bShowLuminance = true;
		break;
	default:
		Shape.bShowLuminance = Luminance.bUnlocked;
		Shape.bShowXp = !Luminance.bUnlocked || Xp.State != EAcExperienceState::HighestLevel;
		break;
	}
	return Shape;
}

bool AcExperienceProgress::ShowsXpRates(const FAcExperienceProgress& Xp, const FAcProgressRates& Rates)
{
	return Xp.State != EAcExperienceState::HighestLevel || Rates.SessionXp > 0;
}

FText AcExperienceProgress::FormatDuration(double Seconds)
{
	const int64 Minutes = static_cast<int64>(FMath::Max(0.0, Seconds) / 60.0);
	if (Minutes < 1)
	{
		return LOCTEXT("UnderAMinute", "under 1m");
	}
	if (Minutes < 60)
	{
		return FText::Format(LOCTEXT("Minutes", "{0}m"), FText::AsNumber(Minutes));
	}
	return FText::Format(LOCTEXT("HoursMinutes", "{0}h {1}m"), FText::AsNumber(Minutes / 60),
		FText::AsNumber(Minutes % 60));
}

/** The rate an ETA is figured from: the last 10 minutes', else the session's (unset or zero: none). */
static double AcEtaRate(const TOptional<double>& Recent, const TOptional<double>& Session)
{
	if (Recent.IsSet() && Recent.GetValue() > 0.0)
	{
		return Recent.GetValue();
	}
	return Session.IsSet() && Session.GetValue() > 0.0 ? Session.GetValue() : 0.0;
}

/** Seconds to earn Remaining at PerHour (none: negative). */
static double AcEtaSeconds(int64 Remaining, double PerHour)
{
	return PerHour > 0.0 && Remaining > 0 ? static_cast<double>(Remaining) / PerHour * 3600.0 : -1.0;
}

static FText AcRateText(const TOptional<double>& PerHour)
{
	return PerHour.IsSet() ? FText::FromString(AcUiNumberFormat::Exact(FMath::RoundToInt64(PerHour.GetValue())))
		: LOCTEXT("RateNotYet", "--");
}

FAcUiRichTooltipContent AcExperienceProgress::BuildBarTooltip(const FAcExperienceProgress& Xp,
	const FAcLuminanceProgress& Luminance, const FAcProgressRates* Rates, bool bFullDetail)
{
	const auto Exact = [](int64 Value) { return FText::FromString(AcUiNumberFormat::Exact(Value)); };
	FAcUiRichTooltipContent Content = BuildTooltip(Xp);
	if (Luminance.bUnlocked)
	{
		const FText Banked = FText::Format(LOCTEXT("LuminanceOf", "{0} of {1} ({2})"), Exact(Luminance.Available),
			Exact(Luminance.Maximum), FormatPercent(Luminance.Fraction));
		if (bFullDetail)
		{
			Content.AddSection(LOCTEXT("LuminanceSection", "Luminance"));
			Content.AddRow(LOCTEXT("LuminanceBanked", "Banked"), Banked);
		}
		else
		{
			Content.AddRow(LOCTEXT("LuminanceRow", "Luminance"), Banked);
		}
		if (Luminance.IsFull())
		{
			Content.AddNote(LOCTEXT("LuminanceFull",
				"Your luminance bank is full. Luminance you earn now is lost until you spend some."), EAcUiTone::Warning);
		}
	}
	// The bar is a thin strip a pointer crosses on its way about the HUD: the session's block waits for Ctrl, so a
	// passing hover shows a small tooltip.
	if (Rates && !bFullDetail)
	{
		Content.AddNote(AcShellGamepad::ForDevice(LOCTEXT("HoldCtrlForSession", "Hold Ctrl for this session's rates."),
				LOCTEXT("PressStickForSession", "Press the right stick for this session's rates.")), EAcUiTone::Muted,
			AcShellGamepad::ForDevice(LOCTEXT("HoldCtrlKey", "Ctrl"), LOCTEXT("PressStickKey", "right stick")));
	}
	if (Rates && bFullDetail)
	{
		Content.AddSection(LOCTEXT("SessionSection", "This session"));
		Content.AddRow(LOCTEXT("SessionTime", "Time"), FormatDuration(Rates->SessionSeconds));
		if (ShowsXpRates(Xp, *Rates))
		{
			Content.AddRow(LOCTEXT("SessionXp", "XP earned"), Exact(Rates->SessionXp));
			Content.AddRow(LOCTEXT("XpRecent", "XP per hour, last 10 min"), AcRateText(Rates->RecentXpPerHour));
			Content.AddRow(LOCTEXT("XpSession", "XP per hour, this session"), AcRateText(Rates->SessionXpPerHour));
			const double Eta = Xp.State == EAcExperienceState::Progress
				? AcEtaSeconds(Xp.Remaining, AcEtaRate(Rates->RecentXpPerHour, Rates->SessionXpPerHour)) : -1.0;
			if (Eta >= 0.0)
			{
				Content.AddRow(FText::Format(LOCTEXT("LevelEta", "Level {0} in"), FText::AsNumber(Xp.Level + 1)),
					FormatDuration(Eta));
			}
		}
		if (Luminance.bUnlocked)
		{
			Content.AddRow(LOCTEXT("SessionLuminance", "Luminance earned"), Exact(Rates->SessionLuminance));
			Content.AddRow(LOCTEXT("LumRecent", "Luminance per hour, last 10 min"),
				AcRateText(Rates->RecentLuminancePerHour));
			Content.AddRow(LOCTEXT("LumSession", "Luminance per hour, this session"),
				AcRateText(Rates->SessionLuminancePerHour));
			const double Eta = AcEtaSeconds(Luminance.Maximum - Luminance.Available,
				AcEtaRate(Rates->RecentLuminancePerHour, Rates->SessionLuminancePerHour));
			if (Eta >= 0.0)
			{
				Content.AddRow(LOCTEXT("BankEta", "Bank full in"), FormatDuration(Eta));
			}
		}
		Content.AddNote(AcShellGamepad::ForDevice(LOCTEXT("MenuHint", "Right-click to reset tracking or report it."),
			LOCTEXT("MenuHintPad", "Press X to reset tracking or report it.")));
	}
	return Content;
}

FString AcExperienceProgress::BuildReport(const FAcExperienceProgress& Xp, const FAcLuminanceProgress& Luminance,
	const FAcProgressRates& Rates)
{
	const auto Exact = [](int64 Value) { return AcUiNumberFormat::Exact(Value); };
	const auto Rate = [&Exact](const TOptional<double>& PerHour)
	{
		return PerHour.IsSet() ? Exact(FMath::RoundToInt64(PerHour.GetValue())) : FString(TEXT("--"));
	};
	const FString Time = FormatDuration(Rates.SessionSeconds).ToString();
	TArray<FString> Parts;
	if (ShowsXpRates(Xp, Rates))
	{
		FString Line = FString::Printf(TEXT("XP: %s in %s (%s/h, last 10 min %s/h)."), *Exact(Rates.SessionXp), *Time,
			*Rate(Rates.SessionXpPerHour), *Rate(Rates.RecentXpPerHour));
		const double Eta = Xp.State == EAcExperienceState::Progress
			? AcEtaSeconds(Xp.Remaining, AcEtaRate(Rates.RecentXpPerHour, Rates.SessionXpPerHour)) : -1.0;
		if (Eta >= 0.0)
		{
			Line += FString::Printf(TEXT(" Level %d in %s."), Xp.Level + 1, *FormatDuration(Eta).ToString());
		}
		Parts.Add(MoveTemp(Line));
	}
	if (Luminance.bUnlocked)
	{
		FString Line = FString::Printf(TEXT("Luminance: %s in %s (%s/h, last 10 min %s/h)."), *Exact(Rates.SessionLuminance),
			*Time, *Rate(Rates.SessionLuminancePerHour), *Rate(Rates.RecentLuminancePerHour));
		if (Luminance.IsFull())
		{
			Line += TEXT(" Bank full.");
		}
		else
		{
			const double Eta = AcEtaSeconds(Luminance.Maximum - Luminance.Available,
				AcEtaRate(Rates.RecentLuminancePerHour, Rates.SessionLuminancePerHour));
			if (Eta >= 0.0)
			{
				Line += FString::Printf(TEXT(" Bank full in %s."), *FormatDuration(Eta).ToString());
			}
		}
		Parts.Add(MoveTemp(Line));
	}
	return FString::Join(Parts, TEXT(" "));
}

#undef LOCTEXT_NAMESPACE
