#include "AcExperienceProgress.h"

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

#undef LOCTEXT_NAMESPACE
