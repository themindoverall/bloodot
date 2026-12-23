#ifndef BLOODOT_PTRCALL_H
#define BLOODOT_PTRCALL_H

#include <stddef.h>
#include <stdint.h>

/*
 * Generic ptrcalls for the generated `gd` package. Every engine operation has a dense id and a
 * spec string; the first use of an id parses the spec and looks the method up, later uses only
 * index a table. Specs:
 *
 *   m CLASS METHOD HASH ARGS>RET   call a method (M: static, no object)
 *   x CLASS METHOD HASH >RET       call a method with any number of arguments, all in the blob
 *   s NAME                         fetch a singleton
 *   c CLASS                        construct an object (a RefCounted one starts with one reference)
 *   t CLASS                        return the object if it is a CLASS, else null
 *   l                              whether the object still exists
 *   + / - / f                      add a reference, drop a reference, destroy
 *
 * ARGS and RET letters: 1..8 = that many inline 64-bit words (bool, int, float and the plain math
 * types), O = object (id word, pointer word), s/n/p = String/StringName/NodePath, v = nothing,
 * V C S D A and b i l f d t x y k = values in the blob (bloodot_value.h).
 */

enum {
    BLOODOT_CALL_FAILED = 0,
    BLOODOT_CALL_OK = 1,
    BLOODOT_CALL_TEXT = 2, /* a text result waits for bloodot_take; ret[0] is its length */
    BLOODOT_CALL_BLOB = 3  /* the same for a value in the format of bloodot_value.h */
};

/* Converts text argument `index` of operation `id`. Call once per text argument, in order. */
uint8_t bloodot_ptrcall_text(
    uint32_t id, const uint8_t *spec, size_t spec_len,
    uint32_t index, const uint8_t *s, size_t s_len);

uint8_t bloodot_ptrcall(
    uint32_t id, const uint8_t *spec, size_t spec_len,
    uint64_t obj_id, uint64_t obj_ptr,
    const uint64_t *args, size_t args_len,
    const uint8_t *blob, size_t blob_len,
    uint64_t *ret, size_t ret_len);

/* A method call whose spec has only word arguments, and words or nothing as its result. Godot reads
 * `args` and writes `ret` in place, so `ret` must be zeroed and hold the whole result. It may be
 * mixed freely with bloodot_ptrcall: both share one table. */
uint8_t bloodot_ptrcall_plain(
    uint32_t id, const uint8_t *spec, size_t spec_len,
    uint64_t obj_id, uint64_t obj_ptr,
    const uint64_t *args, size_t args_len,
    uint64_t *ret, size_t ret_len);

/* The instance id of a live object pointer, 0 for null. */
uint64_t bloodot_ptrcall_object_id(uint64_t obj_ptr);

#endif /* BLOODOT_PTRCALL_H */
