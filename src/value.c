/* Suma heap objects, formatting and the mark-and-sweep collector */
#include "suma.h"
#include <inttypes.h>
#include <math.h>

#ifndef GC_MIN
#define GC_MIN (1024 * 1024)
#endif

static Obj *objects;
static size_t allocated, next_gc = GC_MIN;
static Obj **gray;
static int gray_count, gray_cap;

static void *object_new(size_t size, ObjKind kind) {
    Obj *o = xmalloc(size);
    o->next = objects;
    o->kind = kind;
    o->marked = false;
    objects = o;
    allocated += size;
    return o;
}

ObjString *string_new(const char *chars, int length) {
    ObjString *s = object_new(sizeof(ObjString) + (size_t)length + 1, O_STRING);
    s->length = length;
    if (chars) memcpy(s->chars, chars, length);
    s->chars[length] = '\0';
    return s;
}

ObjArray *array_new(void) {
    ObjArray *a = object_new(sizeof(ObjArray), O_ARRAY);
    a->items = NULL;
    a->count = a->capacity = 0;
    a->type = TY_NONE;
    return a;
}

void array_push(ObjArray *a, Value v) {
    if (a->count == a->capacity) {
        if (a->capacity > (1 << 27)) runtime_error("array is too large");
        int cap = a->capacity ? a->capacity * 2 : 8;
        a->items = xrealloc(a->items, sizeof(Value) * cap);
        allocated += sizeof(Value) * (size_t)(cap - a->capacity);
        a->capacity = cap;
    }
    a->items[a->count++] = v;
}

ObjMap *map_new(void) {
    ObjMap *m = object_new(sizeof(ObjMap), O_MAP);
    m->keys = m->values = NULL;
    m->count = m->capacity = m->slot_count = 0;
    m->slots = NULL;
    return m;
}

static uint64_t hash(Value key) {
    if (key.tag == V_INT) return (uint64_t)key.as.i * 0x9E3779B97F4A7C15u >> 16;
    uint64_t h = 1469598103934665603u; /* FNV-1a */
    for (int i = 0; i < AS_STRING(key)->length; i++)
        h = (h ^ (unsigned char)AS_STRING(key)->chars[i]) * 1099511628211u;
    return h;
}

/* slot holding key, or the free slot where it belongs */
static int probe(const ObjMap *m, Value key) {
    int i = (int)(hash(key) & (uint64_t)(m->slot_count - 1));
    while (m->slots[i] && !values_equal(m->keys[m->slots[i] - 1], key))
        i = (i + 1) & (m->slot_count - 1);
    return i;
}

int map_find(const ObjMap *m, Value key) {
    return m->count ? m->slots[probe(m, key)] - 1 : -1;
}

static void reindex(ObjMap *m) {
    memset(m->slots, 0, sizeof(int) * m->slot_count);
    for (int i = 0; i < m->count; i++) m->slots[probe(m, m->keys[i])] = i + 1;
}

void map_set(ObjMap *m, Value key, Value value) {
    int at = map_find(m, key);
    if (at >= 0) { m->values[at] = value; return; }
    if (m->count == m->capacity) {
        if (m->capacity > (1 << 26)) runtime_error("map is too large");
        int cap = m->capacity ? m->capacity * 2 : 8;
        m->keys = xrealloc(m->keys, sizeof(Value) * cap);
        m->values = xrealloc(m->values, sizeof(Value) * cap);
        allocated += (2 * sizeof(Value) + 2 * sizeof(int)) * (size_t)(cap - m->capacity);
        m->capacity = cap;
        m->slot_count = cap * 2;
        m->slots = xrealloc(m->slots, sizeof(int) * m->slot_count);
        reindex(m);
    }
    m->keys[m->count] = key;
    m->values[m->count] = value;
    m->slots[probe(m, key)] = m->count + 1;
    m->count++;
}

/* keeps insertion order, so removal is O(n) */
bool map_remove(ObjMap *m, Value key) {
    int at = map_find(m, key);
    if (at < 0) return false;
    size_t tail = sizeof(Value) * (size_t)(m->count - at - 1);
    memmove(m->keys + at, m->keys + at + 1, tail);
    memmove(m->values + at, m->values + at + 1, tail);
    m->count--;
    reindex(m);
    return true;
}

bool values_equal(Value a, Value b) {
    switch (a.tag) {
        case V_INT: return a.as.i == b.as.i;
        case V_FLOAT: return a.as.f == b.as.f;
        case V_BOOL: return a.as.b == b.as.b;
        case V_OBJ:
            if (a.as.o->kind == O_STRING)
                return AS_STRING(a)->length == AS_STRING(b)->length &&
                       memcmp(AS_STRING(a)->chars, AS_STRING(b)->chars, AS_STRING(a)->length) == 0;
            return a.as.o == b.as.o;
        default: return true;
    }
}

void buffer_add(Buffer *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        if (b->len + n > (1 << 29)) runtime_error("string is too long");
        while (b->len + n + 1 > b->cap) b->cap = b->cap ? b->cap * 2 : 64;
        b->data = xrealloc(b->data, b->cap);
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void text(Buffer *b, const char *s) { buffer_add(b, s, strlen(s)); }

static void format(Buffer *b, Value v, int depth) {
    char num[64];
    switch (v.tag) {
        case V_NIL: text(b, "nil"); break;
        case V_INT: snprintf(num, sizeof num, "%" PRId64, v.as.i); text(b, num); break;
        case V_BOOL: text(b, v.as.b ? "true" : "false"); break;
        case V_FLOAT:
            snprintf(num, sizeof num, "%.14g", v.as.f);
            text(b, num);
            if (isfinite(v.as.f) && !strpbrk(num, ".e")) text(b, ".0");
            break;
        case V_OBJ:
            if (v.as.o->kind == O_STRING) {
                if (depth) text(b, "\"");
                buffer_add(b, AS_STRING(v)->chars, AS_STRING(v)->length);
                if (depth) text(b, "\"");
            } else if (depth > 8) {
                text(b, "...");
            } else if (v.as.o->kind == O_MAP) {
                ObjMap *m = AS_MAP(v);
                text(b, "{");
                for (int i = 0; i < m->count; i++) {
                    if (i) text(b, ", ");
                    format(b, m->keys[i], depth + 1);
                    text(b, ": ");
                    format(b, m->values[i], depth + 1);
                }
                text(b, "}");
            } else if (v.as.o->kind == O_STRUCT) {
                ObjArray *a = AS_ARRAY(v);
                TypeInfo *info = type_info(a->type);
                text(b, type_str(a->type));
                text(b, " { ");
                for (int i = 0; i < a->count; i++) {
                    if (i) text(b, ", ");
                    buffer_add(b, info->field_names[i], info->field_lens[i]);
                    text(b, ": ");
                    format(b, a->items[i], depth + 1);
                }
                text(b, " }");
            } else {
                ObjArray *a = AS_ARRAY(v);
                text(b, "[");
                for (int i = 0; i < a->count; i++) {
                    if (i) text(b, ", ");
                    format(b, a->items[i], depth + 1);
                }
                text(b, "]");
            }
            break;
    }
}

void value_format(Buffer *b, Value v) {
    buffer_add(b, "", 0);
    format(b, v, 0);
}

bool gc_due(void) { return allocated >= next_gc; }

void gc_mark(Value v) {
    if (v.tag != V_OBJ || v.as.o->marked) return;
    v.as.o->marked = true;
    if (gray_count == gray_cap) {
        gray_cap = gray_cap ? gray_cap * 2 : 64;
        gray = xrealloc(gray, sizeof(Obj *) * gray_cap);
    }
    gray[gray_count++] = v.as.o;
}

/* traces everything reachable from the marked roots, then frees the rest */
void gc_sweep(void) {
    while (gray_count) {
        Obj *o = gray[--gray_count];
        if (o->kind == O_ARRAY || o->kind == O_STRUCT) {
            ObjArray *a = (ObjArray *)o;
            for (int i = 0; i < a->count; i++) gc_mark(a->items[i]);
        } else if (o->kind == O_MAP) {
            ObjMap *m = (ObjMap *)o;
            for (int i = 0; i < m->count; i++) { gc_mark(m->keys[i]); gc_mark(m->values[i]); }
        }
    }
    Obj **link = &objects;
    while (*link) {
        Obj *o = *link;
        if (o->marked) { o->marked = false; link = &o->next; continue; }
        *link = o->next;
        if (o->kind == O_ARRAY || o->kind == O_STRUCT) {
            ObjArray *a = (ObjArray *)o;
            allocated -= sizeof(ObjArray) + sizeof(Value) * (size_t)a->capacity;
            free(a->items);
        } else if (o->kind == O_MAP) {
            ObjMap *m = (ObjMap *)o;
            allocated -= sizeof(ObjMap) + (2 * sizeof(Value) + 2 * sizeof(int)) * (size_t)m->capacity;
            free(m->keys);
            free(m->values);
            free(m->slots);
        } else allocated -= sizeof(ObjString) + (size_t)((ObjString *)o)->length + 1;
        free(o);
    }
    next_gc = allocated * 2 > GC_MIN ? allocated * 2 : GC_MIN;
}
