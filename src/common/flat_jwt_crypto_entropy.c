/* Platform CSPRNG adapter for TF-PSA-Crypto's entropy driver. */
#include <stddef.h>
#include <stdint.h>

#include <psa/crypto_driver_random.h>
#include <mbedtls/platform.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
EM_JS(int, flat_jwt_wasm_random, (unsigned char *out, size_t len), {
    try {
        const cryptoObject = globalThis.crypto;
        if (!cryptoObject || typeof cryptoObject.getRandomValues !== 'function') return -1;
        let offset = 0;
        while (offset < len) {
            const count = Math.min(len - offset, 65536);
            const view = new Uint8Array(HEAPU8.buffer, out + offset, count);
            cryptoObject.getRandomValues(view);
            offset += count;
        }
        return 0;
    } catch (e) {
        return -1;
    }
});
#elif defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#endif

static int flat_jwt_random_bytes(unsigned char *out, size_t len) {
    if (!out && len) return -1;
#if defined(__EMSCRIPTEN__)
    return flat_jwt_wasm_random(out, len);
#elif defined(_WIN32)
    while (len) {
        ULONG chunk = len > 0xffffffffu ? 0xffffffffu : (ULONG) len;
        NTSTATUS status = BCryptGenRandom(NULL, out, chunk,
                                          BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        if (status < 0) return -1;
        out += chunk;
        len -= chunk;
    }
    return 0;
#else
    {
        int fd = open("/dev/urandom", O_RDONLY);
        if (fd < 0) return -1;
        while (len) {
            ssize_t n = read(fd, out, len);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                close(fd);
                return -1;
            }
            out += (size_t) n;
            len -= (size_t) n;
        }
        close(fd);
    }
    return 0;
#endif
}

/* Called by TF-PSA-Crypto when its DRBG needs fresh system entropy. */
int mbedtls_platform_get_entropy(psa_driver_get_entropy_flags_t flags,
                                 size_t *estimate_bits,
                                 unsigned char *output, size_t len) {
    (void) flags;
    if (!estimate_bits || (!output && len)) return -1;
    *estimate_bits = 0;
    if (flat_jwt_random_bytes(output, len) != 0) return -1;
    *estimate_bits = len * 8u;
    return 0;
}
