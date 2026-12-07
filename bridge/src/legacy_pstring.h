// legacy_pstring.h -- the retail AC1Legacy::PStringBase<char> constructor/destructor pair.
//
// The housing and social mailboxes build an AC1Legacy narrow string to pass a name to a
// CM_* event. Its one word points at the START of the ref buffer (vtable +0x00, refcount
// +0x04, length +0x08, text +0x14). The nonlegacy PStringBase<T> destructor (RVA
// 0x0011B0, used for the PStringBase<ushort> chat and pre-world strings) expects a word
// pointing at the TEXT instead, so on a legacy string it decrements the dword 0x10 bytes
// BEFORE the ref buffer -- another heap block -- and leaks the string (#2147). Always
// release a string built by the legacy constructor with the legacy destructor below.

#pragma once

#include <stdint.h>

namespace AcBridgeLegacyPString {
    // AC1Legacy::PStringBase<char>::PStringBase(const char*), thiscall.
    const uint32_t CTOR_RVA = 0x08C3E0u;
    // AC1Legacy::PStringBase<char>::~PStringBase(), thiscall: decrements [buffer+4] and
    // calls the ref buffer's deleting destructor when it reaches zero.
    const uint32_t DTOR_RVA = 0x1ABB30u;
}
