#include <evilcandy/debug.h>
#include <evilcandy/hash.h>
#include <internal/type_registry.h>
#include <math.h>

/* 64-bit version */
#define FNV_PRIME      0x00000100000001B3LL
#define FNV_OFFSET     0xCBF29CE484222325LL

/**
 * fnv_hash - The FNV-1a hash algorithm
 * See Wikipedia article "Fowler-Noll-Vo hash function"
 *
 * Adds an EvilCandy-specific finalizer to prevent return value from
 * being 0 or -1, which are saved values.
 */
hash_t
fnv_hash(const void *ptr, size_t size)
{
        const unsigned char *s = (unsigned char *)ptr;
        const unsigned char *end = s + size;
        hash_t hash = FNV_OFFSET;

        /* FIXME: config.h should wrap 32-bit vs 64-bit hash algos */
        bug_on(sizeof(hash_t) != 8);

        /*
         * XXX: s could have embedded zeros,
         * I need to worry about sticky state.
         */
        while (s < end) {
                unsigned int c = *s++;
                hash = (hash ^ c) * FNV_PRIME;
        }

        return good_hash(hash);
}

/*
 * finalizer for FNV, since we're using it in places with lots of zeros
 * such as Unicode points.
 */
static hash_t
fmix64(hash_t h)
{
        h ^= h >> 33;
        h *= 0xff51afd7ed558ccdULL;
        h ^= h >> 33;
        h *= 0xc4ceb9fe1a85ec53ULL;
        h ^= h >> 33;
        return h;
}

/**
 * fnv_hash_u32 - 32-bit variant of FNV-1a hash
 * @data: 32-bit-wide data array
 * @len: Length of @data in 32-bit words, NOT in bytes
 *
 * Return: hash, with a MurmurHash3 finalizer and an EvilCandy-specific
 * finalizer.
 */
hash_t
fnv_hash_u32(const uint32_t *data, size_t len)
{
        size_t i;
        hash_t hash = FNV_OFFSET;

        for (i = 0; i < len; i++) {
                hash ^= (hash_t)data[i];
                hash *= FNV_PRIME;
        }

        return good_hash(fmix64(hash));
}

/**
 * fnv_hash_u16 - 16-bit variant of FNV-1a hash
 * @data: 16-bit-wide data array
 * @len: Length of @data in 16-bit words, NOT in bytes
 *
 * Return: hash, with a MurmurHash3 finalizer and an EvilCandy-specific
 * finalizer.
 */
hash_t
fnv_hash_u16(const uint16_t *data, size_t len)
{
        size_t i;
        hash_t hash = FNV_OFFSET;

        for (i = 0; i < len; i++) {
                hash ^= (hash_t)data[i];
                hash *= FNV_PRIME;
        }

        return good_hash(fmix64(hash));
}

/*
 * More involved algorithms are located with their type sources
 * in types/XXX.c
 */

/* Do not use for objects with embedded pointers */
hash_t
calc_object_hash_generic(Object *key)
{
        /* Do not hash refcnt etc */
        void *ptr = (void *)((char *)key + sizeof(Object));
        size_t size = key->v_type->size - sizeof(Object);
        return fnv_hash(ptr, size);
}

/**
 * calculate hash of a double-precision floating point number.
 * Result will be same as with integer if d has no fractional component
 */
hash_t
double_hash(double d)
{
        double ival;

        if (isfinite(d) && modf(d, &ival) == 0.0)
                return good_hash((hash_t)ival);
        /*
         * XXX: lots of zeros in bitmap of d, we need a better hash
         * algo than this.
         */
        return fnv_hash(&d, sizeof(d));
}

