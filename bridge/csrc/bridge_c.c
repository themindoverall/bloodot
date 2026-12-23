/*
 * What the dev bridge needs from C: untyped Godot calls, the event log, and Godot's main-loop
 * callbacks. The server itself is Blood (../src). This file is linked only into glue generated
 * with `bloodot gen --bridge`.
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <poll.h>
#include <pthread.h>
#include <sys/stat.h>
#endif
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../bloodot/csrc/bloodot_c.h"
#include "../../bloodot/csrc/gdextension_interface.h"

typedef struct { uint64_t opaque; } GdString;
typedef struct { uint64_t opaque; } GdStringName;
typedef struct { uint64_t opaque[3]; } GdVariant;

/* Slots of the bridge's own class id. Mirrored in ../src/server.blood. */
enum { SLOT_START = 16, SLOT_FRAME = 17, SLOT_STOP = 18 };

enum { MAX_ARGS = 64, EVENT_ARGS = 8, EVENT_CAP = 4096, EVENT_TEXT_MAX = 8192 };

static struct {
    GDExtensionInterfaceStringNewWithUtf8CharsAndLen string_new;
    GDExtensionInterfaceStringToUtf8Chars string_to_utf8;
    GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen name_new;
    GDExtensionInterfaceVariantNewNil variant_nil;
    GDExtensionInterfaceVariantNewCopy variant_copy;
    GDExtensionInterfaceVariantDestroy variant_destroy;
    GDExtensionInterfaceVariantGetType variant_type;
    GDExtensionInterfaceVariantStringify variant_stringify;
    GDExtensionInterfaceVariantCall variant_call;
    GDExtensionInterfaceVariantConstruct variant_construct;
    GDExtensionInterfaceVariantGetIndexed variant_at;
    GDExtensionInterfaceGlobalGetSingleton singleton;
    GDExtensionInterfaceObjectSetInstance set_instance;
    GDExtensionInterfaceClassdbConstructObject3 construct_object;
    GDExtensionInterfaceClassdbRegisterExtensionClass6 register_class;
    GDExtensionInterfaceClassdbUnregisterExtensionClass unregister_class;
    GDExtensionInterfaceClassdbGetMethodBind method_bind;
    GDExtensionInterfaceObjectMethodBindPtrcall ptrcall;
    GDExtensionMethodBindPtr get_physics_frames;
    GDExtensionObjectPtr engine;
    GDExtensionPtrDestructor string_destroy;
    GDExtensionPtrDestructor name_destroy;
    GDExtensionPtrConstructor string_from_name;
    GDExtensionPtrUtilityFunction var_to_str;
    GDExtensionPtrUtilityFunction str_to_var;
    GDExtensionVariantFromTypeConstructorFunc from_type[GDEXTENSION_VARIANT_TYPE_VARIANT_MAX];
    GDExtensionTypeFromVariantConstructorFunc to_type[GDEXTENSION_VARIANT_TYPE_VARIANT_MAX];
} gd;

static uint32_t g_class_id;
static uint64_t g_server; /* std.hot handle of the Blood server */
static bool g_parks;      /* deterministic: the frame callback runs the server */
static bool g_stopping;

/* -------- Strings -------- */

static GdString string_of(const uint8_t *s, size_t len) {
    GdString out = {0};
    gd.string_new(&out, s ? (const char *)s : "", (GDExtensionInt)len);
    return out;
}

static GdStringName name_of(const uint8_t *s, size_t len) {
    GdStringName out = {0};
    gd.name_new(&out, s ? (const char *)s : "", (GDExtensionInt)len);
    return out;
}

static GdStringName name_of_c(const char *s) { return name_of((const uint8_t *)s, strlen(s)); }

/* A malloc'd copy of at most EVENT_TEXT_MAX bytes, cut between UTF-8 characters. */
static char *text_dup(const char *s, size_t len) {
    if (len > EVENT_TEXT_MAX) {
        len = EVENT_TEXT_MAX;
        while (len > 0 && ((unsigned char)s[len] & 0xC0) == 0x80) len--;
    }
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    if (len) memcpy(out, s, len);
    out[len] = '\0';
    return out;
}

static char *text_of_c(const char *s) { return text_dup(s ? s : "", s ? strlen(s) : 0); }

static char *text_of_string(const GdString *gs) {
    GDExtensionInt n = gd.string_to_utf8(gs, NULL, 0);
    char *full = (char *)malloc((size_t)(n > 0 ? n : 0) + 1);
    if (!full) return NULL;
    if (n > 0) gd.string_to_utf8(gs, full, n);
    char *out = text_dup(full, (size_t)(n > 0 ? n : 0));
    free(full);
    return out;
}

static char *text_of_variant(const GdVariant *v) {
    GdString gs = {0};
    gd.variant_stringify(v, &gs);
    char *out = text_of_string(&gs);
    gd.string_destroy(&gs);
    return out;
}

/* -------- Values: a table of variants, named by index + 1 and freed together -------- */

enum { CHUNK = 256 };
static GdVariant **g_chunks;
static uint32_t g_chunk_count;
static uint32_t g_value_count;

/* A new value's id, with *out pointing at uninitialized storage the caller must fill. */
static uint32_t value_push(GdVariant **out) {
    if (g_value_count == g_chunk_count * CHUNK) {
        GdVariant **grown = (GdVariant **)realloc(g_chunks, (g_chunk_count + 1) * sizeof(*g_chunks));
        if (!grown) abort();
        g_chunks = grown;
        g_chunks[g_chunk_count] = (GdVariant *)malloc(CHUNK * sizeof(GdVariant));
        if (!g_chunks[g_chunk_count]) abort();
        g_chunk_count++;
    }
    *out = &g_chunks[g_value_count / CHUNK][g_value_count % CHUNK];
    return ++g_value_count;
}

static GdVariant *value_at(uint32_t id) {
    static GdVariant nil; /* zeroed storage is Godot's nil */
    if (id == 0 || id > g_value_count) return &nil;
    return &g_chunks[(id - 1) / CHUNK][(id - 1) % CHUNK];
}

static uint32_t value_from(GDExtensionVariantType type, void *raw) {
    GdVariant *v;
    uint32_t id = value_push(&v);
    gd.from_type[type](v, raw);
    return id;
}

void bloodot_bridge_reset_values(void) {
    while (g_value_count > 0) {
        gd.variant_destroy(value_at(g_value_count));
        g_value_count--;
    }
}

uint32_t bloodot_bridge_new_nil(void) {
    GdVariant *v;
    uint32_t id = value_push(&v);
    gd.variant_nil(v);
    return id;
}
uint32_t bloodot_bridge_new_bool(uint8_t b) { return value_from(GDEXTENSION_VARIANT_TYPE_BOOL, &b); }
uint32_t bloodot_bridge_new_int(int64_t i) { return value_from(GDEXTENSION_VARIANT_TYPE_INT, &i); }
uint32_t bloodot_bridge_new_float(double f) { return value_from(GDEXTENSION_VARIANT_TYPE_FLOAT, &f); }
uint32_t bloodot_bridge_new_str(const uint8_t *s, size_t len) {
    GdString gs = string_of(s, len);
    uint32_t id = value_from(GDEXTENSION_VARIANT_TYPE_STRING, &gs);
    gd.string_destroy(&gs);
    return id;
}
uint32_t bloodot_bridge_new_object(uint64_t object) {
    GDExtensionObjectPtr o = (GDExtensionObjectPtr)(uintptr_t)object;
    return value_from(GDEXTENSION_VARIANT_TYPE_OBJECT, &o);
}

int32_t bloodot_bridge_type(uint32_t id) { return (int32_t)gd.variant_type(value_at(id)); }

uint8_t bloodot_bridge_get_bool(uint32_t id) {
    uint8_t out = 0;
    if (bloodot_bridge_type(id) == GDEXTENSION_VARIANT_TYPE_BOOL) gd.to_type[GDEXTENSION_VARIANT_TYPE_BOOL](&out, value_at(id));
    return out ? 1 : 0;
}
int64_t bloodot_bridge_get_int(uint32_t id) {
    int64_t out = 0;
    if (bloodot_bridge_type(id) == GDEXTENSION_VARIANT_TYPE_INT) gd.to_type[GDEXTENSION_VARIANT_TYPE_INT](&out, value_at(id));
    return out;
}
double bloodot_bridge_get_float(uint32_t id) {
    double out = 0.0;
    if (bloodot_bridge_type(id) == GDEXTENSION_VARIANT_TYPE_FLOAT) gd.to_type[GDEXTENSION_VARIANT_TYPE_FLOAT](&out, value_at(id));
    return out;
}
static uint64_t get_object(uint32_t id) {
    GDExtensionObjectPtr out = NULL;
    if (bloodot_bridge_type(id) == GDEXTENSION_VARIANT_TYPE_OBJECT) gd.to_type[GDEXTENSION_VARIANT_TYPE_OBJECT](&out, value_at(id));
    return (uint64_t)(uintptr_t)out;
}

/* The value as text, `str(value)`: how many bytes it has, having copied what fits. */
uint64_t bloodot_bridge_get_text(uint32_t id, uint8_t *buf, size_t cap) {
    GdString gs = {0};
    gd.variant_stringify(value_at(id), &gs);
    GDExtensionInt n = gd.string_to_utf8(&gs, NULL, 0);
    if (n > 0 && cap > 0) gd.string_to_utf8(&gs, (char *)buf, (GDExtensionInt)cap < n ? (GDExtensionInt)cap : n);
    gd.string_destroy(&gs);
    return n > 0 ? (uint64_t)n : 0;
}

static bool collect(const uint32_t *ids, size_t n, GDExtensionConstVariantPtr *out) {
    if (n > MAX_ARGS) return false;
    for (size_t i = 0; i < n; i++) out[i] = value_at(ids[i]);
    return true;
}

/* 0 when the call was refused; `error` then holds a GDExtensionCallErrorType and the argument. */
uint32_t bloodot_bridge_call(
    uint32_t self, const uint8_t *method, size_t method_len, const uint32_t *args, size_t arg_count, int32_t *error, int32_t *argument
) {
    GDExtensionConstVariantPtr ptrs[MAX_ARGS];
    *error = GDEXTENSION_CALL_ERROR_TOO_MANY_ARGUMENTS;
    *argument = 0;
    if (!collect(args, arg_count, ptrs)) return 0;
    GDExtensionCallError err = {0};
    GdVariant ret;
    GdStringName name = name_of(method, method_len);
    gd.variant_call(value_at(self), &name, ptrs, (GDExtensionInt)arg_count, &ret, &err);
    gd.name_destroy(&name);
    *error = (int32_t)err.error;
    *argument = err.argument;
    if (err.error != GDEXTENSION_CALL_OK) {
        gd.variant_destroy(&ret);
        return 0;
    }
    GdVariant *v;
    uint32_t id = value_push(&v);
    *v = ret;
    return id;
}

uint32_t bloodot_bridge_construct(int32_t type, const uint32_t *args, size_t arg_count) {
    GDExtensionConstVariantPtr ptrs[MAX_ARGS];
    if (type < 0 || type >= GDEXTENSION_VARIANT_TYPE_VARIANT_MAX || !collect(args, arg_count, ptrs)) return 0;
    GDExtensionCallError err = {0};
    GdVariant out;
    gd.variant_nil(&out);
    gd.variant_construct((GDExtensionVariantType)type, &out, ptrs, (int32_t)arg_count, &err);
    if (err.error != GDEXTENSION_CALL_OK) return 0;
    GdVariant *v;
    uint32_t id = value_push(&v);
    *v = out;
    return id;
}

uint32_t bloodot_bridge_at(uint32_t self, int64_t index) {
    GDExtensionBool valid = 0, oob = 0;
    GdVariant out;
    gd.variant_at(value_at(self), index, &out, &valid, &oob);
    GdVariant *v;
    uint32_t id = value_push(&v);
    *v = out;
    return valid && !oob ? id : 0;
}

uint32_t bloodot_bridge_to_source(uint32_t id) {
    GdString gs = {0};
    GDExtensionConstTypePtr args[1] = { value_at(id) };
    gd.var_to_str(&gs, args, 1);
    uint32_t out = value_from(GDEXTENSION_VARIANT_TYPE_STRING, &gs);
    gd.string_destroy(&gs);
    return out;
}

uint32_t bloodot_bridge_from_source(const uint8_t *s, size_t len) {
    GdString gs = string_of(s, len);
    GDExtensionConstTypePtr args[1] = { &gs };
    GdVariant *v;
    uint32_t id = value_push(&v);
    gd.variant_nil(v);
    gd.str_to_var(v, args, 1);
    gd.string_destroy(&gs);
    return id;
}

uint32_t bloodot_bridge_singleton(const uint8_t *name, size_t len) {
    GdStringName sn = name_of(name, len);
    GDExtensionObjectPtr o = gd.singleton(&sn);
    gd.name_destroy(&sn);
    return bloodot_bridge_new_object((uint64_t)(uintptr_t)o);
}

/* -------- Blood instances -------- */

uint64_t bloodot_bridge_next_instance(uint64_t inst) { return bloodot_instance_next(inst); }

/* The Blood instance behind an object value, or 0. */
uint64_t bloodot_bridge_instance_of(uint32_t id) {
    uint64_t object = get_object(id);
    if (!object) return 0;
    for (uint64_t i = bloodot_instance_next(0); i; i = bloodot_instance_next(i)) {
        if (bloodot_instance_object(i) == object) return i;
    }
    return 0;
}

uint32_t bloodot_bridge_instance_object(uint64_t inst) { return bloodot_bridge_new_object(bloodot_instance_object(inst)); }
uint32_t bloodot_bridge_instance_class(uint64_t inst) {
    const char *name = bloodot_instance_class(inst);
    return bloodot_bridge_new_str((const uint8_t *)name, strlen(name));
}
uint8_t bloodot_bridge_instance_disabled(uint64_t inst) { return bloodot_instance_disabled(inst); }

/* Runs a state slot with `arg`: the value it returned, or 0 if the class's Blood code trapped. */
uint32_t bloodot_bridge_instance_state(uint64_t inst, uint32_t slot, uint32_t arg) {
    GdVariant ret;
    gd.variant_nil(&ret);
    uint8_t ok = bloodot_instance_state(inst, slot, value_at(arg), &ret);
    if (!ok) {
        gd.variant_destroy(&ret);
        return 0;
    }
    GdVariant *v;
    uint32_t id = value_push(&v);
    *v = ret;
    return id;
}

/* -------- Events: the last EVENT_CAP, numbered from 1 -------- */

enum { EVENT_LOG = 0, EVENT_TRAP = 1, EVENT_SIGNAL = 2 };
enum { TEXT_CLASS = 0, TEXT_NAME = 1, TEXT_MESSAGE = 2, TEXT_NODE = 3, TEXT_SOURCE = 4, TEXT_COUNT = 5 };

/* Engine.get_physics_frames(): a plain counter, so the logger may read it from any thread. */
uint64_t bloodot_bridge_tick(void) {
    int64_t ticks = 0;
    gd.ptrcall(gd.get_physics_frames, gd.engine, NULL, &ticks);
    return (uint64_t)ticks;
}

typedef struct {
    int32_t kind;
    int32_t code; /* a trap's code, or a log's level */
    uint32_t slot;
    uint32_t arg_count;
    uint64_t tick;
    char *text[TEXT_COUNT];
    GdVariant args[EVENT_ARGS]; /* never objects: Blood signals carry only plain values */
} Event;

/* Godot logs from any thread. */
#ifdef _WIN32
static SRWLOCK g_event_lock = SRWLOCK_INIT;
static void events_lock(void) { AcquireSRWLockExclusive(&g_event_lock); }
static void events_unlock(void) { ReleaseSRWLockExclusive(&g_event_lock); }
#else
static pthread_mutex_t g_event_lock = PTHREAD_MUTEX_INITIALIZER;
static void events_lock(void) { pthread_mutex_lock(&g_event_lock); }
static void events_unlock(void) { pthread_mutex_unlock(&g_event_lock); }
#endif
static Event *g_events;
static uint64_t g_event_last;
static uint64_t g_trap_count;
static uint64_t g_trap_last;

static void event_clear(Event *e) {
    for (int i = 0; i < TEXT_COUNT; i++) free(e->text[i]);
    for (uint32_t i = 0; i < e->arg_count; i++) gd.variant_destroy(&e->args[i]);
    memset(e, 0, sizeof(*e));
}

static void event_push(Event e) {
    e.tick = bloodot_bridge_tick();
    events_lock();
    if (g_events) {
        Event *slot = &g_events[g_event_last++ % EVENT_CAP];
        Event old = *slot;
        *slot = e;
        if (e.kind == EVENT_TRAP) {
            g_trap_count++;
            g_trap_last = g_event_last;
        }
        e = old;
    }
    events_unlock();
    event_clear(&e);
}

uint64_t bloodot_bridge_last_event(void) {
    events_lock();
    uint64_t n = g_event_last;
    events_unlock();
    return n;
}
uint64_t bloodot_bridge_trap_count(void) { return g_trap_count; }
uint64_t bloodot_bridge_last_trap(void) { return g_trap_last; }

typedef struct {
    uint64_t tick;
    int32_t kind;
    int32_t code;
    uint32_t slot;
    uint32_t arg_count;
    uint32_t text[TEXT_COUNT]; /* value ids */
    uint32_t args[EVENT_ARGS]; /* value ids */
} EventView;

/* Copies event `seq` into values. 0 when it was dropped or has not happened. */
uint8_t bloodot_bridge_read_event(uint64_t seq, EventView *out) {
    memset(out, 0, sizeof(*out));
    events_lock();
    bool found = g_events && seq >= 1 && seq <= g_event_last && g_event_last - seq < EVENT_CAP;
    if (found) {
        const Event *e = &g_events[(seq - 1) % EVENT_CAP];
        out->tick = e->tick;
        out->kind = e->kind;
        out->code = e->code;
        out->slot = e->slot;
        out->arg_count = e->arg_count;
        for (int i = 0; i < TEXT_COUNT; i++) {
            const char *t = e->text[i] ? e->text[i] : "";
            out->text[i] = bloodot_bridge_new_str((const uint8_t *)t, strlen(t));
        }
        for (uint32_t i = 0; i < e->arg_count; i++) {
            GdVariant *v;
            out->args[i] = value_push(&v);
            gd.variant_copy(v, &e->args[i]);
        }
    }
    events_unlock();
    return found ? 1 : 0;
}

/* Calls a method without arguments, or returns nil. */
static GdVariant ask(void *object, const char *method) {
    GdVariant self, ret;
    gd.from_type[GDEXTENSION_VARIANT_TYPE_OBJECT](&self, &object);
    GdStringName name = name_of_c(method);
    GDExtensionCallError err = {0};
    gd.variant_call(&self, &name, NULL, 0, &ret, &err);
    gd.name_destroy(&name);
    gd.variant_destroy(&self);
    return ret;
}

static char *node_path(void *object) {
    if (!object) return NULL;
    GdVariant inside = ask(object, "is_inside_tree");
    GDExtensionBool yes = 0;
    if (gd.variant_type(&inside) == GDEXTENSION_VARIANT_TYPE_BOOL) gd.to_type[GDEXTENSION_VARIANT_TYPE_BOOL](&yes, &inside);
    gd.variant_destroy(&inside);
    if (!yes) return NULL;
    GdVariant path = ask(object, "get_path");
    char *out = text_of_variant(&path);
    gd.variant_destroy(&path);
    return out;
}

static void on_trapped(void *object, const char *class_name, const char *call, uint32_t slot, int32_t code, const char *message) {
    Event e = {0};
    e.kind = EVENT_TRAP;
    e.code = code;
    e.slot = slot;
    e.text[TEXT_CLASS] = text_of_c(class_name);
    e.text[TEXT_NAME] = text_of_c(call);
    e.text[TEXT_MESSAGE] = text_of_c(message);
    e.text[TEXT_NODE] = node_path(object);
    event_push(e);
}

static void on_emitted(void *object, const void *const *args, uint32_t arg_count) {
    Event e = {0};
    e.kind = EVENT_SIGNAL;
    GdVariant cls = ask(object, "get_class");
    e.text[TEXT_CLASS] = text_of_variant(&cls);
    gd.variant_destroy(&cls);
    e.text[TEXT_NAME] = text_of_variant((const GdVariant *)args[0]);
    e.text[TEXT_NODE] = node_path(object);
    for (uint32_t i = 1; i < arg_count && e.arg_count < EVENT_ARGS; i++) gd.variant_copy(&e.args[e.arg_count++], args[i]);
    event_push(e);
}

static const BloodotObserver g_observer = { on_trapped, on_emitted };

/* -------- Logger: a Godot Logger subclass that writes log events -------- */

enum { LOG_INFO = -1 }; /* otherwise Godot's ErrorType: error, warning, script, shader */

static const char *const LOGGER_CLASS = "BloodotBridgeLogger";
static bool g_logger_registered;
static GDExtensionObjectPtr g_logger; /* the only one; Godot's OS holds the reference */

static GDExtensionObjectPtr logger_create(void *userdata, GDExtensionBool notify) {
    (void)userdata; (void)notify;
    GdStringName parent = name_of_c("Logger"), self = name_of_c(LOGGER_CLASS);
    GDExtensionObjectPtr obj = gd.construct_object(&parent);
    if (obj) gd.set_instance(obj, &self, (GDExtensionClassInstancePtr)&g_logger);
    g_logger = obj;
    gd.name_destroy(&self);
    gd.name_destroy(&parent);
    return obj;
}

static void logger_free(void *userdata, GDExtensionClassInstancePtr inst) {
    (void)userdata; (void)inst;
    g_logger = NULL;
}

uint32_t bloodot_bridge_logger(void) { return bloodot_bridge_new_object((uint64_t)(uintptr_t)g_logger); }

static void *logger_virtual(void *userdata, GDExtensionConstStringNamePtr name, uint32_t hash) {
    (void)userdata; (void)hash;
    GdString gs = {0};
    GDExtensionConstTypePtr args[1] = { name };
    gd.string_from_name(&gs, args);
    char *text = text_of_string(&gs);
    gd.string_destroy(&gs);
    uintptr_t which = !text ? 0 : !strcmp(text, "_log_message") ? 1 : !strcmp(text, "_log_error") ? 2 : 0;
    free(text);
    return (void *)which;
}

static void logger_call(
    GDExtensionClassInstancePtr inst, GDExtensionConstStringNamePtr name, void *which, const GDExtensionConstTypePtr *args, GDExtensionTypePtr ret
) {
    (void)inst; (void)name; (void)ret;
    Event e = {0};
    e.kind = EVENT_LOG;
    if ((uintptr_t)which == 1) { /* (message, error) */
        e.code = *(const GDExtensionBool *)args[1] ? 0 : LOG_INFO;
        char *text = text_of_string((const GdString *)args[0]);
        size_t n = text ? strlen(text) : 0;
        if (n > 0 && text[n - 1] == '\n') text[n - 1] = '\0';
        e.text[TEXT_MESSAGE] = text;
    } else { /* (function, file, line, code, rationale, editor_notify, error_type, backtraces) */
        char *file = text_of_string((const GdString *)args[1]);
        char source[512];
        snprintf(source, sizeof(source), "%.480s:%lld", file ? file : "", (long long)*(const int64_t *)args[2]);
        free(file);
        char *why = text_of_string((const GdString *)args[4]);
        if (!why || !*why) {
            free(why);
            why = text_of_string((const GdString *)args[3]);
        }
        e.code = (int32_t)*(const int64_t *)args[6];
        e.text[TEXT_NAME] = text_of_string((const GdString *)args[0]);
        e.text[TEXT_MESSAGE] = why;
        e.text[TEXT_SOURCE] = text_of_c(source);
    }
    event_push(e);
}

/* Registers the logger class. Blood creates one and gives it to OS.add_logger. */
static void logger_register(void) {
    GDExtensionClassCreationInfo6 info;
    memset(&info, 0, sizeof(info));
    info.is_exposed = 1;
    info.create_instance_func = logger_create;
    info.free_instance_func = logger_free;
    info.get_virtual_call_data_func = logger_virtual;
    info.call_virtual_with_data_func = logger_call;
    GdStringName self = name_of_c(LOGGER_CLASS), parent = name_of_c("Logger");
    gd.register_class(bloodot_library(), &self, &parent, &info);
    gd.name_destroy(&parent);
    gd.name_destroy(&self);
    g_logger_registered = true;
}

static void logger_unregister(void) {
    if (!g_logger_registered || g_logger) return;
    GdStringName self = name_of_c(LOGGER_CLASS);
    gd.unregister_class(bloodot_library(), &self);
    gd.name_destroy(&self);
    g_logger_registered = false;
}

/* -------- Main loop -------- */

static void on_startup(void) { bloodot_enter_class(g_class_id, SLOT_START); }

static void on_frame(void) {
    if (!g_parks || g_stopping) return;
    if (!bloodot_enter_class(g_class_id, SLOT_FRAME)) {
        /* The server trapped and its state is gone, so nobody can step or end this process. */
        fprintf(stderr, "bridge_trapped: the bridge server failed; ending the game\n");
        fflush(NULL);
        _Exit(1);
    }
}

static void on_shutdown(void) {
    bloodot_enter_class(g_class_id, SLOT_STOP);
    bloodot_observe(NULL);
    bloodot_bridge_reset_values();
    logger_unregister();
    /* The logger may still be called, so the lock stays and the events only empty. */
    events_lock();
    Event *events = g_events;
    g_events = NULL;
    events_unlock();
    for (int i = 0; events && i < EVENT_CAP; i++) event_clear(&events[i]);
    free(events);
}

#define LOAD(field, type, name) (gd.field = (type)bloodot_proc_address(name))

/*
 * Loads the interface and hooks the main loop. `class_id` is the id glue gave the bridge's node
 * class. Returns 0 if this Godot lacks something the bridge needs.
 */
uint8_t bloodot_bridge_install(uint32_t class_id) {
    g_class_id = class_id;
    GDExtensionInterfaceGetVariantFromTypeConstructor from_type;
    GDExtensionInterfaceGetVariantToTypeConstructor to_type;
    GDExtensionInterfaceVariantGetPtrConstructor constructor;
    GDExtensionInterfaceVariantGetPtrDestructor destructor;
    GDExtensionInterfaceVariantGetPtrUtilityFunction utility;
    GDExtensionInterfaceRegisterMainLoopCallbacks main_loop;
    from_type = (GDExtensionInterfaceGetVariantFromTypeConstructor)bloodot_proc_address("get_variant_from_type_constructor");
    to_type = (GDExtensionInterfaceGetVariantToTypeConstructor)bloodot_proc_address("get_variant_to_type_constructor");
    constructor = (GDExtensionInterfaceVariantGetPtrConstructor)bloodot_proc_address("variant_get_ptr_constructor");
    destructor = (GDExtensionInterfaceVariantGetPtrDestructor)bloodot_proc_address("variant_get_ptr_destructor");
    utility = (GDExtensionInterfaceVariantGetPtrUtilityFunction)bloodot_proc_address("variant_get_ptr_utility_function");
    main_loop = (GDExtensionInterfaceRegisterMainLoopCallbacks)bloodot_proc_address("register_main_loop_callbacks");

    bool ok = from_type && to_type && constructor && destructor && utility && main_loop
        && LOAD(string_new, GDExtensionInterfaceStringNewWithUtf8CharsAndLen, "string_new_with_utf8_chars_and_len")
        && LOAD(string_to_utf8, GDExtensionInterfaceStringToUtf8Chars, "string_to_utf8_chars")
        && LOAD(name_new, GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen, "string_name_new_with_utf8_chars_and_len")
        && LOAD(variant_nil, GDExtensionInterfaceVariantNewNil, "variant_new_nil")
        && LOAD(variant_copy, GDExtensionInterfaceVariantNewCopy, "variant_new_copy")
        && LOAD(variant_destroy, GDExtensionInterfaceVariantDestroy, "variant_destroy")
        && LOAD(variant_type, GDExtensionInterfaceVariantGetType, "variant_get_type")
        && LOAD(variant_stringify, GDExtensionInterfaceVariantStringify, "variant_stringify")
        && LOAD(variant_call, GDExtensionInterfaceVariantCall, "variant_call")
        && LOAD(variant_construct, GDExtensionInterfaceVariantConstruct, "variant_construct")
        && LOAD(variant_at, GDExtensionInterfaceVariantGetIndexed, "variant_get_indexed")
        && LOAD(singleton, GDExtensionInterfaceGlobalGetSingleton, "global_get_singleton")
        && LOAD(set_instance, GDExtensionInterfaceObjectSetInstance, "object_set_instance")
        && LOAD(construct_object, GDExtensionInterfaceClassdbConstructObject3, "classdb_construct_object3")
        && LOAD(register_class, GDExtensionInterfaceClassdbRegisterExtensionClass6, "classdb_register_extension_class6")
        && LOAD(unregister_class, GDExtensionInterfaceClassdbUnregisterExtensionClass, "classdb_unregister_extension_class")
        && LOAD(method_bind, GDExtensionInterfaceClassdbGetMethodBind, "classdb_get_method_bind")
        && LOAD(ptrcall, GDExtensionInterfaceObjectMethodBindPtrcall, "object_method_bind_ptrcall");
    if (!ok) return 0;

    for (int t = 1; t < GDEXTENSION_VARIANT_TYPE_VARIANT_MAX; t++) {
        gd.from_type[t] = from_type((GDExtensionVariantType)t);
        gd.to_type[t] = to_type((GDExtensionVariantType)t);
    }
    gd.string_destroy = destructor(GDEXTENSION_VARIANT_TYPE_STRING);
    gd.name_destroy = destructor(GDEXTENSION_VARIANT_TYPE_STRING_NAME);
    gd.string_from_name = constructor(GDEXTENSION_VARIANT_TYPE_STRING, 2);
    GdStringName name = name_of_c("var_to_str");
    gd.var_to_str = utility(&name, 866625479LL);
    gd.name_destroy(&name);
    name = name_of_c("str_to_var");
    gd.str_to_var = utility(&name, 1891498491LL);
    gd.name_destroy(&name);
    GdStringName engine = name_of_c("Engine");
    name = name_of_c("get_physics_frames");
    gd.engine = gd.singleton(&engine);
    gd.get_physics_frames = gd.method_bind(&engine, &name, 3905245786LL);
    gd.name_destroy(&name);
    gd.name_destroy(&engine);
    if (!gd.var_to_str || !gd.str_to_var || !gd.engine || !gd.get_physics_frames) return 0;

    g_events = (Event *)calloc(EVENT_CAP, sizeof(Event));
    if (!g_events) return 0;
    logger_register();
    bloodot_observe(&g_observer);
    GDExtensionMainLoopCallbacks callbacks = { on_startup, on_shutdown, on_frame };
    main_loop(bloodot_library(), &callbacks);
    return 1;
}

#ifdef _WIN32
/* The server does neither on Windows: there Blood numbers its sockets itself, and nothing but a port is in the file. */
void bloodot_bridge_wait(int32_t fd, uint8_t writing, int32_t timeout_ms) { (void)fd; (void)writing; (void)timeout_ms; }
uint8_t bloodot_bridge_make_private(const uint8_t *path, size_t len) { (void)path; (void)len; return 0; }
#else
/* Waits until `fd` can be read (or written), or `timeout_ms` passes. */
void bloodot_bridge_wait(int32_t fd, uint8_t writing, int32_t timeout_ms) {
    struct pollfd p = { fd, writing ? POLLOUT : POLLIN, 0 };
    poll(&p, 1, timeout_ms); /* an early return only makes the caller look again */
}

/* Makes the socket file readable and writable by its owner alone. */
uint8_t bloodot_bridge_make_private(const uint8_t *path, size_t len) {
    char file[256];
    if (len >= sizeof(file)) return 0;
    memcpy(file, path, len);
    file[len] = '\0';
    return chmod(file, 0600) == 0 ? 1 : 0;
}
#endif

uint64_t bloodot_bridge_server(void) { return g_server; }
void bloodot_bridge_set_server(uint64_t handle) { g_server = handle; }
void bloodot_bridge_set_parks(uint8_t on) { g_parks = on != 0; }
/* After this the frame callback leaves the main loop alone, so Godot can end. */
void bloodot_bridge_set_stopping(void) { g_stopping = true; }
