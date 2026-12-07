#include "AcCinematicPath.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Math/Quat.h"
#include "Math/UnrealMathUtility.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// Reads one optional (or required) finite number. Absent and null leave InOutValue untouched.
static bool CineReadNumber(const FJsonObject& Object, const TCHAR* Field, const FString& Context,
	bool bRequired, double& InOutValue, FString& OutError)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value.IsValid() || Value->IsNull())
	{
		if (bRequired)
		{
			OutError = FString::Printf(TEXT("%s%s is required"), *Context, Field);
			return false;
		}
		return true;
	}
	if (Value->Type != EJson::Number)
	{
		OutError = FString::Printf(TEXT("%s%s must be a number"), *Context, Field);
		return false;
	}
	const double Number = Value->AsNumber();
	if (!FMath::IsFinite(Number))
	{
		OutError = FString::Printf(TEXT("%s%s is not a finite number"), *Context, Field);
		return false;
	}
	InOutValue = Number;
	return true;
}

// Reads an optional (or required) [x, y, z] of finite numbers. bOutFound reports presence.
static bool CineReadVector(const FJsonObject& Object, const TCHAR* Field, const FString& Context,
	bool bRequired, FVector& InOutValue, bool& bOutFound, FString& OutError)
{
	bOutFound = false;
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value.IsValid() || Value->IsNull())
	{
		if (bRequired)
		{
			OutError = FString::Printf(TEXT("%s%s is required"), *Context, Field);
			return false;
		}
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Value->Type != EJson::Array || !Value->TryGetArray(Items) || !Items || Items->Num() != 3)
	{
		OutError = FString::Printf(TEXT("%s%s must be an array of 3 numbers"), *Context, Field);
		return false;
	}
	FVector Result{FVector::ZeroVector};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const TSharedPtr<FJsonValue>& Item = (*Items)[Index];
		if (!Item.IsValid() || Item->Type != EJson::Number || !FMath::IsFinite(Item->AsNumber()))
		{
			OutError = FString::Printf(TEXT("%s%s[%d] is not a finite number"), *Context, Field, Index);
			return false;
		}
		Result[Index] = Item->AsNumber();
	}
	InOutValue = Result;
	bOutFound = true;
	return true;
}

static bool CineReadOptionalVector(const FJsonObject& Object, const TCHAR* Field, const FString& Context,
	FVector& InOutValue, FString& OutError)
{
	bool bFound = false;
	return CineReadVector(Object, Field, Context, false, InOutValue, bFound, OutError);
}

// Reads an optional string; absent and null leave OutValue empty.
static bool CineReadString(const FJsonObject& Object, const TCHAR* Field, const FString& Context,
	FString& OutValue, FString& OutError)
{
	OutValue.Reset();
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value.IsValid() || Value->IsNull())
	{
		return true;
	}
	if (Value->Type != EJson::String)
	{
		OutError = FString::Printf(TEXT("%s%s must be a string"), *Context, Field);
		return false;
	}
	OutValue = Value->AsString();
	return true;
}

// Reads an optional child object; absent and null return a null pointer.
static bool CineReadObject(const FJsonObject& Object, const TCHAR* Field, const FString& Context,
	TSharedPtr<FJsonObject>& OutObject, FString& OutError)
{
	OutObject.Reset();
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value.IsValid() || Value->IsNull())
	{
		return true;
	}
	if (Value->Type != EJson::Object)
	{
		OutError = FString::Printf(TEXT("%s%s must be an object"), *Context, Field);
		return false;
	}
	OutObject = Value->AsObject();
	return OutObject.IsValid();
}

static bool CineParseAnchorKind(const FString& Text, EAcCinematicAnchorKind& OutKind)
{
	if (Text == TEXT("world"))
	{
		OutKind = EAcCinematicAnchorKind::World;
		return true;
	}
	if (Text == TEXT("player"))
	{
		OutKind = EAcCinematicAnchorKind::Player;
		return true;
	}
	if (Text == TEXT("point"))
	{
		OutKind = EAcCinematicAnchorKind::Point;
		return true;
	}
	return false;
}

static bool CineParseKeyframe(const FJsonObject& Object, int32 Index, EAcCinematicAnchorKind AnchorKind,
	float DefaultFovDeg, FAcCinematicKeyframe& OutKeyframe, FString& OutError)
{
	const FString Context = FString::Printf(TEXT("keyframes[%d]."), Index);
	FAcCinematicKeyframe Keyframe;
	Keyframe.FovDeg = DefaultFovDeg;
	if (!CineReadNumber(Object, TEXT("t"), Context, true, Keyframe.TimeSeconds, OutError))
	{
		return false;
	}
	bool bFound = false;
	if (AnchorKind == EAcCinematicAnchorKind::World)
	{
		// The same field names as docs/art-bookmarks/*.json, so a bookmark pastes in as a keyframe.
		if (!CineReadVector(Object, TEXT("camera_absolute_cm"), Context, true, Keyframe.Location, bFound, OutError))
		{
			return false;
		}
		FVector PitchYawRoll{FVector::ZeroVector};
		if (!CineReadOptionalVector(Object, TEXT("rotation_pitch_yaw_roll"), Context, PitchYawRoll, OutError))
		{
			return false;
		}
		Keyframe.Rotation = FRotator(PitchYawRoll.X, PitchYawRoll.Y, PitchYawRoll.Z);
	}
	else
	{
		if (!CineReadVector(Object, TEXT("offset_cm"), Context, true, Keyframe.Location, bFound, OutError))
		{
			return false;
		}
		double YawDeg = 0.0;
		double PitchDeg = 0.0;
		if (!CineReadNumber(Object, TEXT("yaw_deg"), Context, false, YawDeg, OutError) ||
			!CineReadNumber(Object, TEXT("pitch_deg"), Context, false, PitchDeg, OutError))
		{
			return false;
		}
		Keyframe.Rotation = FRotator(PitchDeg, YawDeg, 0.0);
	}
	double FovDeg = Keyframe.FovDeg;
	if (!CineReadNumber(Object, TEXT("fov_degrees"), Context, false, FovDeg, OutError))
	{
		return false;
	}
	Keyframe.FovDeg = static_cast<float>(FovDeg);
	OutKeyframe = Keyframe;
	return true;
}

bool FAcCinematicPath::Parse(const FString& Json, FAcCinematicPath& OutPath, FString& OutError)
{
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("not a JSON object: %s"), *Reader->GetErrorMessage());
		return false;
	}
	const FString Top;
	double Version = 0.0;
	if (!CineReadNumber(*Root, TEXT("version"), Top, true, Version, OutError))
	{
		return false;
	}
	if (Version != 1.0)
	{
		OutError = FString::Printf(TEXT("unsupported version %g (expected 1)"), Version);
		return false;
	}

	FAcCinematicPath Path;
	FString MoveText;
	if (!CineReadString(*Root, TEXT("move"), Top, MoveText, OutError))
	{
		return false;
	}
	if (MoveText == TEXT("keyframes"))
	{
		Path.Move = EAcCinematicMove::Keyframes;
	}
	else if (MoveText == TEXT("orbit"))
	{
		Path.Move = EAcCinematicMove::Orbit;
	}
	else if (MoveText == TEXT("follow"))
	{
		Path.Move = EAcCinematicMove::Follow;
	}
	else
	{
		OutError = FString::Printf(TEXT("unknown move '%s' (keyframes, orbit or follow)"), *MoveText);
		return false;
	}

	FString EaseText;
	if (!CineReadString(*Root, TEXT("ease"), Top, EaseText, OutError))
	{
		return false;
	}
	if (EaseText.IsEmpty() || EaseText == TEXT("linear"))
	{
		Path.Ease = EAcCinematicEase::Linear;
	}
	else if (EaseText == TEXT("in"))
	{
		Path.Ease = EAcCinematicEase::In;
	}
	else if (EaseText == TEXT("out"))
	{
		Path.Ease = EAcCinematicEase::Out;
	}
	else if (EaseText == TEXT("in_out"))
	{
		Path.Ease = EAcCinematicEase::InOut;
	}
	else
	{
		OutError = FString::Printf(TEXT("unknown ease '%s' (linear, in, out or in_out)"), *EaseText);
		return false;
	}

	double FovDeg = Path.FovDeg;
	double DurationSeconds = -1.0;
	if (!CineReadNumber(*Root, TEXT("fov_deg"), Top, false, FovDeg, OutError) ||
		!CineReadNumber(*Root, TEXT("duration_s"), Top, false, DurationSeconds, OutError))
	{
		return false;
	}
	Path.FovDeg = static_cast<float>(FovDeg);

	// Keyframes default to the world anchor (bookmarks); orbit and follow to the player.
	Path.AnchorKind = Path.Move == EAcCinematicMove::Keyframes
		? EAcCinematicAnchorKind::World : EAcCinematicAnchorKind::Player;
	TSharedPtr<FJsonObject> Anchor;
	if (!CineReadObject(*Root, TEXT("anchor"), Top, Anchor, OutError))
	{
		return false;
	}
	if (Anchor.IsValid())
	{
		FString KindText;
		if (!CineReadString(*Anchor, TEXT("kind"), TEXT("anchor."), KindText, OutError))
		{
			return false;
		}
		if (!CineParseAnchorKind(KindText, Path.AnchorKind))
		{
			OutError = FString::Printf(TEXT("unknown anchor.kind '%s' (world, player or point)"), *KindText);
			return false;
		}
		bool bFound = false;
		if (Path.AnchorKind == EAcCinematicAnchorKind::Point &&
			!CineReadVector(*Anchor, TEXT("absolute_cm"), TEXT("anchor."), true, Path.AnchorPointAbsoluteCm, bFound, OutError))
		{
			return false;
		}
	}

	TSharedPtr<FJsonObject> LookAt;
	if (!CineReadObject(*Root, TEXT("look_at"), Top, LookAt, OutError))
	{
		return false;
	}
	if (LookAt.IsValid())
	{
		FString KindText;
		if (!CineReadString(*LookAt, TEXT("kind"), TEXT("look_at."), KindText, OutError))
		{
			return false;
		}
		if (!CineParseAnchorKind(KindText, Path.LookAtKind) || Path.LookAtKind == EAcCinematicAnchorKind::World)
		{
			OutError = FString::Printf(TEXT("unknown look_at.kind '%s' (player or point)"), *KindText);
			return false;
		}
		bool bFound = false;
		if (Path.LookAtKind == EAcCinematicAnchorKind::Player)
		{
			if (!CineReadOptionalVector(*LookAt, TEXT("offset_cm"), TEXT("look_at."), Path.LookAtOffsetCm, OutError))
			{
				return false;
			}
		}
		else if (!CineReadVector(*LookAt, TEXT("absolute_cm"), TEXT("look_at."), true, Path.LookAtPointAbsoluteCm, bFound, OutError))
		{
			return false;
		}
		Path.bHasLookAt = true;
	}

	if (Path.Move == EAcCinematicMove::Keyframes)
	{
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Root->TryGetArrayField(TEXT("keyframes"), Items) || !Items || Items->IsEmpty())
		{
			OutError = TEXT("a keyframes move needs a non-empty keyframes array");
			return false;
		}
		for (int32 Index = 0; Index < Items->Num(); ++Index)
		{
			const TSharedPtr<FJsonValue>& Item = (*Items)[Index];
			if (!Item.IsValid() || Item->Type != EJson::Object)
			{
				OutError = FString::Printf(TEXT("keyframes[%d] must be an object"), Index);
				return false;
			}
			FAcCinematicKeyframe Keyframe;
			if (!CineParseKeyframe(*Item->AsObject(), Index, Path.AnchorKind, Path.FovDeg, Keyframe, OutError))
			{
				return false;
			}
			if (Keyframe.TimeSeconds < 0.0)
			{
				OutError = FString::Printf(TEXT("keyframes[%d].t is negative"), Index);
				return false;
			}
			if (!Path.Keyframes.IsEmpty() && Keyframe.TimeSeconds <= Path.Keyframes.Last().TimeSeconds)
			{
				OutError = FString::Printf(TEXT("keyframes[%d].t is not after keyframes[%d].t"), Index, Index - 1);
				return false;
			}
			Path.Keyframes.Add(Keyframe);
		}
		const double LastTime = Path.Keyframes.Last().TimeSeconds;
		Path.DurationSeconds = DurationSeconds < 0.0 ? LastTime : DurationSeconds;
		if (LastTime > Path.DurationSeconds)
		{
			OutError = FString::Printf(TEXT("keyframes end at t=%g, after duration_s=%g"), LastTime, Path.DurationSeconds);
			return false;
		}
	}
	else if (Path.Move == EAcCinematicMove::Orbit)
	{
		if (Path.AnchorKind == EAcCinematicAnchorKind::World)
		{
			OutError = TEXT("an orbit needs a player or point anchor");
			return false;
		}
		if (DurationSeconds <= 0.0)
		{
			OutError = TEXT("an orbit needs duration_s > 0");
			return false;
		}
		Path.DurationSeconds = DurationSeconds;
		TSharedPtr<FJsonObject> Orbit;
		if (!CineReadObject(*Root, TEXT("orbit"), Top, Orbit, OutError))
		{
			return false;
		}
		if (Orbit.IsValid())
		{
			const FString Context = TEXT("orbit.");
			if (!CineReadNumber(*Orbit, TEXT("radius_cm"), Context, false, Path.Orbit.RadiusCm, OutError) ||
				!CineReadNumber(*Orbit, TEXT("height_cm"), Context, false, Path.Orbit.HeightCm, OutError) ||
				!CineReadNumber(*Orbit, TEXT("start_yaw_deg"), Context, false, Path.Orbit.StartYawDeg, OutError) ||
				!CineReadNumber(*Orbit, TEXT("sweep_deg"), Context, false, Path.Orbit.SweepDeg, OutError) ||
				!CineReadOptionalVector(*Orbit, TEXT("look_at_offset_cm"), Context, Path.Orbit.LookAtOffsetCm, OutError))
			{
				return false;
			}
		}
	}
	else
	{
		if (Path.AnchorKind != EAcCinematicAnchorKind::Player)
		{
			OutError = TEXT("a follow needs the player anchor");
			return false;
		}
		Path.DurationSeconds = FMath::Max(DurationSeconds, 0.0);
		TSharedPtr<FJsonObject> Follow;
		if (!CineReadObject(*Root, TEXT("follow"), Top, Follow, OutError))
		{
			return false;
		}
		if (Follow.IsValid())
		{
			const FString Context = TEXT("follow.");
			if (!CineReadOptionalVector(*Follow, TEXT("offset_cm"), Context, Path.Follow.OffsetCm, OutError) ||
				!CineReadNumber(*Follow, TEXT("lag_s"), Context, false, Path.Follow.LagSeconds, OutError) ||
				!CineReadOptionalVector(*Follow, TEXT("look_at_offset_cm"), Context, Path.Follow.LookAtOffsetCm, OutError))
			{
				return false;
			}
		}
		Path.Follow.LagSeconds = FMath::Max(Path.Follow.LagSeconds, 0.0);
	}
	OutPath = MoveTemp(Path);
	return true;
}

bool FAcCinematicPath::IsFinishedAt(double ElapsedSeconds) const
{
	if (DurationSeconds <= 0.0)
	{
		return Move != EAcCinematicMove::Follow;
	}
	return ElapsedSeconds >= DurationSeconds;
}

double FAcCinematicPath::GetProgress(double ElapsedSeconds) const
{
	if (DurationSeconds <= 0.0)
	{
		return Move == EAcCinematicMove::Follow ? 0.0 : 1.0;
	}
	return FMath::Clamp(ElapsedSeconds / DurationSeconds, 0.0, 1.0);
}

bool FAcCinematicPath::NeedsPlayer() const
{
	return AnchorKind == EAcCinematicAnchorKind::Player ||
		(bHasLookAt && LookAtKind == EAcCinematicAnchorKind::Player);
}

double AcCinematicEase(EAcCinematicEase Ease, double Alpha)
{
	const double T = FMath::Clamp(Alpha, 0.0, 1.0);
	switch (Ease)
	{
	case EAcCinematicEase::In:
		return T * T;
	case EAcCinematicEase::Out:
		return 1.0 - (1.0 - T) * (1.0 - T);
	case EAcCinematicEase::InOut:
		return T * T * (3.0 - 2.0 * T);
	case EAcCinematicEase::Linear:
	default:
		return T;
	}
}

FRotator AcCinematicLookRotation(const FVector& From, const FVector& To)
{
	const FVector Direction = To - From;
	return Direction.IsNearlyZero() ? FRotator::ZeroRotator : Direction.Rotation();
}

FVector AcCinematicFollowSmooth(const FVector& Current, const FVector& Target, double LagSeconds,
	double DeltaSeconds)
{
	if (LagSeconds <= 0.0)
	{
		return Target;
	}
	if (DeltaSeconds <= 0.0)
	{
		return Current;
	}
	const double Alpha = 1.0 - FMath::Exp(-DeltaSeconds / LagSeconds);
	return Current + (Target - Current) * Alpha;
}

FVector AcCinematicFreeFlyStep(const FVector& Location, const FRotator& Rotation, const FVector& Axes,
	double SpeedCmPerSecond, double DeltaSeconds)
{
	if (Axes.ContainsNaN() || !FMath::IsFinite(DeltaSeconds) || !FMath::IsFinite(SpeedCmPerSecond))
	{
		return Location;
	}
	const FVector Direction = Rotation.RotateVector(FVector(Axes.X, Axes.Y, 0.0)) + FVector(0.0, 0.0, Axes.Z);
	return Location + Direction.GetClampedToMaxSize(1.0) * SpeedCmPerSecond * FMath::Clamp(DeltaSeconds, 0.0, 0.1);
}

FRotator AcCinematicFreeLook(const FRotator& Rotation, const FVector2D& MouseDelta, double DegreesPerUnit)
{
	if (MouseDelta.ContainsNaN() || !FMath::IsFinite(DegreesPerUnit))
	{
		return Rotation;
	}
	FRotator Turned = Rotation;
	Turned.Yaw = FRotator::NormalizeAxis(Rotation.Yaw + MouseDelta.X * DegreesPerUnit);
	Turned.Pitch = FMath::Clamp(FRotator::NormalizeAxis(Rotation.Pitch) + MouseDelta.Y * DegreesPerUnit, -89.0, 89.0);
	Turned.Roll = 0.0;
	return Turned;
}

double AcCinematicFreeSpeedScale(double Scale, int32 WheelSteps)
{
	const double Start = FMath::IsFinite(Scale) ? Scale : 1.0;
	return FMath::Clamp(Start * FMath::Pow(1.5, static_cast<double>(WheelSteps)), 1.0 / 16.0, 16.0);
}

// Velocity (cm per second) at a keyframe: the Catmull-Rom chord over the neighbours' time span, so
// the camera keeps its speed through a key between segments of different lengths. An end key uses
// its one neighbour over twice its span, which is the uniform spline's end tangent.
static FVector CineKeyVelocity(const TArray<FAcCinematicKeyframe>& Keys, int32 Index)
{
	const int32 LastIndex = Keys.Num() - 1;
	const int32 Previous = FMath::Max(Index - 1, 0);
	const int32 Next = FMath::Min(Index + 1, LastIndex);
	double Span = Keys[Next].TimeSeconds - Keys[Previous].TimeSeconds;
	if (Previous == Index || Next == Index)
	{
		Span *= 2.0;
	}
	return Span > 0.0 ? (Keys[Next].Location - Keys[Previous].Location) / Span : FVector{FVector::ZeroVector};
}

// Cubic Hermite between keys Index and Index + 1 at local parameter S in [0, 1].
static FVector CineHermite(const TArray<FAcCinematicKeyframe>& Keys, int32 Index, double S)
{
	const FAcCinematicKeyframe& From = Keys[Index];
	const FAcCinematicKeyframe& To = Keys[Index + 1];
	const double Span = To.TimeSeconds - From.TimeSeconds;
	const double S2 = S * S;
	const double S3 = S2 * S;
	return From.Location * (2.0 * S3 - 3.0 * S2 + 1.0) +
		CineKeyVelocity(Keys, Index) * (Span * (S3 - 2.0 * S2 + S)) +
		To.Location * (3.0 * S2 - 2.0 * S3) +
		CineKeyVelocity(Keys, Index + 1) * (Span * (S3 - S2));
}

static FAcCinematicPose CineEvaluateKeyframes(const FAcCinematicPath& Path, double KeyTime,
	const FTransform& Anchor)
{
	const TArray<FAcCinematicKeyframe>& Keys = Path.Keyframes;
	FAcCinematicPose Pose;
	if (Keys.IsEmpty())
	{
		return Pose;
	}
	const int32 LastIndex = Keys.Num() - 1;
	int32 Index = 0;
	double S = 0.0;
	if (KeyTime >= Keys[LastIndex].TimeSeconds)
	{
		Index = LastIndex;
	}
	else if (KeyTime > Keys[0].TimeSeconds)
	{
		while (Index + 1 < LastIndex && KeyTime >= Keys[Index + 1].TimeSeconds)
		{
			++Index;
		}
		const double Span = Keys[Index + 1].TimeSeconds - Keys[Index].TimeSeconds;
		S = Span > 0.0 ? FMath::Clamp((KeyTime - Keys[Index].TimeSeconds) / Span, 0.0, 1.0) : 0.0;
	}
	const FAcCinematicKeyframe& From = Keys[Index];
	if (Index == LastIndex)
	{
		Pose.Location = Anchor.TransformPosition(From.Location);
		Pose.Rotation = (Anchor.GetRotation() * From.Rotation.Quaternion()).Rotator();
		Pose.FovDeg = From.FovDeg;
		return Pose;
	}
	const FAcCinematicKeyframe& To = Keys[Index + 1];
	const FVector Local = CineHermite(Keys, Index, S);
	const FQuat LocalRotation = FQuat::Slerp(From.Rotation.Quaternion(), To.Rotation.Quaternion(), S);
	Pose.Location = Anchor.TransformPosition(Local);
	Pose.Rotation = (Anchor.GetRotation() * LocalRotation).Rotator();
	Pose.FovDeg = FMath::Lerp(From.FovDeg, To.FovDeg, static_cast<float>(S));
	return Pose;
}

FAcCinematicPose AcEvaluateCinematicPath(const FAcCinematicPath& Path, double ElapsedSeconds,
	const FTransform& AnchorAbsolute, const FVector* LookAtAbsolute)
{
	const double Duration = FMath::Max(Path.DurationSeconds, 0.0);
	const double Eased = AcCinematicEase(Path.Ease, Path.GetProgress(ElapsedSeconds));
	FAcCinematicPose Pose;
	Pose.FovDeg = Path.FovDeg;
	FVector MoveLookTarget{FVector::ZeroVector};
	bool bHasMoveLookTarget = false;
	switch (Path.Move)
	{
	case EAcCinematicMove::Keyframes:
		Pose = CineEvaluateKeyframes(Path, Eased * Duration, AnchorAbsolute);
		break;
	case EAcCinematicMove::Orbit:
	{
		const double YawDeg = Path.Orbit.StartYawDeg + Path.Orbit.SweepDeg * Eased;
		const FVector Local = FRotator(0.0, YawDeg, 0.0).Vector() * Path.Orbit.RadiusCm +
			FVector(0.0, 0.0, Path.Orbit.HeightCm);
		Pose.Location = AnchorAbsolute.TransformPosition(Local);
		MoveLookTarget = AnchorAbsolute.TransformPosition(Path.Orbit.LookAtOffsetCm);
		bHasMoveLookTarget = true;
		break;
	}
	case EAcCinematicMove::Follow:
	default:
		Pose.Location = AnchorAbsolute.TransformPosition(Path.Follow.OffsetCm);
		MoveLookTarget = AnchorAbsolute.TransformPosition(Path.Follow.LookAtOffsetCm);
		bHasMoveLookTarget = true;
		break;
	}
	if (LookAtAbsolute)
	{
		Pose.LookTarget = *LookAtAbsolute;
		Pose.bHasLookTarget = true;
	}
	else if (bHasMoveLookTarget)
	{
		Pose.LookTarget = MoveLookTarget;
		Pose.bHasLookTarget = true;
	}
	if (Pose.bHasLookTarget)
	{
		Pose.Rotation = AcCinematicLookRotation(Pose.Location, Pose.LookTarget);
	}
	return Pose;
}
