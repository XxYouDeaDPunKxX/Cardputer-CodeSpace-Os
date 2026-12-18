// Host-only build of the actual pinned SDK HMAC/SHA256 sources, without ESP
// hardware acceleration. Firmware keeps its real SDK-generated configuration.
#define MBEDTLS_MD_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PLATFORM_MEMORY
