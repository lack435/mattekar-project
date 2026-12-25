#include "AcBackgroundSave.h"

void FAcBackgroundSave::Start(TUniqueFunction<FResult()>&& Write)
{
	check(!IsPending());
	Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Write), UE::Tasks::ETaskPriority::BackgroundNormal);
}

TOptional<FAcBackgroundSave::FResult> FAcBackgroundSave::Take(bool bWait)
{
	if (!Task.IsValid() || (!bWait && !Task.IsCompleted()))
	{
		return {};
	}
	// A write no worker has started yet runs here instead of waiting for one.
	TOptional<FResult> Result(MoveTemp(Task.GetResult()));
	Task = {};
	return Result;
}
