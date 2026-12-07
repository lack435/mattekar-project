// housing_capture_readers.cpp -- SEH-guarded decoders of the client's retained HouseData and house
// profile structures (payment lists, PStrings) into the published snapshots.
// Split from housing_capture.cpp; the client layout, shared capture state and
// cross-unit entry points it uses are in housing_capture_internal.h.

#include <windows.h>
#include <string.h>
#include "legacy_pstring.h"
#include "housing_capture_internal.h"

namespace HousingCapturePrivate {
    size_t ReadablePrefix(const void* address, size_t size) {
        if (!address || size == 0u) return 0u;
        uintptr_t cursor = reinterpret_cast<uintptr_t>(address);
        const uintptr_t end = cursor + size;
        if (end < cursor) return 0u;
        const uintptr_t begin = cursor;
        while (cursor < end) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(reinterpret_cast<const void*>(cursor), &mbi, sizeof(mbi)) ||
                    mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) {
                break;
            }
            const DWORD access = mbi.Protect & 0xFFu;
            if (access != PAGE_READONLY && access != PAGE_READWRITE &&
                    access != PAGE_WRITECOPY && access != PAGE_EXECUTE_READ &&
                    access != PAGE_EXECUTE_READWRITE && access != PAGE_EXECUTE_WRITECOPY) break;
            const uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
            if (region_end <= cursor) break;
            cursor = region_end < end ? region_end : end;
        }
        return static_cast<size_t>(cursor - begin);
    }

    bool IsReadableRange(const void* address, size_t size) {
        return size != 0u && ReadablePrefix(address, size) == size;
    }

    bool CopyPString(uintptr_t buffer, char* destination, uint32_t* row_flags,
            uint32_t truncated_flag) {
        if (!buffer || buffer > UINTPTR_MAX - PSTRING_TEXT_OFFSET) return false;
        const uintptr_t text = buffer + PSTRING_TEXT_OFFSET;
        destination[0] = '\0';
        const size_t readable = ReadablePrefix(reinterpret_cast<const void*>(text),
            AC_HOUSING_PAYMENT_NAME_MAX);
        if (!readable) return false;
        for (uint32_t i = 0u; i < readable; ++i) {
            const char value = *reinterpret_cast<const char*>(text + i);
            if (i < AC_HOUSING_PAYMENT_NAME_MAX - 1u) destination[i] = value;
            if (value == '\0') {
                destination[AC_HOUSING_PAYMENT_NAME_MAX - 1u] = '\0';
                return true;
            }
        }
        if (readable < AC_HOUSING_PAYMENT_NAME_MAX) return false;
        destination[AC_HOUSING_PAYMENT_NAME_MAX - 1u] = '\0';
        *row_flags |= truncated_flag;
        return true;
    }

      bool CopyPaymentList(uintptr_t list, AcHousingPayment* destination,
              uint32_t* out_count, uint32_t* snapshot_flags,
              uint32_t complete_flag, uint32_t overflow_flag,
              uint32_t presence_flag) {
        const uintptr_t head = *reinterpret_cast<const uintptr_t*>(list + 4u);
        const uintptr_t tail = *reinterpret_cast<const uintptr_t*>(list + 8u);
        const uint32_t count = *reinterpret_cast<const uint32_t*>(list + 12u);
          if (count > AC_HOUSING_MAX_PAYMENTS) {
              *out_count = 0u;
              *snapshot_flags |= overflow_flag;
              *snapshot_flags &= ~(complete_flag | presence_flag);
              return true;
        }
        *out_count = count;
        if (count == 0u) return head == 0u && tail == 0u;
        if (!head || !tail) return false;
        uintptr_t visited[AC_HOUSING_MAX_PAYMENTS]{};
        uintptr_t node = head;
        uintptr_t previous = 0u;
        for (uint32_t i = 0u; i < count; ++i) {
            if (!IsReadableRange(reinterpret_cast<const void*>(node), PAYMENT_NODE_SIZE)) return false;
            for (uint32_t j = 0u; j < i; ++j) if (visited[j] == node) return false;
            visited[i] = node;
            if (*reinterpret_cast<const uintptr_t*>(node + 0x1Cu) != previous) return false;
            AcHousingPayment& row = destination[i];
            row.wcid = *reinterpret_cast<const uint32_t*>(node + 0x04u);
            row.required = *reinterpret_cast<const uint32_t*>(node + 0x08u);
            row.paid = *reinterpret_cast<const uint32_t*>(node + 0x0Cu);
            if (!row.wcid || !row.required || row.paid > row.required) return false;
            const uintptr_t singular = *reinterpret_cast<const uintptr_t*>(node + 0x10u);
            const uintptr_t plural = *reinterpret_cast<const uintptr_t*>(node + 0x14u);
            if (!CopyPString(singular, row.singular, &row.flags,
                    AC_HOUSING_PAYMENT_SINGULAR_TRUNCATED) ||
                    !CopyPString(plural, row.plural, &row.flags,
                    AC_HOUSING_PAYMENT_PLURAL_TRUNCATED) ||
                    row.singular[0] == '\0' || row.plural[0] == '\0') return false;
            previous = node;
            node = *reinterpret_cast<const uintptr_t*>(node + 0x18u);
        }
        return node == 0u && previous == tail;
    }

    bool CopyHouseData(uintptr_t house, AcHousingSnapshot* out) {
        out->schema = AC_HOUSING_SCHEMA;
        out->byte_size = sizeof(*out);
        out->flags = AC_HOUSING_VALID | AC_HOUSING_COMPLETE;
        if (!house) return true;
        __try {
            if (!IsReadableRange(reinterpret_cast<const void*>(house), HOUSE_DATA_SIZE)) return false;
            out->purchase_time = *reinterpret_cast<const uint32_t*>(house + 0x04u);
            out->maintenance_time = *reinterpret_cast<const uint32_t*>(house + 0x08u);
            out->cell_id = *reinterpret_cast<const uint32_t*>(house + 0x30u);
            out->origin_x = *reinterpret_cast<const float*>(house + 0x68u);
            out->origin_y = *reinterpret_cast<const float*>(house + 0x6Cu);
            out->origin_z = *reinterpret_cast<const float*>(house + 0x70u);
            out->house_type = *reinterpret_cast<const uint32_t*>(house + 0x74u);
            out->maintenance_free = *reinterpret_cast<const uint32_t*>(house + 0x78u);
              out->flags |= AC_HOUSING_HAS_HOUSE;
              return CopyPaymentList(house + 0x0Cu, out->purchase,
                         &out->purchase_count, &out->flags,
                         AC_HOUSING_COMPLETE, AC_HOUSING_OVERFLOW, 0u) &&
                     CopyPaymentList(house + 0x1Cu, out->maintenance,
                         &out->maintenance_count, &out->flags,
                         AC_HOUSING_COMPLETE, AC_HOUSING_OVERFLOW, 0u);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    bool CopyHouseProfile(uint32_t marker_iid, uintptr_t profile,
            AcHousingProfileSnapshot* out) {
        out->schema = AC_HOUSING_PROFILE_SCHEMA;
        out->byte_size = sizeof(*out);
        out->flags = AC_HOUSING_PROFILE_VALID | AC_HOUSING_PROFILE_COMPLETE |
            AC_HOUSING_PROFILE_ACTIVE;
        out->marker_iid = marker_iid;
        if (!marker_iid || !profile) return false;
        __try {
            if (!IsReadableRange(reinterpret_cast<const void*>(profile),
                    HOUSE_PROFILE_SIZE)) return false;
            out->house_id = *reinterpret_cast<const uint32_t*>(profile + 0x04u);
            out->owner_iid = *reinterpret_cast<const uint32_t*>(profile + 0x08u);
            out->bitmask = *reinterpret_cast<const uint32_t*>(profile + 0x10u);
            out->min_level = *reinterpret_cast<const uint32_t*>(profile + 0x34u);
            out->max_level = *reinterpret_cast<const uint32_t*>(profile + 0x38u);
            out->min_allegiance_rank =
                *reinterpret_cast<const uint32_t*>(profile + 0x3Cu);
            out->max_allegiance_rank =
                *reinterpret_cast<const uint32_t*>(profile + 0x40u);
            out->maintenance_free =
                *reinterpret_cast<const uint32_t*>(profile + 0x44u);
              out->house_type = *reinterpret_cast<const uint32_t*>(profile + 0x48u);
              if (!out->house_id) return false;
              // v111 (#2086): the owner-name PString at +0x0C. An absent or unreadable name
              // stays empty (the house still publishes); an unowned house has none.
              static_assert(AC_HOUSING_OWNER_NAME_MAX == AC_HOUSING_PAYMENT_NAME_MAX,
                  "CopyPString fills AC_HOUSING_PAYMENT_NAME_MAX bytes");
              if (!CopyPString(*reinterpret_cast<const uintptr_t*>(profile + 0x0Cu),
                      out->owner_name, &out->flags,
                      AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED)) {
                  out->owner_name[0] = '\0';
                  out->flags &= ~static_cast<uint32_t>(AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED);
              }
              return CopyPaymentList(profile + 0x14u, out->purchase,
                         &out->purchase_count, &out->flags,
                         AC_HOUSING_PROFILE_COMPLETE, AC_HOUSING_PROFILE_OVERFLOW,
                         AC_HOUSING_PROFILE_ACTIVE) &&
                     CopyPaymentList(profile + 0x24u, out->maintenance,
                         &out->maintenance_count, &out->flags,
                         AC_HOUSING_PROFILE_COMPLETE, AC_HOUSING_PROFILE_OVERFLOW,
                         AC_HOUSING_PROFILE_ACTIVE);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
}
