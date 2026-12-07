#include "../src/windowed_policy.h"
#include <assert.h>
#include <string.h>
#include <vector>

// A synthetic client image with the display-preference site planted at `at`, carrying
// `displacement` as its JNE displacement. The filler is 0x90 (nop) so nothing else can
// match by accident.
static std::vector<unsigned char> Image(size_t size, size_t at, unsigned char displacement)
{
    std::vector<unsigned char> image(size, 0x90);
    memcpy(&image[at], AC_WINDOWED_SIGNATURE, AC_WINDOWED_SIGNATURE_SIZE);
    image[at + AC_WINDOWED_PATCH_INDEX] = displacement;
    return image;
}

int main()
{
    // The stock client: one site, the JNE still skips the store, reported at its
    // displacement byte.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_WINDOWED_STOCK_BYTE);
        AcWindowedSite site = AcFindWindowedSite(image.data(), image.size());
        assert(site.state == AC_WINDOWED_UNPATCHED);
        assert(site.patch_offset == 1000 + AC_WINDOWED_PATCH_INDEX);
    }
    // Patched already (an earlier call): found, and left alone.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_WINDOWED_PATCH_BYTE);
        AcWindowedSite site = AcFindWindowedSite(image.data(), image.size());
        assert(site.state == AC_WINDOWED_ALREADY);
        assert(site.patch_offset == 1000 + AC_WINDOWED_PATCH_INDEX);
    }
    // Any other displacement is a build we do not know: refuse.
    {
        std::vector<unsigned char> image = Image(4096, 1000, 0x06);
        AcWindowedSite site = AcFindWindowedSite(image.data(), image.size());
        assert(site.state == AC_WINDOWED_UNKNOWN_BRANCH);
    }
    // Two matches: refuse rather than take the first.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_WINDOWED_STOCK_BYTE);
        memcpy(&image[2000], AC_WINDOWED_SIGNATURE, AC_WINDOWED_SIGNATURE_SIZE);
        image[2000 + AC_WINDOWED_PATCH_INDEX] = AC_WINDOWED_STOCK_BYTE;
        AcWindowedSite site = AcFindWindowedSite(image.data(), image.size());
        assert(site.state == AC_WINDOWED_AMBIGUOUS);
    }
    // One wrong byte anywhere outside the wildcard disqualifies the match (the absolute
    // address of the allow-fullscreen flag included).
    for (size_t i = 0; i < AC_WINDOWED_SIGNATURE_SIZE; ++i) {
        if (i == AC_WINDOWED_PATCH_INDEX) continue;
        std::vector<unsigned char> image = Image(4096, 1000, AC_WINDOWED_STOCK_BYTE);
        image[1000 + i] ^= 0xFF;
        AcWindowedSite site = AcFindWindowedSite(image.data(), image.size());
        assert(site.state == AC_WINDOWED_NOT_FOUND);
    }
    // A signature running past the end of the window never matches.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_WINDOWED_STOCK_BYTE);
        for (size_t size = 1000; size < 1000 + AC_WINDOWED_SIGNATURE_SIZE; ++size) {
            AcWindowedSite site = AcFindWindowedSite(image.data(), size);
            assert(site.state == AC_WINDOWED_NOT_FOUND);
        }
        AcWindowedSite site = AcFindWindowedSite(image.data(),
                                                 1000 + AC_WINDOWED_SIGNATURE_SIZE);
        assert(site.state == AC_WINDOWED_UNPATCHED);
    }
    // No image at all.
    {
        AcWindowedSite site = AcFindWindowedSite(nullptr, 4096);
        assert(site.state == AC_WINDOWED_NOT_FOUND);
    }
    return 0;
}
