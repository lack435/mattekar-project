#include "AcOriginalViewCameraControls.h"

#include "Math/UnrealMathUtility.h"

static const FVector3f InHeadOffset{0.18f, 0.0f, 0.0f};

bool FAcOriginalViewCameraControls::IsInHead(const FAcOriginalViewViewpoint& Pose)
{
	return Pose.OffsetMeters == InHeadOffset;
}

EAcCameraView FAcOriginalViewCameraControls::GetView() const
{
	if (HasTemporaryView())
	{
		return bMap ? EAcCameraView::Map : EAcCameraView::LookDown;
	}
	return IsInHead(Viewpoint) ? EAcCameraView::FirstPerson : EAcCameraView::Follow;
}

FVector FAcOriginalViewCameraControls::GetOffset() const
{
	return FVector(Viewpoint.OffsetMeters) * 100.0;
}

FVector FAcOriginalViewCameraControls::GetFollowOffset() const
{
	return FVector(GetRestorableViewpoint().OffsetMeters) * 100.0;
}

FAcOriginalViewViewpoint FAcOriginalViewCameraControls::GetRestorableViewpoint() const
{
	return SavedViewpoint ? SavedViewpoint.GetValue() : Viewpoint;
}

void FAcOriginalViewCameraControls::SetStiffnessPreference(float Stiffness)
{
	if (SavedStiffness != Stiffness)
	{
		SavedStiffness = Stiffness;
		ActiveStiffness.Rotation = Stiffness;
		if (!IsInHead(Viewpoint))
		{
			ActiveStiffness.Translation = Stiffness;
		}
	}
}

void FAcOriginalViewCameraControls::SetDefaultView()
{
	LeaveTemporaryView();
	if (IsInHead(Viewpoint))
	{
		CancelZoom();
	}
	Viewpoint = FAcOriginalViewViewpoint{};
	SetBothStiffness(SavedStiffness);
}

void FAcOriginalViewCameraControls::RestoreViewpoint(const FAcOriginalViewViewpoint& BaseViewpoint)
{
	LeaveTemporaryView();
	CancelZoom();
	CancelCameraKeys();
	Viewpoint = BaseViewpoint;
	SetBothStiffness(Viewpoint.OffsetMeters.Z <= -1.8f ? 1.0f : SavedStiffness);
	if (IsInHead(Viewpoint))
	{
		ActiveStiffness.Translation = 1.0f;
	}
}

void FAcOriginalViewCameraControls::SetInHeadView()
{
	LeaveTemporaryView();
	Viewpoint = {InHeadOffset, 0.0f};
	ActiveStiffness.Translation = 1.0f;
}

void FAcOriginalViewCameraControls::EnterLookDown()
{
	SavedViewpoint = Viewpoint;
	if (IsInHead(Viewpoint))
	{
		SetBothStiffness(SavedStiffness);
	}
	const float Pitch = FMath::RadiansToDegrees(FMath::Atan2(-1.8f, 0.5f));
	Viewpoint = {{-2.0f, 0.0f, 0.75f}, Pitch};
}

void FAcOriginalViewCameraControls::ToggleLookDown()
{
	if (HasTemporaryView())
	{
		LeaveTemporaryView();
	}
	else
	{
		EnterLookDown();
	}
}

void FAcOriginalViewCameraControls::ToggleMap()
{
	if (bMap)
	{
		LeaveTemporaryView();
		return;
	}
	if (!HasTemporaryView())
	{
		EnterLookDown();
	}
	bMap = true;
	Viewpoint.OffsetMeters.X = -450.0f;
	SetBothStiffness(1.0f);
}

void FAcOriginalViewCameraControls::LeaveTemporaryView()
{
	if (!SavedViewpoint)
	{
		return;
	}
	Viewpoint = SavedViewpoint.GetValue();
	SavedViewpoint.Reset();
	if (IsInHead(Viewpoint))
	{
		SetBothStiffness(1.0f);
	}
	else if (bMap)
	{
		SetBothStiffness(SavedStiffness);
	}
	bMap = false;
}

void FAcOriginalViewCameraControls::SetFollowOffset(const FVector& Offset)
{
	Viewpoint.OffsetMeters = FVector3f(Offset / 100.0);
	SetBothStiffness(Viewpoint.OffsetMeters.Z <= -1.8f ? 1.0f : SavedStiffness);
}

void FAcOriginalViewCameraControls::ObserveFrame(float FrameSeconds)
{
	// Retail estimates framerate from the previous 20 render intervals before storing this one.
	double Elapsed = 0.0;
	for (const float Interval : FrameHistory)
	{
		Elapsed += Interval;
	}
	FrameRate = Elapsed > 0.0002f ? static_cast<float>(FrameHistorySize / Elapsed) : 0.0f;
	FrameHistory[NextFrameInterval] = FrameSeconds;
	NextFrameInterval = (NextFrameInterval + 1) % FrameHistorySize;
}

double FAcOriginalViewCameraControls::GetZoomFrameSeconds(double StartupFrameSeconds) const
{
	return FrameRate > 0.0f ? 1.0 / FrameRate : StartupFrameSeconds;
}

void FAcOriginalViewCameraControls::SetZoom(EAcCameraZoom Direction, bool bHeld, double Now, double FrameSeconds,
	float Speed, float Extent)
{
	if (Direction == EAcCameraZoom::Closer && Extent == 0.0f)
	{
		return;
	}
	HeldZoom = bHeld ? TOptional<EAcCameraZoom>(Direction) : TOptional<EAcCameraZoom>();
	if (StepZoom(Direction, Now, FrameSeconds, Speed, Extent) && !bHeld)
	{
		LastZoomSeconds = 0.0;
	}
}

void FAcOriginalViewCameraControls::ReleaseZoom(EAcCameraZoom Direction)
{
	if (HeldZoom && HeldZoom.GetValue() == Direction)
	{
		HeldZoom.Reset();
	}
	LastZoomSeconds = 0.0;
}

void FAcOriginalViewCameraControls::CancelZoom()
{
	HeldZoom.Reset();
	LastZoomSeconds = 0.0;
}

void FAcOriginalViewCameraControls::UpdateZoom(double Now, double FrameSeconds, float Speed)
{
	if (HeldZoom)
	{
		StepZoom(HeldZoom.GetValue(), Now, FrameSeconds, Speed, 1.0f);
	}
}

bool FAcOriginalViewCameraControls::StepZoom(EAcCameraZoom Direction, double Now, double FrameSeconds, float Speed,
	float Extent)
{
	LeaveTemporaryView();
	const bool bCloser = Direction == EAcCameraZoom::Closer;
	const bool bInHead = IsInHead(Viewpoint);
	if (bCloser && bInHead)
	{
		return false;
	}
	if (LastZoomSeconds == 0.0)
	{
		LastZoomSeconds = Now - FrameSeconds;
	}
	const double Elapsed = Now - LastZoomSeconds;
	if (Elapsed < 0.0002)
	{
		return false;
	}
	LastZoomSeconds = Now;
	if (bInHead)
	{
		Viewpoint.OffsetMeters = FVector3f(-0.60f, 0.0f, 0.50f);
		SetBothStiffness(SavedStiffness);
		return true;
	}
	const double Adjustment = Extent == 1.0f ? Elapsed * Speed : (bCloser ? 1.0 / Extent : Extent);
	const double Scale = 1.0 + (bCloser ? -0.2f : 0.2f) * Adjustment;
	const FVector3f Candidate(FVector(Viewpoint.OffsetMeters) * Scale);
	if (bCloser ? FVector(Candidate).SizeSquared() < FMath::Square(0.50) :
		FMath::Abs(Candidate.X) > 10.0f || FMath::Abs(Candidate.Y) > 10.0f || Candidate.Z > 450.0f)
	{
		return false;
	}
	Viewpoint.OffsetMeters = Candidate;
	SetBothStiffness(Candidate.Z <= -1.8f ? 1.0f : SavedStiffness);
	return true;
}
