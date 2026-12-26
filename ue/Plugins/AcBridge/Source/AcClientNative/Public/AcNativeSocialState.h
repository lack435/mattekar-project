#pragma once

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcFellowshipXpShare.h"
#include "AcCore/AcSocialActions.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

enum class EAcNativeSocialCommandKind : uint8
{
	Action,
	KickVassal,
	AnswerLocal,
	AnswerServer,
	Squelch,
	/** An /allegiance form retail does not recognise: its local help line, nothing sent (#5938). */
	AllegianceHelp
};

enum class EAcNativeSquelchKind : uint8
{
	Character,
	Account,
	Global,
	RemoveVisibleEntry,
	ListCharacters,
	ListGlobal,
	ListTypes,
};

struct FAcNativeSquelchCommand
{
	EAcNativeSquelchKind Kind = EAcNativeSquelchKind::Character;
	FString Name;
	FString UsageError;
	uint32 ChatType = 1;
	bool bAdd = true;
	bool bLastTeller = false;
};

struct FAcNativeSocialCommand
{
	EAcNativeSocialCommandKind Kind = EAcNativeSocialCommandKind::Action;
	AcCore::FSocialAction Action;
	uint32 TargetId = 0;
	uint32 Type = 0;
	uint32 Context = 0;
	bool bAccepted = false;
	FAcNativeSquelchCommand Squelch;
};

struct FAcNativeSocialRequest
{
	uint32 Context = 0;
	FString Text;
	bool bPending = false;
};

struct FAcNativeSocialSnapshot
{
	std::optional<AcCore::FFellowshipFullUpdate> Fellowship;
	std::optional<AcCore::FAllegianceProfile> Allegiance;
	std::vector<AcCore::FFellowshipXpShare> FellowshipXpShares;
	TMap<uint32, FString> AllegianceTitles;
	std::vector<AcCore::FFriendData> Friends;
	std::optional<AcCore::FSquelchDatabase> Squelch;
	std::optional<AcCore::FSocialActionPrompt> LocalPrompt;
	FAcNativeSocialRequest FellowshipInvite;
	FAcNativeSocialRequest AllegianceInvite;
	FString Status;
	/** Moves when a request sets Status, so a reader tells a new line from an old one sent again (#9647). */
	uint32 StatusGeneration = 0;
	uint32 PlayerId = 0;
	uint32 PromptGeneration = 0;
	bool bShareExperience = false;
	bool bRefused = false;
	bool bSquelchPending = false;
};
