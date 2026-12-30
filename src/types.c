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
    TypeInfo primitive = { K_PRIMITIVE, TY_NONE };
    for (int i = 0; i < TY_PRIMITIVES; i++) add(primitive);
}

TypeInfo *type_info(Type t) { init(); return &types[t]; }

Type type_array(Type elem) {
    init();
    for (int i = TY_PRIMITIVES; i < count; i++)
        if (types[i].kind == K_ARRAY && types[i].elem == elem) return i;
    TypeInfo info = { K_ARRAY, elem };
    return add(info);
}

bool is_array(Type t) { return type_info(t)->kind == K_ARRAY; }

const char *type_str(Type t) {
    static const char *names[] = { "?", "void", "int", "float", "bool", "string" };
    if (t < TY_PRIMITIVES) return names[t];
    const char *elem = type_str(type_info(t)->elem);
    size_t n = strlen(elem) + 3;
    char *s = xmalloc(n); /* only used in error messages */
    snprintf(s, n, "[%s]", elem);
    return s;
}
