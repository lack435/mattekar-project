#include "../src/intro_skip_policy.h"
#include <assert.h>
#include <string.h>
#include <vector>

// A synthetic client image with the intro-movie site planted at `at`, carrying `branch`
// as its condition byte. The filler is 0x90 (nop) so nothing else can match by accident.
static std::vector<unsigned char> Image(size_t size, size_t at, unsigned char branch)
{
    std::vector<unsigned char> image(size, 0x90);
    memcpy(&image[at], AC_INTRO_SKIP_SIGNATURE, AC_INTRO_SKIP_SIGNATURE_SIZE);
    image[at + AC_INTRO_SKIP_BRANCH_INDEX] = branch;
    return image;
}

int main()
{
    // The stock client: one site, still the JE, reported at the condition byte.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_INTRO_SKIP_STOCK_BYTE);
        AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), image.size());
        assert(site.state == AC_INTRO_SKIP_UNPATCHED);
        assert(site.branch_offset == 1000 + AC_INTRO_SKIP_BRANCH_INDEX);
    }

    // Decal's SplashDisable (or a second call of ours) already flipped it: no rewrite.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_INTRO_SKIP_PATCH_BYTE);
        AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), image.size());
        assert(site.state == AC_INTRO_SKIP_ALREADY);
        assert(site.branch_offset == 1000 + AC_INTRO_SKIP_BRANCH_INDEX);
    }

    // The wildcard is only a wildcard for matching: a condition byte that is neither
    // JE nor JNE means we are not looking at the branch we think we are.
    {
        std::vector<unsigned char> image = Image(4096, 1000, 0x86);
        AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), image.size());
        assert(site.state == AC_INTRO_SKIP_UNKNOWN_BRANCH);
    }

    // Two matches: the signature no longer names one place, so patching either is a
    // guess. Refuse rather than take the first.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_INTRO_SKIP_STOCK_BYTE);
        memcpy(&image[2000], AC_INTRO_SKIP_SIGNATURE, AC_INTRO_SKIP_SIGNATURE_SIZE);
        image[2000 + AC_INTRO_SKIP_BRANCH_INDEX] = AC_INTRO_SKIP_STOCK_BYTE;
        AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), image.size());
        assert(site.state == AC_INTRO_SKIP_AMBIGUOUS);
    }
    // ... including when the two disagree about the condition byte.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_INTRO_SKIP_STOCK_BYTE);
        memcpy(&image[2000], AC_INTRO_SKIP_SIGNATURE, AC_INTRO_SKIP_SIGNATURE_SIZE);
        image[2000 + AC_INTRO_SKIP_BRANCH_INDEX] = AC_INTRO_SKIP_PATCH_BYTE;
        AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), image.size());
        assert(site.state == AC_INTRO_SKIP_AMBIGUOUS);
    }

    // An image without the site (a different client build) is left alone.
    {
        std::vector<unsigned char> image(4096, 0x90);
        AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), image.size());
        assert(site.state == AC_INTRO_SKIP_NOT_FOUND);
    }

    // A near miss is a miss: one wrong byte anywhere outside the wildcard, including
    // the branch's rel32 displacement, disqualifies the match.
    for (size_t i = 0; i < AC_INTRO_SKIP_SIGNATURE_SIZE; ++i) {
        if (i == AC_INTRO_SKIP_BRANCH_INDEX) continue;
        std::vector<unsigned char> image = Image(4096, 1000, AC_INTRO_SKIP_STOCK_BYTE);
        image[1000 + i] = (unsigned char)(image[1000 + i] ^ 0xFF);
        AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), image.size());
        assert(site.state == AC_INTRO_SKIP_NOT_FOUND);
    }

    // A signature that runs past the end of the scanned window never matches, so the
    // scan can never read past the buffer it was handed.
    {
        std::vector<unsigned char> image = Image(4096, 1000, AC_INTRO_SKIP_STOCK_BYTE);
        for (size_t size = 1000; size < 1000 + AC_INTRO_SKIP_SIGNATURE_SIZE; ++size) {
            AcIntroSkipSite site = AcFindIntroSkipSite(image.data(), size);
            assert(site.state == AC_INTRO_SKIP_NOT_FOUND);
        }
        AcIntroSkipSite site = AcFindIntroSkipSite(image.data(),
                                                   1000 + AC_INTRO_SKIP_SIGNATURE_SIZE);
        assert(site.state == AC_INTRO_SKIP_UNPATCHED);
    }

    // Degenerate inputs fail safe rather than dereferencing anything.
    {
        AcIntroSkipSite site = AcFindIntroSkipSite(nullptr, 4096);
        assert(site.state == AC_INTRO_SKIP_NOT_FOUND);
        std::vector<unsigned char> image = Image(4096, 1000, AC_INTRO_SKIP_STOCK_BYTE);
        site = AcFindIntroSkipSite(image.data(), 0);
        assert(site.state == AC_INTRO_SKIP_NOT_FOUND);
    }

    // The signature must describe the branch we documented: JE and JNE differ only in
    // the condition byte, and it is the byte the wildcard sits on.
    assert(AC_INTRO_SKIP_SIGNATURE[AC_INTRO_SKIP_BRANCH_INDEX - 1] == 0x0F);
    assert(AC_INTRO_SKIP_STOCK_BYTE != AC_INTRO_SKIP_PATCH_BYTE);
    assert(AC_INTRO_SKIP_SIGNATURE_SIZE == 21);
    return 0;
}
