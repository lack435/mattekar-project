#include "../src/multi_client_policy.h"
#include "ac_bridge_protocol.h"
#include <assert.h>
#include <string.h>
#include <initializer_list>
#include <vector>

// A synthetic client image with `spec`'s site planted at `at`, carrying `range` in its patch
// range. The filler is 0x90 (nop) so nothing else can match by accident.
static std::vector<unsigned char> Image(const AcCodePatchSpec& spec, size_t at,
                                        const unsigned char* range)
{
    std::vector<unsigned char> image(4096, 0x90);
    memcpy(&image[at], spec.signature, spec.signature_size);
    memcpy(&image[at + spec.patch_index], range, spec.patch_size);
    return image;
}

static void CheckSite(const AcCodePatchSpec& spec)
{
    // The stock client: one site, found at its first patched byte.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock);
        AcCodePatchSite site = AcFindCodePatchSite(image.data(), image.size(), spec);
        assert(site.state == AC_CODE_PATCH_UNPATCHED);
        assert(site.patch_offset == 1000 + spec.patch_index);
    }
    // Patched already (an earlier call, or another tool): found, and left alone.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.patched);
        assert(AcFindCodePatchSite(image.data(), image.size(), spec).state == AC_CODE_PATCH_ALREADY);
    }
    // Anything else in the patch range is a build we do not know: refuse.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock);
        image[1000 + spec.patch_index + spec.patch_size - 1] ^= 0x01;
        assert(AcFindCodePatchSite(image.data(), image.size(), spec).state == AC_CODE_PATCH_UNKNOWN);
    }
    // Two matches: refuse rather than take the first.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock);
        memcpy(&image[2000], spec.signature, spec.signature_size);
        assert(AcFindCodePatchSite(image.data(), image.size(), spec).state == AC_CODE_PATCH_AMBIGUOUS);
    }
    // One wrong byte outside the patch range disqualifies the match.
    for (size_t i = 0; i < spec.signature_size; ++i) {
        if (i >= spec.patch_index && i < spec.patch_index + spec.patch_size) continue;
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock);
        image[1000 + i] ^= 0xFF;
        assert(AcFindCodePatchSite(image.data(), image.size(), spec).state == AC_CODE_PATCH_NOT_FOUND);
    }
    // A signature running past the end of the window never matches.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock);
        assert(AcFindCodePatchSite(image.data(), 1000 + spec.signature_size - 1, spec).state ==
               AC_CODE_PATCH_NOT_FOUND);
        assert(AcFindCodePatchSite(image.data(), 1000 + spec.signature_size, spec).state ==
               AC_CODE_PATCH_UNPATCHED);
    }
    assert(AcFindCodePatchSite(nullptr, 4096, spec).state == AC_CODE_PATCH_NOT_FOUND);
}

int main()
{
    const AcSuspendedLaunchPatches decal = AcPlanSuspendedLaunchPatches(true, false);
    assert(decal.bAllowMultipleClients && decal.bShareDats);
    const AcSuspendedLaunchPatches writableDecal = AcPlanSuspendedLaunchPatches(true, true);
    assert(writableDecal.bAllowMultipleClients && !writableDecal.bShareDats);
    const AcSuspendedLaunchPatches generic = AcPlanSuspendedLaunchPatches(false, false);
    assert(!generic.bAllowMultipleClients && generic.bShareDats);
    const AcSuspendedLaunchPatches writableGeneric = AcPlanSuspendedLaunchPatches(false, true);
    assert(!writableGeneric.bAllowMultipleClients && !writableGeneric.bShareDats);

    CheckSite(AC_RUNNING_CHECK_PATCH);
    CheckSite(AC_UNIQUE_PORT_PATCH);
    CheckSite(AC_DAT_READONLY_PATCH);
    CheckSite(AC_DAT_SHARE_PATCH);

    // Instance names: 0 is the plain name; others gain ".i<n>".
    char name[64];
    assert(AcBridge_InstanceName(name, sizeof(name), "Global\\AC1Bridge.State.v1", 0u));
    assert(strcmp(name, "Global\\AC1Bridge.State.v1") == 0);
    assert(AcBridge_InstanceName(name, sizeof(name), "Global\\AC1Bridge.State.v1", 3u));
    assert(strcmp(name, "Global\\AC1Bridge.State.v1.i3") == 0);
    assert(AcBridge_InstanceName(name, sizeof(name), "Local\\AC1Bridge.InputMutex", 15u));
    assert(strcmp(name, "Local\\AC1Bridge.InputMutex.i15") == 0);
    assert(!AcBridge_InstanceName(name, sizeof(name), "X", AC_BRIDGE_MAX_INSTANCES));
    assert(name[0] == '\0');
    // Exactly enough room fits; one byte less does not, and leaves an empty string.
    char exact[7];
    assert(AcBridge_InstanceName(exact, sizeof(exact), "ab", 12u) && strcmp(exact, "ab.i12") == 0);
    char small[6];
    assert(!AcBridge_InstanceName(small, sizeof(small), "ab", 12u) && small[0] == '\0');

    // The environment value: a plain decimal below the limit.
    unsigned instance = 99u;
    assert(AcBridge_ParseInstance("0", &instance) && instance == 0u);
    assert(AcBridge_ParseInstance("7", &instance) && instance == 7u);
    assert(AcBridge_ParseInstance("15", &instance) && instance == 15u);
    for (const char* bad : {"", "16", "-1", "+1", " 1", "1 ", "01", "1x", "99999999999"}) {
        instance = 42u;
        assert(!AcBridge_ParseInstance(bad, &instance) && instance == 42u);
    }
    assert(!AcBridge_ParseInstance(nullptr, &instance));
    return 0;
}
