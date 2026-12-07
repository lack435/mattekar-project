#include "../src/hidden_client_policy.h"
#include "../src/windowed_policy.h"
#include <assert.h>
#include <string.h>
#include <vector>

// A synthetic client image with `spec`'s site planted at `at`, carrying `value` as its
// wildcard byte. The filler is 0x90 (nop) so nothing else can match by accident.
static std::vector<unsigned char> Image(const AcCodeByteSpec& spec, size_t at,
                                        unsigned char value)
{
    std::vector<unsigned char> image(4096, 0x90);
    memcpy(&image[at], spec.signature, spec.signature_size);
    image[at + spec.patch_index] = value;
    return image;
}

static void CheckSite(const AcCodeByteSpec& spec)
{
    // The stock client: one site, reported at its wildcard byte.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock_byte);
        AcCodeByteSite site = AcFindCodeByteSite(spec, image.data(), image.size());
        assert(site.state == AC_CODE_BYTE_UNPATCHED);
        assert(site.patch_offset == 1000 + spec.patch_index);
    }
    // Patched already (an earlier call): found, and left alone.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.patch_byte);
        AcCodeByteSite site = AcFindCodeByteSite(spec, image.data(), image.size());
        assert(site.state == AC_CODE_BYTE_ALREADY);
    }
    // Any other value is a build we do not know: refuse.
    {
        std::vector<unsigned char> image = Image(spec, 1000, 0x7E);
        AcCodeByteSite site = AcFindCodeByteSite(spec, image.data(), image.size());
        assert(site.state == AC_CODE_BYTE_UNKNOWN);
    }
    // Two matches: refuse rather than take the first.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock_byte);
        memcpy(&image[2000], spec.signature, spec.signature_size);
        AcCodeByteSite site = AcFindCodeByteSite(spec, image.data(), image.size());
        assert(site.state == AC_CODE_BYTE_AMBIGUOUS);
    }
    // One wrong byte anywhere outside the wildcard disqualifies the match.
    for (size_t i = 0; i < spec.signature_size; ++i) {
        if (i == spec.patch_index) {
            continue;
        }
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock_byte);
        image[1000 + i] ^= 0xFF;
        AcCodeByteSite site = AcFindCodeByteSite(spec, image.data(), image.size());
        assert(site.state == AC_CODE_BYTE_NOT_FOUND);
    }
    // A signature running past the end of the window never matches; no image at all.
    {
        std::vector<unsigned char> image = Image(spec, 1000, spec.stock_byte);
        AcCodeByteSite site = AcFindCodeByteSite(spec, image.data(),
                                                 1000 + spec.signature_size - 1);
        assert(site.state == AC_CODE_BYTE_NOT_FOUND);
        site = AcFindCodeByteSite(spec, nullptr, 4096);
        assert(site.state == AC_CODE_BYTE_NOT_FOUND);
    }
}

int main()
{
    CheckSite(AC_HIDDEN_START_SITE);
    CheckSite(AC_HIDDEN_STYLE_SITE);

    // The launch applies these next to the windowed patch in one image: no signature
    // finds another's site.
    {
        std::vector<unsigned char> style = Image(AC_HIDDEN_STYLE_SITE, 1000,
                                                 AC_HIDDEN_STYLE_STOCK_BYTE);
        assert(AcFindCodeByteSite(AC_HIDDEN_START_SITE, style.data(), style.size()).state ==
               AC_CODE_BYTE_NOT_FOUND);
        assert(AcFindWindowedSite(style.data(), style.size()).state == AC_WINDOWED_NOT_FOUND);
        std::vector<unsigned char> start = Image(AC_HIDDEN_START_SITE, 1000,
                                                 AC_HIDDEN_START_STOCK_BYTE);
        assert(AcFindCodeByteSite(AC_HIDDEN_STYLE_SITE, start.data(), start.size()).state ==
               AC_CODE_BYTE_NOT_FOUND);
    }

    // The patched presentation styles are the stock ones without WS_VISIBLE, nothing else:
    // the site computes (FullScreen ? 0x7F360000 : 0) + (top byte << 24 | 0xCA0000).
    {
        const uint32_t stockAdd = ((uint32_t)AC_HIDDEN_STYLE_STOCK_BYTE << 24) | 0x00CA0000u;
        const uint32_t patchAdd = ((uint32_t)AC_HIDDEN_STYLE_PATCH_BYTE << 24) | 0x00CA0000u;
        assert(stockAdd == 0x12CA0000u);
        assert(patchAdd == (stockAdd & ~AC_WINDOW_STYLE_VISIBLE));
        assert(0x7F360000u + patchAdd == ((0x7F360000u + stockAdd) & ~AC_WINDOW_STYLE_VISIBLE));
    }

    // A client style rewrite keeps the window's current visibility, both ways.
    assert(AcClientStyle(false, 0x12CA0000u) == 0x02CA0000u);   // hidden stays hidden
    assert(AcClientStyle(true, 0x02CA0000u) == 0x12CA0000u);    // shown stays shown
    assert(AcClientStyle(true, 0x12CA0000u) == 0x12CA0000u);    // stock, visible: untouched
    assert(AcClientStyle(false, 0x02CA0000u) == 0x02CA0000u);   // patched, hidden: untouched

    // A policy-hidden client that another application's thread lost the foreground to
    // hands it back; nothing else does.
    assert(AcShouldReturnForeground(true, false, true, 7u, 3u));
    assert(!AcShouldReturnForeground(false, false, true, 7u, 3u));   // no hide policy
    assert(!AcShouldReturnForeground(true, true, true, 7u, 3u));     // shown on purpose
    assert(!AcShouldReturnForeground(true, false, false, 7u, 3u));   // deactivation
    assert(!AcShouldReturnForeground(true, false, true, 0u, 3u));    // unknown thread
    assert(!AcShouldReturnForeground(true, false, true, 3u, 3u));    // its own thread
    return 0;
}
