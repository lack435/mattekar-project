#pragma once

#include "CoreTypes.h"

namespace AcCore
{
	struct FFellowshipFullUpdate;
	struct FFellowshipMember;
}

struct FAcFellowshipMemberState;

uint32 AcProjectFellowshipFlags(const AcCore::FFellowshipFullUpdate& Profile);
void AcProjectFellowshipMember(const AcCore::FFellowshipMember& Member, FAcFellowshipMemberState& Out);
