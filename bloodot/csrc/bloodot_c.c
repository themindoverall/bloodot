#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bloodot_c.h"
#include "gdextension_interface.h"

/* Opaque Godot builtin storage (64-bit single-precision Godot 4.x ABI) */
typedef struct { uint64_t opaque; } GdString;
typedef struct { uint64_t opaque; } GdStringName;
typedef struct { uint64_t opaque; } GdNodePath;
typedef struct { uint64_t opaque[3]; } GdVariant; /* 24 bytes */

/*
 * The only two Blood exports an extension library has. `bloodot_init` is Godot's entry symbol, so
 * C never calls it; `bloodot_dispatch` receives every callback. Both live in the generated glue
 * package. The reference is weak so `blood test` binaries, which have no glue, still link.
 *
 * Returns BLOODOT_DISPATCH_OK when the Blood body ran to completion. A Blood trap unwinds to the
 * export frame and yields the zero sentinel instead, which is how the firewall detects it: the
 * return value is exact per call, whereas blood_cdylib_last_trap() is sticky per thread and would
 * also report a trap from a nested callback the outer call survived.
 */
extern __attribute__((weak)) uint32_t bloodot_dispatch(
    uint32_t class_id, uint32_t slot, uint64_t inst, uint64_t ctx, double delta);
extern __attribute__((weak)) int32_t blood_last_trap_code(void);
extern __attribute__((weak)) const char *blood_last_trap_msg(void);

enum {
    BLOODOT_MAX_ARGS = 8,
    BLOODOT_DISPATCH_OK = 1,
    BLOODOT_FLAG_POISONED = 1u,
    BLOODOT_NOTIFICATION_POSTINITIALIZE = 0
};

#define BLOODOT_SYSTEM_CLASS UINT32_MAX

/* Slot numbers. Mirrored by the SLOT_* constants in src/glue.blood. */
enum {
    BLOODOT_SLOT_CREATE = 0,
    BLOODOT_SLOT_FREE = 1,
    BLOODOT_SLOT_ENTER_TREE = 2,
    BLOODOT_SLOT_READY = 3,
    BLOODOT_SLOT_PROCESS = 4,
    BLOODOT_SLOT_PHYSICS_PROCESS = 5,
    BLOODOT_SLOT_EXIT_TREE = 6,
    /* Read, check and replace the state as JSON. Only dev glue handles these. */
    BLOODOT_SLOT_STATE_GET = 7,
    BLOODOT_SLOT_STATE_CHECK = 8,
    BLOODOT_SLOT_STATE_SET = 9
};

/* Cached GDExtension interface function pointers */
typedef struct {
    GDExtensionInterfaceGetProcAddress get_proc;
    GDExtensionClassLibraryPtr library;

    GDExtensionInterfaceGetGodotVersion get_godot_version;
    GDExtensionInterfaceGetGodotVersion2 get_godot_version2;
    GDExtensionInterfaceMemAlloc mem_alloc;
    GDExtensionInterfaceMemFree mem_free;

    GDExtensionInterfacePrintError print_error;
    GDExtensionInterfacePrintWarning print_warning;

    GDExtensionInterfaceStringNewWithUtf8CharsAndLen string_new_utf8_len;
    GDExtensionInterfaceStringToUtf8Chars string_to_utf8;
    GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen string_name_new_utf8_len;

    GDExtensionInterfaceVariantNewNil variant_new_nil;
    GDExtensionInterfaceVariantNewCopy variant_new_copy;
    GDExtensionInterfaceVariantDestroy variant_destroy;
    GDExtensionInterfaceVariantGetType variant_get_type;
    GDExtensionInterfaceGetVariantFromTypeConstructor get_variant_from_type;
    GDExtensionInterfaceGetVariantToTypeConstructor get_variant_to_type;
    GDExtensionInterfaceVariantGetPtrConstructor variant_get_ptr_constructor;
    GDExtensionInterfaceVariantGetPtrDestructor variant_get_ptr_destructor;
    GDExtensionInterfaceVariantGetPtrUtilityFunction variant_get_ptr_utility_function;

    GDExtensionInterfaceGlobalGetSingleton global_get_singleton;
    GDExtensionInterfaceClassdbGetMethodBind classdb_get_method_bind;
    GDExtensionInterfaceClassdbConstructObject2 classdb_construct_object2;
    GDExtensionInterfaceClassdbConstructObject3 classdb_construct_object3;
    GDExtensionInterfaceObjectGetInstanceId object_get_instance_id;
    GDExtensionInterfaceObjectGetInstanceFromId object_get_instance_from_id;
    GDExtensionInterfaceObjectSetInstance object_set_instance;
    GDExtensionInterfaceObjectSetInstanceBinding object_set_instance_binding;
    GDExtensionInterfaceObjectMethodBindCall object_method_bind_call;
    GDExtensionInterfaceObjectMethodBindPtrcall object_method_bind_ptrcall;

    GDExtensionInterfaceClassdbRegisterExtensionClass4 register_class4;
    GDExtensionInterfaceClassdbRegisterExtensionClass6 register_class6;
    GDExtensionInterfaceClassdbUnregisterExtensionClass unregister_class;
    GDExtensionInterfaceClassdbRegisterExtensionClassMethod register_method;
    GDExtensionInterfaceClassdbRegisterExtensionClassProperty register_property;
    GDExtensionInterfaceClassdbRegisterExtensionClassSignal register_signal;

    /* Cached builtin ctors / dtors */
    GDExtensionPtrDestructor dtor_string;
    GDExtensionPtrDestructor dtor_string_name;
    GDExtensionPtrDestructor dtor_node_path;
    GDExtensionPtrConstructor ctor_string_from_string_name;
    GDExtensionPtrConstructor ctor_node_path_from_string;

    GDExtensionVariantFromTypeConstructorFunc to_variant[GDEXTENSION_VARIANT_TYPE_VARIANT_MAX];
    GDExtensionTypeFromVariantConstructorFunc from_variant[GDEXTENSION_VARIANT_TYPE_VARIANT_MAX];

    GDExtensionPtrUtilityFunction fn_print;

    /* Cached engine method binds */
    GDExtensionMethodBindPtr mb_object_notification;
    GDExtensionMethodBindPtr mb_object_emit_signal;
    GDExtensionMethodBindPtr mb_engine_is_editor_hint;
    GDExtensionMethodBindPtr mb_engine_get_fps;
    GDExtensionMethodBindPtr mb_engine_get_process_frames;
    GDExtensionMethodBindPtr mb_node_get_name;
    GDExtensionMethodBindPtr mb_node_set_name;
    GDExtensionMethodBindPtr mb_node_get_node_or_null;
    GDExtensionMethodBindPtr mb_node_queue_free;
    GDExtensionMethodBindPtr mb_node2d_get_position;
    GDExtensionMethodBindPtr mb_node2d_set_position;
    GDExtensionMethodBindPtr mb_node2d_get_rotation;
    GDExtensionMethodBindPtr mb_node2d_set_rotation;
    GDExtensionMethodBindPtr mb_node2d_get_scale;
    GDExtensionMethodBindPtr mb_node2d_set_scale;
    GDExtensionMethodBindPtr mb_canvas_item_get_modulate;
    GDExtensionMethodBindPtr mb_canvas_item_set_modulate;
    GDExtensionMethodBindPtr mb_label_set_text;
    GDExtensionMethodBindPtr mb_label_get_text;

    GDExtensionObjectPtr engine_singleton;

    bool editor_hint;
    bool initialized;
} BloodotApi;

typedef struct {
    char name[128];
    char parent[128];
    uint32_t hooks; /* bit N set: the class handles lifecycle slot N */
    bool registered;
} BloodotClassDesc;

typedef struct {
    uint32_t class_id;
    uint32_t slot;
    int32_t return_type;
    uint32_t arg_count;
    int32_t arg_types[BLOODOT_MAX_ARGS];
    char name[64];
} BloodotMethodDesc;

/* Per-node header. The state itself lives in Blood, behind a std.hot handle. */
typedef struct BloodotInstance {
    GDExtensionObjectPtr godot_obj;
    uint64_t state_box;
    uint32_t class_id;
    uint32_t flags;
    struct BloodotInstance *prev; /* every live instance is on the g_instances list */
    struct BloodotInstance *next;
} BloodotInstance;

typedef struct {
    const GDExtensionConstVariantPtr *args;
    uint32_t arg_count;
    GDExtensionVariantPtr ret;
    bool has_ret;
} BloodotCallContext;

typedef struct BloodotEmitContext {
    struct BloodotEmitContext *next;
    GDObjectInstanceID object_id;
    GdVariant args[BLOODOT_MAX_ARGS + 1]; /* slot 0 = signal StringName */
    uint32_t count;
    bool finished;
} BloodotEmitContext;

/* One Blood call in progress. Signals emitted during it wait here until the state is committed. */
typedef struct BloodotFrame {
    struct BloodotFrame *prev;
    BloodotEmitContext *head;
    BloodotEmitContext *tail;
} BloodotFrame;

static BloodotApi g_api;
static BloodotClassDesc *g_classes = NULL;
static uint32_t g_class_count = 0;
static uint32_t g_class_cap = 0;
static BloodotMethodDesc *g_methods = NULL;
static uint32_t g_method_count = 0;
static uint32_t g_method_cap = 0;
static BloodotInstance *g_instances = NULL;
static const BloodotObserver *g_observer = NULL;
static _Thread_local BloodotFrame *g_frame = NULL;

static bool bloodot_reserve(void **items, uint32_t *cap, uint32_t needed, size_t item_size) {
    if (needed <= *cap) return true;
    uint32_t next = *cap ? *cap * 2 : 32;
    while (next < needed) next *= 2;
    void *grown = realloc(*items, (size_t)next * item_size);
    if (!grown) return false;
    *items = grown;
    *cap = next;
    return true;
}

static bool emit_now(BloodotEmitContext *e);
static void emit_free(BloodotEmitContext *e);

/* -------- String / StringName / NodePath / Variant helpers -------- */

static GdString gd_str_from_bytes(const uint8_t *s, size_t len) {
    GdString out = {0};
    if (g_api.string_new_utf8_len) {
        g_api.string_new_utf8_len(&out, s ? (const char *)s : "", (GDExtensionInt)len);
    }
    return out;
}

static GdString gd_str_from_cstr(const char *s) {
    return gd_str_from_bytes((const uint8_t *)s, s ? strlen(s) : 0);
}

static void gd_str_destroy(GdString *s) {
    if (g_api.dtor_string && s) {
        g_api.dtor_string(s);
    }
}

static GdStringName gd_sn_from_bytes(const uint8_t *s, size_t len) {
    GdStringName out = {0};
    if (g_api.string_name_new_utf8_len) {
        g_api.string_name_new_utf8_len(&out, s ? (const char *)s : "", (GDExtensionInt)len);
    }
    return out;
}

static GdStringName gd_sn_from_cstr(const char *s) {
    return gd_sn_from_bytes((const uint8_t *)s, s ? strlen(s) : 0);
}

static void gd_sn_destroy(GdStringName *sn) {
    if (g_api.dtor_string_name && sn) {
        g_api.dtor_string_name(sn);
    }
}

static GdNodePath gd_np_from_bytes(const uint8_t *s, size_t len) {
    GdNodePath out = {0};
    GdString gs = gd_str_from_bytes(s, len);
    if (g_api.ctor_node_path_from_string) {
        GDExtensionConstTypePtr args[1] = { &gs };
        g_api.ctor_node_path_from_string(&out, args);
    }
    gd_str_destroy(&gs);
    return out;
}

static void gd_np_destroy(GdNodePath *np) {
    if (g_api.dtor_node_path && np) {
        g_api.dtor_node_path(np);
    }
}

static uint64_t gd_str_copy_utf8(const GdString *gs, uint8_t *buf, size_t buf_len) {
    if (!g_api.string_to_utf8 || !gs) return 0;
    GDExtensionInt needed = g_api.string_to_utf8(gs, NULL, 0);
    if (needed <= 0) return 0;
    if (buf && buf_len > 0) {
        GDExtensionInt to_copy = (GDExtensionInt)buf_len < needed ? (GDExtensionInt)buf_len : needed;
        g_api.string_to_utf8(gs, (char *)buf, to_copy);
    }
    return (uint64_t)needed;
}

static bool gd_sn_equals_cstr(GDExtensionConstStringNamePtr sn, const char *target) {
    if (!sn || !target || !g_api.ctor_string_from_string_name || !g_api.string_to_utf8) {
        return false;
    }
    GdString gs = {0};
    GDExtensionConstTypePtr args[1] = { sn };
    g_api.ctor_string_from_string_name(&gs, args);

    char buf[128];
    GDExtensionInt len = g_api.string_to_utf8(&gs, NULL, 0);
    bool eq = false;
    size_t tlen = strlen(target);
    if (len == (GDExtensionInt)tlen && len < (GDExtensionInt)sizeof(buf)) {
        g_api.string_to_utf8(&gs, buf, len);
        buf[len] = '\0';
        eq = (memcmp(buf, target, tlen) == 0);
    }
    gd_str_destroy(&gs);
    return eq;
}

static GDExtensionMethodBindPtr gd_get_mb(const char *cls, const char *method, GDExtensionInt hash) {
    if (!g_api.classdb_get_method_bind) return NULL;
    GdStringName c = gd_sn_from_cstr(cls);
    GdStringName m = gd_sn_from_cstr(method);
    GDExtensionMethodBindPtr mb = g_api.classdb_get_method_bind(&c, &m, hash);
    gd_sn_destroy(&m);
    gd_sn_destroy(&c);
    return mb;
}

static void gd_load_engine_binds(void) {
    g_api.mb_object_notification = gd_get_mb("Object", "notification", 4023243586LL);
    g_api.mb_object_emit_signal = gd_get_mb("Object", "emit_signal", 4047867050LL);

    g_api.mb_engine_is_editor_hint = gd_get_mb("Engine", "is_editor_hint", 36873697LL);
    g_api.mb_engine_get_fps = gd_get_mb("Engine", "get_frames_per_second", 1740695150LL);
    g_api.mb_engine_get_process_frames = gd_get_mb("Engine", "get_process_frames", 3905245786LL);

    g_api.mb_node_get_name = gd_get_mb("Node", "get_name", 2002593661LL);
    g_api.mb_node_set_name = gd_get_mb("Node", "set_name", 3304788590LL);
    g_api.mb_node_get_node_or_null = gd_get_mb("Node", "get_node_or_null", 2734337346LL);
    g_api.mb_node_queue_free = gd_get_mb("Node", "queue_free", 3218959716LL);

    g_api.mb_node2d_get_position = gd_get_mb("Node2D", "get_position", 3341600327LL);
    g_api.mb_node2d_set_position = gd_get_mb("Node2D", "set_position", 743155724LL);
    g_api.mb_node2d_get_rotation = gd_get_mb("Node2D", "get_rotation", 1740695150LL);
    g_api.mb_node2d_set_rotation = gd_get_mb("Node2D", "set_rotation", 373806689LL);
    g_api.mb_node2d_get_scale = gd_get_mb("Node2D", "get_scale", 3341600327LL);
    g_api.mb_node2d_set_scale = gd_get_mb("Node2D", "set_scale", 743155724LL);

    g_api.mb_canvas_item_get_modulate = gd_get_mb("CanvasItem", "get_modulate", 3444240500LL);
    g_api.mb_canvas_item_set_modulate = gd_get_mb("CanvasItem", "set_modulate", 2920490490LL);

    g_api.mb_label_set_text = gd_get_mb("Label", "set_text", 83702148LL);
    g_api.mb_label_get_text = gd_get_mb("Label", "get_text", 201670096LL);

    if (g_api.global_get_singleton) {
        GdStringName eng_sn = gd_sn_from_cstr("Engine");
        g_api.engine_singleton = g_api.global_get_singleton(&eng_sn);
        gd_sn_destroy(&eng_sn);
    }
    g_api.editor_hint = bloodot_engine_is_editor_hint() != 0;
}

/* -------- Trap firewall -------- */

static const char *bloodot_slot_name(uint32_t slot) {
    switch (slot) {
        case BLOODOT_SLOT_CREATE: return "create";
        case BLOODOT_SLOT_FREE: return "free";
        case BLOODOT_SLOT_ENTER_TREE: return "enter_tree";
        case BLOODOT_SLOT_READY: return "ready";
        case BLOODOT_SLOT_PROCESS: return "process";
        case BLOODOT_SLOT_PHYSICS_PROCESS: return "physics_process";
        case BLOODOT_SLOT_EXIT_TREE: return "exit_tree";
        case BLOODOT_SLOT_STATE_GET: return "state_get";
        case BLOODOT_SLOT_STATE_CHECK: return "state_check";
        case BLOODOT_SLOT_STATE_SET: return "state_set";
        default: return NULL;
    }
}

static const char *bloodot_call_name(uint32_t class_id, uint32_t slot) {
    const char *name = bloodot_slot_name(slot);
    for (uint32_t i = 0; !name && i < g_method_count; i++) {
        if (g_methods[i].class_id == class_id && g_methods[i].slot == slot) name = g_methods[i].name;
    }
    return name ? name : "method";
}

static void bloodot_report_trap(GDExtensionObjectPtr obj, uint32_t class_id, uint32_t slot, bool disabled) {
    int32_t code = blood_last_trap_code ? blood_last_trap_code() : -1;
    const char *msg = blood_last_trap_msg ? blood_last_trap_msg() : NULL;
    const char *cls = class_id < g_class_count ? g_classes[class_id].name : "<registration>";
    char text[1024];
    snprintf(text, sizeof(text),
        "bloodot_trap: Blood trapped in %s.%s (slot %u, code %d): %s%s",
        cls, bloodot_call_name(class_id, slot), slot, code, msg ? msg : "unknown",
        disabled ? ". This instance is disabled." : "");
    if (g_api.print_error) {
        g_api.print_error(text, cls, "bloodot", 0, 0);
    } else {
        fprintf(stderr, "%s\n", text);
    }
    if (g_observer) {
        g_observer->trapped(obj, cls, bloodot_call_name(class_id, slot), slot, code, msg ? msg : "unknown");
    }
}

/*
 * Every C -> Blood call goes through here. On success the signals emitted during the call are
 * sent, in order, now that Blood has committed the instance state. On a trap they are discarded
 * and the instance is poisoned, because traps skip `defer` and may leave state half-written. The
 * JSON slots are the exception: they convert a copy, so a trap there leaves the state intact.
 * Returns false if the call was refused or trapped.
 */
static bool bloodot_enter(
    BloodotInstance *inst, uint32_t class_id, uint32_t slot, BloodotCallContext *ctx, double delta
) {
    if (!bloodot_dispatch) return false;
    if (inst && (inst->flags & BLOODOT_FLAG_POISONED) && slot != BLOODOT_SLOT_FREE) return false;

    BloodotFrame frame = { g_frame, NULL, NULL };
    g_frame = &frame;
    uint32_t status = bloodot_dispatch(
        class_id, slot, (uint64_t)(uintptr_t)inst, (uint64_t)(uintptr_t)ctx, delta);
    g_frame = frame.prev;

    bool ok = status == BLOODOT_DISPATCH_OK;
    if (!ok) {
        bool json = slot >= BLOODOT_SLOT_STATE_GET && slot <= BLOODOT_SLOT_STATE_SET;
        if (inst && !json) inst->flags |= BLOODOT_FLAG_POISONED;
        bloodot_report_trap(inst ? inst->godot_obj : NULL, class_id, slot, inst && !json);
    }

    /* A signal handler may free this node, so `inst` is not touched past this point. */
    BloodotEmitContext *e = frame.head;
    while (e) {
        BloodotEmitContext *next = e->next;
        if (ok && e->finished) emit_now(e);
        emit_free(e);
        e = next;
    }
    return ok;
}

/* -------- Instance binding & ClassDB callbacks -------- */

static void *bloodot_binding_create(void *p_token, void *p_instance) {
    (void)p_token;
    return p_instance;
}

static void bloodot_binding_free(void *p_token, void *p_instance, void *p_binding) {
    (void)p_token;
    (void)p_instance;
    (void)p_binding;
}

static GDExtensionBool bloodot_binding_reference(void *p_token, void *p_binding, GDExtensionBool p_reference) {
    (void)p_token;
    (void)p_binding;
    (void)p_reference;
    return 1;
}

static const GDExtensionInstanceBindingCallbacks g_binding_callbacks = {
    bloodot_binding_create,
    bloodot_binding_free,
    bloodot_binding_reference
};

static BloodotInstance *bloodot_instance_new(GDExtensionObjectPtr obj, uint32_t class_id) {
    BloodotInstance *inst = (BloodotInstance *)calloc(1, sizeof(BloodotInstance));
    if (!inst) return NULL;
    inst->godot_obj = obj;
    inst->class_id = class_id;
    inst->next = g_instances;
    if (g_instances) g_instances->prev = inst;
    g_instances = inst;
    return inst;
}

static GDExtensionObjectPtr bloodot_create_instance_common(void *p_class_userdata, GDExtensionBool p_notify_postinitialize) {
    uint32_t class_id = (uint32_t)(uintptr_t)p_class_userdata;
    if (class_id >= g_class_count) return NULL;
    BloodotClassDesc *desc = &g_classes[class_id];

    GdStringName parent_sn = gd_sn_from_cstr(desc->parent);
    GDExtensionObjectPtr obj = NULL;
    if (g_api.classdb_construct_object3) {
        obj = g_api.classdb_construct_object3(&parent_sn);
    } else if (g_api.classdb_construct_object2) {
        obj = g_api.classdb_construct_object2(&parent_sn);
    }
    gd_sn_destroy(&parent_sn);
    if (!obj) return NULL;

    BloodotInstance *inst = bloodot_instance_new(obj, class_id);
    if (!inst) return NULL;

    GdStringName class_sn = gd_sn_from_cstr(desc->name);
    g_api.object_set_instance(obj, &class_sn, (GDExtensionClassInstancePtr)inst);
    gd_sn_destroy(&class_sn);

    if (g_api.object_set_instance_binding) {
        g_api.object_set_instance_binding(obj, g_api.library, inst, &g_binding_callbacks);
    }

    bloodot_enter(inst, class_id, BLOODOT_SLOT_CREATE, NULL, 0.0);

    if (p_notify_postinitialize && g_api.mb_object_notification && g_api.object_method_bind_ptrcall) {
        int64_t what = BLOODOT_NOTIFICATION_POSTINITIALIZE;
        uint8_t reversed = 0;
        GDExtensionConstTypePtr args[2] = { &what, &reversed };
        g_api.object_method_bind_ptrcall(g_api.mb_object_notification, obj, args, NULL);
    }

    return obj;
}

static GDExtensionClassInstancePtr bloodot_recreate_instance(
    void *p_class_userdata,
    GDExtensionObjectPtr p_object
) {
    uint32_t class_id = (uint32_t)(uintptr_t)p_class_userdata;
    if (class_id >= g_class_count) return NULL;

    BloodotInstance *inst = bloodot_instance_new(p_object, class_id);
    if (!inst) return NULL;

    if (g_api.object_set_instance_binding) {
        g_api.object_set_instance_binding(p_object, g_api.library, inst, &g_binding_callbacks);
    }
    bloodot_enter(inst, class_id, BLOODOT_SLOT_CREATE, NULL, 0.0);
    return (GDExtensionClassInstancePtr)inst;
}

static void bloodot_free_instance(void *p_class_userdata, GDExtensionClassInstancePtr p_instance) {
    uint32_t class_id = (uint32_t)(uintptr_t)p_class_userdata;
    BloodotInstance *inst = (BloodotInstance *)p_instance;
    if (!inst) return;
    if (inst->state_box) bloodot_enter(inst, class_id, BLOODOT_SLOT_FREE, NULL, 0.0);
    if (inst->prev) inst->prev->next = inst->next; else g_instances = inst->next;
    if (inst->next) inst->next->prev = inst->prev;
    free(inst);
}

static void *bloodot_get_virtual_call_data(void *p_class_userdata, GDExtensionConstStringNamePtr p_name, uint32_t p_hash) {
    (void)p_hash;
    uint32_t class_id = (uint32_t)(uintptr_t)p_class_userdata;
    if (class_id >= g_class_count) return NULL;
    BloodotClassDesc *desc = &g_classes[class_id];

    static const struct { uint32_t slot; const char *name; } hooks[] = {
        { BLOODOT_SLOT_ENTER_TREE, "_enter_tree" },
        { BLOODOT_SLOT_READY, "_ready" },
        { BLOODOT_SLOT_PROCESS, "_process" },
        { BLOODOT_SLOT_PHYSICS_PROCESS, "_physics_process" },
        { BLOODOT_SLOT_EXIT_TREE, "_exit_tree" },
    };
    for (size_t i = 0; i < sizeof(hooks) / sizeof(hooks[0]); i++) {
        if ((desc->hooks & (1u << hooks[i].slot)) && gd_sn_equals_cstr(p_name, hooks[i].name)) {
            return (void *)(uintptr_t)hooks[i].slot;
        }
    }
    return NULL;
}

static void bloodot_call_virtual_with_data(
    GDExtensionClassInstancePtr p_instance,
    GDExtensionConstStringNamePtr p_name,
    void *p_virtual_call_userdata,
    const GDExtensionConstTypePtr *p_args,
    GDExtensionTypePtr r_ret
) {
    (void)p_name;
    (void)r_ret;
    BloodotInstance *inst = (BloodotInstance *)p_instance;
    if (!inst || inst->class_id >= g_class_count) return;
    uint32_t slot = (uint32_t)(uintptr_t)p_virtual_call_userdata;
    double delta = 0.0;
    if (slot == BLOODOT_SLOT_PROCESS || slot == BLOODOT_SLOT_PHYSICS_PROCESS) {
        /* Gameplay ticks do not run on nodes open in the editor. */
        if (g_api.editor_hint || !p_args || !p_args[0]) return;
        delta = *(const double *)p_args[0];
    }
    bloodot_enter(inst, inst->class_id, slot, NULL, delta);
}

/* -------- Method call & ptrcall trampolines -------- */

/* Whether a Variant of type `got` may be passed where the method declares `want`. */
static bool bloodot_arg_compatible(int32_t want, int32_t got) {
    if (want == got || want == GDEXTENSION_VARIANT_TYPE_NIL) return true;
    bool got_number = got == GDEXTENSION_VARIANT_TYPE_INT || got == GDEXTENSION_VARIANT_TYPE_FLOAT;
    switch (want) {
        case GDEXTENSION_VARIANT_TYPE_FLOAT: return got_number;
        case GDEXTENSION_VARIANT_TYPE_INT: return got_number || got == GDEXTENSION_VARIANT_TYPE_BOOL;
        case GDEXTENSION_VARIANT_TYPE_BOOL: return got == GDEXTENSION_VARIANT_TYPE_INT;
        case GDEXTENSION_VARIANT_TYPE_STRING: return got == GDEXTENSION_VARIANT_TYPE_STRING_NAME;
        default: return false;
    }
}

static void bloodot_method_call(
    void *method_userdata,
    GDExtensionClassInstancePtr p_instance,
    const GDExtensionConstVariantPtr *p_args,
    GDExtensionInt p_argument_count,
    GDExtensionVariantPtr r_return,
    GDExtensionCallError *r_error
) {
    uint32_t mid = (uint32_t)(uintptr_t)method_userdata;
    if (r_error) {
        r_error->error = GDEXTENSION_CALL_OK;
        r_error->argument = 0;
        r_error->expected = 0;
    }
    if (r_return && g_api.variant_new_nil) {
        g_api.variant_new_nil(r_return);
    }
    if (mid >= g_method_count) {
        if (r_error) r_error->error = GDEXTENSION_CALL_ERROR_INVALID_METHOD;
        return;
    }
    const BloodotMethodDesc *m = &g_methods[mid];
    if (p_argument_count != (GDExtensionInt)m->arg_count) {
        if (r_error) {
            r_error->error = p_argument_count < (GDExtensionInt)m->arg_count
                ? GDEXTENSION_CALL_ERROR_TOO_FEW_ARGUMENTS
                : GDEXTENSION_CALL_ERROR_TOO_MANY_ARGUMENTS;
            r_error->expected = (int32_t)m->arg_count;
        }
        return;
    }
    for (uint32_t i = 0; i < m->arg_count; i++) {
        if (!bloodot_arg_compatible(m->arg_types[i], (int32_t)g_api.variant_get_type(p_args[i]))) {
            if (r_error) {
                r_error->error = GDEXTENSION_CALL_ERROR_INVALID_ARGUMENT;
                r_error->argument = (int32_t)i;
                r_error->expected = m->arg_types[i];
            }
            return;
        }
    }

    BloodotCallContext ctx;
    ctx.args = p_args;
    ctx.arg_count = p_argument_count > 0 ? (uint32_t)p_argument_count : 0;
    ctx.ret = r_return;
    ctx.has_ret = (r_return != NULL);

    bloodot_enter((BloodotInstance *)p_instance, m->class_id, m->slot, &ctx, 0.0);
}

static void bloodot_method_ptrcall(
    void *method_userdata,
    GDExtensionClassInstancePtr p_instance,
    const GDExtensionConstTypePtr *p_args,
    GDExtensionTypePtr r_ret
) {
    uint32_t mid = (uint32_t)(uintptr_t)method_userdata;
    if (mid >= g_method_count) return;
    const BloodotMethodDesc *m = &g_methods[mid];

    GdVariant vargs[BLOODOT_MAX_ARGS];
    GDExtensionConstVariantPtr vptrs[BLOODOT_MAX_ARGS];
    uint32_t count = m->arg_count <= BLOODOT_MAX_ARGS ? m->arg_count : BLOODOT_MAX_ARGS;

    for (uint32_t i = 0; i < count; i++) {
        int32_t ty = m->arg_types[i];
        if (ty > 0 && ty < GDEXTENSION_VARIANT_TYPE_VARIANT_MAX && g_api.to_variant[ty] && p_args && p_args[i]) {
            g_api.to_variant[ty](&vargs[i], (void *)p_args[i]);
        } else {
            g_api.variant_new_nil(&vargs[i]);
        }
        vptrs[i] = &vargs[i];
    }

    GdVariant vret;
    g_api.variant_new_nil(&vret);

    BloodotCallContext ctx;
    ctx.args = vptrs;
    ctx.arg_count = count;
    ctx.ret = &vret;
    ctx.has_ret = (m->return_type != GDEXTENSION_VARIANT_TYPE_NIL && r_ret != NULL);

    bloodot_enter((BloodotInstance *)p_instance, m->class_id, m->slot, &ctx, 0.0);

    if (r_ret && m->return_type > 0 && m->return_type < GDEXTENSION_VARIANT_TYPE_VARIANT_MAX && g_api.from_variant[m->return_type]
        && (int32_t)g_api.variant_get_type(&vret) == m->return_type) {
        g_api.from_variant[m->return_type](r_ret, &vret);
    }

    g_api.variant_destroy(&vret);
    for (uint32_t i = 0; i < count; i++) {
        g_api.variant_destroy(&vargs[i]);
    }
}

/* -------- GDExtension lifecycle callbacks -------- */

static void bloodot_c_initialize(void *userdata, GDExtensionInitializationLevel p_level) {
    (void)userdata;
    if (p_level == GDEXTENSION_INITIALIZATION_SCENE) {
        gd_load_engine_binds();
        bloodot_enter(NULL, BLOODOT_SYSTEM_CLASS, 0, NULL, 0.0); /* register classes */
    }
}

static void bloodot_c_deinitialize(void *userdata, GDExtensionInitializationLevel p_level) {
    (void)userdata;
    if (p_level == GDEXTENSION_INITIALIZATION_SCENE && g_api.unregister_class) {
        for (int32_t i = (int32_t)g_class_count - 1; i >= 0; i--) {
            if (g_classes[i].registered) {
                GdStringName sn = gd_sn_from_cstr(g_classes[i].name);
                g_api.unregister_class(g_api.library, &sn);
                gd_sn_destroy(&sn);
                g_classes[i].registered = false;
            }
        }
        g_class_count = 0;
        g_method_count = 0;
    }
}

/* -------- Public C API called by Blood -------- */

#define LOAD_PROC(field, type, name) \
    g_api.field = (type)(void *)p_get_proc(name)

uint8_t bloodot_bootstrap(
    uint64_t get_proc_addr,
    uint64_t library_ptr,
    uint64_t init_out_ptr,
    int32_t min_level
) {
    if (!get_proc_addr || !library_ptr || !init_out_ptr) return 0;

    memset(&g_api, 0, sizeof(g_api));
    g_class_count = 0;
    g_method_count = 0;

    GDExtensionInterfaceGetProcAddress p_get_proc =
        (GDExtensionInterfaceGetProcAddress)(uintptr_t)get_proc_addr;
    g_api.get_proc = p_get_proc;
    g_api.library = (GDExtensionClassLibraryPtr)(uintptr_t)library_ptr;

    LOAD_PROC(get_godot_version, GDExtensionInterfaceGetGodotVersion, "get_godot_version");
    LOAD_PROC(get_godot_version2, GDExtensionInterfaceGetGodotVersion2, "get_godot_version2");
    LOAD_PROC(mem_alloc, GDExtensionInterfaceMemAlloc, "mem_alloc");
    LOAD_PROC(mem_free, GDExtensionInterfaceMemFree, "mem_free");

    LOAD_PROC(print_error, GDExtensionInterfacePrintError, "print_error");
    LOAD_PROC(print_warning, GDExtensionInterfacePrintWarning, "print_warning");

    LOAD_PROC(string_new_utf8_len, GDExtensionInterfaceStringNewWithUtf8CharsAndLen, "string_new_with_utf8_chars_and_len");
    LOAD_PROC(string_to_utf8, GDExtensionInterfaceStringToUtf8Chars, "string_to_utf8_chars");
    LOAD_PROC(string_name_new_utf8_len, GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen, "string_name_new_with_utf8_chars_and_len");

    LOAD_PROC(variant_new_nil, GDExtensionInterfaceVariantNewNil, "variant_new_nil");
    LOAD_PROC(variant_new_copy, GDExtensionInterfaceVariantNewCopy, "variant_new_copy");
    LOAD_PROC(variant_destroy, GDExtensionInterfaceVariantDestroy, "variant_destroy");
    LOAD_PROC(variant_get_type, GDExtensionInterfaceVariantGetType, "variant_get_type");
    LOAD_PROC(get_variant_from_type, GDExtensionInterfaceGetVariantFromTypeConstructor, "get_variant_from_type_constructor");
    LOAD_PROC(get_variant_to_type, GDExtensionInterfaceGetVariantToTypeConstructor, "get_variant_to_type_constructor");
    LOAD_PROC(variant_get_ptr_constructor, GDExtensionInterfaceVariantGetPtrConstructor, "variant_get_ptr_constructor");
    LOAD_PROC(variant_get_ptr_destructor, GDExtensionInterfaceVariantGetPtrDestructor, "variant_get_ptr_destructor");
    LOAD_PROC(variant_get_ptr_utility_function, GDExtensionInterfaceVariantGetPtrUtilityFunction, "variant_get_ptr_utility_function");

    LOAD_PROC(global_get_singleton, GDExtensionInterfaceGlobalGetSingleton, "global_get_singleton");
    LOAD_PROC(classdb_get_method_bind, GDExtensionInterfaceClassdbGetMethodBind, "classdb_get_method_bind");
    LOAD_PROC(classdb_construct_object2, GDExtensionInterfaceClassdbConstructObject2, "classdb_construct_object2");
    LOAD_PROC(classdb_construct_object3, GDExtensionInterfaceClassdbConstructObject3, "classdb_construct_object3");
    LOAD_PROC(object_get_instance_id, GDExtensionInterfaceObjectGetInstanceId, "object_get_instance_id");
    LOAD_PROC(object_get_instance_from_id, GDExtensionInterfaceObjectGetInstanceFromId, "object_get_instance_from_id");
    LOAD_PROC(object_set_instance, GDExtensionInterfaceObjectSetInstance, "object_set_instance");
    LOAD_PROC(object_set_instance_binding, GDExtensionInterfaceObjectSetInstanceBinding, "object_set_instance_binding");
    LOAD_PROC(object_method_bind_call, GDExtensionInterfaceObjectMethodBindCall, "object_method_bind_call");
    LOAD_PROC(object_method_bind_ptrcall, GDExtensionInterfaceObjectMethodBindPtrcall, "object_method_bind_ptrcall");

    LOAD_PROC(register_class4, GDExtensionInterfaceClassdbRegisterExtensionClass4, "classdb_register_extension_class4");
    LOAD_PROC(register_class6, GDExtensionInterfaceClassdbRegisterExtensionClass6, "classdb_register_extension_class6");
    LOAD_PROC(unregister_class, GDExtensionInterfaceClassdbUnregisterExtensionClass, "classdb_unregister_extension_class");
    LOAD_PROC(register_method, GDExtensionInterfaceClassdbRegisterExtensionClassMethod, "classdb_register_extension_class_method");
    LOAD_PROC(register_property, GDExtensionInterfaceClassdbRegisterExtensionClassProperty, "classdb_register_extension_class_property");
    LOAD_PROC(register_signal, GDExtensionInterfaceClassdbRegisterExtensionClassSignal, "classdb_register_extension_class_signal");

    if (g_api.variant_get_ptr_destructor) {
        g_api.dtor_string = g_api.variant_get_ptr_destructor(GDEXTENSION_VARIANT_TYPE_STRING);
        g_api.dtor_string_name = g_api.variant_get_ptr_destructor(GDEXTENSION_VARIANT_TYPE_STRING_NAME);
        g_api.dtor_node_path = g_api.variant_get_ptr_destructor(GDEXTENSION_VARIANT_TYPE_NODE_PATH);
    }
    if (g_api.variant_get_ptr_constructor) {
        g_api.ctor_string_from_string_name = g_api.variant_get_ptr_constructor(GDEXTENSION_VARIANT_TYPE_STRING, 2);
        g_api.ctor_node_path_from_string = g_api.variant_get_ptr_constructor(GDEXTENSION_VARIANT_TYPE_NODE_PATH, 2);
    }
    if (g_api.get_variant_from_type && g_api.get_variant_to_type) {
        for (int t = 1; t < GDEXTENSION_VARIANT_TYPE_VARIANT_MAX; t++) {
            g_api.to_variant[t] = g_api.get_variant_from_type((GDExtensionVariantType)t);
            g_api.from_variant[t] = g_api.get_variant_to_type((GDExtensionVariantType)t);
        }
    }
    if (g_api.variant_get_ptr_utility_function) {
        GdStringName print_sn = gd_sn_from_cstr("print");
        g_api.fn_print = g_api.variant_get_ptr_utility_function(&print_sn, 2648703342LL);
        gd_sn_destroy(&print_sn);
    }

    GDExtensionInitialization *init_out = (GDExtensionInitialization *)(uintptr_t)init_out_ptr;
    init_out->minimum_initialization_level = (GDExtensionInitializationLevel)min_level;
    init_out->userdata = NULL;
    init_out->initialize = bloodot_c_initialize;
    init_out->deinitialize = bloodot_c_deinitialize;

    g_api.initialized = true;
    return 1;
}

void bloodot_get_godot_version(BloodotGodotVersion *out_ver) {
    if (!out_ver) return;
    memset(out_ver, 0, sizeof(*out_ver));
    if (g_api.get_godot_version2) {
        GDExtensionGodotVersion2 v2;
        memset(&v2, 0, sizeof(v2));
        g_api.get_godot_version2(&v2);
        out_ver->major = v2.major;
        out_ver->minor = v2.minor;
        out_ver->patch = v2.patch;
        out_ver->hex = v2.hex;
    } else if (g_api.get_godot_version) {
        GDExtensionGodotVersion v;
        memset(&v, 0, sizeof(v));
        g_api.get_godot_version(&v);
        out_ver->major = v.major;
        out_ver->minor = v.minor;
        out_ver->patch = v.patch;
        out_ver->hex = (v.major << 16) | (v.minor << 8) | v.patch;
    }
}

void bloodot_print(const uint8_t *msg, size_t msg_len) {
    if (!g_api.fn_print || !g_api.to_variant[GDEXTENSION_VARIANT_TYPE_STRING]) {
        if (msg && msg_len > 0) {
            fwrite(msg, 1, msg_len, stdout);
            fputc('\n', stdout);
            fflush(stdout);
        }
        return;
    }
    GdString gs = gd_str_from_bytes(msg, msg_len);
    GdVariant v;
    g_api.to_variant[GDEXTENSION_VARIANT_TYPE_STRING](&v, &gs);
    GDExtensionConstTypePtr args[1] = { &v };
    g_api.fn_print(NULL, args, 1);
    g_api.variant_destroy(&v);
    gd_str_destroy(&gs);
}

static void copy_cstr_trunc(char *dst, size_t dst_cap, const uint8_t *src, size_t len) {
    if (!dst || dst_cap == 0) return;
    size_t n = (src && len > 0) ? (len < dst_cap - 1 ? len : dst_cap - 1) : 0;
    if (n > 0) memcpy(dst, src, n);
    dst[n] = '\0';
}

void bloodot_print_warning(
    const uint8_t *msg, size_t msg_len,
    const uint8_t *func, size_t func_len,
    const uint8_t *file, size_t file_len,
    int32_t line
) {
    if (!g_api.print_warning) return;
    char c_msg[512], c_func[128], c_file[256];
    copy_cstr_trunc(c_msg, sizeof(c_msg), msg, msg_len);
    copy_cstr_trunc(c_func, sizeof(c_func), func, func_len);
    copy_cstr_trunc(c_file, sizeof(c_file), file, file_len);
    g_api.print_warning(c_msg, c_func, c_file, line, 1);
}

void bloodot_print_error(
    const uint8_t *msg, size_t msg_len,
    const uint8_t *func, size_t func_len,
    const uint8_t *file, size_t file_len,
    int32_t line
) {
    if (!g_api.print_error) return;
    char c_msg[512], c_func[128], c_file[256];
    copy_cstr_trunc(c_msg, sizeof(c_msg), msg, msg_len);
    copy_cstr_trunc(c_func, sizeof(c_func), func, func_len);
    copy_cstr_trunc(c_file, sizeof(c_file), file, file_len);
    g_api.print_error(c_msg, c_func, c_file, line, 1);
}

/* -------- Class, Method, Property, Signal registration -------- */

uint8_t bloodot_register_class(
    uint32_t class_id,
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *parent_name, size_t parent_name_len,
    uint32_t hooks
) {
    /* Glue numbers its classes 0..n and registers them in order. */
    if (!g_api.initialized || class_id != g_class_count) return 0;
    if (!bloodot_reserve((void **)&g_classes, &g_class_cap, class_id + 1, sizeof(*g_classes))) return 0;

    uint32_t id = g_class_count++;
    BloodotClassDesc *desc = &g_classes[id];
    memset(desc, 0, sizeof(*desc));
    copy_cstr_trunc(desc->name, sizeof(desc->name), class_name, class_name_len);
    copy_cstr_trunc(desc->parent, sizeof(desc->parent), parent_name, parent_name_len);
    desc->hooks = hooks;

    GdStringName class_sn = gd_sn_from_cstr(desc->name);
    GdStringName parent_sn = gd_sn_from_cstr(desc->parent);

    if (g_api.register_class6) {
        GDExtensionClassCreationInfo6 info;
        memset(&info, 0, sizeof(info));
        info.is_virtual = 0;
        info.is_abstract = 0;
        info.is_exposed = 1;
        info.is_runtime = 0;
        info.create_instance_func = bloodot_create_instance_common;
        info.free_instance_func = bloodot_free_instance;
        info.recreate_instance_func = bloodot_recreate_instance;
        info.get_virtual_call_data_func = bloodot_get_virtual_call_data;
        info.call_virtual_with_data_func = bloodot_call_virtual_with_data;
        info.class_userdata = (void *)(uintptr_t)id;
        g_api.register_class6(g_api.library, &class_sn, &parent_sn, &info);
        desc->registered = true;
    } else if (g_api.register_class4) {
        GDExtensionClassCreationInfo4 info;
        memset(&info, 0, sizeof(info));
        info.is_virtual = 0;
        info.is_abstract = 0;
        info.is_exposed = 1;
        info.is_runtime = 0;
        info.create_instance_func = bloodot_create_instance_common;
        info.free_instance_func = bloodot_free_instance;
        info.recreate_instance_func = bloodot_recreate_instance;
        info.get_virtual_call_data_func = bloodot_get_virtual_call_data;
        info.call_virtual_with_data_func = bloodot_call_virtual_with_data;
        info.class_userdata = (void *)(uintptr_t)id;
        g_api.register_class4(g_api.library, &class_sn, &parent_sn, &info);
        desc->registered = true;
    }

    gd_sn_destroy(&parent_sn);
    gd_sn_destroy(&class_sn);
    return desc->registered ? 1 : 0;
}

static void split_csv_name(
    const uint8_t *csv, size_t csv_len, uint32_t index,
    char *out_buf, size_t out_cap
) {
    uint32_t cur = 0;
    size_t start = 0;
    for (size_t i = 0; i <= csv_len; i++) {
        if (i == csv_len || (csv && csv[i] == ',')) {
            if (cur == index) {
                copy_cstr_trunc(out_buf, out_cap, csv ? (csv + start) : NULL, i - start);
                return;
            }
            cur++;
            start = i + 1;
        }
    }
    snprintf(out_buf, out_cap, "arg%u", index);
}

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
) {
    if (!g_api.register_method || class_id >= g_class_count) return 0;
    if (arg_count > BLOODOT_MAX_ARGS || arg_count > arg_types_len) return 0;

    if (!bloodot_reserve((void **)&g_methods, &g_method_cap, g_method_count + 1, sizeof(*g_methods))) return 0;

    uint32_t mid = g_method_count++;
    BloodotMethodDesc *m = &g_methods[mid];
    m->class_id = class_id;
    m->slot = slot;
    m->return_type = return_type;
    m->arg_count = arg_count;
    copy_cstr_trunc(m->name, sizeof(m->name), method_name, method_name_len);
    for (uint32_t i = 0; i < arg_count; i++) {
        m->arg_types[i] = arg_types[i];
    }

    GdStringName class_sn = gd_sn_from_bytes(class_name, class_name_len);
    GdStringName method_sn = gd_sn_from_bytes(method_name, method_name_len);
    GdStringName empty_sn = gd_sn_from_cstr("");
    GdString empty_str = gd_str_from_cstr("");

    GDExtensionPropertyInfo ret_info;
    memset(&ret_info, 0, sizeof(ret_info));
    ret_info.type = (GDExtensionVariantType)return_type;
    ret_info.name = &empty_sn;
    ret_info.class_name = &empty_sn;
    ret_info.hint = 0;
    ret_info.hint_string = &empty_str;
    ret_info.usage = 6; /* PROPERTY_USAGE_DEFAULT */

    GDExtensionPropertyInfo arg_infos[BLOODOT_MAX_ARGS];
    GDExtensionClassMethodArgumentMetadata arg_metas[BLOODOT_MAX_ARGS];
    GdStringName arg_name_sns[BLOODOT_MAX_ARGS];
    memset(arg_infos, 0, sizeof(arg_infos));
    memset(arg_metas, 0, sizeof(arg_metas));

    for (uint32_t i = 0; i < arg_count; i++) {
        char nm[64];
        split_csv_name(arg_names_csv, arg_names_csv_len, i, nm, sizeof(nm));
        arg_name_sns[i] = gd_sn_from_cstr(nm);
        arg_infos[i].type = (GDExtensionVariantType)arg_types[i];
        arg_infos[i].name = &arg_name_sns[i];
        arg_infos[i].class_name = &empty_sn;
        arg_infos[i].hint = 0;
        arg_infos[i].hint_string = &empty_str;
        arg_infos[i].usage = 6;
        arg_metas[i] = GDEXTENSION_METHOD_ARGUMENT_METADATA_NONE;
    }

    GDExtensionClassMethodInfo info;
    memset(&info, 0, sizeof(info));
    info.name = &method_sn;
    info.method_userdata = (void *)(uintptr_t)mid;
    info.call_func = bloodot_method_call;
    info.ptrcall_func = bloodot_method_ptrcall;
    info.method_flags = method_flags ? method_flags : GDEXTENSION_METHOD_FLAGS_DEFAULT;
    info.has_return_value = (return_type != GDEXTENSION_VARIANT_TYPE_NIL) ? 1 : 0;
    info.return_value_info = (return_type != GDEXTENSION_VARIANT_TYPE_NIL) ? &ret_info : NULL;
    info.return_value_metadata = GDEXTENSION_METHOD_ARGUMENT_METADATA_NONE;
    info.argument_count = arg_count;
    info.arguments_info = arg_count > 0 ? arg_infos : NULL;
    info.arguments_metadata = arg_count > 0 ? arg_metas : NULL;

    g_api.register_method(g_api.library, &class_sn, &info);

    for (uint32_t i = 0; i < arg_count; i++) {
        gd_sn_destroy(&arg_name_sns[i]);
    }
    gd_str_destroy(&empty_str);
    gd_sn_destroy(&empty_sn);
    gd_sn_destroy(&method_sn);
    gd_sn_destroy(&class_sn);
    return 1;
}

uint8_t bloodot_register_property(
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *prop_name, size_t prop_name_len,
    int32_t prop_type,
    uint32_t hint,
    const uint8_t *hint_string, size_t hint_string_len,
    uint32_t usage,
    const uint8_t *getter_name, size_t getter_name_len,
    const uint8_t *setter_name, size_t setter_name_len
) {
    if (!g_api.register_property) return 0;

    GdStringName class_sn = gd_sn_from_bytes(class_name, class_name_len);
    GdStringName prop_sn = gd_sn_from_bytes(prop_name, prop_name_len);
    GdStringName empty_sn = gd_sn_from_cstr("");
    GdString hint_str = gd_str_from_bytes(hint_string, hint_string_len);
    GdStringName getter_sn = gd_sn_from_bytes(getter_name, getter_name_len);
    GdStringName setter_sn = gd_sn_from_bytes(setter_name, setter_name_len);

    GDExtensionPropertyInfo info;
    memset(&info, 0, sizeof(info));
    info.type = (GDExtensionVariantType)prop_type;
    info.name = &prop_sn;
    info.class_name = &empty_sn;
    info.hint = hint;
    info.hint_string = &hint_str;
    info.usage = usage ? usage : 6; /* PROPERTY_USAGE_DEFAULT = STORAGE | EDITOR */

    g_api.register_property(g_api.library, &class_sn, &info, &setter_sn, &getter_sn);

    gd_sn_destroy(&setter_sn);
    gd_sn_destroy(&getter_sn);
    gd_str_destroy(&hint_str);
    gd_sn_destroy(&empty_sn);
    gd_sn_destroy(&prop_sn);
    gd_sn_destroy(&class_sn);
    return 1;
}

uint8_t bloodot_register_signal(
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *signal_name, size_t signal_name_len,
    uint32_t arg_count,
    const int32_t *arg_types, size_t arg_types_len,
    const uint8_t *arg_names_csv, size_t arg_names_csv_len
) {
    if (!g_api.register_signal || arg_count > BLOODOT_MAX_ARGS || arg_count > arg_types_len) return 0;

    GdStringName class_sn = gd_sn_from_bytes(class_name, class_name_len);
    GdStringName sig_sn = gd_sn_from_bytes(signal_name, signal_name_len);
    GdStringName empty_sn = gd_sn_from_cstr("");
    GdString empty_str = gd_str_from_cstr("");

    GDExtensionPropertyInfo arg_infos[BLOODOT_MAX_ARGS];
    GdStringName arg_sns[BLOODOT_MAX_ARGS];
    memset(arg_infos, 0, sizeof(arg_infos));

    for (uint32_t i = 0; i < arg_count; i++) {
        char nm[64];
        split_csv_name(arg_names_csv, arg_names_csv_len, i, nm, sizeof(nm));
        arg_sns[i] = gd_sn_from_cstr(nm);
        arg_infos[i].type = (GDExtensionVariantType)arg_types[i];
        arg_infos[i].name = &arg_sns[i];
        arg_infos[i].class_name = &empty_sn;
        arg_infos[i].hint = 0;
        arg_infos[i].hint_string = &empty_str;
        arg_infos[i].usage = 6;
    }

    g_api.register_signal(g_api.library, &class_sn, &sig_sn, arg_count > 0 ? arg_infos : NULL, (GDExtensionInt)arg_count);

    for (uint32_t i = 0; i < arg_count; i++) {
        gd_sn_destroy(&arg_sns[i]);
    }
    gd_str_destroy(&empty_str);
    gd_sn_destroy(&empty_sn);
    gd_sn_destroy(&sig_sn);
    gd_sn_destroy(&class_sn);
    return 1;
}

/* -------- Instance accessors -------- */

uint64_t bloodot_instance_object(uint64_t inst_ptr) {
    BloodotInstance *inst = (BloodotInstance *)(uintptr_t)inst_ptr;
    return inst ? (uint64_t)(uintptr_t)inst->godot_obj : 0;
}

uint64_t bloodot_instance_state_box(uint64_t inst_ptr) {
    BloodotInstance *inst = (BloodotInstance *)(uintptr_t)inst_ptr;
    return inst ? inst->state_box : 0;
}

void bloodot_instance_set_state_box(uint64_t inst_ptr, uint64_t state_box) {
    BloodotInstance *inst = (BloodotInstance *)(uintptr_t)inst_ptr;
    if (inst) inst->state_box = state_box;
}

/* -------- Host seam -------- */

void bloodot_observe(const BloodotObserver *observer) { g_observer = observer; }

void *bloodot_proc_address(const char *name) {
    return g_api.get_proc ? (void *)g_api.get_proc(name) : NULL;
}

void *bloodot_library(void) { return g_api.library; }

uint8_t bloodot_enter_class(uint32_t class_id, uint32_t slot) {
    return bloodot_enter(NULL, class_id, slot, NULL, 0.0) ? 1 : 0;
}

uint64_t bloodot_instance_next(uint64_t inst_ptr) {
    BloodotInstance *inst = (BloodotInstance *)(uintptr_t)inst_ptr;
    return (uint64_t)(uintptr_t)(inst ? inst->next : g_instances);
}

const char *bloodot_instance_class(uint64_t inst_ptr) {
    BloodotInstance *inst = (BloodotInstance *)(uintptr_t)inst_ptr;
    return inst && inst->class_id < g_class_count ? g_classes[inst->class_id].name : "";
}

uint8_t bloodot_instance_disabled(uint64_t inst_ptr) {
    BloodotInstance *inst = (BloodotInstance *)(uintptr_t)inst_ptr;
    return inst && (inst->flags & BLOODOT_FLAG_POISONED) ? 1 : 0;
}

uint8_t bloodot_instance_state(uint64_t inst_ptr, uint32_t slot, const void *arg, void *ret) {
    BloodotInstance *inst = (BloodotInstance *)(uintptr_t)inst_ptr;
    if (!inst || slot < BLOODOT_SLOT_STATE_GET || slot > BLOODOT_SLOT_STATE_SET) return 0;
    GDExtensionConstVariantPtr args[1] = { arg };
    BloodotCallContext ctx = { args, arg ? 1u : 0u, ret, true };
    return bloodot_enter(inst, inst->class_id, slot, &ctx, 0.0) ? 1 : 0;
}

/* -------- Call context: argument readers -------- */

static GDExtensionConstVariantPtr get_arg_variant(uint64_t ctx_ptr, uint32_t idx) {
    BloodotCallContext *ctx = (BloodotCallContext *)(uintptr_t)ctx_ptr;
    if (!ctx || !ctx->args || idx >= ctx->arg_count) return NULL;
    return ctx->args[idx];
}

uint32_t bloodot_arg_count(uint64_t ctx_ptr) {
    BloodotCallContext *ctx = (BloodotCallContext *)(uintptr_t)ctx_ptr;
    return ctx ? ctx->arg_count : 0;
}

int32_t bloodot_arg_type(uint64_t ctx_ptr, uint32_t idx) {
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v || !g_api.variant_get_type) return GDEXTENSION_VARIANT_TYPE_NIL;
    return (int32_t)g_api.variant_get_type(v);
}

uint8_t bloodot_arg_bool(uint64_t ctx_ptr, uint32_t idx) {
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v) return 0;
    GDExtensionVariantType t = g_api.variant_get_type(v);
    if (t == GDEXTENSION_VARIANT_TYPE_BOOL) {
        uint8_t out = 0;
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_BOOL](&out, (GDExtensionVariantPtr)v);
        return out ? 1 : 0;
    }
    if (t == GDEXTENSION_VARIANT_TYPE_INT) {
        int64_t out = 0;
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_INT](&out, (GDExtensionVariantPtr)v);
        return out != 0 ? 1 : 0;
    }
    return 0;
}

int64_t bloodot_arg_i64(uint64_t ctx_ptr, uint32_t idx) {
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v) return 0;
    GDExtensionVariantType t = g_api.variant_get_type(v);
    if (t == GDEXTENSION_VARIANT_TYPE_INT) {
        int64_t out = 0;
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_INT](&out, (GDExtensionVariantPtr)v);
        return out;
    }
    if (t == GDEXTENSION_VARIANT_TYPE_FLOAT) {
        double out = 0.0;
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_FLOAT](&out, (GDExtensionVariantPtr)v);
        return (int64_t)out;
    }
    if (t == GDEXTENSION_VARIANT_TYPE_BOOL) {
        uint8_t out = 0;
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_BOOL](&out, (GDExtensionVariantPtr)v);
        return out ? 1 : 0;
    }
    return 0;
}

double bloodot_arg_f64(uint64_t ctx_ptr, uint32_t idx) {
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v) return 0.0;
    GDExtensionVariantType t = g_api.variant_get_type(v);
    if (t == GDEXTENSION_VARIANT_TYPE_FLOAT) {
        double out = 0.0;
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_FLOAT](&out, (GDExtensionVariantPtr)v);
        return out;
    }
    if (t == GDEXTENSION_VARIANT_TYPE_INT) {
        int64_t out = 0;
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_INT](&out, (GDExtensionVariantPtr)v);
        return (double)out;
    }
    return 0.0;
}

void bloodot_arg_vec2(uint64_t ctx_ptr, uint32_t idx, BloodotVec2 *out) {
    if (!out) return;
    out->x = 0.0f;
    out->y = 0.0f;
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v || g_api.variant_get_type(v) != GDEXTENSION_VARIANT_TYPE_VECTOR2) return;
    g_api.from_variant[GDEXTENSION_VARIANT_TYPE_VECTOR2](out, (GDExtensionVariantPtr)v);
}

void bloodot_arg_vec3(uint64_t ctx_ptr, uint32_t idx, BloodotVec3 *out) {
    if (!out) return;
    out->x = 0.0f;
    out->y = 0.0f;
    out->z = 0.0f;
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v || g_api.variant_get_type(v) != GDEXTENSION_VARIANT_TYPE_VECTOR3) return;
    g_api.from_variant[GDEXTENSION_VARIANT_TYPE_VECTOR3](out, (GDExtensionVariantPtr)v);
}

void bloodot_arg_color(uint64_t ctx_ptr, uint32_t idx, BloodotColor *out) {
    if (!out) return;
    out->r = 0.0f; out->g = 0.0f; out->b = 0.0f; out->a = 1.0f;
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v || g_api.variant_get_type(v) != GDEXTENSION_VARIANT_TYPE_COLOR) return;
    g_api.from_variant[GDEXTENSION_VARIANT_TYPE_COLOR](out, (GDExtensionVariantPtr)v);
}

uint64_t bloodot_arg_object(uint64_t ctx_ptr, uint32_t idx) {
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v || g_api.variant_get_type(v) != GDEXTENSION_VARIANT_TYPE_OBJECT) return 0;
    GDExtensionObjectPtr out = NULL;
    g_api.from_variant[GDEXTENSION_VARIANT_TYPE_OBJECT](&out, (GDExtensionVariantPtr)v);
    return (uint64_t)(uintptr_t)out;
}

uint64_t bloodot_arg_string(uint64_t ctx_ptr, uint32_t idx, uint8_t *buf, size_t buf_len) {
    GDExtensionConstVariantPtr v = get_arg_variant(ctx_ptr, idx);
    if (!v) return 0;
    GDExtensionVariantType t = g_api.variant_get_type(v);
    if (t == GDEXTENSION_VARIANT_TYPE_STRING) {
        GdString gs = {0};
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_STRING](&gs, (GDExtensionVariantPtr)v);
        uint64_t n = gd_str_copy_utf8(&gs, buf, buf_len);
        gd_str_destroy(&gs);
        return n;
    }
    if (t == GDEXTENSION_VARIANT_TYPE_STRING_NAME && g_api.ctor_string_from_string_name) {
        GdStringName sn = {0};
        g_api.from_variant[GDEXTENSION_VARIANT_TYPE_STRING_NAME](&sn, (GDExtensionVariantPtr)v);
        GdString gs = {0};
        GDExtensionConstTypePtr args[1] = { &sn };
        g_api.ctor_string_from_string_name(&gs, args);
        uint64_t n = gd_str_copy_utf8(&gs, buf, buf_len);
        gd_str_destroy(&gs);
        gd_sn_destroy(&sn);
        return n;
    }
    return 0;
}

/* -------- Call context: return value writers -------- */

static void set_ret_variant(uint64_t ctx_ptr, GDExtensionVariantType ty, void *value_ptr) {
    BloodotCallContext *ctx = (BloodotCallContext *)(uintptr_t)ctx_ptr;
    if (!ctx || !ctx->has_ret || !ctx->ret) return;
    g_api.variant_destroy(ctx->ret);
    if (ty == GDEXTENSION_VARIANT_TYPE_NIL || !g_api.to_variant[ty]) {
        g_api.variant_new_nil(ctx->ret);
    } else {
        g_api.to_variant[ty](ctx->ret, value_ptr);
    }
}

void bloodot_ret_nil(uint64_t ctx_ptr) {
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_NIL, NULL);
}

void bloodot_ret_bool(uint64_t ctx_ptr, uint8_t v) {
    uint8_t b = v ? 1 : 0;
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_BOOL, &b);
}

void bloodot_ret_i64(uint64_t ctx_ptr, int64_t v) {
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_INT, &v);
}

void bloodot_ret_f64(uint64_t ctx_ptr, double v) {
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_FLOAT, &v);
}

void bloodot_ret_vec2(uint64_t ctx_ptr, float x, float y) {
    BloodotVec2 vec = { x, y };
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_VECTOR2, &vec);
}

void bloodot_ret_vec3(uint64_t ctx_ptr, float x, float y, float z) {
    BloodotVec3 vec = { x, y, z };
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_VECTOR3, &vec);
}

void bloodot_ret_color(uint64_t ctx_ptr, float r, float g, float b, float a) {
    BloodotColor c = { r, g, b, a };
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_COLOR, &c);
}

void bloodot_ret_object(uint64_t ctx_ptr, uint64_t obj_ptr) {
    GDExtensionObjectPtr o = (GDExtensionObjectPtr)(uintptr_t)obj_ptr;
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_OBJECT, &o);
}

void bloodot_ret_string(uint64_t ctx_ptr, const uint8_t *s, size_t s_len) {
    GdString gs = gd_str_from_bytes(s, s_len);
    set_ret_variant(ctx_ptr, GDEXTENSION_VARIANT_TYPE_STRING, &gs);
    gd_str_destroy(&gs);
}

/* -------- Signal emission builder -------- */

uint64_t bloodot_emit_begin(uint64_t obj_ptr, const uint8_t *signal_name, size_t signal_name_len) {
    if (!obj_ptr || !g_api.mb_object_emit_signal) return 0;
    BloodotEmitContext *e = (BloodotEmitContext *)calloc(1, sizeof(BloodotEmitContext));
    if (!e) return 0;
    e->object_id = g_api.object_get_instance_id((GDExtensionConstObjectPtr)(uintptr_t)obj_ptr);
    GdStringName sn = gd_sn_from_bytes(signal_name, signal_name_len);
    g_api.to_variant[GDEXTENSION_VARIANT_TYPE_STRING_NAME](&e->args[0], &sn);
    gd_sn_destroy(&sn);
    e->count = 1;
    if (g_frame) {
        /* Queued from the start, so a trap between begin and finish cannot leak it. */
        if (g_frame->tail) g_frame->tail->next = e; else g_frame->head = e;
        g_frame->tail = e;
    }
    return (uint64_t)(uintptr_t)e;
}

static void emit_push_typed(uint64_t emit_ptr, GDExtensionVariantType ty, void *val) {
    BloodotEmitContext *e = (BloodotEmitContext *)(uintptr_t)emit_ptr;
    if (!e || e->count >= BLOODOT_MAX_ARGS + 1 || !g_api.to_variant[ty]) return;
    g_api.to_variant[ty](&e->args[e->count++], val);
}

void bloodot_emit_push_bool(uint64_t emit_ptr, uint8_t v) {
    uint8_t b = v ? 1 : 0;
    emit_push_typed(emit_ptr, GDEXTENSION_VARIANT_TYPE_BOOL, &b);
}

void bloodot_emit_push_i64(uint64_t emit_ptr, int64_t v) {
    emit_push_typed(emit_ptr, GDEXTENSION_VARIANT_TYPE_INT, &v);
}

void bloodot_emit_push_f64(uint64_t emit_ptr, double v) {
    emit_push_typed(emit_ptr, GDEXTENSION_VARIANT_TYPE_FLOAT, &v);
}

void bloodot_emit_push_vec2(uint64_t emit_ptr, float x, float y) {
    BloodotVec2 vec = { x, y };
    emit_push_typed(emit_ptr, GDEXTENSION_VARIANT_TYPE_VECTOR2, &vec);
}

void bloodot_emit_push_vec3(uint64_t emit_ptr, float x, float y, float z) {
    BloodotVec3 vec = { x, y, z };
    emit_push_typed(emit_ptr, GDEXTENSION_VARIANT_TYPE_VECTOR3, &vec);
}

void bloodot_emit_push_color(uint64_t emit_ptr, float r, float g, float b, float a) {
    BloodotColor c = { r, g, b, a };
    emit_push_typed(emit_ptr, GDEXTENSION_VARIANT_TYPE_COLOR, &c);
}

void bloodot_emit_push_string(uint64_t emit_ptr, const uint8_t *s, size_t s_len) {
    GdString gs = gd_str_from_bytes(s, s_len);
    emit_push_typed(emit_ptr, GDEXTENSION_VARIANT_TYPE_STRING, &gs);
    gd_str_destroy(&gs);
}

static bool emit_now(BloodotEmitContext *e) {
    /* The emitter may have been freed by an earlier handler in the same flush. */
    GDExtensionObjectPtr obj = g_api.object_get_instance_from_id(e->object_id);
    if (!obj) return false;

    GDExtensionConstVariantPtr ptrs[BLOODOT_MAX_ARGS + 1];
    for (uint32_t i = 0; i < e->count; i++) {
        ptrs[i] = &e->args[i];
    }
    if (g_observer) g_observer->emitted(obj, ptrs, e->count);

    GdVariant ret;
    g_api.variant_new_nil(&ret);
    GDExtensionCallError err;
    memset(&err, 0, sizeof(err));

    g_api.object_method_bind_call(
        g_api.mb_object_emit_signal,
        obj,
        ptrs,
        (GDExtensionInt)e->count,
        &ret,
        &err
    );

    g_api.variant_destroy(&ret);
    return err.error == GDEXTENSION_CALL_OK;
}

static void emit_free(BloodotEmitContext *e) {
    for (uint32_t i = 0; i < e->count; i++) {
        g_api.variant_destroy(&e->args[i]);
    }
    free(e);
}

void bloodot_emit_finish(uint64_t emit_ptr) {
    BloodotEmitContext *e = (BloodotEmitContext *)(uintptr_t)emit_ptr;
    if (!e) return;
    if (g_frame) {
        e->finished = true; /* sent by bloodot_enter once the state is committed */
        return;
    }
    emit_now(e);
    emit_free(e);
}

/* -------- Engine singleton helpers -------- */

uint8_t bloodot_engine_is_editor_hint(void) {
    if (!g_api.engine_singleton || !g_api.mb_engine_is_editor_hint) return 0;
    uint8_t ret = 0;
    g_api.object_method_bind_ptrcall(g_api.mb_engine_is_editor_hint, g_api.engine_singleton, NULL, &ret);
    return ret ? 1 : 0;
}

double bloodot_engine_get_fps(void) {
    if (!g_api.engine_singleton || !g_api.mb_engine_get_fps) return 0.0;
    double ret = 0.0;
    g_api.object_method_bind_ptrcall(g_api.mb_engine_get_fps, g_api.engine_singleton, NULL, &ret);
    return ret;
}

uint64_t bloodot_engine_get_process_frames(void) {
    if (!g_api.engine_singleton || !g_api.mb_engine_get_process_frames) return 0;
    int64_t ret = 0;
    g_api.object_method_bind_ptrcall(g_api.mb_engine_get_process_frames, g_api.engine_singleton, NULL, &ret);
    return ret > 0 ? (uint64_t)ret : 0;
}

/* -------- Node / Node2D / CanvasItem / Label helpers -------- */

uint64_t bloodot_node_get_name(uint64_t obj_ptr, uint8_t *buf, size_t buf_len) {
    if (!obj_ptr || !g_api.mb_node_get_name || !g_api.ctor_string_from_string_name) return 0;
    GdStringName sn = {0};
    g_api.object_method_bind_ptrcall(g_api.mb_node_get_name, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, NULL, &sn);
    GdString gs = {0};
    GDExtensionConstTypePtr args[1] = { &sn };
    g_api.ctor_string_from_string_name(&gs, args);
    uint64_t n = gd_str_copy_utf8(&gs, buf, buf_len);
    gd_str_destroy(&gs);
    gd_sn_destroy(&sn);
    return n;
}

void bloodot_node_set_name(uint64_t obj_ptr, const uint8_t *name, size_t name_len) {
    if (!obj_ptr || !g_api.mb_node_set_name) return;
    GdStringName sn = gd_sn_from_bytes(name, name_len);
    GDExtensionConstTypePtr args[1] = { &sn };
    g_api.object_method_bind_ptrcall(g_api.mb_node_set_name, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, args, NULL);
    gd_sn_destroy(&sn);
}

uint64_t bloodot_node_get_node_or_null(uint64_t obj_ptr, const uint8_t *path, size_t path_len) {
    if (!obj_ptr || !g_api.mb_node_get_node_or_null) return 0;
    GdNodePath np = gd_np_from_bytes(path, path_len);
    GDExtensionConstTypePtr args[1] = { &np };
    GDExtensionObjectPtr out = NULL;
    g_api.object_method_bind_ptrcall(g_api.mb_node_get_node_or_null, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, args, &out);
    gd_np_destroy(&np);
    return (uint64_t)(uintptr_t)out;
}

void bloodot_node_queue_free(uint64_t obj_ptr) {
    if (!obj_ptr || !g_api.mb_node_queue_free) return;
    g_api.object_method_bind_ptrcall(g_api.mb_node_queue_free, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, NULL, NULL);
}

void bloodot_node2d_get_position(uint64_t obj_ptr, BloodotVec2 *out) {
    if (!out) return;
    out->x = 0.0f; out->y = 0.0f;
    if (!obj_ptr || !g_api.mb_node2d_get_position) return;
    g_api.object_method_bind_ptrcall(g_api.mb_node2d_get_position, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, NULL, out);
}

void bloodot_node2d_set_position(uint64_t obj_ptr, float x, float y) {
    if (!obj_ptr || !g_api.mb_node2d_set_position) return;
    BloodotVec2 v = { x, y };
    GDExtensionConstTypePtr args[1] = { &v };
    g_api.object_method_bind_ptrcall(g_api.mb_node2d_set_position, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, args, NULL);
}

double bloodot_node2d_get_rotation(uint64_t obj_ptr) {
    if (!obj_ptr || !g_api.mb_node2d_get_rotation) return 0.0;
    double ret = 0.0;
    g_api.object_method_bind_ptrcall(g_api.mb_node2d_get_rotation, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, NULL, &ret);
    return ret;
}

void bloodot_node2d_set_rotation(uint64_t obj_ptr, double radians) {
    if (!obj_ptr || !g_api.mb_node2d_set_rotation) return;
    GDExtensionConstTypePtr args[1] = { &radians };
    g_api.object_method_bind_ptrcall(g_api.mb_node2d_set_rotation, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, args, NULL);
}

void bloodot_node2d_get_scale(uint64_t obj_ptr, BloodotVec2 *out) {
    if (!out) return;
    out->x = 1.0f; out->y = 1.0f;
    if (!obj_ptr || !g_api.mb_node2d_get_scale) return;
    g_api.object_method_bind_ptrcall(g_api.mb_node2d_get_scale, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, NULL, out);
}

void bloodot_node2d_set_scale(uint64_t obj_ptr, float x, float y) {
    if (!obj_ptr || !g_api.mb_node2d_set_scale) return;
    BloodotVec2 v = { x, y };
    GDExtensionConstTypePtr args[1] = { &v };
    g_api.object_method_bind_ptrcall(g_api.mb_node2d_set_scale, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, args, NULL);
}

void bloodot_canvas_item_get_modulate(uint64_t obj_ptr, BloodotColor *out) {
    if (!out) return;
    out->r = 1.0f; out->g = 1.0f; out->b = 1.0f; out->a = 1.0f;
    if (!obj_ptr || !g_api.mb_canvas_item_get_modulate) return;
    g_api.object_method_bind_ptrcall(g_api.mb_canvas_item_get_modulate, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, NULL, out);
}

void bloodot_canvas_item_set_modulate(uint64_t obj_ptr, float r, float g, float b, float a) {
    if (!obj_ptr || !g_api.mb_canvas_item_set_modulate) return;
    BloodotColor c = { r, g, b, a };
    GDExtensionConstTypePtr args[1] = { &c };
    g_api.object_method_bind_ptrcall(g_api.mb_canvas_item_set_modulate, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, args, NULL);
}

void bloodot_label_set_text(uint64_t obj_ptr, const uint8_t *text, size_t text_len) {
    if (!obj_ptr || !g_api.mb_label_set_text) return;
    GdString gs = gd_str_from_bytes(text, text_len);
    GDExtensionConstTypePtr args[1] = { &gs };
    g_api.object_method_bind_ptrcall(g_api.mb_label_set_text, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, args, NULL);
    gd_str_destroy(&gs);
}

uint64_t bloodot_label_get_text(uint64_t obj_ptr, uint8_t *buf, size_t buf_len) {
    if (!obj_ptr || !g_api.mb_label_get_text) return 0;
    GdString gs = {0};
    g_api.object_method_bind_ptrcall(g_api.mb_label_get_text, (GDExtensionObjectPtr)(uintptr_t)obj_ptr, NULL, &gs);
    uint64_t n = gd_str_copy_utf8(&gs, buf, buf_len);
    gd_str_destroy(&gs);
    return n;
}
