#ifndef BLOODOT_C_H
#define BLOODOT_C_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
    uint32_t hex;
} BloodotGodotVersion;

/* Entry point bootstrap */
uint8_t bloodot_bootstrap(
    uint64_t get_proc_addr,
    uint64_t library_ptr,
    uint64_t init_out_ptr,
    int32_t min_level
);

/* Godot version & logging */
void bloodot_get_godot_version(BloodotGodotVersion *out_ver);
void bloodot_print(const uint8_t *msg, size_t msg_len);
void bloodot_print_warning(
    const uint8_t *msg, size_t msg_len,
    const uint8_t *func, size_t func_len,
    const uint8_t *file, size_t file_len,
    int32_t line
);
void bloodot_print_error(
    const uint8_t *msg, size_t msg_len,
    const uint8_t *func, size_t func_len,
    const uint8_t *file, size_t file_len,
    int32_t line
);

/* Class registration */
uint8_t bloodot_register_class(
    uint32_t class_id,
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *parent_name, size_t parent_name_len,
    uint32_t hooks
);

/*
 * `types` holds Variant type numbers, -1 for a parameter that takes any value; `classes_csv` has
 * one entry for each: the class of an object, or of an array's objects, with `?` after it if the
 * value may be null. A method's result comes first in every list, as type 0 if it has none.
 */
uint8_t bloodot_bind_method(
    uint32_t class_id,
    uint32_t slot,
    const uint8_t *method_name, size_t method_name_len,
    const int32_t *types, size_t types_len,
    const uint8_t *classes_csv, size_t classes_csv_len,
    const uint8_t *names_csv, size_t names_csv_len
);

uint8_t bloodot_register_property(
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *prop_name, size_t prop_name_len,
    int32_t prop_type,
    const uint8_t *prop_class, size_t prop_class_len,
    uint32_t hint,
    const uint8_t *hint_string, size_t hint_string_len,
    const uint8_t *getter_name, size_t getter_name_len,
    const uint8_t *setter_name, size_t setter_name_len
);

uint8_t bloodot_register_signal(
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *signal_name, size_t signal_name_len,
    const int32_t *types, size_t types_len,
    const uint8_t *classes_csv, size_t classes_csv_len,
    const uint8_t *names_csv, size_t names_csv_len
);

/* Instance accessors */
uint64_t bloodot_instance_object(uint64_t inst_ptr);
uint64_t bloodot_instance_state_box(uint64_t inst_ptr);
void bloodot_instance_set_state_box(uint64_t inst_ptr, uint64_t state_box);

/*
 * Lends the state of another node of a Blood class to the call in progress, as its box handle.
 * 0 when the object is gone, is of another class, is disabled, or is already lent. A trap before
 * bloodot_give_back disables that node.
 */
uint64_t bloodot_borrow(uint64_t object_id, const uint8_t *class_name, size_t class_name_len);
void bloodot_give_back(uint64_t object_id);

/*
 * Host seam, for a package that watches or inspects a running library, as the dev bridge does.
 * Objects and variants are Godot's own pointers.
 */
typedef struct {
    void (*trapped)(void *object, const char *class_name, const char *call, uint32_t slot, int32_t code, const char *message);
    /* args[0] is the signal's name. */
    void (*emitted)(void *object, const void *const *args, uint32_t arg_count);
} BloodotObserver;

void bloodot_observe(const BloodotObserver *observer);
/* One of Godot's interface functions; NULL before bootstrap. */
void *bloodot_proc_address(const char *name);
void *bloodot_library(void);
/* Dispatches a slot that belongs to no instance. Returns 0 if it trapped. */
uint8_t bloodot_enter_class(uint32_t class_id, uint32_t slot);
/* Walks the live instances: 0 gives the first, and the last gives 0. */
uint64_t bloodot_instance_next(uint64_t inst_ptr);
const char *bloodot_instance_class(uint64_t inst_ptr);
uint8_t bloodot_instance_disabled(uint64_t inst_ptr);
/* Runs a BLOODOT_SLOT_STATE_* slot. `ret` is an initialized variant. Returns 0 if it trapped. */
uint8_t bloodot_instance_state(uint64_t inst_ptr, uint32_t slot, const void *arg, void *ret);

/* The InputEvent of an input slot; 0 in any other. */
uint64_t bloodot_event_object(uint64_t ctx_ptr);

/*
 * Values cross as bytes, which bloodot_value.h describes. bloodot_args writes a count, then for
 * each argument its declared class as text and its value; it returns the length, 0 for no
 * arguments, and bloodot_take copies the bytes out. The other two return 0 if a value names a freed object.
 */
uint64_t bloodot_args(uint64_t ctx_ptr);
void bloodot_take(uint8_t *buf, size_t buf_len);
uint8_t bloodot_ret(uint64_t ctx_ptr, const uint8_t *value, size_t value_len);
/* `args` is a count and that many variants. Sent when the call in progress has returned. */
uint8_t bloodot_emit(
    uint64_t obj_ptr, const uint8_t *signal_name, size_t signal_name_len, const uint8_t *args, size_t args_len
);

#ifdef __cplusplus
}
#endif

#endif /* BLOODOT_C_H */
