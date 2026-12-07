#include "AcNativeFellowshipChat.h"

static FString ToText(const std::string& Text)
{
	return FString(UTF8_TO_TCHAR(Text.c_str()));
}

TArray<FString> FAcNativeFellowshipChat::Observe(const AcCore::FSocialEvent& Event,
	const AcCore::FFellowshipFullUpdate* Applied, uint32 PlayerId)
{
	TArray<FString> Lines;
	const uint32 EventType = Event.Envelope.EventType;
	if (EventType == AcCore::FellowshipFullUpdateEventType)
	{
		if (!Applied)
		{
			return Lines;
		}
		const bool bCreated = !bInFellowship;
		Keep(*Applied);
		// A full update for a fellowship the player is already in says nothing (a new fellow comes by its update).
		if (bCreated)
		{
			Lines.Add(LeaderId == PlayerId
				? FString::Printf(TEXT("You have created the Fellowship of %s."), *Name)
				: FString::Printf(TEXT("You have been recruited into the %s fellowship, a fellowship led by %s."),
					*Name, *FindName(LeaderId)));
		}
		return Lines;
	}
	if (!bInFellowship)
	{
		return Lines;
	}
	if (EventType == AcCore::FellowshipUpdateFellowEventType)
	{
		const auto* Update = std::get_if<AcCore::FFellowshipMemberUpdate>(&Event.Payload);
		if (!Update || !Applied)
		{
			return Lines;
		}
		const uint32 FellowId = Update->Member.CharacterId;
		const bool bAdded = !Members.Contains(FellowId);
		Keep(*Applied);
		if (bAdded && FellowId != PlayerId)
		{
			Lines.Add(FString::Printf(TEXT("%s is now a member of your Fellowship."), *FindName(FellowId)));
		}
		return Lines;
	}
	if (EventType == AcCore::FellowshipDisbandEventType)
	{
		Lines.Add(LeaderId == PlayerId ? FString(TEXT("You have disbanded your Fellowship."))
			: FString::Printf(TEXT("%s has disbanded your Fellowship."), *FindName(LeaderId)));
		Leave();
		return Lines;
	}
	const auto* Notice = std::get_if<AcCore::FFellowshipCharacterNotice>(&Event.Payload);
	if (!Notice || (EventType != AcCore::FellowshipQuitEventType && EventType != AcCore::FellowshipDismissEventType))
	{
		return Lines;
	}
	const uint32 FellowId = Notice->CharacterId;
	if (FellowId == PlayerId)
	{
		Lines.Add(EventType == AcCore::FellowshipQuitEventType
			? FString::Printf(TEXT("You are no longer a member of the %s Fellowship."), *Name)
			: FString::Printf(TEXT("%s has dismissed you from the Fellowship."), *FindName(LeaderId)));
		Leave();
		return Lines;
	}
	if (!Members.Contains(FellowId))
	{
		return Lines;
	}
	const FString Fellow = FindName(FellowId);
	if (EventType == AcCore::FellowshipQuitEventType)
	{
		Lines.Add(FString::Printf(TEXT("%s has left your Fellowship."), *Fellow));
	}
	else
	{
		Lines.Add(LeaderId == PlayerId ? FString::Printf(TEXT("You dismiss %s from your Fellowship."), *Fellow)
			: FString::Printf(TEXT("%s has been dismissed from the Fellowship."), *Fellow));
	}
	Members.Remove(FellowId);
	return Lines;
}

void FAcNativeFellowshipChat::Keep(const AcCore::FFellowshipFullUpdate& Fellowship)
{
	bInFellowship = true;
	Name = ToText(Fellowship.Name);
	LeaderId = Fellowship.LeaderId;
	Members.Reset();
	for (const AcCore::FFellowshipMember& Member : Fellowship.Members)
	{
		Members.Add(Member.CharacterId, ToText(Member.Name));
	}
}

void FAcNativeFellowshipChat::Leave()
{
	bInFellowship = false;
	Name.Reset();
	LeaderId = 0;
	Members.Reset();
}

FString FAcNativeFellowshipChat::FindName(uint32 CharacterId) const
{
	const FString* Found = Members.Find(CharacterId);
	return Found ? *Found : FString();
}
