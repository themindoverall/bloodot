#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bloodot_c.h"
#include "bloodot_ptrcall.h"
#include "bloodot_value.h"
#include "gdextension_interface.h"

enum { MAX_ARGS = 16, MAX_RET_WORDS = 8, PAGE = 256, PAGES = 256, NAME = 96 };

typedef struct {
    char op;
    char ret;
    char args[MAX_ARGS + 1];
    char text_kinds[MAX_ARGS + 1];
    uint8_t arg_count, text_count, value_count, arg_words;
    int32_t ret_value; /* the bloodot_value_type of `ret` */
    bool plain; /* bloodot_ptrcall_plain can make this call */
    uint8_t ret_words, offsets[MAX_ARGS]; /* for plain calls: where each argument starts */
    char cls[NAME], method[NAME];
    GDExtensionMethodBindPtr bind;
} Entry;

typedef struct { _Atomic(Entry *) at[PAGE]; } Page;

static _Atomic(Page *) g_pages[PAGES];

/* Text arguments converted for the call about to happen. A call takes them all before it enters
 * the engine, so calls that re-enter Blood never see each other's. */
static _Thread_local uint64_t t_texts[MAX_ARGS];
static _Thread_local char t_text_kinds[MAX_ARGS];
static _Thread_local uint32_t t_text_count;

static struct {
    _Atomic bool ready;
    GDExtensionInterfaceStringNewWithUtf8CharsAndLen string_new;
    GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen name_new;
    GDExtensionInterfaceClassdbGetMethodBind get_bind;
    GDExtensionInterfaceClassdbConstructObject3 construct;
    GDExtensionInterfaceGlobalGetSingleton get_singleton;
    GDExtensionInterfaceObjectGetInstanceId get_id;
    GDExtensionInterfaceObjectGetInstanceFromId from_id;
    GDExtensionInterfaceObjectMethodBindPtrcall ptrcall;
    GDExtensionInterfaceObjectMethodBindCall call;
    GDExtensionInterfaceVariantDestroy free_variant;
    GDExtensionInterfaceObjectDestroy destroy;
    GDExtensionPtrDestructor free_string, free_name, free_path;
    GDExtensionPtrConstructor path_from_string;
    GDExtensionMethodBindPtr notification, is_class, reference, unreference;
} api;

static uint8_t fail(const char *code, const Entry *e, const char *why) {
    char text[512];
    snprintf(text, sizeof(text), "%s: %s%s%s: %s", code,
        e ? e->cls : "", e && e->method[0] ? "." : "", e ? e->method : "", why);
    bloodot_print_error((const uint8_t *)text, strlen(text), (const uint8_t *)"gd", 2,
        (const uint8_t *)"bloodot", 7, 0);
    return BLOODOT_CALL_FAILED;
}

static GDExtensionMethodBindPtr find_bind(const char *cls, const char *method, GDExtensionInt hash) {
    uint64_t c = 0, m = 0;
    api.name_new(&c, cls, (GDExtensionInt)strlen(cls));
    api.name_new(&m, method, (GDExtensionInt)strlen(method));
    GDExtensionMethodBindPtr bind = api.get_bind(&c, &m, hash);
    api.free_name(&m);
    api.free_name(&c);
    return bind;
}

/* Idempotent, so two threads racing here store the same values. */
static bool load_api(void) {
    if (atomic_load_explicit(&api.ready, memory_order_acquire)) return true;
#define LOAD(field, type, name) if (!(api.field = (type)bloodot_proc_address(name))) return false
    LOAD(string_new, GDExtensionInterfaceStringNewWithUtf8CharsAndLen, "string_new_with_utf8_chars_and_len");
    LOAD(name_new, GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen, "string_name_new_with_utf8_chars_and_len");
    LOAD(get_bind, GDExtensionInterfaceClassdbGetMethodBind, "classdb_get_method_bind");
    LOAD(construct, GDExtensionInterfaceClassdbConstructObject3, "classdb_construct_object3");
    LOAD(get_singleton, GDExtensionInterfaceGlobalGetSingleton, "global_get_singleton");
    LOAD(get_id, GDExtensionInterfaceObjectGetInstanceId, "object_get_instance_id");
    LOAD(from_id, GDExtensionInterfaceObjectGetInstanceFromId, "object_get_instance_from_id");
    LOAD(ptrcall, GDExtensionInterfaceObjectMethodBindPtrcall, "object_method_bind_ptrcall");
    LOAD(call, GDExtensionInterfaceObjectMethodBindCall, "object_method_bind_call");
    LOAD(free_variant, GDExtensionInterfaceVariantDestroy, "variant_destroy");
    LOAD(destroy, GDExtensionInterfaceObjectDestroy, "object_destroy");
    GDExtensionInterfaceVariantGetPtrDestructor dtor;
    GDExtensionInterfaceVariantGetPtrConstructor ctor;
    if (!(dtor = (GDExtensionInterfaceVariantGetPtrDestructor)bloodot_proc_address("variant_get_ptr_destructor"))) return false;
    if (!(ctor = (GDExtensionInterfaceVariantGetPtrConstructor)bloodot_proc_address("variant_get_ptr_constructor"))) return false;
#undef LOAD
    api.free_string = dtor(GDEXTENSION_VARIANT_TYPE_STRING);
    api.free_name = dtor(GDEXTENSION_VARIANT_TYPE_STRING_NAME);
    api.free_path = dtor(GDEXTENSION_VARIANT_TYPE_NODE_PATH);
    /* Constructor numbers are the `index` fields in extension_api.json. */
    api.path_from_string = ctor(GDEXTENSION_VARIANT_TYPE_NODE_PATH, 2);
    api.notification = find_bind("Object", "notification", 4023243586LL);
    api.is_class = find_bind("Object", "is_class", 2619796661LL);
    api.reference = find_bind("RefCounted", "reference", 2240911060LL);
    api.unreference = find_bind("RefCounted", "unreference", 2240911060LL);
    if (!api.notification || !api.is_class || !api.reference || !api.unreference) return false;
    atomic_store_explicit(&api.ready, true, memory_order_release);
    return true;
}

static const char *word(const char *s, char *out, size_t cap) {
    size_t n = 0;
    while (*s == ' ') s++;
    while (*s && *s != ' ') {
        if (n + 1 < cap) out[n++] = *s;
        s++;
    }
    out[n] = '\0';
    return s;
}

static bool is_method(char op) { return op == 'm' || op == 'M' || op == 'x'; }

static bool is_words(char kind) { return kind >= '1' && kind <= '8'; }

static bool is_text(char kind) { return kind == 's' || kind == 'n' || kind == 'p'; }

static bool parse(const uint8_t *spec, size_t len, Entry *e) {
    char text[256], sig[MAX_ARGS + 4], hash[32];
    if (!spec || len == 0 || len >= sizeof(text)) return false;
    memcpy(text, spec, len);
    text[len] = '\0';
    memset(e, 0, sizeof(*e));
    e->op = text[0];
    const char *s = word(text + 1, e->cls, NAME);
    if (!is_method(e->op)) return true;

    s = word(s, e->method, NAME);
    s = word(s, hash, sizeof(hash));
    word(s, sig, sizeof(sig));
    const char *p = sig;
    e->plain = e->op != 'x';
    for (; *p && *p != '>'; p++) {
        if (e->arg_count == MAX_ARGS) return false;
        if (!is_words(*p)) e->plain = false;
        e->offsets[e->arg_count] = e->arg_words;
        e->args[e->arg_count++] = *p;
        if (is_text(*p)) e->text_kinds[e->text_count++] = *p;
        else if (*p == 'O') e->arg_words += 2;
        else if (is_words(*p)) e->arg_words += (uint8_t)(*p - '0');
        else if (bloodot_value_type(*p) >= 0) e->value_count++;
        else return false;
    }
    if (*p != '>') return false;
    e->ret = p[1];
    e->ret_value = bloodot_value_type(e->ret);
    if (is_words(e->ret)) e->ret_words = (uint8_t)(e->ret - '0');
    else if (e->ret != 'v') e->plain = false;
    e->bind = find_bind(e->cls, e->method, strtoll(hash, NULL, 10));
    return true;
}

/* The operation behind `id`, if it was used before. */
static inline Entry *known(uint32_t id) {
    if (id >= PAGES * PAGE) return NULL;
    Page *page = atomic_load_explicit(&g_pages[id / PAGE], memory_order_acquire);
    return page ? atomic_load_explicit(&page->at[id % PAGE], memory_order_acquire) : NULL;
}

/* The operation behind `id`, looked up on first use. */
static Entry *lookup(uint32_t id, const uint8_t *spec, size_t len) {
    if (id >= PAGES * PAGE) return NULL;
    Page *page = atomic_load_explicit(&g_pages[id / PAGE], memory_order_acquire);
    if (!page) {
        Page *fresh = calloc(1, sizeof(Page));
        if (!fresh) return NULL;
        if (atomic_compare_exchange_strong(&g_pages[id / PAGE], &page, fresh)) page = fresh;
        else free(fresh);
    }
    Entry *e = atomic_load_explicit(&page->at[id % PAGE], memory_order_acquire);
    if (e) return e;

    if (!load_api()) {
        fail("bloodot_no_engine", NULL, "the engine interface is not loaded");
        return NULL;
    }
    Entry *made = malloc(sizeof(Entry));
    if (!made) return NULL;
    if (!parse(spec, len, made)) {
        fail("bloodot_bad_spec", NULL, "the generated package does not match this runtime");
        free(made);
        return NULL;
    }
    if (is_method(made->op) && !made->bind) {
        /* Not cached: a class can be registered later (editor and extension classes). */
        fail("bloodot_missing_method", made, "this Godot build has no such method; regenerate `gd`");
        free(made);
        return NULL;
    }
    if (atomic_compare_exchange_strong(&page->at[id % PAGE], &e, made)) return made;
    free(made);
    return e;
}

static void free_text(char kind, uint64_t *value) {
    if (kind == 's') api.free_string(value);
    else if (kind == 'n') api.free_name(value);
    else api.free_path(value);
}

/* Forgets text arguments whose call never took them: it was refused, or Blood trapped first. */
static void drop_texts(void) {
    while (t_text_count) {
        t_text_count--;
        free_text(t_text_kinds[t_text_count], &t_texts[t_text_count]);
    }
}

uint8_t bloodot_ptrcall_text(
    uint32_t id, const uint8_t *spec, size_t spec_len,
    uint32_t index, const uint8_t *s, size_t s_len
) {
    if (index == 0) drop_texts();
    Entry *e = lookup(id, spec, spec_len);
    if (!e || index >= e->text_count || index != t_text_count) return 0;
    const char *chars = s ? (const char *)s : "";
    uint64_t value = 0;
    char kind = e->text_kinds[index];
    if (kind == 'n') {
        api.name_new(&value, chars, (GDExtensionInt)s_len);
    } else {
        api.string_new(&value, chars, (GDExtensionInt)s_len);
        if (kind == 'p') {
            uint64_t str = value;
            GDExtensionConstTypePtr args[1] = { &str };
            value = 0;
            api.path_from_string(&value, args);
            api.free_string(&str);
        }
    }
    t_text_kinds[index] = kind;
    t_texts[index] = value;
    t_text_count++;
    return 1;
}

static const char BAD_VALUE[] = "an argument holds a freed object, a lambda, or more than 64 nested arrays";

static void put_object(GDExtensionObjectPtr obj, uint64_t *ret) {
    ret[0] = obj ? (uint64_t)api.get_id(obj) : 0;
    ret[1] = (uint64_t)(uintptr_t)obj;
}

/* Validates a weak handle. BLOODOT_TRUST_HANDLES skips the check for release builds. */
static GDExtensionObjectPtr live(uint64_t id, uint64_t ptr) {
#ifdef BLOODOT_TRUST_HANDLES
    (void)id;
    return (GDExtensionObjectPtr)(uintptr_t)ptr;
#else
    (void)ptr;
    return id ? api.from_id((GDObjectInstanceID)id) : NULL;
#endif
}

static int32_t text_type(char kind) {
    if (kind == 's') return GDEXTENSION_VARIANT_TYPE_STRING;
    return kind == 'n' ? GDEXTENSION_VARIANT_TYPE_STRING_NAME : GDEXTENSION_VARIANT_TYPE_NODE_PATH;
}

static uint8_t call_method(
    const Entry *e, GDExtensionObjectPtr obj, const uint64_t *args, BloodotReader blob, uint64_t *ret, size_t ret_len
) {
    uint64_t texts[MAX_ARGS];
    GDExtensionObjectPtr objects[MAX_ARGS];
    BloodotSlot values[MAX_ARGS]; /* those from the blob, by argument number */
    GDExtensionConstTypePtr ptrs[MAX_ARGS];
    memcpy(texts, t_texts, e->text_count * sizeof(uint64_t));
    t_text_count = 0;

    uint32_t text = 0, done = 0;
    uint8_t status = BLOODOT_CALL_OK;
    for (; done < e->arg_count && status == BLOODOT_CALL_OK; done++) {
        char kind = e->args[done];
        if (kind == 'O') {
            objects[done] = args[0] ? live(args[0], args[1]) : NULL;
            if (args[0] && !objects[done]) status = fail("dead_object", e, "an object argument was already freed");
            ptrs[done] = &objects[done];
            args += 2;
        } else if (is_text(kind)) {
            ptrs[done] = &texts[text++];
        } else if (is_words(kind)) {
            ptrs[done] = args;
            args += kind - '0';
        } else {
            ptrs[done] = &values[done];
            if (!bloodot_value_read(&blob, bloodot_value_type(kind), &values[done])) {
                status = fail("bad_value", e, BAD_VALUE);
                break;
            }
        }
    }
    if (status == BLOODOT_CALL_OK) {
        /* Zeroed: Godot assigns into String and Ref results, so they must start valid. */
        BloodotSlot out = {{0}};
        int32_t type = e->ret_value;
        if (type >= 0) bloodot_value_init(type, &out);
        api.ptrcall(e->bind, obj, ptrs, e->ret == 'v' ? NULL : &out);
        if (e->ret == 'O') {
            put_object((GDExtensionObjectPtr)(uintptr_t)out.words[0], ret);
        } else if (is_text(e->ret)) {
            BloodotBytes *bytes = bloodot_out();
            bloodot_value_write_chars(bytes, text_type(e->ret), &out);
            free_text(e->ret, &out.words[0]);
            ret[0] = bytes->len;
            status = BLOODOT_CALL_TEXT;
        } else if (type >= 0) {
            BloodotBytes *bytes = bloodot_out();
            bloodot_value_write(bytes, type, &out);
            bloodot_value_free(type, &out);
            ret[0] = bytes->len;
            status = BLOODOT_CALL_BLOB;
        } else if (e->ret != 'v') {
            memcpy(ret, out.words, ret_len * sizeof(uint64_t));
        }
    }
    for (uint32_t i = 0; e->value_count && i < done; i++) {
        int32_t type = bloodot_value_type(e->args[i]);
        if (type >= 0) bloodot_value_free(type, &values[i]);
    }
    for (uint32_t i = 0; i < e->text_count; i++) free_text(e->text_kinds[i], &texts[i]);
    return status;
}

static uint8_t fail_call(const Entry *e, const void *first, const GDExtensionCallError *err) {
    /* The first argument is the name of what is being called, except for GDScript.new. */
    char what[160] = "", why[256];
    BloodotBytes name = {0};
    if (first) bloodot_value_write(&name, BLOODOT_VALUE_ANY, first);
    if (name.len > 5 && (name.data[0] == GDEXTENSION_VARIANT_TYPE_STRING || name.data[0] == GDEXTENSION_VARIANT_TYPE_STRING_NAME)) {
        snprintf(what, sizeof(what), "\"%.*s\": ", (int)(name.len - 5), (const char *)name.data + 5);
    }
    free(name.data);
    switch (err->error) {
        case GDEXTENSION_CALL_ERROR_INVALID_METHOD: snprintf(why, sizeof(why), "%sno such method", what); break;
        case GDEXTENSION_CALL_ERROR_INVALID_ARGUMENT:
            snprintf(why, sizeof(why), "%sargument %d has the wrong type", what, err->argument + 1); break;
        case GDEXTENSION_CALL_ERROR_TOO_MANY_ARGUMENTS:
        case GDEXTENSION_CALL_ERROR_TOO_FEW_ARGUMENTS:
            snprintf(why, sizeof(why), "%sit takes %d arguments", what, err->expected); break;
        default: snprintf(why, sizeof(why), "%sGodot refused the call (error %d)", what, (int)err->error);
    }
    return fail("bad_call", e, why);
}

static uint8_t call_variadic(const Entry *e, GDExtensionObjectPtr obj, BloodotReader blob, uint64_t *ret) {
    uint32_t n = bloodot_value_count(&blob), done = 0;
    if (n > (size_t)(blob.end - blob.at)) return fail("bloodot_bad_spec", e, "wrong argument count");
    BloodotSlot *values = calloc(n + 1u, sizeof(*values));
    GDExtensionConstVariantPtr *ptrs = calloc(n + 1u, sizeof(*ptrs));
    uint8_t status = values && ptrs ? BLOODOT_CALL_OK : BLOODOT_CALL_FAILED;
    for (; status == BLOODOT_CALL_OK && done < n; done++) {
        ptrs[done] = values + done;
        if (!bloodot_value_read(&blob, BLOODOT_VALUE_ANY, values + done)) {
            status = fail("bad_value", e, BAD_VALUE);
            break;
        }
    }
    if (status == BLOODOT_CALL_OK) {
        BloodotSlot out;
        GDExtensionCallError err = {0};
        bloodot_value_init(BLOODOT_VALUE_ANY, &out);
        api.call(e->bind, obj, ptrs, n, &out, &err);
        if (err.error != GDEXTENSION_CALL_OK) {
            status = fail_call(e, n ? ptrs[0] : NULL, &err);
        } else if (e->ret != 'v') {
            BloodotBytes *bytes = bloodot_out();
            bloodot_value_write(bytes, BLOODOT_VALUE_ANY, &out);
            ret[0] = bytes->len;
            status = BLOODOT_CALL_BLOB;
        }
        api.free_variant(&out);
    }
    for (uint32_t i = 0; i < done; i++) api.free_variant(values + i);
    free(ptrs);
    free(values);
    return status;
}

uint8_t bloodot_ptrcall_plain(
    uint32_t id, const uint8_t *spec, size_t spec_len,
    uint64_t obj_id, uint64_t obj_ptr,
    const uint64_t *args, size_t args_len,
    uint64_t *ret, size_t ret_len
) {
    Entry *e = known(id);
    if (!e && !(e = lookup(id, spec, spec_len))) return BLOODOT_CALL_FAILED;
    if (!e->plain || args_len != e->arg_words || ret_len < e->ret_words) {
        return fail("bloodot_bad_spec", e, "not a plain call, or wrong argument count");
    }
    GDExtensionObjectPtr obj = NULL;
    if (e->op == 'm' && !(obj = live(obj_id, obj_ptr))) return fail("dead_object", e, "the object was already freed");
    if (t_text_count) drop_texts();
    GDExtensionConstTypePtr ptrs[MAX_ARGS];
    for (uint32_t i = 0; i < e->arg_count; i++) ptrs[i] = args + e->offsets[i];
    api.ptrcall(e->bind, obj, ptrs, e->ret_words ? ret : NULL);
    return BLOODOT_CALL_OK;
}

static GDExtensionObjectPtr construct(const Entry *e) {
    uint64_t name = 0;
    api.name_new(&name, e->cls, (GDExtensionInt)strlen(e->cls));
    GDExtensionObjectPtr obj = api.construct(&name);
    api.free_name(&name);
    if (!obj) return NULL;
    int64_t postinitialize = 0;
    uint8_t reversed = 0;
    GDExtensionConstTypePtr args[2] = { &postinitialize, &reversed };
    api.ptrcall(api.notification, obj, args, NULL);
    return obj;
}

uint8_t bloodot_ptrcall(
    uint32_t id, const uint8_t *spec, size_t spec_len,
    uint64_t obj_id, uint64_t obj_ptr,
    const uint64_t *args, size_t args_len,
    const uint8_t *blob, size_t blob_len,
    uint64_t *ret, size_t ret_len
) {
    Entry *e = lookup(id, spec, spec_len);
    if (!e) return BLOODOT_CALL_FAILED;
    if (ret_len != MAX_RET_WORDS) return fail("bloodot_bad_spec", e, "wrong result size");

    GDExtensionObjectPtr obj = NULL;
    if (e->op == 'l') {
        ret[0] = obj_id && api.from_id((GDObjectInstanceID)obj_id);
        return BLOODOT_CALL_OK;
    }
    if (e->op != 'M' && e->op != 's' && e->op != 'c') {
        /* A cast is where an identity becomes a handle, so it never trusts the pointer. */
        obj = e->op == 't' ? (obj_id ? api.from_id((GDObjectInstanceID)obj_id) : NULL) : live(obj_id, obj_ptr);
        if (!obj) return fail("dead_object", e, "the object was already freed");
    }
    switch (e->op) {
        case 'm':
        case 'M':
            if (e->text_count == 0) drop_texts();
            if (args_len != e->arg_words || t_text_count != e->text_count) {
                return fail("bloodot_bad_spec", e, "wrong argument count");
            }
            return call_method(e, obj, args, (BloodotReader){ blob, blob + blob_len }, ret, ret_len);
        case 'x':
            return call_variadic(e, obj, (BloodotReader){ blob, blob + blob_len }, ret);
        case 's': {
            uint64_t name = 0;
            api.name_new(&name, e->cls, (GDExtensionInt)strlen(e->cls));
            GDExtensionObjectPtr found = api.get_singleton(&name);
            api.free_name(&name);
            if (!found) return fail("bloodot_missing_singleton", e, "not available in this build");
            put_object(found, ret);
            return BLOODOT_CALL_OK;
        }
        case 'c': {
            GDExtensionObjectPtr made = construct(e);
            if (!made) return fail("bloodot_cannot_create", e, "Godot refused to construct it");
            put_object(made, ret);
            return BLOODOT_CALL_OK;
        }
        case 't': {
            uint64_t name = 0, yes = 0;
            api.name_new(&name, e->cls, (GDExtensionInt)strlen(e->cls));
            GDExtensionConstTypePtr one[1] = { &name };
            api.ptrcall(api.is_class, obj, one, &yes);
            api.free_name(&name);
            put_object((uint8_t)yes ? obj : NULL, ret);
            return BLOODOT_CALL_OK;
        }
        case '+':
        case '-': {
            uint64_t yes = 0;
            /* Godot marks the ids of RefCounted objects with the top bit. */
            if (!(obj_id >> 63)) return fail("bloodot_bad_spec", e, "the object is not reference counted");
            api.ptrcall(e->op == '+' ? api.reference : api.unreference, obj, NULL, &yes);
            /* unreference() returns true when that was the last reference. */
            if (e->op == '-' && (uint8_t)yes) api.destroy(obj);
            return BLOODOT_CALL_OK;
        }
        case 'f':
            api.destroy(obj);
            return BLOODOT_CALL_OK;
        default:
            return fail("bloodot_bad_spec", e, "unknown operation");
    }
}

uint64_t bloodot_ptrcall_object_id(uint64_t obj_ptr) {
    if (!obj_ptr || !load_api()) return 0;
    return (uint64_t)api.get_id((GDExtensionObjectPtr)(uintptr_t)obj_ptr);
}
