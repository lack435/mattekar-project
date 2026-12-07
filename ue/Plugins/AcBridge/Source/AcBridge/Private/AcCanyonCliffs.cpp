#include "AcCanyonRelief.h"
#include "AcCanyonRandom.h"

namespace
{
	struct FCourse
	{
		double Level = 0.;
		double Thickness = 0.;
		double Phase = 0.;
		double Hardness = 0.;
	};
	struct FContour
	{
		double Fraction = 0.;
		FVector First = FVector::ZeroVector;
		FVector Last = FVector::ZeroVector;
	};
}

static const TArray<FCourse>& CanyonCourses()
{
	static const TArray<FCourse> Courses = []
	{
		TArray<FCourse> Result;
		FAcCanyonRandom Random(609);
		for (double Level = 0.; Level < 337.;)
		{
			FCourse Course;
			Course.Level = Level;
			Course.Thickness = Random.Uniform(2.1, 5.6);
			Course.Phase = Random.Uniform(0., 90.);
			Course.Hardness = Random.Uniform(.68, 1.15);
			Result.Add(Course);
			Level += Course.Thickness + Random.Uniform(.65, 3.8);
		}
		return Result;
	}();
	return Courses;
}

static const FVector2D CanyonProfile[] = {{0.,-.09},{.075,.015},{.16,.14},{.22,.060},{.29,.15},
	{.53,.22},{.75,.27},{.83,.30},{.91,.17},{.96,.035},{1.,-.09}};

static void FitCourse(const FCourse& Course, const FVector (&Corners)[3], const double (&Heights)[3],
	double Low, double High, const FVector2D& Origin, double Grade, FProcMeshSection& Section)
{
	const double Start = FMath::Max(0., (Low - Course.Level) / Course.Thickness);
	const double End = FMath::Min(1., (High - Course.Level) / Course.Thickness);
	TArray<double, TInlineAllocator<16>> Rows = {Start, End};
	for (const FVector2D& Point : CanyonProfile)
	{
		if (Point.X > Start && Point.X < End) { Rows.Add(Point.X); }
	}
	for (double Z : Heights)
	{
		const double T = (Z - Course.Level) / Course.Thickness;
		if (T > Start && T < End) { Rows.AddUnique(T); }
	}
	Rows.Sort();
	TArray<FContour, TInlineAllocator<16>> Contours;
	double Width = 0.;
	double Depth = 0.;
	double Longest = 0.;
	for (double T : Rows)
	{
		const double Z = Course.Level + Course.Thickness*T;
		TArray<FVector, TInlineAllocator<3>> Hits;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const int32 Next = (Index + 1) % 3;
			const double A = Heights[Index];
			const double B = Heights[Next];
			if (FMath::Abs(A-B) > 1.e-8 && Z >= FMath::Min(A,B)-1.e-8 && Z <= FMath::Max(A,B)+1.e-8)
			{
				Hits.Add(FMath::Lerp(Corners[Index], Corners[Next], (Z-A)/(B-A)));
			}
		}
		if (Hits.IsEmpty()) { continue; }
		FContour Line{T, Hits[0], Hits[0]};
		double MaxDistance = 0.;
		for (int32 A = 0; A < Hits.Num(); ++A)
		{
			for (int32 B = A+1; B < Hits.Num(); ++B)
			{
				const double Distance = FVector::Dist2D(Hits[A], Hits[B]);
				if (Distance > MaxDistance)
				{
					Line.First = Hits[A];
					Line.Last = Hits[B];
					MaxDistance = Distance;
				}
			}
		}
		Width = FMath::Max(Width, FMath::Abs(Line.Last.X-Line.First.X));
		Depth = FMath::Max(Depth, FMath::Abs(Line.Last.Y-Line.First.Y));
		Longest = FMath::Max(Longest, MaxDistance);
		Contours.Add(Line);
	}
	if (Contours.Num() < 2) { return; }
	const int32 Along = FMath::Max(1, FMath::CeilToInt(Longest / .66));
	TArray<int32, TInlineAllocator<256>> Indices;
	TArray<bool, TInlineAllocator<256>> Exposed;
	for (FContour Line : Contours)
	{
		if (Width > Depth ? Line.First.X > Line.Last.X : Line.First.Y > Line.Last.Y)
		{
			Swap(Line.First, Line.Last);
		}
		const double T = Line.Fraction;
		double Profile = CanyonProfile[0].Y;
		for (int32 Index = 1; Index < UE_ARRAY_COUNT(CanyonProfile); ++Index)
		{
			const FVector2D A = CanyonProfile[Index-1];
			const FVector2D B = CanyonProfile[Index];
			if (T <= B.X + 1.e-6)
			{
				Profile = FMath::Lerp(A.Y, B.Y, (T-A.X)/(B.X-A.X));
				break;
			}
		}
		for (int32 Index = 0; Index <= Along; ++Index)
		{
			FVector Position = FMath::Lerp(Line.First, Line.Last, double(Index)/Along);
			const double X = Position.X + Origin.X;
			const double Y = Position.Y + Origin.Y;
			const double Strike = .76*X + .65*Y;
			const double Cross = .65*X - .76*Y;
			const double K = Strike*.113 + Course.Phase + .21*FMath::Sin(Cross*.21+Course.Phase) + .11*T;
			const double M = Cross*.092 - Course.Phase + .27*FMath::Sin(Strike*.13-Course.Phase) - .19*T;
			const double D = FMath::Min(FMath::Abs(K-FMath::RoundToDouble(K))*8.85, FMath::Abs(M-FMath::RoundToDouble(M))*10.87);
			const double Wear = .5 + .5*FMath::Sin(.42*Strike+.31*Cross+Course.Phase+.5*T);
			const double Joint = FMath::SmoothStep(.045, .34+.57*T*Wear, D);
			const double Patch = .61 + .27*FMath::Sin(.075*Strike+Course.Phase) + .20*FMath::Sin(.141*Cross-Course.Phase);
			const double Edge = FMath::Min(FMath::Min(Position.X,192.-Position.X), FMath::Min(Position.Y,192.-Position.Y));
			const double Fade = FMath::SmoothStep(0.,4.,Edge)*FMath::SmoothStep(1.35,1.95,Grade);
			const double Relief = -.04 + Fade*FMath::SmoothStep(.14,.81,Patch)*Joint*(Profile*Course.Hardness*(.75+.34*Wear)+.04);
			Position.Z += Relief*FMath::Min(2.6, FMath::Sqrt(1.+Grade*Grade));
			const FLinearColor Color(.30+.53*Wear, FMath::Clamp((1.-Joint)*.82+(1.-FMath::SmoothStep(.07,.31,T))*.79,0.,1.), T, 1.);
			Indices.Add(AcCanyonRelief::Vertex(Section, Position, Color));
			Exposed.Add(Relief >= -.002);
		}
	}
	const auto Draw = [&](int32 A, int32 B, int32 C)
	{
		if (!Exposed[A] && !Exposed[B] && !Exposed[C]) { return; }
		A = Indices[A];
		B = Indices[B];
		C = Indices[C];
		const FVector& P = Section.ProcVertexBuffer[A].Position;
		const FVector& Q = Section.ProcVertexBuffer[B].Position;
		const FVector& R = Section.ProcVertexBuffer[C].Position;
		const double Winding = (Q.X-P.X)*(R.Y-P.Y) - (Q.Y-P.Y)*(R.X-P.X);
		if (FMath::Abs(Winding) > .0001)
		{
			AcCanyonRelief::Triangle(Section, A, Winding < 0. ? B : C, Winding < 0. ? C : B);
		}
	};
	for (int32 Row = 0; Row < Contours.Num()-1; ++Row)
	{
		for (int32 Column = 0; Column < Along; ++Column)
		{
			const int32 A = Row*(Along+1)+Column;
			const int32 B = A+Along+1;
			Draw(A, A+1, B);
			Draw(A+1, B+1, B);
		}
	}
}

static void CliffTriangle(const FVector& A, const FVector& B, const FVector& C,
	const FVector2D& Origin, double Grade, FProcMeshSection& Section)
{
	const FVector Corners[] = {A,B,C};
	double Heights[3]{};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const double X = Origin.X + Corners[Index].X;
		const double Y = Origin.Y + Corners[Index].Y;
		Heights[Index] = Corners[Index].Z - .025*X + .017*Y + 1.16*FMath::Sin(.054*Y+.032*X)
			+ .37*FMath::Sin(.14*X-.112*Y) + .17*FMath::Sin(.27*Y+.084*X);
	}
	const double Low = FMath::Min3(Heights[0], Heights[1], Heights[2]);
	const double High = FMath::Max3(Heights[0], Heights[1], Heights[2]);
	for (const FCourse& Course : CanyonCourses())
	{
		if (Course.Level >= High) { break; }
		if (Course.Level + Course.Thickness > Low)
		{
			FitCourse(Course, Corners, Heights, Low, High, Origin, Grade, Section);
		}
	}
}

void AcCanyonRelief::BuildCliffs(uint32 Word, const FAcCanyonGround& Ground, const FAcCanyonTile& BorderFields, FProcMeshSection& OutSection)
{
	const FVector2D Origin((Word >> 8)*192.-5952., 24384.-((Word & 255)+1)*192.);
	const auto Eligible = [&](int32 X, int32 Y)
	{
		constexpr int32 Width = FAcCanyonTile::Resolution + 4;
		return BorderFields.Weight[(2 + Y*2/3)*Width + 2 + X*2/3] >= 254;
	};
	for (int32 X = 0; X < 192; X += 24)
	{
		for (int32 Y = 0; Y < 192; Y += 24)
		{
			if (!Eligible(X,Y) || !Eligible(X+24,Y) || !Eligible(X,Y+24) || !Eligible(X+24,Y+24) || !Eligible(X+12,Y+12))
			{
				continue;
			}
			const FVector A(X,Y,Ground.HeightMeters(X,Y));
			const FVector B(X+24,Y,Ground.HeightMeters(X+24,Y));
			const FVector C(X+24,Y+24,Ground.HeightMeters(X+24,Y+24));
			const FVector D(X,Y+24,Ground.HeightMeters(X,Y+24));
			if (FMath::Max(FMath::Max(A.Z,B.Z),FMath::Max(C.Z,D.Z)) - FMath::Min(FMath::Min(A.Z,B.Z),FMath::Min(C.Z,D.Z)) < 17.)
			{
				continue;
			}
			const auto DrawHalf = [&](const FVector& P, const FVector& Q, const FVector& R)
			{
				const FVector Normal = FVector::CrossProduct(Q-P,R-P);
				const double Grade = Normal.Size2D() / FMath::Abs(Normal.Z);
				if (Grade < 1.35) { return; }
				const FVector PQ = (P+Q)*.5, QR = (Q+R)*.5, RP = (R+P)*.5;
				CliffTriangle(P,PQ,RP,Origin,Grade,OutSection);
				CliffTriangle(PQ,Q,QR,Origin,Grade,OutSection);
				CliffTriangle(RP,QR,R,Origin,Grade,OutSection);
				CliffTriangle(PQ,QR,RP,Origin,Grade,OutSection);
			};
			const double Mid = Ground.HeightMeters(X+12,Y+12);
			if (FMath::Abs(A.Z+C.Z-2*Mid) <= FMath::Abs(B.Z+D.Z-2*Mid))
			{
				DrawHalf(A,B,C);
				DrawHalf(A,C,D);
			}
			else
			{
				DrawHalf(A,B,D);
				DrawHalf(B,C,D);
			}
		}
	}
}
