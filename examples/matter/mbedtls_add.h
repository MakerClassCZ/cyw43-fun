// Added to the Mbed TLS configuration of OpenThread, so that matter-c can share the library
#undef MBEDTLS_AES_ONLY_128_BIT_KEY_LENGTH  // its random generator is AES-256
#undef MBEDTLS_ECP_FIXED_POINT_OPTIM
#define MBEDTLS_ECP_FIXED_POINT_OPTIM 1  // the table is constant, in the flash
#undef MBEDTLS_ECP_WINDOW_SIZE
#define MBEDTLS_ECP_WINDOW_SIZE 4
#define MBEDTLS_CIPHER_MODE_CTR
#define MBEDTLS_ENTROPY_FORCE_SHA256
#define MBEDTLS_SHA1_C
#define MBEDTLS_HKDF_C
#define MBEDTLS_PKCS5_C
#define MBEDTLS_X509_USE_C
#define MBEDTLS_X509_CREATE_C
#define MBEDTLS_X509_CRT_PARSE_C
#define MBEDTLS_X509_CSR_PARSE_C
#define MBEDTLS_X509_CSR_WRITE_C
