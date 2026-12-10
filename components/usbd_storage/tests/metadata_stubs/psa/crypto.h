// SPDX-License-Identifier: Apache-2.0
// Test-only PSA SHA-256 adapter to the platform's actual CommonCrypto SHA-256.
#pragma once
#include <CommonCrypto/CommonDigest.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef int32_t psa_status_t;
typedef uint32_t psa_algorithm_t;
#define PSA_SUCCESS 0
#define PSA_ERROR_NOT_SUPPORTED (-134)
#define PSA_ERROR_INVALID_ARGUMENT (-135)
#define PSA_ERROR_BAD_STATE (-137)
#define PSA_ERROR_BUFFER_TOO_SMALL (-138)
#define PSA_ALG_SHA_256 ((psa_algorithm_t)0x02000009)
typedef struct { CC_SHA256_CTX state; bool active; } psa_hash_operation_t;
#define PSA_HASH_OPERATION_INIT {0}

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif

static inline psa_status_t psa_crypto_init(void) { return PSA_SUCCESS; }
static inline psa_hash_operation_t psa_hash_operation_init(void)
{
    psa_hash_operation_t operation = PSA_HASH_OPERATION_INIT;
    return operation;
}
static inline psa_status_t psa_hash_setup(psa_hash_operation_t *operation, psa_algorithm_t algorithm)
{
    if (!operation || operation->active) return PSA_ERROR_BAD_STATE;
    if (algorithm != PSA_ALG_SHA_256) return PSA_ERROR_NOT_SUPPORTED;
    if (!CC_SHA256_Init(&operation->state)) return PSA_ERROR_BAD_STATE;
    operation->active = true;
    return PSA_SUCCESS;
}
static inline psa_status_t psa_hash_update(psa_hash_operation_t *operation, const uint8_t *data, size_t length)
{
    if (!operation || !operation->active) return PSA_ERROR_BAD_STATE;
    if (!data && length) return PSA_ERROR_INVALID_ARGUMENT;
    while (length) {
        CC_LONG chunk = length > UINT_MAX ? UINT_MAX : (CC_LONG)length;
        if (!CC_SHA256_Update(&operation->state, data, chunk)) return PSA_ERROR_BAD_STATE;
        data += chunk;
        length -= chunk;
    }
    return PSA_SUCCESS;
}
static inline psa_status_t psa_hash_finish(psa_hash_operation_t *operation, uint8_t *hash,
                                           size_t capacity, size_t *length)
{
    if (!operation || !operation->active) return PSA_ERROR_BAD_STATE;
    if (!hash || !length) return PSA_ERROR_INVALID_ARGUMENT;
    if (capacity < CC_SHA256_DIGEST_LENGTH) return PSA_ERROR_BUFFER_TOO_SMALL;
    if (!CC_SHA256_Final(hash, &operation->state)) return PSA_ERROR_BAD_STATE;
    operation->active = false;
    *length = CC_SHA256_DIGEST_LENGTH;
    return PSA_SUCCESS;
}
static inline psa_status_t psa_hash_abort(psa_hash_operation_t *operation)
{
    if (operation) memset(operation, 0, sizeof(*operation));
    return PSA_SUCCESS;
}

#if defined(__clang__)
#pragma clang diagnostic pop
#endif
