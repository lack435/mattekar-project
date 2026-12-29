#include "AcServerDataHttp.h"

#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/ScopeLock.h"

/** A line this quiet is broken. */
static constexpr float AcServerDataQuietSeconds = 15.0f;

namespace
{
	/** What the HTTP thread and the waiting one share; a callback after the wait finds no receiver. */
	struct FAcServerDataGetState
	{
		explicit FAcServerDataGetState(const FAcServerDataGet& Request)
			: Patience(Request, FPlatformTime::Seconds())
		{
		}

		FCriticalSection Lock;
		FEventRef Ended;
		TFunctionRef<bool(TConstArrayView<uint8>)>* Receive = nullptr;
		FString Url;
		/** The Content-Range a partial answer must state; empty for a whole file. */
		FString Range;
		FString AnsweredRange;
		int32 Status = 0;
		FAcServerDataPatience Patience;
		bool bChecked = false;
		bool bRefused = false;
		bool bEnough = false;
		bool bEnded = false;
		bool bSucceeded = false;
	};
}

static bool IsAcServerDataAnswer(FAcServerDataGetState& State, const FString& EffectiveUrl)
{
	if (!State.bChecked)
	{
		State.bChecked = true;
		State.bRefused = EffectiveUrl != State.Url || State.Status != (State.Range.IsEmpty() ? 200 : 206) ||
			State.AnsweredRange != State.Range;
	}
	return !State.bRefused;
}

EAcServerDataGetResult FAcServerDataHttp::Get(const FAcServerDataGet& Request,
	TFunctionRef<bool(TConstArrayView<uint8>)> Receive, const std::atomic<bool>& bCancel)
{
	const TSharedRef<FAcServerDataGetState, ESPMode::ThreadSafe> State = MakeShared<FAcServerDataGetState, ESPMode::ThreadSafe>(Request);
	State->Receive = &Receive;
	State->Url = Request.Url;

	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(Request.Url);
	Http->SetVerb(TEXT("GET"));
	// The engine's own names the project, the build and the player's Windows version.
	Http->SetHeader(TEXT("User-Agent"), TEXT("Mattekar"));
	Http->SetHeader(TEXT("Accept-Encoding"), TEXT("identity"));
	if (Request.Total > 0)
	{
		Http->SetHeader(TEXT("Range"), FString::Printf(TEXT("bytes=%llu-%llu"), Request.First, Request.Last));
		State->Range = FString::Printf(TEXT("bytes %llu-%llu/%llu"), Request.First, Request.Last, Request.Total);
	}
	Http->SetActivityTimeout(AcServerDataQuietSeconds);
	Http->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
	Http->OnStatusCodeReceived().BindLambda([State](FHttpRequestPtr, int32 Status)
	{
		const FScopeLock Scope(&State->Lock);
		State->Status = Status;
	});
	Http->OnHeaderReceived().BindLambda([State](FHttpRequestPtr, const FString& Name, const FString& Value)
	{
		const FScopeLock Scope(&State->Lock);
		if (Name.Equals(TEXT("Content-Range"), ESearchCase::IgnoreCase))
		{
			State->AnsweredRange = Value.TrimStartAndEnd();
		}
	});
	// Weak: the request owns this.
	const TWeakPtr<IHttpRequest, ESPMode::ThreadSafe> WeakHttp = Http;
	Http->SetResponseBodyReceiveStreamDelegateV2(FHttpRequestStreamDelegateV2::CreateLambda(
		[State, WeakHttp](void* Bytes, int64& InOutLength)
	{
		const FScopeLock Scope(&State->Lock);
		const TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> Pinned = WeakHttp.Pin();
		if (!State->Receive || State->bEnough || !Pinned || !IsAcServerDataAnswer(*State, Pinned->GetEffectiveURL()))
		{
			InOutLength = 0;
			return;
		}
		State->Patience.Take(static_cast<uint64>(InOutLength), FPlatformTime::Seconds());
		if (!(*State->Receive)(MakeArrayView(static_cast<const uint8*>(Bytes), static_cast<int32>(InOutLength))))
		{
			State->bEnough = true;
			State->Ended->Trigger();
		}
	}));
	Http->OnProcessRequestComplete().BindLambda([State](FHttpRequestPtr Finished, FHttpResponsePtr, bool bSucceeded)
	{
		const FScopeLock Scope(&State->Lock);
		State->bEnded = true;
		State->bSucceeded = bSucceeded;
		if (State->Status != 0 && Finished)
		{
			// An answer without a body is judged here.
			IsAcServerDataAnswer(*State, Finished->GetEffectiveURL());
		}
		State->Ended->Trigger();
	});
	Http->ProcessRequest();

	EAcServerDataGetResult Result = EAcServerDataGetResult::Broken;
	for (;;)
	{
		State->Ended->Wait(50);
		const FScopeLock Scope(&State->Lock);
		if (bCancel || State->bEnough || State->bRefused || State->bEnded ||
			State->Patience.IsOver(FPlatformTime::Seconds()))
		{
			State->Receive = nullptr;
			Result = bCancel ? EAcServerDataGetResult::Cancelled : State->bRefused ? EAcServerDataGetResult::Refused
				: State->bEnough || (State->bEnded && State->bSucceeded && State->Status != 0) ? EAcServerDataGetResult::Complete
				: EAcServerDataGetResult::Broken;
			if (State->bEnded)
			{
				return Result;
			}
			break;
		}
	}
	Http->CancelRequest();
	return Result;
}
