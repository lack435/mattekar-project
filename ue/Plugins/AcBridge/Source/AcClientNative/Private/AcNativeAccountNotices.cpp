#include "AcNativeSessionWorker.h"

#include "AcCore/AcAccountNotices.h"
#include "AcNativeWireText.h"
#include "Containers/StringConv.h"
#include "Logging/LogMacros.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeAccountNotices, Log, All);

static FString AccountReason(const std::string& Reason)
{
	return AcDecodeNativeWireText(Reason);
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
		if (bGdleServer && Connection.WasLoginRepeated() && Reason.IsEmpty() && Phase == EAcNativeSessionPhase::Connecting)
		{
			// A classic GDL server boots a login this way when the account's next login request arrives.
			// It takes only the GDLE login form, and may not be known as classic yet.
			Text += TEXT("\n\nThis is probably not a ban: the server got a second login for this account and dropped the ")
				TEXT("first. Trying again usually works.");
		}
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
