#include <stdlib.h>
#include <string.h>

#include "bloodot_c.h"
#include "bloodot_value.h"
#include "gdextension_interface.h"

enum {
    MAX_DEPTH = 64,
    NIL = GDEXTENSION_VARIANT_TYPE_NIL,
    STRING = GDEXTENSION_VARIANT_TYPE_STRING,
    NAME = GDEXTENSION_VARIANT_TYPE_STRING_NAME,
    PATH = GDEXTENSION_VARIANT_TYPE_NODE_PATH,
    OBJECT = GDEXTENSION_VARIANT_TYPE_OBJECT,
    CALLABLE = GDEXTENSION_VARIANT_TYPE_CALLABLE,
    SIGNAL = GDEXTENSION_VARIANT_TYPE_SIGNAL,
    DICTIONARY = GDEXTENSION_VARIANT_TYPE_DICTIONARY,
    ARRAY = GDEXTENSION_VARIANT_TYPE_ARRAY,
    PACKED = GDEXTENSION_VARIANT_TYPE_PACKED_BYTE_ARRAY,
    STRINGS = GDEXTENSION_VARIANT_TYPE_PACKED_STRING_ARRAY,
    TYPES = GDEXTENSION_VARIANT_TYPE_VARIANT_MAX
};

/* Bytes of each plain type; 0 for the others. */
static const uint8_t PLAIN[TYPES] = {
    [GDEXTENSION_VARIANT_TYPE_BOOL] = 1, [GDEXTENSION_VARIANT_TYPE_INT] = 8, [GDEXTENSION_VARIANT_TYPE_FLOAT] = 8,
    [GDEXTENSION_VARIANT_TYPE_VECTOR2] = 8, [GDEXTENSION_VARIANT_TYPE_VECTOR2I] = 8,
    [GDEXTENSION_VARIANT_TYPE_RECT2] = 16, [GDEXTENSION_VARIANT_TYPE_RECT2I] = 16,
    [GDEXTENSION_VARIANT_TYPE_VECTOR3] = 12, [GDEXTENSION_VARIANT_TYPE_VECTOR3I] = 12,
    [GDEXTENSION_VARIANT_TYPE_TRANSFORM2D] = 24,
    [GDEXTENSION_VARIANT_TYPE_VECTOR4] = 16, [GDEXTENSION_VARIANT_TYPE_VECTOR4I] = 16,
    [GDEXTENSION_VARIANT_TYPE_PLANE] = 16, [GDEXTENSION_VARIANT_TYPE_QUATERNION] = 16,
    [GDEXTENSION_VARIANT_TYPE_AABB] = 24, [GDEXTENSION_VARIANT_TYPE_BASIS] = 36,
    [GDEXTENSION_VARIANT_TYPE_TRANSFORM3D] = 48, [GDEXTENSION_VARIANT_TYPE_PROJECTION] = 64,
    [GDEXTENSION_VARIANT_TYPE_COLOR] = 16, [GDEXTENSION_VARIANT_TYPE_RID] = 8,
};

/* Bytes of one element of each packed array, from PackedByteArray on; 0 for strings. */
static const uint8_t ELEMENT[TYPES - PACKED] = { 1, 4, 8, 4, 8, 0, 8, 12, 16, 16 };

static struct {
    bool ready;
    GDExtensionInterfaceVariantNewNil nil;
    GDExtensionInterfaceVariantDestroy destroy;
    GDExtensionInterfaceVariantGetType type_of;
    GDExtensionInterfaceVariantGetObjectInstanceId object_id;
    GDExtensionInterfaceStringNewWithUtf8CharsAndLen string_new;
    GDExtensionInterfaceStringToUtf8Chars string_to_utf8;
    GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen name_new;
    GDExtensionInterfaceObjectGetInstanceId get_id;
    GDExtensionInterfaceObjectGetInstanceFromId from_id;
    GDExtensionInterfaceArrayOperatorIndex array_at;
    GDExtensionInterfaceArrayOperatorIndexConst array_at_const;
    GDExtensionInterfaceDictionaryOperatorIndex entry;
    GDExtensionInterfaceDictionaryOperatorIndexConst entry_const;
    void *(*packed_at[TYPES - PACKED])(void *, GDExtensionInt);
    const void *(*packed_at_const[TYPES - PACKED])(const void *, GDExtensionInt);
    GDExtensionVariantFromTypeConstructorFunc to_variant[TYPES];
    GDExtensionTypeFromVariantConstructorFunc from_variant[TYPES];
    GDExtensionPtrConstructor empty[TYPES], from_target[TYPES], string_from_name, string_from_path, path_from_string;
    GDExtensionPtrDestructor free_value[TYPES];
    GDExtensionPtrBuiltInMethod size[TYPES], resize[TYPES];
    GDExtensionPtrBuiltInMethod keys, callable_object, callable_method, callable_custom, signal_object, signal_name;
} api;

static const char *const PACKED_NAMES[TYPES - PACKED] = {
    "byte", "int32", "int64", "float32", "float64", "string", "vector2", "vector3", "color", "vector4"
};

static bool load_api(void) {
    if (api.ready) return true;
#define LOAD(field, type, name) if (!(api.field = (type)bloodot_proc_address(name))) return false
    LOAD(nil, GDExtensionInterfaceVariantNewNil, "variant_new_nil");
    LOAD(destroy, GDExtensionInterfaceVariantDestroy, "variant_destroy");
    LOAD(type_of, GDExtensionInterfaceVariantGetType, "variant_get_type");
    LOAD(object_id, GDExtensionInterfaceVariantGetObjectInstanceId, "variant_get_object_instance_id");
    LOAD(string_new, GDExtensionInterfaceStringNewWithUtf8CharsAndLen, "string_new_with_utf8_chars_and_len");
    LOAD(string_to_utf8, GDExtensionInterfaceStringToUtf8Chars, "string_to_utf8_chars");
    LOAD(name_new, GDExtensionInterfaceStringNameNewWithUtf8CharsAndLen, "string_name_new_with_utf8_chars_and_len");
    LOAD(get_id, GDExtensionInterfaceObjectGetInstanceId, "object_get_instance_id");
    LOAD(from_id, GDExtensionInterfaceObjectGetInstanceFromId, "object_get_instance_from_id");
    LOAD(array_at, GDExtensionInterfaceArrayOperatorIndex, "array_operator_index");
    LOAD(array_at_const, GDExtensionInterfaceArrayOperatorIndexConst, "array_operator_index_const");
    LOAD(entry, GDExtensionInterfaceDictionaryOperatorIndex, "dictionary_operator_index");
    LOAD(entry_const, GDExtensionInterfaceDictionaryOperatorIndexConst, "dictionary_operator_index_const");
#undef LOAD
    GDExtensionInterfaceGetVariantFromTypeConstructor from = (GDExtensionInterfaceGetVariantFromTypeConstructor)bloodot_proc_address("get_variant_from_type_constructor");
    GDExtensionInterfaceGetVariantToTypeConstructor to = (GDExtensionInterfaceGetVariantToTypeConstructor)bloodot_proc_address("get_variant_to_type_constructor");
    GDExtensionInterfaceVariantGetPtrConstructor ctor = (GDExtensionInterfaceVariantGetPtrConstructor)bloodot_proc_address("variant_get_ptr_constructor");
    GDExtensionInterfaceVariantGetPtrDestructor dtor = (GDExtensionInterfaceVariantGetPtrDestructor)bloodot_proc_address("variant_get_ptr_destructor");
    GDExtensionInterfaceVariantGetPtrBuiltinMethod method = (GDExtensionInterfaceVariantGetPtrBuiltinMethod)bloodot_proc_address("variant_get_ptr_builtin_method");
    if (!from || !to || !ctor || !dtor || !method) return false;

    for (int32_t t = 1; t < TYPES; t++) {
        api.to_variant[t] = from((GDExtensionVariantType)t);
        api.from_variant[t] = to((GDExtensionVariantType)t);
        if (PLAIN[t] || t == OBJECT) continue;
        api.free_value[t] = dtor((GDExtensionVariantType)t);
        api.empty[t] = ctor((GDExtensionVariantType)t, 0);
    }
    /* Constructor numbers and hashes are in extension_api.json. */
    api.from_target[CALLABLE] = ctor(GDEXTENSION_VARIANT_TYPE_CALLABLE, 2);
    api.from_target[SIGNAL] = ctor(GDEXTENSION_VARIANT_TYPE_SIGNAL, 2);
    api.string_from_name = ctor(GDEXTENSION_VARIANT_TYPE_STRING, 2);
    api.string_from_path = ctor(GDEXTENSION_VARIANT_TYPE_STRING, 3);
    api.path_from_string = ctor(GDEXTENSION_VARIANT_TYPE_NODE_PATH, 2);

    bool ok = true;
#define BUILTIN(field, type, name, hash) do { \
        uint64_t n = 0; \
        api.name_new(&n, name, (GDExtensionInt)strlen(name)); \
        api.field = method((GDExtensionVariantType)(type), &n, hash); \
        api.free_value[NAME](&n); \
        if (!api.field) ok = false; \
    } while (0)
    BUILTIN(keys, DICTIONARY, "keys", 4144163970LL);
    BUILTIN(callable_object, CALLABLE, "get_object_id", 3173160232LL);
    BUILTIN(callable_method, CALLABLE, "get_method", 1825232092LL);
    BUILTIN(callable_custom, CALLABLE, "is_custom", 3918633141LL);
    BUILTIN(signal_object, SIGNAL, "get_object_id", 3173160232LL);
    BUILTIN(signal_name, SIGNAL, "get_name", 1825232092LL);
    for (int32_t t = ARRAY; t < TYPES; t++) {
        BUILTIN(size[t], t, "size", 3173160232LL);
        BUILTIN(resize[t], t, "resize", 848867239LL);
        if (t < PACKED) continue;
        char name[64] = "packed_";
        strcat(strcat(name, PACKED_NAMES[t - PACKED]), "_array_operator_index");
        api.packed_at[t - PACKED] = (void *(*)(void *, GDExtensionInt))bloodot_proc_address(name);
        api.packed_at_const[t - PACKED] = (const void *(*)(const void *, GDExtensionInt))bloodot_proc_address(strcat(name, "_const"));
        if (!api.packed_at[t - PACKED] || !api.packed_at_const[t - PACKED]) ok = false;
    }
#undef BUILTIN
    api.ready = ok;
    return ok;
}

int32_t bloodot_value_type(char letter) {
    switch (letter) {
        case 'V': return BLOODOT_VALUE_ANY;
        case 'C': return CALLABLE;
        case 'S': return SIGNAL;
        case 'D': return DICTIONARY;
        case 'A': return ARRAY;
        default: break;
    }
    static const char letters[] = "bilfdtxyk";
    const char *p = letter ? strchr(letters, letter) : NULL;
    return p ? PACKED + (int32_t)(p - letters) : -1;
}

void bloodot_value_init(int32_t type, void *value) {
    memset(value, 0, sizeof(BloodotSlot));
    if (!load_api()) return;
    if (type == BLOODOT_VALUE_ANY) api.nil(value);
    else if (type > 0 && type < TYPES && api.empty[type]) api.empty[type](value, NULL);
}

void bloodot_value_free(int32_t type, void *value) {
    if (type == BLOODOT_VALUE_ANY) api.destroy(value);
    else if (type > 0 && type < TYPES && api.free_value[type]) api.free_value[type](value);
}

/* -------- reading -------- */

static const uint8_t *take(BloodotReader *in, size_t n) {
    if ((size_t)(in->end - in->at) < n) return NULL;
    const uint8_t *p = in->at;
    in->at += n;
    return p;
}

static bool take_u64(BloodotReader *in, uint64_t *out) {
    const uint8_t *p = take(in, 8);
    if (p) memcpy(out, p, 8);
    return p != NULL;
}

static bool take_u32(BloodotReader *in, uint32_t *out) {
    const uint8_t *p = take(in, 4);
    if (p) memcpy(out, p, 4);
    return p != NULL;
}

uint32_t bloodot_value_count(BloodotReader *in) {
    uint32_t n = 0;
    return take_u32(in, &n) ? n : 0;
}

/* Makes a String, StringName or NodePath. */
static bool read_text(BloodotReader *in, int32_t type, void *out) {
    uint32_t n;
    if (!take_u32(in, &n)) return false;
    const char *chars = (const char *)take(in, n);
    if (!chars) return false;
    memset(out, 0, 8);
    if (type == NAME) {
        api.name_new(out, chars, (GDExtensionInt)n);
    } else if (type == STRING) {
        api.string_new(out, chars, (GDExtensionInt)n);
    } else {
        uint64_t s = 0;
        api.string_new(&s, chars, (GDExtensionInt)n);
        GDExtensionConstTypePtr args[1] = { &s };
        api.path_from_string(out, args);
        api.free_value[STRING](&s);
    }
    return true;
}

/* An object that was freed fails the read: passing null in its place would hide the mistake. */
static bool read_object(BloodotReader *in, GDExtensionObjectPtr *out) {
    uint64_t id, ptr;
    if (!take_u64(in, &id) || !take_u64(in, &ptr)) return false;
    *out = id ? api.from_id((GDObjectInstanceID)id) : NULL;
    return !id || *out;
}

static bool read_variant(BloodotReader *in, void *out, int depth);

static bool read_value(BloodotReader *in, int32_t type, void *out, int depth) {
    if (depth > MAX_DEPTH) return false;
    if (PLAIN[type]) {
        size_t n = (PLAIN[type] + 7u) / 8u * 8u;
        const uint8_t *p = take(in, n);
        if (p) memcpy(out, p, n);
        return p != NULL;
    }
    if (type == STRING || type == NAME || type == PATH) return read_text(in, type, out);
    if (type == OBJECT) return read_object(in, (GDExtensionObjectPtr *)out);
    if (type == CALLABLE || type == SIGNAL) {
        uint64_t id, name;
        if (!take_u64(in, &id)) return false;
        const uint8_t *named = in->at + 4;
        if (!read_text(in, NAME, &name)) return false;
        /* An empty name is a lambda or a bound callable, which cannot be made again from its parts. */
        GDExtensionObjectPtr obj = id ? api.from_id((GDObjectInstanceID)id) : NULL;
        if (named == in->at) obj = NULL;
        GDExtensionConstTypePtr args[2] = { &obj, &name };
        memset(out, 0, sizeof(BloodotSlot));
        if (obj) api.from_target[type](out, args);
        else api.empty[type](out, NULL);
        api.free_value[NAME](&name);
        return !id || obj;
    }

    uint32_t n;
    if (!take_u32(in, &n)) return false;
    memset(out, 0, sizeof(BloodotSlot));
    api.empty[type](out, NULL);
    if (type == DICTIONARY) {
        for (uint32_t i = 0; i < n; i++) {
            BloodotSlot key, value;
            if (!read_variant(in, &key, depth + 1)) goto bad;
            if (!read_variant(in, &value, depth + 1)) {
                api.destroy(&key);
                goto bad;
            }
            GDExtensionVariantPtr place = api.entry(out, &key);
            api.destroy(place);
            memcpy(place, &value, 24); /* moved: a Variant may change its address */
            api.destroy(&key);
        }
        return true;
    }
    if (type != ARRAY && type < PACKED) goto bad;
    /* Every element takes at least a byte, so a wrong count cannot ask for much memory. */
    if (n > (size_t)(in->end - in->at)) goto bad;
    if (n == 0) return true;
    int64_t count = n, ignored = 0;
    GDExtensionConstTypePtr args[1] = { &count };
    api.resize[type](out, args, &ignored, 1);
    if (type == ARRAY) {
        for (uint32_t i = 0; i < n; i++) {
            BloodotSlot value;
            if (!read_variant(in, &value, depth + 1)) goto bad;
            GDExtensionVariantPtr place = api.array_at(out, i);
            api.destroy(place);
            memcpy(place, &value, 24);
        }
        return true;
    }
    if (type == STRINGS) {
        for (uint32_t i = 0; i < n; i++) {
            void *place = api.packed_at[type - PACKED](out, i);
            uint64_t s;
            if (!read_text(in, STRING, &s)) goto bad;
            api.free_value[STRING](place);
            memcpy(place, &s, 8);
        }
        return true;
    }
    {
        size_t bytes = (size_t)n * ELEMENT[type - PACKED];
        const uint8_t *p = take(in, bytes);
        if (!p) goto bad;
        memcpy(api.packed_at[type - PACKED](out, 0), p, bytes);
        return true;
    }
bad:
    api.free_value[type](out);
    return false;
}

static bool read_variant(BloodotReader *in, void *out, int depth) {
    const uint8_t *tag = take(in, 1);
    if (!tag || *tag >= TYPES) return false;
    int32_t type = *tag;
    if (type == NIL) {
        api.nil(out);
        return true;
    }
    BloodotSlot value;
    if (!read_value(in, type, &value, depth)) return false;
    api.to_variant[type](out, &value);
    if (api.free_value[type]) api.free_value[type](&value);
    return true;
}

bool bloodot_value_read(BloodotReader *in, int32_t type, void *out) {
    if (!load_api()) return false;
    return type == BLOODOT_VALUE_ANY ? read_variant(in, out, 0) : read_value(in, type, out, 0);
}

/* -------- writing -------- */

static _Thread_local BloodotBytes t_out;

BloodotBytes *bloodot_out(void) {
    t_out.len = 0;
    return &t_out;
}

void bloodot_take(uint8_t *buf, size_t buf_len) {
    memcpy(buf, t_out.data, buf_len < t_out.len ? buf_len : t_out.len);
    if (t_out.cap > 1u << 20) {
        free(t_out.data);
        t_out = (BloodotBytes){0};
    }
}

int64_t bloodot_value_size(int32_t type, const void *value) {
    int64_t n = 0;
    if (load_api()) api.size[type]((void *)(uintptr_t)value, NULL, &n, 0);
    return n;
}

static uint8_t *room(BloodotBytes *out, size_t n) {
    if (out->len + n > out->cap) {
        size_t cap = out->cap ? out->cap * 2 : 256;
        while (cap < out->len + n) cap *= 2;
        uint8_t *grown = realloc(out->data, cap);
        if (!grown) abort();
        out->data = grown;
        out->cap = cap;
    }
    uint8_t *p = out->data + out->len;
    out->len += n;
    return p;
}

static void put(BloodotBytes *out, const void *p, size_t n) { memcpy(room(out, n), p, n); }
static void put_u64(BloodotBytes *out, uint64_t v) { put(out, &v, 8); }
static void put_u32(BloodotBytes *out, uint32_t v) { put(out, &v, 4); }

void bloodot_value_put_text(BloodotBytes *out, const char *s, size_t len) {
    put_u32(out, (uint32_t)len);
    if (len) put(out, s, len);
}

void bloodot_value_write_chars(BloodotBytes *out, int32_t type, const void *value) {
    if (!load_api()) return;
    uint64_t made = 0;
    const void *s = value;
    if (type != STRING) {
        GDExtensionConstTypePtr args[1] = { value };
        (type == NAME ? api.string_from_name : api.string_from_path)(&made, args);
        s = &made;
    }
    GDExtensionInt n = api.string_to_utf8(s, NULL, 0);
    if (n > 0) api.string_to_utf8(s, (char *)room(out, (size_t)n), n);
    if (type != STRING) api.free_value[STRING](&made);
}

static void write_text(BloodotBytes *out, int32_t type, const void *value) {
    size_t at = out->len;
    put_u32(out, 0);
    bloodot_value_write_chars(out, type, value);
    uint32_t n = (uint32_t)(out->len - at - 4);
    memcpy(out->data + at, &n, 4);
}

static void write_object(BloodotBytes *out, GDExtensionObjectPtr obj) {
    uint64_t id = obj ? (uint64_t)api.get_id(obj) : 0;
    put_u64(out, id);
    put_u64(out, (uint64_t)(uintptr_t)obj);
    /* Godot marks the ids of RefCounted objects with the top bit. */
    if (id >> 63) bloodot_keep(obj);
}

static void write_variant(BloodotBytes *out, const void *variant, int depth);

static void write_value(BloodotBytes *out, int32_t type, const void *value, int depth) {
    if (PLAIN[type]) {
        uint64_t words[8] = {0};
        memcpy(words, value, PLAIN[type]);
        put(out, words, (PLAIN[type] + 7u) / 8u * 8u);
        return;
    }
    if (type == STRING || type == NAME || type == PATH) return write_text(out, type, value);
    if (type == OBJECT) return write_object(out, *(const GDExtensionObjectPtr *)value);
    if (type == CALLABLE || type == SIGNAL) {
        int64_t id = 0;
        uint8_t custom = 0;
        uint64_t name = 0;
        (type == CALLABLE ? api.callable_object : api.signal_object)((void *)(uintptr_t)value, NULL, &id, 0);
        if (type == CALLABLE) api.callable_custom((void *)(uintptr_t)value, NULL, &custom, 0);
        put_u64(out, (uint64_t)id);
        if (custom) return put_u32(out, 0);
        api.name_new(&name, "", 0);
        (type == CALLABLE ? api.callable_method : api.signal_name)((void *)(uintptr_t)value, NULL, &name, 0);
        write_text(out, NAME, &name);
        api.free_value[NAME](&name);
        return;
    }
    if (type == DICTIONARY) {
        BloodotSlot keys = {{0}};
        api.empty[ARRAY](&keys, NULL);
        api.keys((void *)(uintptr_t)value, NULL, &keys, 0);
        int64_t n = bloodot_value_size(ARRAY, &keys);
        put_u32(out, (uint32_t)n);
        for (int64_t i = 0; i < n; i++) {
            GDExtensionVariantPtr key = api.array_at_const(&keys, i);
            write_variant(out, key, depth + 1);
            write_variant(out, api.entry_const(value, key), depth + 1);
        }
        api.free_value[ARRAY](&keys);
        return;
    }
    int64_t n = bloodot_value_size(type, value);
    put_u32(out, (uint32_t)n);
    if (n == 0) return;
    if (type == ARRAY) {
        for (int64_t i = 0; i < n; i++) write_variant(out, api.array_at_const(value, i), depth + 1);
    } else if (type == STRINGS) {
        for (int64_t i = 0; i < n; i++) write_text(out, STRING, api.packed_at_const[type - PACKED](value, i));
    } else {
        put(out, api.packed_at_const[type - PACKED](value, 0), (size_t)n * ELEMENT[type - PACKED]);
    }
}

/* An array that holds itself ends in null instead of never. */
static void write_variant(BloodotBytes *out, const void *variant, int depth) {
    int32_t type = variant && depth <= MAX_DEPTH ? (int32_t)api.type_of(variant) : NIL;
    uint8_t tag = (uint8_t)type;
    put(out, &tag, 1);
    if (type == NIL) return;
    if (type == OBJECT) {
        /* By id, because a Variant can outlive its object and still hold the old pointer. */
        uint64_t id = (uint64_t)api.object_id(variant);
        return write_object(out, id ? api.from_id((GDObjectInstanceID)id) : NULL);
    }
    BloodotSlot value;
    memset(&value, 0, sizeof(value));
    api.from_variant[type](&value, (GDExtensionVariantPtr)(uintptr_t)variant);
    write_value(out, type, &value, depth);
    if (api.free_value[type]) api.free_value[type](&value);
}

void bloodot_value_write(BloodotBytes *out, int32_t type, const void *value) {
    if (!load_api()) return;
    if (type == BLOODOT_VALUE_ANY) write_variant(out, value, 0);
    else write_value(out, type, value, 0);
}
