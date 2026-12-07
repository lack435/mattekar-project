// object_walk_vendor.cpp -- the vendor read model (v44, ADR 0017 P5a).
// Split from object_walk.cpp; the client layout and read helpers it uses are in
// object_walk_internal.h, and AcBridge_PublishFrame (object_walk.cpp) drives it.

#include <windows.h>
#include <string.h>
#include <cmath>
#include "vendor_capture.h"
#include "object_walk_internal.h"

namespace ObjectWalkPrivate {
      // ---- Vendor read model (v44, ADR 0017 P5a) --------------------------
      AcVendorSnapshot g_vendorV44Scratch{};
      AcVendorSnapshot g_vendorV44Last{};
      AcVendorCapture g_vendorCaptureScratch{};
      bool g_vendorV44EverPublished = false;
      uint64_t g_vendorV44Generation = 0;
      uint32_t g_vendorV44PlayerEpoch = 0;

      void CopyVendorString(char* out, const char* source) {
          uint32_t index = 0;
          if (source) {
              for (; index + 1u < AC_VENDOR_NAME_MAX && source[index]; ++index)
                  out[index] = source[index];
          }
          out[index] = 0;
      }

      void VendorCopyMetadata(const AcInventoryNode& source, AcVendorItem* out) {
          out->wcid = source.wcid;
          out->unit_value = source.base_value / (source.stack_size ? source.stack_size : 1u);
          out->base_icon_did = source.base_icon_did;
          out->underlay_icon_did = source.underlay_icon_did;
          out->overlay_icon_did = source.overlay_icon_did;
          out->item_type = source.item_type;
          out->metadata_flags = source.metadata_flags;
          out->client_flags = source.client_flags;
          out->ui_effects = source.ui_effects;
          memcpy(out->name, source.name, sizeof(out->name));
      }

      uint32_t VendorAcceptanceFlags(
              uintptr_t base, const AcVendorCapture& vendor,
              const AcInventoryNode& item, uintptr_t weenie, bool* valid) {
          const uint32_t VENDOR_ACCEPTABILITY_RVA = 0x1D2A90;
          const uint32_t ACC_WEENIE_PWD = 0x98;
          const uint32_t RETAINED = 0x01000000u;
          const uint32_t UI_EFFECT_MAGICAL = 0x00000001u;
          struct VendorProfileView {
              uint32_t vftable;
              uint32_t itemTypes;
              int32_t minimumValue;
              int32_t maximumValue;
              uint32_t magic;
              float buyPriceMultiplier;
              float sellPriceMultiplier;
          } profile{
              0u, vendor.itemTypes, vendor.minimumValue, vendor.maximumValue,
              vendor.acceptsMagic, vendor.buyPriceMultiplier,
              vendor.sellPriceMultiplier};
          static_assert(offsetof(VendorProfileView, itemTypes) == 0x04,
              "VendorProfile item-type offset drift");
          static_assert(offsetof(VendorProfileView, magic) == 0x10,
              "VendorProfile magic offset drift");
          typedef uint32_t(__thiscall* VendorAcceptabilityFn)(
              void* profile, void* publicWeenieDesc);
          if (!weenie) {
              *valid = false;
              return AC_VENDOR_ITEM_REJECTED_TYPE;
          }
          // InqAcceptability covers the retail type, retained, and value rules
          // but does not inspect VendorProfile::magic. The retail magical
          // contour is the authoritative UI_EFFECT_MAGICAL bit already
          // captured on the client-owned inventory node.
          if (!vendor.acceptsMagic &&
                  (item.ui_effects & UI_EFFECT_MAGICAL) != 0u)
              return AC_VENDOR_ITEM_REJECTED_MAGIC;
          const uint32_t reason = reinterpret_cast<VendorAcceptabilityFn>(
              base + VENDOR_ACCEPTABILITY_RVA)(
                  &profile, reinterpret_cast<void*>(weenie + ACC_WEENIE_PWD));
          if (reason == 0u) return AC_VENDOR_ITEM_ACCEPTED;
          if ((item.client_flags & RETAINED) != 0u)
              return AC_VENDOR_ITEM_REJECTED_RETAINED;
          if ((item.item_type & vendor.itemTypes) == 0u)
              return AC_VENDOR_ITEM_REJECTED_TYPE;
          if (reason == 2u) return AC_VENDOR_ITEM_REJECTED_NO_VALUE;
          if (reason == 3u) return AC_VENDOR_ITEM_REJECTED_BELOW_MIN;
          if (reason == 4u) return AC_VENDOR_ITEM_REJECTED_ABOVE_MAX;
          *valid = false;
          return AC_VENDOR_ITEM_REJECTED_TYPE;
      }

      uint32_t VendorBuyPrice(uintptr_t base, uint32_t unitValue,
                              uint32_t itemType, float multiplier,
                              uint32_t quantity, bool* valid) {
          const uint32_t SHOP_BUY_PRICE_RVA = 0x2B7060;
          typedef int(__cdecl* ShopBuyPriceFn)(
              int value, uint32_t type, float rate, int amount);
          if (!std::isfinite(multiplier) ||
                  unitValue > static_cast<uint32_t>(INT_MAX) ||
                  quantity > static_cast<uint32_t>(INT_MAX)) {
              *valid = false;
              return 0u;
          }
          const int result = reinterpret_cast<ShopBuyPriceFn>(
              base + SHOP_BUY_PRICE_RVA)(
                  static_cast<int>(unitValue), itemType, multiplier,
                  static_cast<int>(quantity));
          if (result <= 0) {
              *valid = false;
              return 0u;
          }
          return static_cast<uint32_t>(result);
      }

      bool VendorAppendItem(AcVendorSnapshotHeader* h, AcVendorItem** out) {
          if (h->item_count >= AC_VENDOR_MAX_ITEMS) {
              h->flags |= AC_VENDOR_SNAPSHOT_OVERFLOW;
              return false;
          }
          *out = &g_vendorV44Scratch.items[h->item_count++];
          return true;
      }

      // Returns 1 for a coherent active/inactive snapshot and -1 for a
      // transient fault that must preserve the last published state.
      int GatherVendorV44(uintptr_t base, uint32_t playerIid,
                          uint32_t playerEpoch, uint64_t observedFrame,
                          bool inventoryCoherent) {
          memset(&g_vendorV44Scratch, 0, sizeof(g_vendorV44Scratch));
          AcVendorSnapshotHeader* h = &g_vendorV44Scratch.header;
          h->schema = AC_VENDOR_SNAPSHOT_SCHEMA;
          h->byte_size = sizeof(AcVendorSnapshot);
          h->player_epoch = playerEpoch;
          h->observed_frame_lo = static_cast<uint32_t>(observedFrame);
          h->observed_frame_hi = static_cast<uint32_t>(observedFrame >> 32);

          if (g_vendorV44PlayerEpoch != playerEpoch) {
              AcBridge_ClearVendorCapture(AC_VENDOR_CLOSE_PLAYER_EPOCH);
              g_vendorV44PlayerEpoch = playerEpoch;
          }
          if (!playerIid) return 1;

          AcVendorCapture& capture = g_vendorCaptureScratch;
          if (!AcBridge_ReadVendorCapture(&capture)) return -1;
          h->response_generation = capture.responseGeneration;
          const bool profileValid =
              std::isfinite(capture.buyPriceMultiplier) &&
              std::isfinite(capture.sellPriceMultiplier) &&
              capture.acceptsMagic <= 1u;
          h->vendor_iid = capture.vendorIid;
          h->session_generation = capture.sessionGeneration;
          h->close_reason = capture.closeReason;
          h->currency_wcid = capture.currencyWcid;
          h->available_currency = capture.availableCurrency;
          h->accepted_item_types = capture.itemTypes;
          h->minimum_value = capture.minimumValue;
          h->maximum_value = capture.maximumValue;
          h->accepts_magic = capture.acceptsMagic;
          h->buy_price_multiplier = capture.buyPriceMultiplier;
          h->sell_price_multiplier = capture.sellPriceMultiplier;
          h->flags = AC_VENDOR_SNAPSHOT_VALID |
              (capture.flags & (AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY |
                  AC_VENDOR_SNAPSHOT_OVERFLOW | AC_VENDOR_SNAPSHOT_MALFORMED |
                  AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE));
          if (!profileValid)
              h->flags |= AC_VENDOR_SNAPSHOT_MALFORMED;
          CopyVendorString(h->currency_name, capture.currencyName);
          if (!capture.active) {
              if ((h->flags & (AC_VENDOR_SNAPSHOT_OVERFLOW |
                      AC_VENDOR_SNAPSHOT_MALFORMED)) == 0u)
                  h->flags |= AC_VENDOR_SNAPSHOT_COMPLETE;
              return 1;
          }
          h->flags |= AC_VENDOR_SNAPSHOT_ACTIVE;
          // A malformed committed open must invalidate the previous vendor
          // publication. It is a coherent terminal read-model state, not a
          // transient gather fault that should preserve stale data.
          if (!profileValid) return 1;
          if (!inventoryCoherent) return -1;
          if ((h->flags & AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY) != 0u) {
              uint64_t available = 0u;
              for (uint32_t index = 0;
                      index < g_inventoryV41Scratch.header.node_count; ++index) {
                  const AcInventoryNode& node = g_inventoryV41Scratch.nodes[index];
                  if (node.wcid != h->currency_wcid) continue;
                  available += node.max_stack_size ? node.stack_size : 1u;
              }
              if (available > UINT32_MAX) {
                  h->available_currency = UINT32_MAX;
                  h->flags |= AC_VENDOR_SNAPSHOT_OVERFLOW;
              } else {
                  h->available_currency = static_cast<uint32_t>(available);
              }
          }

          __try {
              const uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
              if (!objMaint) return -1;
              const uintptr_t vendorWeenie = WeenieLookup(objMaint, capture.vendorIid);
              if (vendorWeenie) {
                  AcInventoryNode vendorMetadata{};
                  InventoryCopyMetadata(base, vendorWeenie, &vendorMetadata);
                  memcpy(h->vendor_name, vendorMetadata.name, sizeof(h->vendor_name));
              } else {
                  h->flags |= AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE;
              }

              if (capture.declaredItemCount >
                      UINT32_MAX - g_inventoryV41Scratch.header.node_count) {
                  h->declared_item_count = UINT32_MAX;
                  h->flags |= AC_VENDOR_SNAPSHOT_OVERFLOW;
              } else {
                  h->declared_item_count = capture.declaredItemCount +
                      g_inventoryV41Scratch.header.node_count;
              }
              for (uint32_t index = 0; index < capture.itemCount; ++index) {
                  AcVendorItem* out = nullptr;
                  if (!VendorAppendItem(h, &out)) break;
                  const AcVendorCapturedItem& source = capture.items[index];
                  out->iid = source.iid;
                  out->stock_ordinal = index;
                  out->unit_price = source.unitPrice;
                  out->total_price = source.totalPrice;
                  out->currency_wcid = capture.currencyWcid;
                  if (source.amount < 0) {
                      out->quantity = UINT32_MAX;
                      out->maximum_quantity = UINT32_MAX;
                      out->flags = AC_VENDOR_ITEM_STOCK |
                          AC_VENDOR_ITEM_UNLIMITED;
                      ++h->stock_count;
                  } else {
                      out->quantity = static_cast<uint32_t>(source.amount);
                      out->maximum_quantity = out->quantity;
                      if ((capture.flags &
                              AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY) == 0u) {
                          out->flags = AC_VENDOR_ITEM_RECENTLY_SOLD;
                          ++h->recently_sold_count;
                      } else {
                          out->flags = AC_VENDOR_ITEM_STOCK;
                          ++h->stock_count;
                      }
                  }
                  const uintptr_t weenie = WeenieLookup(objMaint, source.iid);
                  if (weenie) {
                      AcInventoryNode metadata{};
                      InventoryCopyMetadata(base, weenie, &metadata);
                      VendorCopyMetadata(metadata, out);
                  } else {
                      h->flags |= AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE;
                  }
              }

              for (uint32_t index = 0;
                      index < g_inventoryV41Scratch.header.node_count; ++index) {
                  AcVendorItem* out = nullptr;
                  if (!VendorAppendItem(h, &out)) break;
                  const AcInventoryNode& source = g_inventoryV41Scratch.nodes[index];
                  const uintptr_t weenie = WeenieLookup(objMaint, source.iid);
                  out->iid = source.iid;
                  out->stock_ordinal = source.ordinal;
                  bool acceptanceValid = true;
                  out->flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE |
                      VendorAcceptanceFlags(
                          base, capture, source, weenie, &acceptanceValid);
                  if (!acceptanceValid)
                      h->flags |= AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE;
                  if (source.wielded) out->flags |= AC_VENDOR_ITEM_WIELDED;
                  out->quantity = source.stack_size ? source.stack_size : 1u;
                  out->maximum_quantity = out->quantity;
                  out->currency_wcid = capture.currencyWcid;
                  const uint32_t unitValue = source.base_value /
                      (source.stack_size ? source.stack_size : 1u);
                  if ((out->flags & AC_VENDOR_ITEM_ACCEPTED) != 0u) {
                      bool pricesValid = true;
                      out->unit_price = VendorBuyPrice(
                          base, unitValue, source.item_type,
                          capture.buyPriceMultiplier, 1u, &pricesValid);
                      out->total_price = VendorBuyPrice(
                          base, unitValue, source.item_type,
                          capture.buyPriceMultiplier, out->quantity,
                          &pricesValid);
                      if (!pricesValid)
                          h->flags |= AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE;
                  }
                  VendorCopyMetadata(source, out);
                  ++h->player_sell_candidate_count;
              }

              if (h->item_count != h->declared_item_count)
                  h->flags |= AC_VENDOR_SNAPSHOT_OVERFLOW;
              const uint32_t failureFlags = AC_VENDOR_SNAPSHOT_OVERFLOW |
                  AC_VENDOR_SNAPSHOT_MALFORMED |
                  AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE;
              if ((h->flags & failureFlags) == 0u)
                  h->flags |= AC_VENDOR_SNAPSHOT_COMPLETE;
              return 1;
          } __except (EXCEPTION_EXECUTE_HANDLER) {
              return -1;
          }
      }

      void PublishVendorV44(AcBridgeShared* shared) {
          AcVendorSnapshotHeader* h = &g_vendorV44Scratch.header;
          const uint32_t observedLo = h->observed_frame_lo;
          const uint32_t observedHi = h->observed_frame_hi;
          h->observed_frame_lo = 0;
          h->observed_frame_hi = 0;
          if (g_vendorV44EverPublished &&
                  memcmp(&g_vendorV44Scratch, &g_vendorV44Last,
                         sizeof(AcVendorSnapshot)) == 0) {
              h->observed_frame_lo = observedLo;
              h->observed_frame_hi = observedHi;
              return;
          }
          h->observed_frame_lo = observedLo;
          h->observed_frame_hi = observedHi;
          ++g_vendorV44Generation;
          if (!g_vendorV44Generation) ++g_vendorV44Generation;
          h->generation_lo = static_cast<uint32_t>(g_vendorV44Generation);
          h->generation_hi = static_cast<uint32_t>(g_vendorV44Generation >> 32);
          AcVendorSnapshot* destination = &shared->inventory_extension.vendor;
          const uint32_t seq = destination->header.seq;
          AcBridge_VendorBegin(destination);
          memcpy(reinterpret_cast<uint8_t*>(destination) + sizeof(uint32_t),
                 reinterpret_cast<const uint8_t*>(&g_vendorV44Scratch) +
                    sizeof(uint32_t),
                 sizeof(AcVendorSnapshot) - sizeof(uint32_t));
          destination->header.seq = seq + 1u;
          AcBridge_VendorEnd(destination);
          h->generation_lo = 0;
          h->generation_hi = 0;
          h->observed_frame_lo = 0;
          h->observed_frame_hi = 0;
          memcpy(&g_vendorV44Last, &g_vendorV44Scratch,
                 sizeof(AcVendorSnapshot));
          g_vendorV44EverPublished = true;
      }
}
