#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "bloodot_c.h"
#include "bloodot_value.h"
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
    BLOODOT_MAX_METHODS = 16384,
    BLOODOT_DISPATCH_OK = 1,
    BLOODOT_FLAG_POISONED = 1u,
    BLOODOT_NOTIFICATION_POSTINITIALIZE = 0,
    BLOODOT_TYPE_ANY = -1, /* a parameter or result that is a Variant */
    BLOODOT_USAGE_DEFAULT = 6,
    BLOODOT_USAGE_NIL_IS_VARIANT = 1 << 17
};

#define BLOODOT_SYSTEM_CLASS UINT32_MAX
#define BLOODOT_SLOT_SIGNAL UINT32_MAX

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
    BLOODOT_SLOT_STATE_SET = 9,
    BLOODOT_SLOT_INPUT = 10,
    BLOODOT_SLOT_UNHANDLED_INPUT = 11,
    BLOODOT_SLOT_DRAW = 12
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
    GDExtensionInterfaceVariantGetObjectInstanceId variant_get_object_id;
    GDExtensionInterfaceArrayOperatorIndexConst array_at;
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
    GDExtensionInterfaceObjectGetInstanceBinding object_get_instance_binding;
    GDExtensionInterfaceRefGetObject ref_get_object;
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
    GDExtensionPtrConstructor ctor_string_from_string_name;

    GDExtensionVariantFromTypeConstructorFunc to_variant[GDEXTENSION_VARIANT_TYPE_VARIANT_MAX];
    GDExtensionTypeFromVariantConstructorFunc from_variant[GDEXTENSION_VARIANT_TYPE_VARIANT_MAX];

    GDExtensionPtrUtilityFunction fn_print;

    /* Cached engine method binds */
    GDExtensionMethodBindPtr mb_object_notification;
    GDExtensionMethodBindPtr mb_object_emit_signal;
    GDExtensionMethodBindPtr mb_object_is_class;

    bool editor_hint;
    bool initialized;
} BloodotApi;

typedef struct {
    char name[128];
    char parent[128];
    uint32_t hooks; /* bit N set: the class handles lifecycle slot N */
    bool registered;
} BloodotClassDesc;

/* A parameter or a result. For an object `class_name` is its class; for an Array, its elements'. */
typedef struct {
    int32_t type;
    bool optional;
    char class_name[64];
} BloodotParam;

typedef struct {
    uint32_t class_id;
    uint32_t slot;
    uint32_t arg_count;
    BloodotParam returns;
    BloodotParam args[BLOODOT_MAX_ARGS];
    char name[64];
} BloodotMethodDesc;

/* Per-node header. The state itself lives in Blood, behind a std.hot handle. */
typedef struct BloodotInstance {
    GDExtensionObjectPtr godot_obj;
    uint64_t state_box;
    uint32_t class_id;
    uint32_t flags;
    struct BloodotFrame *running; /* this node's own call in progress */
    struct BloodotFrame *borrower; /* the call of another node that has this state checked out */
    struct BloodotInstance *prev; /* every live instance is on the g_instances list */
    struct BloodotInstance *next;
} BloodotInstance;

typedef struct {
    const GDExtensionConstVariantPtr *args;
    uint32_t arg_count;
    GDExtensionVariantPtr ret;
    bool has_ret;
    GDExtensionObjectPtr event; /* only for the two input slots */
    const BloodotMethodDesc *method; /* only for method and property slots */
} BloodotCallContext;

/* A signal to send, or a call to a node that was busy: `slot` says which. */
typedef struct BloodotPending {
    struct BloodotPending *next;
    GDObjectInstanceID object_id;
    uint32_t slot;
    const BloodotMethodDesc *method; /* of a method or property slot */
    GdVariant args[BLOODOT_MAX_ARGS + 1]; /* a signal's first is its name */
    uint32_t count;
} BloodotPending;

/* One Blood call in progress. What must wait until its state is committed queues here. */
typedef struct BloodotFrame {
    struct BloodotFrame *prev;
    BloodotInstance *inst; /* cleared if the node is freed during the call */
    BloodotPending *head;
    BloodotPending *tail;
    GdVariant *kept; /* see bloodot_keep */
    uint32_t kept_count, kept_cap;
} BloodotFrame;

static BloodotApi g_api;
static BloodotClassDesc *g_classes = NULL;
static uint32_t g_class_count = 0;
static uint32_t g_class_cap = 0;
/* Not grown, because calls in progress point into it. Untouched pages cost nothing. */
static BloodotMethodDesc g_methods[BLOODOT_MAX_METHODS];
static uint32_t g_method_count = 0;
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

static void pending_run(BloodotPending *p);
static void pending_free(BloodotPending *p);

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
    g_api.mb_object_is_class = gd_get_mb("Object", "is_class", 2619796661LL);

    GDExtensionMethodBindPtr in_editor = gd_get_mb("Engine", "is_editor_hint", 36873697LL);
    if (g_api.global_get_singleton && in_editor) {
        GdStringName name = gd_sn_from_cstr("Engine");
        GDExtensionObjectPtr engine = g_api.global_get_singleton(&name);
        gd_sn_destroy(&name);
        GDExtensionBool yes = 0;
        if (engine) g_api.object_method_bind_ptrcall(in_editor, engine, NULL, &yes);
        g_api.editor_hint = yes != 0;
    }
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
        case BLOODOT_SLOT_INPUT: return "input";
        case BLOODOT_SLOT_UNHANDLED_INPUT: return "unhandled_input";
        case BLOODOT_SLOT_DRAW: return "draw";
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

/* A trap loses every state its call had borrowed from other nodes, so they stop as well. */
static void disable_borrowed(const BloodotFrame *frame) {
    for (BloodotInstance *i = g_instances; i; i = i->next) {
        if (i->borrower != frame) continue;
        i->borrower = NULL;
        i->flags |= BLOODOT_FLAG_POISONED;
        char text[256];
        snprintf(text, sizeof(text), "bloodot: the call that trapped was changing a %s, which is disabled too",
            g_classes[i->class_id].name);
        if (g_api.print_error) g_api.print_error(text, g_classes[i->class_id].name, "bloodot", 0, 0);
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

    BloodotFrame frame = { .prev = g_frame, .inst = inst };
    g_frame = &frame;
    bool outermost = inst && !inst->running;
    if (outermost) inst->running = &frame;
    uint32_t status = bloodot_dispatch(
        class_id, slot, (uint64_t)(uintptr_t)inst, (uint64_t)(uintptr_t)ctx, delta);
    inst = frame.inst; /* NULL if the call freed its own node */
    if (outermost && inst) inst->running = NULL;
    g_frame = frame.prev;

    bool ok = status == BLOODOT_DISPATCH_OK;
    if (!ok) {
        bool json = slot >= BLOODOT_SLOT_STATE_GET && slot <= BLOODOT_SLOT_STATE_SET;
        if (inst && !json) inst->flags |= BLOODOT_FLAG_POISONED;
        bloodot_report_trap(inst ? inst->godot_obj : NULL, class_id, slot, inst && !json);
        disable_borrowed(&frame);
    }

    /* From here other code runs and may free this node, so `inst` is not touched again. */
    for (uint32_t i = 0; i < frame.kept_count; i++) g_api.variant_destroy(&frame.kept[i]);
    free(frame.kept);
    BloodotPending *p = frame.head;
    while (p) {
        BloodotPending *next = p->next;
        if (ok) pending_run(p);
        pending_free(p);
        p = next;
    }
    return ok;
}

void bloodot_keep(void *object) {
    BloodotFrame *f = g_frame;
    if (!f || !object) return;
    if (!bloodot_reserve((void **)&f->kept, &f->kept_cap, f->kept_count + 1, sizeof(GdVariant))) return;
    /* A Variant of a RefCounted object holds a reference to it. */
    g_api.to_variant[GDEXTENSION_VARIANT_TYPE_OBJECT](&f->kept[f->kept_count++], &object);
}

/* -------- Calls and signals that wait -------- */

static void pending_push(BloodotFrame *frame, BloodotPending *p) {
    if (frame->tail) frame->tail->next = p; else frame->head = p;
    frame->tail = p;
}

/*
 * Holds a call to a node whose state is in use until that use ends. A call that returns a value
 * cannot wait, and is refused by the glue instead.
 */
static bool bloodot_defer(BloodotInstance *inst, uint32_t slot, const BloodotCallContext *ctx) {
    BloodotFrame *frame = inst->running ? inst->running : inst->borrower;
    if (!frame || (inst->flags & BLOODOT_FLAG_POISONED)) return false;
    BloodotPending *p = (BloodotPending *)calloc(1, sizeof(BloodotPending));
    if (!p) return false;
    p->object_id = g_api.object_get_instance_id(inst->godot_obj);
    p->slot = slot;
    p->method = ctx ? ctx->method : NULL;
    p->count = ctx ? ctx->arg_count : 0;
    for (uint32_t i = 0; i < p->count; i++) g_api.variant_new_copy(&p->args[i], ctx->args[i]);
    pending_push(frame, p);
    return true;
}

static BloodotInstance *bloodot_instance_of(GDObjectInstanceID object_id) {
    GDExtensionObjectPtr obj = g_api.object_get_instance_from_id(object_id);
    if (!obj || !g_api.object_get_instance_binding) return NULL;
    /* Without callbacks this only looks: an object that is not Blood's gives NULL. */
    BloodotInstance *inst = (BloodotInstance *)g_api.object_get_instance_binding(obj, g_api.library, NULL);
    return inst && inst->class_id < g_class_count ? inst : NULL;
}

/* Runs a slot, or queues it if the node is busy and nobody waits for a result. */
static void bloodot_enter_or_defer(BloodotInstance *inst, uint32_t slot, BloodotCallContext *ctx, double delta) {
    bool can_wait = ctx ? ctx->method && ctx->method->returns.type == GDEXTENSION_VARIANT_TYPE_NIL
                        : slot == BLOODOT_SLOT_ENTER_TREE || slot == BLOODOT_SLOT_READY || slot == BLOODOT_SLOT_EXIT_TREE;
    if (can_wait && bloodot_defer(inst, slot, ctx)) return;
    bloodot_enter(inst, inst->class_id, slot, ctx, delta);
}

/* The object may have been freed by an earlier entry of the same queue. */
static void pending_run(BloodotPending *p) {
    GDExtensionConstVariantPtr ptrs[BLOODOT_MAX_ARGS + 1];
    for (uint32_t i = 0; i < p->count; i++) ptrs[i] = &p->args[i];
    if (p->slot != BLOODOT_SLOT_SIGNAL) {
        BloodotInstance *inst = bloodot_instance_of(p->object_id);
        BloodotCallContext ctx = { .args = ptrs, .arg_count = p->count, .method = p->method };
        if (inst) bloodot_enter_or_defer(inst, p->slot, p->method ? &ctx : NULL, 0.0);
        return;
    }
    GDExtensionObjectPtr obj = g_api.object_get_instance_from_id(p->object_id);
    if (!obj) return;
    if (g_observer) g_observer->emitted(obj, ptrs, p->count);
    GdVariant ret;
    GDExtensionCallError err = {0};
    g_api.variant_new_nil(&ret);
    g_api.object_method_bind_call(g_api.mb_object_emit_signal, obj, ptrs, (GDExtensionInt)p->count, &ret, &err);
    g_api.variant_destroy(&ret);
}

static void pending_free(BloodotPending *p) {
    for (uint32_t i = 0; i < p->count; i++) g_api.variant_destroy(&p->args[i]);
    free(p);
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
    for (BloodotFrame *f = g_frame; f; f = f->prev) {
        if (f->inst == inst) f->inst = NULL;
    }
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
        { BLOODOT_SLOT_INPUT, "_input" },
        { BLOODOT_SLOT_UNHANDLED_INPUT, "_unhandled_input" },
        { BLOODOT_SLOT_DRAW, "_draw" },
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
    if (slot == BLOODOT_SLOT_INPUT || slot == BLOODOT_SLOT_UNHANDLED_INPUT) {
        if (g_api.editor_hint || !p_args || !p_args[0] || !g_api.ref_get_object) return;
        /* Godot holds a reference to the event until this call returns. */
        BloodotCallContext ctx = { .event = g_api.ref_get_object((GDExtensionConstRefPtr)p_args[0]) };
        if (ctx.event) bloodot_enter(inst, inst->class_id, slot, &ctx, 0.0);
        return;
    }
    bloodot_enter_or_defer(inst, slot, NULL, delta);
}

/* -------- Method call & ptrcall trampolines -------- */

static bool bloodot_is_class(GDExtensionConstVariantPtr v, const char *class_name) {
    if (g_api.variant_get_type(v) != GDEXTENSION_VARIANT_TYPE_OBJECT) return false;
    GDObjectInstanceID id = g_api.variant_get_object_id(v);
    GDExtensionObjectPtr obj = id ? g_api.object_get_instance_from_id(id) : NULL;
    if (!obj) return false;
    GdStringName name = gd_sn_from_cstr(class_name);
    GDExtensionConstTypePtr args[1] = { &name };
    uint8_t yes = 0;
    g_api.object_method_bind_ptrcall(g_api.mb_object_is_class, obj, args, &yes);
    gd_sn_destroy(&name);
    return yes != 0;
}

/*
 * Whether `v` may be passed for `want`. Blood reads objects as handles of the class named here
 * without asking again, so a wrong yes would corrupt memory.
 */
static bool bloodot_arg_compatible(const BloodotParam *want, GDExtensionConstVariantPtr v) {
    int32_t got = (int32_t)g_api.variant_get_type(v);
    if (want->type == BLOODOT_TYPE_ANY) return true;
    if (got == GDEXTENSION_VARIANT_TYPE_NIL
        || (got == GDEXTENSION_VARIANT_TYPE_OBJECT && !g_api.variant_get_object_id(v))) return want->optional;
    bool number = got == GDEXTENSION_VARIANT_TYPE_INT || got == GDEXTENSION_VARIANT_TYPE_FLOAT;
    switch (want->type) {
        case GDEXTENSION_VARIANT_TYPE_FLOAT: return number;
        case GDEXTENSION_VARIANT_TYPE_INT: return number || got == GDEXTENSION_VARIANT_TYPE_BOOL;
        case GDEXTENSION_VARIANT_TYPE_BOOL: return got == GDEXTENSION_VARIANT_TYPE_BOOL || got == GDEXTENSION_VARIANT_TYPE_INT;
        case GDEXTENSION_VARIANT_TYPE_STRING:
            return got == GDEXTENSION_VARIANT_TYPE_STRING || got == GDEXTENSION_VARIANT_TYPE_STRING_NAME
                || got == GDEXTENSION_VARIANT_TYPE_NODE_PATH;
        case GDEXTENSION_VARIANT_TYPE_OBJECT: return bloodot_is_class(v, want->class_name);
        case GDEXTENSION_VARIANT_TYPE_ARRAY: {
            if (!want->class_name[0]) return got >= GDEXTENSION_VARIANT_TYPE_ARRAY;
            if (got != GDEXTENSION_VARIANT_TYPE_ARRAY) return false;
            uint64_t array = 0;
            g_api.from_variant[GDEXTENSION_VARIANT_TYPE_ARRAY](&array, (GDExtensionVariantPtr)v);
            int64_t n = bloodot_value_size(GDEXTENSION_VARIANT_TYPE_ARRAY, &array);
            bool ok = true;
            for (int64_t i = 0; ok && i < n; i++) ok = bloodot_is_class(g_api.array_at(&array, i), want->class_name);
            bloodot_value_free(GDEXTENSION_VARIANT_TYPE_ARRAY, &array);
            return ok;
        }
        default: return got == want->type;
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
        if (!bloodot_arg_compatible(&m->args[i], p_args[i])) {
            if (r_error) {
                r_error->error = GDEXTENSION_CALL_ERROR_INVALID_ARGUMENT;
                r_error->argument = (int32_t)i;
                r_error->expected = m->args[i].type;
            }
            return;
        }
    }

    BloodotCallContext ctx = {
        .args = p_args, .arg_count = m->arg_count, .ret = r_return, .has_ret = r_return != NULL, .method = m,
    };
    bloodot_enter_or_defer((BloodotInstance *)p_instance, m->slot, &ctx, 0.0);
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
    bool fits = true;
    for (uint32_t i = 0; i < m->arg_count; i++) {
        int32_t type = m->args[i].type;
        bool as_variant = type == BLOODOT_TYPE_ANY || (m->args[i].optional && type != GDEXTENSION_VARIANT_TYPE_OBJECT);
        if (as_variant) g_api.variant_new_copy(&vargs[i], (GDExtensionConstVariantPtr)p_args[i]);
        else g_api.to_variant[type](&vargs[i], (void *)p_args[i]);
        vptrs[i] = &vargs[i];
        if (!bloodot_arg_compatible(&m->args[i], vptrs[i])) fits = false;
    }

    GdVariant vret;
    g_api.variant_new_nil(&vret);
    BloodotCallContext ctx = {
        .args = vptrs, .arg_count = m->arg_count, .ret = &vret, .has_ret = r_ret != NULL, .method = m,
    };
    if (fits) {
        bloodot_enter_or_defer((BloodotInstance *)p_instance, m->slot, &ctx, 0.0);
    } else {
        char text[256];
        snprintf(text, sizeof(text), "bloodot: %s.%s was called with an argument of the wrong class, or null",
            g_classes[m->class_id].name, m->name);
        g_api.print_error(text, m->name, "bloodot", 0, 0);
    }

    /* Godot gives a valid value to assign to, not raw memory. */
    int32_t type = m->returns.type;
    if (r_ret && (type == BLOODOT_TYPE_ANY || (m->returns.optional && type != GDEXTENSION_VARIANT_TYPE_OBJECT))) {
        g_api.variant_destroy(r_ret);
        g_api.variant_new_copy(r_ret, &vret);
    } else if (r_ret && type > 0 && (int32_t)g_api.variant_get_type(&vret) == type) {
        bloodot_value_free(type, r_ret);
        g_api.from_variant[type](r_ret, &vret);
    }

    g_api.variant_destroy(&vret);
    for (uint32_t i = 0; i < m->arg_count; i++) g_api.variant_destroy(&vargs[i]);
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
    LOAD_PROC(variant_get_object_id, GDExtensionInterfaceVariantGetObjectInstanceId, "variant_get_object_instance_id");
    LOAD_PROC(array_at, GDExtensionInterfaceArrayOperatorIndexConst, "array_operator_index_const");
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
    LOAD_PROC(object_get_instance_binding, GDExtensionInterfaceObjectGetInstanceBinding, "object_get_instance_binding");
    LOAD_PROC(ref_get_object, GDExtensionInterfaceRefGetObject, "ref_get_object");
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
    }
    if (g_api.variant_get_ptr_constructor) {
        g_api.ctor_string_from_string_name = g_api.variant_get_ptr_constructor(GDEXTENSION_VARIANT_TYPE_STRING, 2);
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

#ifdef _WIN32
    /*
     * Blood's runtime leaves a thread-exit callback registered for the life of the process, so its
     * DLL must stay loaded. Godot unloads extensions as it quits, and would then crash.
     */
    static const char here = 0;
    HMODULE self;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)&here, &self);
#endif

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

/* `class_name` is a class, `?` for a value that may be null, or both, as in `Node2D?`. */
static BloodotParam read_param(int32_t type, const uint8_t *classes, size_t classes_len, uint32_t index) {
    BloodotParam p = { .type = type };
    split_csv_name(classes, classes_len, index, p.class_name, sizeof(p.class_name));
    size_t n = strlen(p.class_name);
    if (n && p.class_name[n - 1] == '?') {
        p.optional = true;
        p.class_name[n - 1] = '\0';
    }
    return p;
}

/* What Godot is told about a parameter, result or property. Frees nothing: see info_free. */
typedef struct {
    GDExtensionPropertyInfo info;
    GdStringName name, class_name;
    GdString hint;
} BloodotInfo;

static void info_init(BloodotInfo *out, const BloodotParam *p, const char *name) {
    memset(out, 0, sizeof(*out));
    bool object = p->type == GDEXTENSION_VARIANT_TYPE_OBJECT;
    /* Godot has no "int or null", so such a value is declared as any Variant. */
    bool any = p->type == BLOODOT_TYPE_ANY || (p->optional && !object);
    out->name = gd_sn_from_cstr(name);
    out->class_name = gd_sn_from_cstr(object ? p->class_name : "");
    out->hint = gd_str_from_cstr("");
    out->info.type = any ? GDEXTENSION_VARIANT_TYPE_NIL : (GDExtensionVariantType)p->type;
    out->info.name = &out->name;
    out->info.class_name = &out->class_name;
    out->info.hint_string = &out->hint;
    out->info.usage = BLOODOT_USAGE_DEFAULT | (any ? BLOODOT_USAGE_NIL_IS_VARIANT : 0);
}

static void info_free(BloodotInfo *i) {
    gd_str_destroy(&i->hint);
    gd_sn_destroy(&i->class_name);
    gd_sn_destroy(&i->name);
}

uint8_t bloodot_bind_method(
    uint32_t class_id,
    uint32_t slot,
    const uint8_t *method_name, size_t method_name_len,
    const int32_t *types, size_t types_len,
    const uint8_t *classes_csv, size_t classes_csv_len,
    const uint8_t *names_csv, size_t names_csv_len
) {
    if (!g_api.register_method || class_id >= g_class_count) return 0;
    if (types_len < 1 || types_len > BLOODOT_MAX_ARGS + 1 || g_method_count >= BLOODOT_MAX_METHODS) return 0;

    uint32_t mid = g_method_count++;
    BloodotMethodDesc *m = &g_methods[mid];
    memset(m, 0, sizeof(*m));
    m->class_id = class_id;
    m->slot = slot;
    m->arg_count = (uint32_t)types_len - 1;
    copy_cstr_trunc(m->name, sizeof(m->name), method_name, method_name_len);
    m->returns = read_param(types[0], classes_csv, classes_csv_len, 0);

    BloodotInfo returns, args[BLOODOT_MAX_ARGS];
    GDExtensionPropertyInfo arg_infos[BLOODOT_MAX_ARGS];
    GDExtensionClassMethodArgumentMetadata arg_metas[BLOODOT_MAX_ARGS] = {0};
    info_init(&returns, &m->returns, "");
    for (uint32_t i = 0; i < m->arg_count; i++) {
        char name[64];
        split_csv_name(names_csv, names_csv_len, i + 1, name, sizeof(name));
        m->args[i] = read_param(types[i + 1], classes_csv, classes_csv_len, i + 1);
        info_init(&args[i], &m->args[i], name);
        arg_infos[i] = args[i].info;
    }

    GdStringName class_sn = gd_sn_from_cstr(g_classes[class_id].name);
    GdStringName method_sn = gd_sn_from_cstr(m->name);
    bool has_return = m->returns.type != GDEXTENSION_VARIANT_TYPE_NIL;
    GDExtensionClassMethodInfo info;
    memset(&info, 0, sizeof(info));
    info.name = &method_sn;
    info.method_userdata = (void *)(uintptr_t)mid;
    info.call_func = bloodot_method_call;
    info.ptrcall_func = bloodot_method_ptrcall;
    info.method_flags = GDEXTENSION_METHOD_FLAGS_DEFAULT;
    info.has_return_value = has_return;
    info.return_value_info = has_return ? &returns.info : NULL;
    info.argument_count = m->arg_count;
    info.arguments_info = m->arg_count ? arg_infos : NULL;
    info.arguments_metadata = m->arg_count ? arg_metas : NULL;
    g_api.register_method(g_api.library, &class_sn, &info);

    for (uint32_t i = 0; i < m->arg_count; i++) info_free(&args[i]);
    info_free(&returns);
    gd_sn_destroy(&method_sn);
    gd_sn_destroy(&class_sn);
    return 1;
}

uint8_t bloodot_register_property(
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *prop_name, size_t prop_name_len,
    int32_t prop_type,
    const uint8_t *prop_class, size_t prop_class_len,
    uint32_t hint,
    const uint8_t *hint_string, size_t hint_string_len,
    const uint8_t *getter_name, size_t getter_name_len,
    const uint8_t *setter_name, size_t setter_name_len
) {
    if (!g_api.register_property) return 0;

    char name[128];
    copy_cstr_trunc(name, sizeof(name), prop_name, prop_name_len);
    BloodotParam p = read_param(prop_type, prop_class, prop_class_len, 0);
    BloodotInfo prop;
    info_init(&prop, &p, name);
    gd_str_destroy(&prop.hint);
    prop.hint = gd_str_from_bytes(hint_string, hint_string_len);
    prop.info.hint = hint;

    GdStringName class_sn = gd_sn_from_bytes(class_name, class_name_len);
    GdStringName getter_sn = gd_sn_from_bytes(getter_name, getter_name_len);
    GdStringName setter_sn = gd_sn_from_bytes(setter_name, setter_name_len);
    g_api.register_property(g_api.library, &class_sn, &prop.info, &setter_sn, &getter_sn);
    gd_sn_destroy(&setter_sn);
    gd_sn_destroy(&getter_sn);
    gd_sn_destroy(&class_sn);
    info_free(&prop);
    return 1;
}

uint8_t bloodot_register_signal(
    const uint8_t *class_name, size_t class_name_len,
    const uint8_t *signal_name, size_t signal_name_len,
    const int32_t *types, size_t types_len,
    const uint8_t *classes_csv, size_t classes_csv_len,
    const uint8_t *names_csv, size_t names_csv_len
) {
    if (!g_api.register_signal || types_len > BLOODOT_MAX_ARGS) return 0;

    BloodotInfo args[BLOODOT_MAX_ARGS];
    GDExtensionPropertyInfo arg_infos[BLOODOT_MAX_ARGS];
    for (uint32_t i = 0; i < types_len; i++) {
        char name[64];
        split_csv_name(names_csv, names_csv_len, i, name, sizeof(name));
        BloodotParam p = read_param(types[i], classes_csv, classes_csv_len, i);
        info_init(&args[i], &p, name);
        arg_infos[i] = args[i].info;
    }
    GdStringName class_sn = gd_sn_from_bytes(class_name, class_name_len);
    GdStringName signal_sn = gd_sn_from_bytes(signal_name, signal_name_len);
    g_api.register_signal(g_api.library, &class_sn, &signal_sn, types_len ? arg_infos : NULL, (GDExtensionInt)types_len);
    gd_sn_destroy(&signal_sn);
    gd_sn_destroy(&class_sn);
    for (uint32_t i = 0; i < types_len; i++) info_free(&args[i]);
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

uint64_t bloodot_borrow(uint64_t object_id, const uint8_t *class_name, size_t class_name_len) {
    BloodotInstance *inst = g_frame ? bloodot_instance_of((GDObjectInstanceID)object_id) : NULL;
    if (!inst) return 0;
    const char *name = g_classes[inst->class_id].name;
    if (strlen(name) != class_name_len || memcmp(name, class_name, class_name_len) != 0) return 0;
    if (inst->borrower || (inst->flags & BLOODOT_FLAG_POISONED)) return 0;
    inst->borrower = g_frame;
    return inst->state_box;
}

void bloodot_give_back(uint64_t object_id) {
    BloodotInstance *inst = bloodot_instance_of((GDObjectInstanceID)object_id);
    if (inst && inst->borrower == g_frame) inst->borrower = NULL;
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
    BloodotCallContext ctx = { .args = args, .arg_count = arg ? 1u : 0u, .ret = ret, .has_ret = true };
    return bloodot_enter(inst, inst->class_id, slot, &ctx, 0.0) ? 1 : 0;
}

/* -------- Call context -------- */

uint64_t bloodot_event_object(uint64_t ctx_ptr) {
    BloodotCallContext *ctx = (BloodotCallContext *)(uintptr_t)ctx_ptr;
    return ctx ? (uint64_t)(uintptr_t)ctx->event : 0;
}

uint64_t bloodot_args(uint64_t ctx_ptr) {
    BloodotCallContext *ctx = (BloodotCallContext *)(uintptr_t)ctx_ptr;
    uint32_t n = ctx ? ctx->arg_count : 0;
    if (n == 0) return 0;
    BloodotBytes *out = bloodot_out();
    bloodot_value_put_text(out, NULL, 0);
    memcpy(out->data, &n, 4);
    for (uint32_t i = 0; i < n; i++) {
        /* bloodot_arg_compatible has checked the objects, so Blood may take them as this class. */
        const char *cls = ctx->method ? ctx->method->args[i].class_name : "";
        bloodot_value_put_text(out, cls, strlen(cls));
        bloodot_value_write(out, BLOODOT_VALUE_ANY, ctx->args[i]);
    }
    return out->len;
}

uint8_t bloodot_ret(uint64_t ctx_ptr, const uint8_t *value, size_t value_len) {
    BloodotCallContext *ctx = (BloodotCallContext *)(uintptr_t)ctx_ptr;
    if (!ctx || !ctx->has_ret || !ctx->ret) return 1;
    BloodotReader in = { value, value + value_len };
    BloodotSlot v;
    if (!bloodot_value_read(&in, BLOODOT_VALUE_ANY, &v)) return 0;
    g_api.variant_destroy(ctx->ret);
    g_api.variant_new_copy(ctx->ret, &v);
    g_api.variant_destroy(&v);
    return 1;
}

/* -------- Signal emission -------- */

uint8_t bloodot_emit(
    uint64_t obj_ptr, const uint8_t *signal_name, size_t signal_name_len, const uint8_t *args, size_t args_len
) {
    if (!obj_ptr || !g_api.mb_object_emit_signal) return 0;
    BloodotPending *p = (BloodotPending *)calloc(1, sizeof(BloodotPending));
    if (!p) return 0;
    p->object_id = g_api.object_get_instance_id((GDExtensionConstObjectPtr)(uintptr_t)obj_ptr);
    p->slot = BLOODOT_SLOT_SIGNAL;
    GdStringName name = gd_sn_from_bytes(signal_name, signal_name_len);
    g_api.to_variant[GDEXTENSION_VARIANT_TYPE_STRING_NAME](&p->args[p->count++], &name);
    gd_sn_destroy(&name);

    BloodotReader in = { args, args + args_len };
    uint32_t n = bloodot_value_count(&in);
    bool ok = n <= BLOODOT_MAX_ARGS;
    for (uint32_t i = 0; ok && i < n; i++) {
        BloodotSlot v;
        ok = bloodot_value_read(&in, BLOODOT_VALUE_ANY, &v);
        if (ok) memcpy(&p->args[p->count++], &v, sizeof(GdVariant));
    }
    if (ok && g_frame) {
        pending_push(g_frame, p); /* sent by bloodot_enter once the state is committed */
        return 1;
    }
    if (ok) pending_run(p);
    pending_free(p);
    return ok ? 1 : 0;
}
