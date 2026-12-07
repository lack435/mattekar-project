#pragma once

#include "HAL/Platform.h"

struct FAcItemDetailRecordState;
struct FAcNativeAppraisal;

/** Project appraisal properties into the item-detail channel used by both views. */
FAcItemDetailRecordState AcProjectNativeItemDetail(const FAcNativeAppraisal& Appraisal, uint32 PlayerEpoch);
