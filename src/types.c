/* Suma type table */
#include "suma.h"

static TypeInfo *types;
static int count;

static Type add(TypeInfo info) {
    types = xrealloc(types, sizeof(TypeInfo) * (count + 1));
    types[count] = info;
    return count++;
}

static void init(void) {
    if (count) return;
    TypeInfo primitive = { .kind = K_PRIMITIVE };
    for (int i = 0; i < TY_PRIMITIVES; i++) add(primitive);
}

TypeInfo *type_info(Type t) { init(); return &types[t]; }

Type type_array(Type elem) {
    init();
    for (int i = TY_PRIMITIVES; i < count; i++)
        if (types[i].kind == K_ARRAY && types[i].elem == elem) return i;
    TypeInfo info = { .kind = K_ARRAY, .elem = elem };
    return add(info);
}

int type_count(void) { init(); return count; }
bool is_struct(Type t) { return type_info(t)->kind == K_STRUCT; }

/* structs may be named before they are declared */
Type type_struct(const char *name, int len, int line) {
    init();
    for (int i = TY_PRIMITIVES; i < count; i++)
        if (types[i].kind == K_STRUCT && types[i].name_len == len &&
            memcmp(types[i].name, name, len) == 0)
            return i;
    TypeInfo info = { .kind = K_STRUCT, .name = name, .name_len = len, .line = line };
    return add(info);
}

Type type_map(Type key, Type value) {
    init();
    for (int i = TY_PRIMITIVES; i < count; i++)
        if (types[i].kind == K_MAP && types[i].key == key && types[i].elem == value) return i;
    TypeInfo info = { .kind = K_MAP, .key = key, .elem = value };
    return add(info);
}

bool is_map(Type t) { return type_info(t)->kind == K_MAP; }

bool is_array(Type t) { return type_info(t)->kind == K_ARRAY; }

const char *type_str(Type t) {
    static const char *names[] = { "?", "void", "int", "float", "bool", "string" };
    if (t < TY_PRIMITIVES) return names[t];
    if (is_struct(t)) {
        char *s = xmalloc(types[t].name_len + 1);
        memcpy(s, types[t].name, types[t].name_len);
        s[types[t].name_len] = '\0';
        return s;
    }
    if (is_map(t)) {
        const char *k = type_str(type_info(t)->key), *v = type_str(type_info(t)->elem);
        size_t len = strlen(k) + strlen(v) + 5;
        char *s = xmalloc(len);
        snprintf(s, len, "{%s: %s}", k, v);
        return s;
    }
    const char *elem = type_str(type_info(t)->elem);
    size_t n = strlen(elem) + 3;
    char *s = xmalloc(n); /* only used in error messages */
    snprintf(s, n, "[%s]", elem);
    return s;
}
