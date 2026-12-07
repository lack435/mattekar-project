#pragma once

#include "AcCore/AcBookEvents.h"
#include "HAL/Platform.h"

struct FAcNativeBookSnapshot
{
	uint32 BookId = 0;
	uint32 OpenGeneration = 0;
	uint32 PlayerId = 0;
	uint32 LastRequest = 0;
	uint32 LastRefusal = 0;
	int32 CurrentPage = -1;
	bool bOpen = false;
	bool bRequestPending = false;
	bool bCloseForRange = false;
	std::string Title;
	AcCore::FBookContents Contents;
};

struct FAcNativeBookCommand
{
	uint32 BookId = 0;
	uint32 OpenGeneration = 0;
	uint32 Request = 0;
	int32 CurrentPage = -1;
	int32 TargetPage = -1;
	bool bClose = false;
	bool bSave = false;
	std::string Text;
};
