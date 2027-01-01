#include "AcFormalGarden.h"
#include "AcWorldStreamerRecords.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

static TAutoConsoleVariable<int32> CVarWeddingGardenTrial(
	TEXT("ac.WeddingGardenTrial"), 0,
	TEXT("Preview the handmade wedding garden in Remastered World Art. 0 keeps the current kit."));

bool AcFormalGarden::IsTrialEnabled()
{
	return CVarWeddingGardenTrial.GetValueOnGameThread() != 0;
}

bool AcFormalGarden::HasVariants(uint32 ModelId)
{
	switch (ModelId)
	{
	case Hedge:
	case Corner:
	case 0x02001961: // Bandstand
	case 0x02001963: // Seat
	case 0x02001966: // Bed
	case 0x02001967: // Topiary
	case 0x010043DE: // Paver
		return true;
	default:
		return false;
	}
}

namespace
{
	struct FGardenSite
	{
		int32 Index = 0;
		int32 Section = 0;
		int32 X = 0;
		int32 Y = 0;
		uint32 PlacementId = 0;
	};
}

static bool AreGardenNeighbours(uint32 ModelId, int32 X, int32 Y)
{
	switch (ModelId)
	{
	case 0x02001966:
		return X*X + Y*Y < 550*550;
	case AcFormalGarden::Hedge:
		return X*X + Y*Y < 260*260;
	case AcFormalGarden::Corner:
		return X*X + Y*Y < 2050*2050;
	default:
		return (X < 150 && Y < 215) || (X < 300 && Y < 60);
	}
}

// Sort in the original local frame. A streaming deadline, new actor order or a world rebase must
// never rearrange the row. The index here is zero based within the trial set.
void AcFormalGarden::ChooseRow(const TArray<FAcScenePlacement>& Placements, uint32 ModelId,
	uint32 Count, TArray<FAcGardenForms>& InOutVariants)
{
	if (Count == 0 || Count > 16)
	{
		return;
	}
	TArray<FGardenSite> Sites;
	for (int32 Index = 0; Index < Placements.Num(); ++Index)
	{
		const FAcScenePlacement& Piece = Placements[Index];
		auto AddSite = [&](int32 Section, const FVector& Local)
		{
			const FVector Position = Piece.AcPos * 100.0 + Piece.AcRot.RotateVector(Local * Piece.Scale);
			Sites.Add(FGardenSite{Index, Section, FMath::RoundToInt32(Position.X),
				FMath::RoundToInt32(Position.Y), Piece.PlacementId});
		};
		if (Piece.ModelId == ModelId)
		{
			AddSite(0, FVector::ZeroVector);
		}
		if (ModelId == Hedge && (Piece.ModelId == Hedge || Piece.ModelId == Corner))
		{
			for (int32 Arm = 0; Arm < 4; ++Arm)
			{
				const FVector Offset = HedgeSection(Piece.ModelId == Corner, Arm).GetTranslation();
				AddSite(1 + Arm, FVector(Offset.X, -Offset.Y, Offset.Z));
			}
		}
	}
	if (Sites.IsEmpty())
	{
		return;
	}
	InOutVariants.SetNum(Placements.Num());
	Sites.Sort([](const FGardenSite& A, const FGardenSite& B)
	{
		const int32 ColumnA = (A.X + 25) / 50;
		const int32 ColumnB = (B.X + 25) / 50;
		if (ColumnA != ColumnB) { return ColumnA < ColumnB; }
		if (A.Y != B.Y) { return A.Y < B.Y; }
		if (A.X != B.X) { return A.X < B.X; }
		return A.PlacementId < B.PlacementId;
	});
	int32 Frequency[16] = {};
	for (int32 Index = 0; Index < Sites.Num(); ++Index)
	{
		const FGardenSite& Site = Sites[Index];
		uint32 Available = (1u << Count) - 1u;
		int32 Last[3] = {-1, -1, -1};
		for (int32 Earlier = 0; Earlier < Index; ++Earlier)
		{
			const FGardenSite& Other = Sites[Earlier];
			const int32 X = FMath::Abs(Site.X - Other.X);
			const int32 Y = FMath::Abs(Site.Y - Other.Y);
			const uint8 Form = InOutVariants[Other.Index].Pieces[Other.Section];
			if (AreGardenNeighbours(ModelId, X, Y))
			{
				Available &= ~(1u << Form);
			}
			if (X < 50)
			{
				Last[0] = Last[1];
				Last[1] = Last[2];
				Last[2] = Form;
			}
		}
		if (Last[0] >= 0 && Last[0] == Last[2] && (Available & (Available - 1u)))
		{
			Available &= ~(1u << Last[1]);
		}
		const uint32 Seed = (Site.X * 92821u) ^ (Site.Y * 68917u);
		const uint32 Start = (Seed ^ (Seed >> 7) ^ (Seed >> 13)) % Count;
		uint32 Pick = Start;
		int32 Fewest = MAX_int32;
		for (uint32 Offset = 0; Offset < Count; ++Offset)
		{
			const uint32 Candidate = (Start + Offset) % Count;
			if ((!Available || (Available & (1u << Candidate))) && Frequency[Candidate] < Fewest)
			{
				Fewest = Frequency[Candidate];
				Pick = Candidate;
			}
		}
		++Frequency[Pick];
		InOutVariants[Site.Index].Pieces[Site.Section] = static_cast<uint8>(Pick);
	}
}

// The straight piece owns the middle two metres. An elbow owns the mitre and half a metre
// of each arm. The four remaining sections share the same two-metre mesh family in both cases.
FTransform AcFormalGarden::HedgeSection(bool bCorner, int32 Section)
{
	const int32 Offset = Section < 2 ? Section - 2 : Section - 1;
	if (bCorner && Offset > 0)
	{
		return FTransform(FRotator(0., -90., 0.), FVector(-50., 50. - 200. * Offset, 0.));
	}
	return FTransform(FVector(200. * Offset, 0., 0.));
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGardenRowTest, "Mattekar.Streaming.WeddingGarden.Row",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGardenRowTest::RunTest(const FString&)
{
	// Two hedge runs touch at the join between sections 4 and 1. Stream
	// them in both orders and check the choice across that boundary too.
	TArray<FAcScenePlacement> Runs;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FAcScenePlacement& Run = Runs.AddDefaulted_GetRef();
		Run.ModelId = AcFormalGarden::Hedge;
		Run.AcPos.X = 10. * Index;
	}
	TArray<FAcGardenForms> Forward;
	TArray<FAcGardenForms> Reverse;
	AcFormalGarden::ChooseRow(Runs, AcFormalGarden::Hedge, 5, Forward);
	Runs.Swap(0, 1);
	AcFormalGarden::ChooseRow(Runs, AcFormalGarden::Hedge, 5, Reverse);
	if (!TestEqual(TEXT("both runs chosen"), Forward.Num(), 2) ||
		!TestEqual(TEXT("both runs chosen after reload"), Reverse.Num(), 2))
	{
		return false;
	}
	constexpr int32 Sections[] = {1, 2, 0, 3, 4};
	int32 Previous = INDEX_NONE;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		for (const int32 Section : Sections)
		{
			const uint8 Form = Forward[Index].Pieces[Section];
			TestTrue(TEXT("neighbours differ"), Form != Previous);
			TestEqual(TEXT("same form after reload"), Form, Reverse[1 - Index].Pieces[Section]);
			Previous = Form;
		}
	}
	return true;
}
#endif
