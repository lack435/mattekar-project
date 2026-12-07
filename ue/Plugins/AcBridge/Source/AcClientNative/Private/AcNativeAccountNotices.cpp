#include "AcNativeSessionWorker.h"

#include "AcCore/AcAccountNotices.h"
#include "Containers/StringConv.h"
#include "Logging/LogMacros.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeAccountNotices, Log, All);

static FString AccountReason(const std::string& Reason)
{
	const FUTF8ToTCHAR Converted(Reason.data(), static_cast<int32>(Reason.size()));
	return FString(Converted.Length(), Converted.Get());
}

bool FAcNativeSessionWorker::ObserveAccountNotice(const uint8* Data, size_t Size)
{
	AcCore::FAccountNotice Notice;
	if (!AcCore::DecodeAccountNotice(Data, Size, Notice))
	{
		return false;
	}
	if (Phase >= EAcNativeSessionPhase::Closing)
	{
		return true;
	}
	if (Notice.Type == AcCore::EAccountNoticeType::AwaitingSubscriptionExpiration)
	{
		// The installed retail display sink is a no-op. Do not expose this retired subscription UI.
		UE_LOG(LogAcNativeAccountNotices, Verbose, TEXT("Server subscription notice: %u seconds remaining"),
			Notice.SubscriptionSeconds);
		return true;
	}
	FString Text;
	const FString Reason = AccountReason(Notice.Reason);
	if (Notice.Type == AcCore::EAccountNoticeType::AccountBooted)
	{
		Text = FString::Printf(TEXT("You have been booted from Asheron's Call%s."),
			Reason.IsEmpty() ? TEXT(" for Code of Conduct Violations") : *Reason);
		Error = EAcNativeSessionError::AccountBooted;
	}
	else
	{
		Error = EAcNativeSessionError::AccountBanned;
		if (Notice.BanSeconds > 0)
		{
			const int64 Now = FDateTime::Now().ToUnixTimestamp();
			const FDateTime Until = FDateTime::FromUnixTimestamp(((Now + 59) / 60) * 60 + Notice.BanSeconds);
			Text = FString::Printf(TEXT("You have been banned until %s%s."), *Until.ToString(TEXT("%Y-%m-%d %H:%M:%S")), *Reason);
		}
		else
		{
			Text = FString::Printf(TEXT("You have been banned from Asheron's Call%s."), *Reason);
		}
	}
	{
		FScopeLock Lock(&UpdateMutex);
		Update.ErrorText = MoveTemp(Text);
	}
	Publish(EAcNativeSessionPhase::Closing);
	Disconnect();
	return true;
}
