// client_capture.cpp -- see client_capture.h. Ports the proven D3D9 readback from
// re/tools/frida/client_screenshot.js into the bridge and writes the PNG directly.
//
// The PNG encoder is deliberately self-contained (stored/uncompressed DEFLATE
// blocks + hand-rolled CRC-32/Adler-32) so the bridge takes on no zlib dependency
// for a disposable debug screenshot. Files are larger than a compressed PNG but
// valid and small enough for a local capture; matching the standard-library
// writer in mcp/frida_actions.py (_write_bgra_png), the pixel path is BGRA/BGRX
// (D3DFMT_A8R8G8B8 / X8R8G8B8) -> RGB.
#include "client_capture.h"

#include <windows.h>
#include <string.h>
#include <stdlib.h>

namespace {
    // D3DPOOL_SYSTEMMEM and D3DLOCK_READONLY (avoid pulling extra headers).
    const D3DPOOL   POOL_SYSTEMMEM = D3DPOOL_SYSTEMMEM;
    const DWORD     LOCK_READONLY  = D3DLOCK_READONLY;

    void PutU32BE(uint8_t* p, uint32_t v) {
        p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
        p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
    }

    uint32_t Crc32(const uint8_t* data, size_t len, uint32_t crc) {
        crc = ~crc;
        for (size_t i = 0; i < len; ++i) {
            crc ^= data[i];
            for (int b = 0; b < 8; ++b)
                crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
        }
        return ~crc;
    }

    // Append a PNG chunk (length, type, data, CRC-32 over type+data) to `out`.
    void AppendChunk(uint8_t*& out, const char type[4], const uint8_t* data, uint32_t len) {
        PutU32BE(out, len); out += 4;
        uint8_t* crcStart = out;
        memcpy(out, type, 4); out += 4;
        if (len) { memcpy(out, data, len); out += len; }
        uint32_t crc = Crc32(crcStart, 4 + (size_t)len, 0);
        PutU32BE(out, crc); out += 4;
    }

    // Encode `raw` (already PNG-filtered scanlines) into a zlib stream of stored
    // DEFLATE blocks. Returns the number of bytes written to `dst`.
    size_t ZlibStored(const uint8_t* raw, size_t rawLen, uint8_t* dst) {
        uint8_t* p = dst;
        *p++ = 0x78; *p++ = 0x01;             // zlib header (CM=8, no preset dict, fastest)
        size_t off = 0;
        while (off < rawLen || rawLen == 0) {
            size_t remaining = rawLen - off;
            uint16_t block = (remaining > 0xFFFF) ? 0xFFFF : (uint16_t)remaining;
            bool last = (off + block) >= rawLen;
            *p++ = last ? 0x01 : 0x00;         // BFINAL + BTYPE=00 (stored)
            *p++ = (uint8_t)(block & 0xFF); *p++ = (uint8_t)(block >> 8);       // LEN
            uint16_t nlen = (uint16_t)~block;
            *p++ = (uint8_t)(nlen & 0xFF); *p++ = (uint8_t)(nlen >> 8);         // NLEN
            if (block) { memcpy(p, raw + off, block); p += block; }
            off += block;
            if (last) break;
        }
        // Adler-32 over the raw (uncompressed) data.
        uint32_t a = 1, b = 0;
        for (size_t i = 0; i < rawLen; ++i) { a = (a + raw[i]) % 65521u; b = (b + a) % 65521u; }
        uint32_t adler = (b << 16) | a;
        PutU32BE(p, adler); p += 4;
        return (size_t)(p - dst);
    }

    bool WritePng(const char* path, uint32_t width, uint32_t height,
                  uint32_t pitch, const uint8_t* bgra) {
        if (width == 0 || height == 0) return false;
        // Filtered scanlines: one filter byte (0) + width*3 RGB bytes per row.
        const size_t rowBytes = (size_t)width * 3 + 1;
        const size_t rawLen = rowBytes * height;
        uint8_t* raw = (uint8_t*)malloc(rawLen);
        if (!raw) return false;
        for (uint32_t y = 0; y < height; ++y) {
            uint8_t* row = raw + (size_t)y * rowBytes;
            *row++ = 0; // filter type: None
            const uint8_t* src = bgra + (size_t)y * pitch;
            for (uint32_t x = 0; x < width; ++x) {
                row[0] = src[x * 4 + 2]; // R
                row[1] = src[x * 4 + 1]; // G
                row[2] = src[x * 4 + 0]; // B
                row += 3;
            }
        }
        // IDAT worst case: 2 (hdr) + 5 per 65535-byte block + rawLen + 4 (adler).
        const size_t blocks = (rawLen / 0xFFFF) + 1;
        uint8_t* idat = (uint8_t*)malloc(rawLen + blocks * 5 + 16);
        if (!idat) { free(raw); return false; }
        size_t idatLen = ZlibStored(raw, rawLen, idat);
        free(raw);

        uint8_t ihdr[13];
        PutU32BE(ihdr + 0, width);
        PutU32BE(ihdr + 4, height);
        ihdr[8] = 8;   // bit depth
        ihdr[9] = 2;   // color type: truecolor RGB
        ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0; // deflate / adaptive filtering / no interlace

        const size_t fileCap = 8 + (12 + 13) + (12 + idatLen) + 12;
        uint8_t* file = (uint8_t*)malloc(fileCap);
        if (!file) { free(idat); return false; }
        uint8_t* out = file;
        static const uint8_t sig[8] = {0x89,'P','N','G',0x0D,0x0A,0x1A,0x0A};
        memcpy(out, sig, 8); out += 8;
        AppendChunk(out, "IHDR", ihdr, 13);
        AppendChunk(out, "IDAT", idat, (uint32_t)idatLen);
        AppendChunk(out, "IEND", nullptr, 0);
        free(idat);

        bool ok = false;
        HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            const DWORD total = (DWORD)(out - file);
            ok = WriteFile(h, file, total, &written, nullptr) && written == total;
            CloseHandle(h);
        }
        free(file);
        return ok;
    }

    template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }
}

bool AcBridge_CaptureBackbufferPng(IDirect3DDevice9* device, const char* path,
                                   uint32_t* out_width, uint32_t* out_height,
                                   uint32_t* out_pitch, uint32_t* out_format,
                                   uint32_t* out_step) {
    uint32_t step = 9; // bad args until we get past the guard
    if (out_step) *out_step = step;
    if (!device || !path || !*path) return false;
    bool ok = false;
    __try {
        IDirect3DSurface9* backbuffer = nullptr;
        step = 1;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer)) || !backbuffer) {
            if (out_step) *out_step = step;
            return false;
        }
        IDirect3DSurface9* system = nullptr;
        D3DSURFACE_DESC desc;
        memset(&desc, 0, sizeof(desc));
        step = 2;
        HRESULT hr = backbuffer->GetDesc(&desc);
        if (SUCCEEDED(hr)) {
            step = 6; // unsupported format (checked before the copy is worthwhile)
            if (desc.Format == D3DFMT_A8R8G8B8 || desc.Format == D3DFMT_X8R8G8B8) {
                step = 3;
                hr = device->CreateOffscreenPlainSurface(
                    desc.Width, desc.Height, desc.Format, POOL_SYSTEMMEM, &system, nullptr);
                if (SUCCEEDED(hr) && system) {
                    step = 4;
                    hr = device->GetRenderTargetData(backbuffer, system);
                    if (SUCCEEDED(hr)) {
                        D3DLOCKED_RECT locked;
                        memset(&locked, 0, sizeof(locked));
                        step = 5;
                        if (SUCCEEDED(system->LockRect(&locked, nullptr, LOCK_READONLY))) {
                            step = 7;
                            ok = WritePng(path, desc.Width, desc.Height,
                                          (uint32_t)locked.Pitch, (const uint8_t*)locked.pBits);
                            if (ok) {
                                step = 0;
                                if (out_width)  *out_width  = desc.Width;
                                if (out_height) *out_height = desc.Height;
                                if (out_pitch)  *out_pitch  = (uint32_t)locked.Pitch;
                                if (out_format) *out_format = (uint32_t)desc.Format;
                            }
                            system->UnlockRect();
                        }
                    }
                }
            }
        }
        SafeRelease(system);
        SafeRelease(backbuffer);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        step = 8;
        ok = false;
    }
    if (out_step) *out_step = step;
    return ok;
}
