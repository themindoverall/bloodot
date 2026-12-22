#ifndef BLOODOT_C_H
#define BLOODOT_C_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x;
    float y;
} BloodotVec2;

typedef struct {
    float x;
    float y;
    float z;
} BloodotVec3;

typedef struct {
    float r;
    float g;
    float b;
    float a;
} BloodotColor;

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

uint8_t bloodot_bind_method(
    uint32_t class_id,
    uint32_t slot,
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *method_name, size_t method_name_len,
    int32_t return_type,
    uint32_t arg_count,
    const int32_t *arg_types, size_t arg_types_len,
    const uint8_t *arg_names_csv, size_t arg_names_csv_len,
    uint32_t method_flags
);

uint8_t bloodot_register_property(
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *prop_name, size_t prop_name_len,
    int32_t prop_type,
    uint32_t hint,
    const uint8_t *hint_string, size_t hint_string_len,
    uint32_t usage,
    const uint8_t *getter_name, size_t getter_name_len,
    const uint8_t *setter_name, size_t setter_name_len
);

uint8_t bloodot_register_signal(
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *signal_name, size_t signal_name_len,
    uint32_t arg_count,
    const int32_t *arg_types, size_t arg_types_len,
    const uint8_t *arg_names_csv, size_t arg_names_csv_len
);

/* Instance accessors */
uint64_t bloodot_instance_object(uint64_t inst_ptr);
uint64_t bloodot_instance_state_box(uint64_t inst_ptr);
void bloodot_instance_set_state_box(uint64_t inst_ptr, uint64_t state_box);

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

/* Method call context: argument readers */
uint32_t bloodot_arg_count(uint64_t ctx_ptr);
int32_t bloodot_arg_type(uint64_t ctx_ptr, uint32_t idx);
uint8_t bloodot_arg_bool(uint64_t ctx_ptr, uint32_t idx);
int64_t bloodot_arg_i64(uint64_t ctx_ptr, uint32_t idx);
double bloodot_arg_f64(uint64_t ctx_ptr, uint32_t idx);
void bloodot_arg_vec2(uint64_t ctx_ptr, uint32_t idx, BloodotVec2 *out);
void bloodot_arg_vec3(uint64_t ctx_ptr, uint32_t idx, BloodotVec3 *out);
void bloodot_arg_color(uint64_t ctx_ptr, uint32_t idx, BloodotColor *out);
uint64_t bloodot_arg_object(uint64_t ctx_ptr, uint32_t idx);
uint64_t bloodot_arg_string(uint64_t ctx_ptr, uint32_t idx, uint8_t *buf, size_t buf_len);

/* Method call context: return value writers */
void bloodot_ret_nil(uint64_t ctx_ptr);
void bloodot_ret_bool(uint64_t ctx_ptr, uint8_t v);
void bloodot_ret_i64(uint64_t ctx_ptr, int64_t v);
void bloodot_ret_f64(uint64_t ctx_ptr, double v);
void bloodot_ret_vec2(uint64_t ctx_ptr, float x, float y);
void bloodot_ret_vec3(uint64_t ctx_ptr, float x, float y, float z);
void bloodot_ret_color(uint64_t ctx_ptr, float r, float g, float b, float a);
void bloodot_ret_object(uint64_t ctx_ptr, uint64_t obj_ptr);
void bloodot_ret_string(uint64_t ctx_ptr, const uint8_t *s, size_t s_len);

/* Signal emission helpers */
uint64_t bloodot_emit_begin(uint64_t obj_ptr, const uint8_t *signal_name, size_t signal_name_len);
void bloodot_emit_push_bool(uint64_t emit_ptr, uint8_t v);
void bloodot_emit_push_i64(uint64_t emit_ptr, int64_t v);
void bloodot_emit_push_f64(uint64_t emit_ptr, double v);
void bloodot_emit_push_vec2(uint64_t emit_ptr, float x, float y);
void bloodot_emit_push_vec3(uint64_t emit_ptr, float x, float y, float z);
void bloodot_emit_push_color(uint64_t emit_ptr, float r, float g, float b, float a);
void bloodot_emit_push_string(uint64_t emit_ptr, const uint8_t *s, size_t s_len);
void bloodot_emit_finish(uint64_t emit_ptr);

/* Engine singleton helpers */
uint8_t bloodot_engine_is_editor_hint(void);
double bloodot_engine_get_fps(void);
uint64_t bloodot_engine_get_process_frames(void);

/* Node / Node2D / CanvasItem / Label helpers */
uint64_t bloodot_node_get_name(uint64_t obj_ptr, uint8_t *buf, size_t buf_len);
void bloodot_node_set_name(uint64_t obj_ptr, const uint8_t *name, size_t name_len);
uint64_t bloodot_node_get_node_or_null(uint64_t obj_ptr, const uint8_t *path, size_t path_len);
void bloodot_node_queue_free(uint64_t obj_ptr);

void bloodot_node2d_get_position(uint64_t obj_ptr, BloodotVec2 *out);
void bloodot_node2d_set_position(uint64_t obj_ptr, float x, float y);
double bloodot_node2d_get_rotation(uint64_t obj_ptr);
void bloodot_node2d_set_rotation(uint64_t obj_ptr, double radians);
void bloodot_node2d_get_scale(uint64_t obj_ptr, BloodotVec2 *out);
void bloodot_node2d_set_scale(uint64_t obj_ptr, float x, float y);

void bloodot_canvas_item_get_modulate(uint64_t obj_ptr, BloodotColor *out);
void bloodot_canvas_item_set_modulate(uint64_t obj_ptr, float r, float g, float b, float a);

void bloodot_label_set_text(uint64_t obj_ptr, const uint8_t *text, size_t text_len);
uint64_t bloodot_label_get_text(uint64_t obj_ptr, uint8_t *buf, size_t buf_len);

#ifdef __cplusplus
}
#endif

#endif /* BLOODOT_C_H */
