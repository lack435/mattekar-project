#include "../src/material_source.h"

#include <assert.h>

int main()
{
    {
        const AcEquippedMaterialSource sources[] = {
            {0x60000001u, 0x00000400u, 0x40u},
            {0x60000002u, 0x00000008u, 0x03u},
        };
        uint32_t iid = 0, material = 0, flags = 0;
        assert(AcResolvePartMaterialSource(sources, 2, 9, &iid, &material, &flags));
        assert(iid == 0x60000001u);
        assert(material == 0x40u);
        assert(flags == (AC_PART_SOURCE_ITEM_VALID | AC_PART_SOURCE_MATERIAL_VALID));
    }
    {
        const AcEquippedMaterialSource sources[] = {
            {0x60000001u, 0x00000400u, 0x40u},
            {0x60000002u, 0x00000400u, 0x38u},
        };
        uint32_t iid = 1, material = 1, flags = 1;
        assert(!AcResolvePartMaterialSource(sources, 2, 9, &iid, &material, &flags));
        assert(iid == 0 && material == 0 && flags == AC_PART_SOURCE_NONE);
    }
    {
        const AcEquippedMaterialSource sources[] = {
            {0x60000003u, 0x00004000u, 0xFFFFFFFFu},
        };
        uint32_t iid = 0, material = 0, flags = 0;
        assert(AcResolvePartMaterialSource(sources, 1, 16, &iid, &material, &flags));
        assert(iid == 0x60000003u);
        assert(material == 0);
        assert(flags == AC_PART_SOURCE_ITEM_VALID);
    }
      {
          const AcEquippedMaterialSource sources[] = {
              {0x60000004u, 0x00000400u, 0x40u},
        };
        uint32_t iid = 1, material = 1, flags = 1;
          assert(!AcResolvePartMaterialSource(sources, 1, 99, &iid, &material, &flags));
          assert(iid == 0 && material == 0 && flags == AC_PART_SOURCE_NONE);
      }
      {
          const AcEquippedMaterialSource sources[] = {
              {0, 0x00000400u, 0x40u},
          };
          uint32_t iid = 1, material = 1, flags = 1;
          assert(!AcResolvePartMaterialSource(sources, 1, 9, &iid, &material, &flags));
          assert(iid == 0 && material == 0 && flags == AC_PART_SOURCE_NONE);
      }
      assert(!AcShouldPublishPartSource(0x01000001u, 0x01000001u, AC_PART_SOURCE_NONE));
      assert(AcShouldPublishPartSource(
          0x01000001u, 0x01000001u, AC_PART_SOURCE_ITEM_VALID));
      assert(AcShouldPublishPartSource(
          0x01000002u, 0x01000001u, AC_PART_SOURCE_NONE));
      return 0;
  }
