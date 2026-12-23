#ifndef BLOODOT_VALUE_H
#define BLOODOT_VALUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Godot values as bytes, for everything that does not fit in a few words. `src/codec.blood` is
 * the other end. Little endian, without padding:
 *
 *   plain types (bool, int, float, math, RID)  whole 64-bit words, as Godot lays them out
 *   String, StringName, NodePath               u32 length, UTF-8
 *   Object                                     u64 instance id, u64 pointer (0, 0 for null)
 *   Callable, Signal                           u64 instance id, name; a lambda has an empty name
 *   Array, packed arrays                       u32 count, elements; an Array's are variants
 *   Dictionary                                 u32 count, key and value variants
 *   Variant                                    u8 type, then the value as above
 */

typedef struct {
    uint8_t *data;
    size_t len, cap;
} BloodotBytes;

typedef struct {
    const uint8_t *at, *end;
} BloodotReader;

/* Room for a Variant or any builtin type that is not a plain one. */
typedef struct { uint64_t words[8]; } BloodotSlot;

/* The type a signature letter stands for: V variant, C callable, S signal, D dictionary, A array,
 * and b i l f d t x y k, the packed arrays in Godot's order. -1 for any other letter. */
int32_t bloodot_value_type(char letter);
#define BLOODOT_VALUE_ANY 1000

/* Makes a value of `type` (or a Variant) in `out`. On failure `out` holds nothing to free. */
bool bloodot_value_read(BloodotReader *in, int32_t type, void *out);
void bloodot_value_write(BloodotBytes *out, int32_t type, const void *value);
void bloodot_value_free(int32_t type, void *value);
/* Zero words are not a valid Variant, but they are a valid value of every other type. */
void bloodot_value_init(int32_t type, void *value);

uint32_t bloodot_value_count(BloodotReader *in);
/* How many elements an Array or packed array has. */
int64_t bloodot_value_size(int32_t type, const void *value);

/* This thread's output, emptied. bloodot_take copies it to Blood, which must happen before the
 * next call into C. */
BloodotBytes *bloodot_out(void);
void bloodot_value_put_text(BloodotBytes *out, const char *s, size_t len);
/* The UTF-8 of a String, StringName or NodePath, without a length. */
void bloodot_value_write_chars(BloodotBytes *out, int32_t type, const void *value);

/* Keeps a RefCounted object alive until the Blood call in progress returns, because the value that
 * held it is gone before Blood can take a reference. Defined in bloodot_c.c. */
void bloodot_keep(void *object);

#endif /* BLOODOT_VALUE_H */
