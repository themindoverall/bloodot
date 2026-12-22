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
 *   s NAME                         fetch a singleton
 *   c CLASS                        construct an object (a RefCounted one starts with one reference)
 *   t CLASS                        return the object if it is a CLASS, else null
 *   + / - / f                      add a reference, drop a reference, destroy
 *
 * ARGS and RET letters: 1..8 = that many inline 64-bit words (bool, int, float and the plain math
 * types), O = object (id word, pointer word), s/n/p = String/StringName/NodePath, v = nothing.
 */

enum {
    BLOODOT_CALL_FAILED = 0,
    BLOODOT_CALL_OK = 1,
    BLOODOT_CALL_TEXT = 2 /* a text result waits for bloodot_ptrcall_take_text; ret[0] is its length */
};

/* Converts text argument `index` of operation `id`. Call once per text argument, in order. */
uint8_t bloodot_ptrcall_text(
    uint32_t id, const uint8_t *spec, size_t spec_len,
    uint32_t index, const uint8_t *s, size_t s_len);

uint8_t bloodot_ptrcall(
    uint32_t id, const uint8_t *spec, size_t spec_len,
    uint64_t obj_id, uint64_t obj_ptr,
    const uint64_t *args, size_t args_len,
    uint64_t *ret, size_t ret_len);

void bloodot_ptrcall_take_text(uint8_t *buf, size_t buf_len);

/* The instance id of a live object pointer, 0 for null. */
uint64_t bloodot_ptrcall_object_id(uint64_t obj_ptr);

#endif /* BLOODOT_PTRCALL_H */
