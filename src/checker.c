/* Suma semantic analysis: name resolution and static type checking */
#include "suma.h"

typedef struct Context {
    struct Context *parent;
    Node *fn;
    Symbol *locals[MAX_LOCALS];
    int count, scope, loop_depth;
} Context;

static Context *ctx;
static Symbol **globals;
static int global_count;
static Node **functions;
static int function_count;

static bool same(const char *a, int al, const char *b, int bl) {
    return al == bl && memcmp(a, b, al) == 0;
}

static int builtin_of(const char *s, int n) {
    for (int i = 0; i < BI_COUNT; i++)
        if (same(s, n, builtins[i].name, (int)strlen(builtins[i].name))) return i + 1;
    return 0;
}

static Type expr(Node *n, Type hint);
static void stmt(Node *n);

static Type value_of(Node *n, Type hint) {
    Type t = expr(n, hint);
    if (t == TY_VOID) compile_error(n->line, "this expression has no value");
    return t;
}

static void require(Node *n, Type want, const char *what) {
    Type got = expr(n, want);
    if (got != want)
        compile_error(n->line, "%s must be %s, got %s", what, type_str(want), type_str(got));
}

static Symbol *lookup(Node *n) {
    for (int i = ctx->count - 1; i >= 0; i--)
        if (same(n->name, n->name_len, ctx->locals[i]->name, ctx->locals[i]->len))
            return ctx->locals[i];
    for (int i = 0; i < global_count; i++)
        if (same(n->name, n->name_len, globals[i]->name, globals[i]->len))
            return globals[i];
    compile_error(n->line, "undefined variable '%.*s'", n->name_len, n->name);
    return NULL;
}

static Symbol *declare(const char *name, int len, Type type, bool is_const, int line) {
    Symbol *s = xmalloc(sizeof *s);
    Symbol init = { name, len, ctx->scope, 0, type, is_const, false };
    *s = init;
    s->is_global = !ctx->parent && ctx->scope == 0;
    if (s->is_global) {
        for (int i = 0; i < global_count; i++)
            if (same(name, len, globals[i]->name, globals[i]->len))
                compile_error(line, "'%.*s' is already declared", len, name);
        if (global_count > UINT16_MAX) compile_error(line, "too many global variables");
        globals = xrealloc(globals, sizeof(Symbol *) * (global_count + 1));
        s->slot = global_count;
        globals[global_count++] = s;
    } else {
        for (int i = ctx->count - 1; i >= 0 && ctx->locals[i]->depth == ctx->scope; i--)
            if (same(name, len, ctx->locals[i]->name, ctx->locals[i]->len))
                compile_error(line, "'%.*s' is already declared in this scope", len, name);
        if (ctx->count == MAX_LOCALS) compile_error(line, "too many local variables");
        s->slot = ctx->count;
        ctx->locals[ctx->count++] = s;
        if (ctx->count > ctx->fn->max_locals) ctx->fn->max_locals = ctx->count;
    }
    return s;
}

static void begin_scope(void) { ctx->scope++; }
static void end_scope(void) {
    ctx->scope--;
    while (ctx->count > 0 && ctx->locals[ctx->count - 1]->depth > ctx->scope) ctx->count--;
}

/* the receiver of a.f() is checked once, before the callee is chosen */
static Type argument(Node *call, int i, Type hint) {
    if (i == 0 && call->op == T_DOT) return call->items[0]->type;
    return value_of(call->items[i], hint);
}

static void require_argument(Node *call, int i, Type want, const char *what) {
    Type got = argument(call, i, want);
    if (got != want)
        compile_error(call->line, "%s must be %s, got %s", what, type_str(want), type_str(got));
}

static Type signature_type(char c) {
    switch (c) {
        case 'i': return TY_INT;
        case 'f': return TY_FLOAT;
        case 'b': return TY_BOOL;
        case 's': return TY_STRING;
        case 'S': return type_array(TY_STRING);
        default: return TY_VOID;
    }
}

static void arity(Node *n, int want) {
    if (n->count != want)
        compile_error(n->line, "'%.*s' expects %d argument(s)", n->name_len, n->name, want);
}

static Type builtin(Node *n, Type hint) {
    Builtin bi = (Builtin)(n->builtin - 1);
    const char *sig = builtins[bi].signature;
    if (n->count > 255) compile_error(n->line, "too many arguments");
    if (bi == BI_RANGE) { /* the one [int] result */
        arity(n, 2);
        require_argument(n, 0, TY_INT, "range start");
        require_argument(n, 1, TY_INT, "range end");
        return type_array(TY_INT);
    }
    if (*sig) {
        int count = (int)(strchr(sig, '>') - sig);
        arity(n, count);
        for (int i = 0; i < count; i++)
            require_argument(n, i, signature_type(sig[i]), "argument");
        return signature_type(sig[count + 1]);
    }
    if (bi == BI_PRINT) {
        for (int i = 0; i < n->count; i++) argument(n, i, TY_NONE);
        return TY_VOID;
    }
    arity(n, bi == BI_PUSH || bi == BI_HAS || bi == BI_REMOVE || bi == BI_MIN || bi == BI_MAX ? 2 : 1);
    Type t = argument(n, 0, bi == BI_POP && hint ? type_array(hint) : TY_NONE);
    const char *name = builtins[bi].name;
    switch (bi) {
        case BI_STR: return TY_STRING;
        case BI_PUSH:
        case BI_POP:
        case BI_SORT:
            if (!is_array(t)) compile_error(n->line, "'%s' needs an array", name);
            if (bi == BI_POP) return type_info(t)->elem;
            if (bi == BI_PUSH) {
                require_argument(n, 1, type_info(t)->elem, "pushed value");
                return TY_VOID;
            }
            t = type_info(t)->elem;
            if (t != TY_INT && t != TY_FLOAT && t != TY_STRING)
                compile_error(n->line, "cannot sort %s values", type_str(t));
            return TY_VOID;
        case BI_LEN:
            if (t != TY_STRING && !is_array(t) && !is_map(t))
                compile_error(n->line, "len expects a string, array or map");
            return TY_INT;
        case BI_HAS:
        case BI_REMOVE:
        case BI_KEYS:
            if (!is_map(t)) compile_error(n->line, "'%s' needs a map", name);
            if (bi == BI_KEYS) return type_array(type_info(t)->key);
            require_argument(n, 1, type_info(t)->key, "key");
            return TY_BOOL;
        case BI_ABS:
        case BI_MIN:
        case BI_MAX:
            if (t != TY_INT && t != TY_FLOAT) compile_error(n->line, "'%s' needs numbers", name);
            if (bi != BI_ABS) require_argument(n, 1, t, "second argument");
            return t;
        default:
            if (t != TY_INT && t != TY_FLOAT && t != TY_STRING)
                compile_error(n->line, "cannot convert %s to a number", type_str(t));
            return bi == BI_INT ? TY_INT : TY_FLOAT;
    }
}

static int find_function(const char *name, int len) {
    for (int i = 1; i < function_count; i++)
        if (same(name, len, functions[i]->name, functions[i]->name_len)) return i;
    return 0;
}

static Type call(Node *n, Type hint) {
    int found = 0;
    if (n->op == T_DOT) {
        Type receiver = value_of(n->items[0], TY_NONE);
        if (is_struct(receiver)) {
            char full[256];
            int len = snprintf(full, sizeof full, "%s.%.*s", type_str(receiver),
                               n->name_len, n->name);
            if (len < (int)sizeof full) found = find_function(full, len);
        }
    }
    if (!found) found = find_function(n->name, n->name_len);
    if (found) {
        Node *f = functions[found];
        if (n->count != f->count)
            compile_error(n->line, "'%.*s' expects %d argument(s), got %d",
                          n->name_len, n->name, f->count, n->count);
        for (int j = 0; j < n->count; j++)
            require_argument(n, j, f->items[j]->declared, "argument");
        n->slot = found;
        return f->declared;
    }
    n->builtin = builtin_of(n->name, n->name_len);
    if (n->builtin) return builtin(n, hint);
    compile_error(n->line, "undefined function '%.*s'", n->name_len, n->name);
    return TY_NONE;
}

static int find_field(Type t, Node *n) {
    TypeInfo *info = type_info(t);
    for (int i = 0; i < info->field_count; i++)
        if (same(n->name, n->name_len, info->field_names[i], info->field_lens[i])) return i;
    compile_error(n->line, "%s has no field '%.*s'", type_str(t), n->name_len, n->name);
    return 0;
}

static Type binary_type(Node *n, TokenType op, Type a, Type b) {
    if (a != b)
        compile_error(n->line, "type mismatch: %s and %s (convert with int(), float() or str())",
                      type_str(a), type_str(b));
    bool number = a == TY_INT || a == TY_FLOAT;
    switch (op) {
        case T_EQ: case T_NE: return TY_BOOL;
        case T_LT: case T_LE: case T_GT: case T_GE:
            if (!number) compile_error(n->line, "comparison needs numbers");
            return TY_BOOL;
        case T_PLUS:
            if (!number && a != TY_STRING) compile_error(n->line, "'+' needs numbers or strings");
            return a;
        case T_PERCENT:
            if (a != TY_INT) compile_error(n->line, "'%%' needs integers");
            return a;
        default:
            if (!number) compile_error(n->line, "arithmetic needs numbers");
            return a;
    }
}

/* hint is the expected type; it gives empty literals their type */
static Type expr(Node *n, Type hint) {
    switch (n->kind) {
        case N_INT: return n->type = TY_INT;
        case N_FLOAT: return n->type = TY_FLOAT;
        case N_BOOL: return n->type = TY_BOOL;
        case N_STRING: return n->type = TY_STRING;
        case N_ARRAY: {
            Type elem = hint && is_array(hint) ? type_info(hint)->elem : TY_NONE;
            if (n->count > UINT16_MAX) compile_error(n->line, "array literal is too long");
            for (int i = 0; i < n->count; i++) {
                if (!elem) elem = value_of(n->items[i], TY_NONE);
                else require(n->items[i], elem, "array element");
            }
            if (!elem) compile_error(n->line, "empty array needs a type, e.g. let a: [int] = [];");
            return n->type = type_array(elem);
        }
        case N_MAP: {
            Type key = hint && is_map(hint) ? type_info(hint)->key : TY_NONE;
            Type value = hint && is_map(hint) ? type_info(hint)->elem : TY_NONE;
            if (n->count / 2 > UINT16_MAX) compile_error(n->line, "map literal is too long");
            for (int i = 0; i < n->count; i += 2) {
                if (!key) key = value_of(n->items[i], TY_NONE);
                else require(n->items[i], key, "map key");
                if (!value) value = value_of(n->items[i + 1], TY_NONE);
                else require(n->items[i + 1], value, "map value");
            }
            if (!key) compile_error(n->line, "empty map needs a type, e.g. let m: {string: int} = {};");
            if (key != TY_INT && key != TY_STRING)
                compile_error(n->line, "map keys must be int or string");
            return n->type = type_map(key, value);
        }
        case N_STRUCT: {
            Type t = n->declared;
            bool seen[MAX_FIELDS] = { false };
            for (int i = 0; i < n->count; i++) {
                Node *f = n->items[i];
                f->slot = find_field(t, f);
                if (seen[f->slot]) compile_error(f->line, "field given twice");
                seen[f->slot] = true;
                require(f->a, type_info(t)->field_types[f->slot], "field value");
            }
            if (n->count != type_info(t)->field_count)
                compile_error(n->line, "all fields of %s must be given", type_str(t));
            return n->type = t;
        }
        case N_FIELD: {
            Type t = value_of(n->a, TY_NONE);
            if (!is_struct(t)) compile_error(n->line, "%s has no fields", type_str(t));
            n->slot = find_field(t, n);
            return n->type = type_info(t)->field_types[n->slot];
        }
        case N_VAR:
            n->sym = lookup(n);
            return n->type = n->sym->type;
        case N_INDEX: {
            Type t = value_of(n->a, TY_NONE);
            if (!is_array(t) && !is_map(t)) compile_error(n->line, "cannot index %s", type_str(t));
            require(n->b, is_map(t) ? type_info(t)->key : TY_INT, "index");
            return n->type = type_info(t)->elem;
        }
        case N_ASSIGN: {
            Type t = expr(n->a, TY_NONE);
            if (n->a->kind == N_VAR && n->a->sym->is_const)
                compile_error(n->line, "cannot assign to const '%.*s'", n->a->name_len, n->a->name);
            if (n->op == T_ASSIGN) require(n->b, t, "assigned value");
            else binary_type(n, n->op, t, value_of(n->b, t));
            return n->type = t;
        }
        case N_UNARY: {
            Type t = value_of(n->a, hint);
            if (n->op == T_NOT && t != TY_BOOL) compile_error(n->line, "'!' needs a bool");
            if (n->op == T_MINUS && t != TY_INT && t != TY_FLOAT)
                compile_error(n->line, "'-' needs a number");
            return n->type = t;
        }
        case N_BINARY: {
            Type a = value_of(n->a, TY_NONE);
            Type b = value_of(n->b, a);
            return n->type = binary_type(n, n->op, a, b);
        }
        case N_LOGICAL:
            require(n->a, TY_BOOL, "left side");
            require(n->b, TY_BOOL, "right side");
            return n->type = TY_BOOL;
        case N_CALL: return n->type = call(n, hint);
        default: compile_error(n->line, "internal: not an expression");
    }
    return TY_NONE;
}

static void loop_body(Node *body) {
    ctx->loop_depth++;
    stmt(body);
    ctx->loop_depth--;
}

static void stmt(Node *n) {
    switch (n->kind) {
        case N_LET: {
            Type t = value_of(n->a, n->declared);
            if (n->declared != TY_NONE && n->declared != t)
                compile_error(n->line, "declared %s but value is %s",
                              type_str(n->declared), type_str(t));
            n->sym = declare(n->name, n->name_len, t, n->op == T_CONST, n->line);
            break;
        }
        case N_EXPR: expr(n->a, TY_NONE); break;
        case N_BLOCK:
            begin_scope();
            for (int i = 0; i < n->count; i++) stmt(n->items[i]);
            end_scope();
            break;
        case N_IF:
            require(n->a, TY_BOOL, "condition");
            stmt(n->b);
            if (n->c) stmt(n->c);
            break;
        case N_WHILE:
            require(n->a, TY_BOOL, "condition");
            loop_body(n->b);
            break;
        case N_FOR:
            begin_scope();
            if (n->a) stmt(n->a);
            if (n->b) require(n->b, TY_BOOL, "condition");
            if (n->c) stmt(n->c);
            loop_body(n->d);
            end_scope();
            break;
        case N_FOR_IN: {
            begin_scope();
            Type t = value_of(n->a, TY_NONE);
            if (is_map(t)) t = type_array(type_info(t)->key); /* loops over the keys */
            else if (!is_array(t)) compile_error(n->line, "'for in' needs an array or a map");
            n->iter = declare(" it", 3, t, true, n->line);
            n->index = declare(" ix", 3, TY_INT, false, n->line);
            n->sym = declare(n->name, n->name_len, type_info(t)->elem, false, n->line);
            loop_body(n->d);
            end_scope();
            break;
        }
        case N_BREAK: case N_CONTINUE:
            if (!ctx->loop_depth) compile_error(n->line, "break/continue outside a loop");
            break;
        case N_RETURN:
            if (!ctx->parent) compile_error(n->line, "return outside a function");
            if (ctx->fn->declared == TY_VOID) {
                if (n->a) compile_error(n->line, "a void function cannot return a value");
            } else {
                if (!n->a) compile_error(n->line, "missing return value");
                require(n->a, ctx->fn->declared, "return value");
            }
            break;
        default: compile_error(n->line, "internal: not a statement");
    }
}

static bool always_returns(Node *n) {
    if (n->kind == N_RETURN) return true;
    if (n->kind == N_IF) return n->c && always_returns(n->b) && always_returns(n->c);
    if (n->kind == N_BLOCK)
        for (int i = 0; i < n->count; i++)
            if (always_returns(n->items[i])) return true;
    return false;
}

static void check_function(Node *f) {
    Context inner = { 0 };
    inner.parent = ctx;
    inner.fn = f;
    inner.scope = 1;
    ctx = &inner;
    for (int i = 0; i < f->count; i++) {
        Node *p = f->items[i];
        p->sym = declare(p->name, p->name_len, p->declared, false, p->line);
    }
    stmt(f->a);
    if (f->declared != TY_VOID && !always_returns(f->a))
        compile_error(f->line, "'%.*s' must return a value on every path", f->name_len, f->name);
    ctx = inner.parent;
}

Program check_program(Node *root) {
    for (Type t = TY_PRIMITIVES; t < type_count(); t++)
        if (is_struct(t) && !type_info(t)->defined)
            compile_error(type_info(t)->line, "unknown type '%s'", type_str(t));

    Node *script = xmalloc(sizeof *script);
    memset(script, 0, sizeof *script);
    script->kind = N_FN;
    script->declared = TY_VOID;
    script->name = "script";
    script->name_len = 6;
    script->a = root;

    functions = xmalloc(sizeof(Node *) * (root->count + 1));
    functions[0] = script;
    function_count = 1;
    for (int i = 0; i < root->count; i++) {
        Node *f = root->items[i];
        if (f->kind != N_FN) continue;
        for (int j = 1; j < function_count; j++)
            if (same(f->name, f->name_len, functions[j]->name, functions[j]->name_len))
                compile_error(f->line, "function '%.*s' is already defined", f->name_len, f->name);
        if (function_count > UINT16_MAX) compile_error(f->line, "too many functions");
        functions[function_count++] = f;
    }

    /* source order: a function sees only the globals declared above it */
    static Context top;
    top.fn = script;
    ctx = &top;
    for (int i = 0; i < root->count; i++) {
        if (root->items[i]->kind == N_FN) check_function(root->items[i]);
        else stmt(root->items[i]);
    }
    Program p = { functions, function_count, global_count };
    return p;
}
