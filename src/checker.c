/* Suma semantic analysis: name resolution and static type checking */
#include "suma.h"

typedef struct { const char *name; int len, depth, slot; Type type; bool is_const; } Symbol;

static Symbol *globals;
static int global_count;
static Symbol locals[MAX_LOCALS];
static int local_count, scope, loop_depth;
static Node *current;          /* function being checked */
static Node **functions;
static int function_count;

static const char *type_str(Type t) {
    static const char *names[] = { "?", "void", "int", "float", "bool", "string" };
    return names[t];
}

static bool same(const char *a, int al, const char *b, int bl) {
    return al == bl && memcmp(a, b, al) == 0;
}

static Builtin builtin_of(const char *s, int n) {
    static const char *names[] = { "print", "str", "int", "float", "len", "clock" };
    for (int i = 0; i < 6; i++)
        if (same(s, n, names[i], (int)strlen(names[i]))) return (Builtin)(i + 1);
    return BI_NONE;
}

static Type expr(Node *n);
static void stmt(Node *n);

static Type value_of(Node *n) {
    Type t = expr(n);
    if (t == TY_VOID) compile_error(n->line, "this expression has no value");
    return t;
}

static void require(Node *n, Type want, const char *what) {
    Type got = expr(n);
    if (got != want)
        compile_error(n->line, "%s must be %s, got %s", what, type_str(want), type_str(got));
}

static Symbol *lookup(Node *n, bool *is_global) {
    for (int i = local_count - 1; i >= 0; i--)
        if (same(n->name, n->name_len, locals[i].name, locals[i].len)) {
            *is_global = false;
            return &locals[i];
        }
    for (int i = 0; i < global_count; i++)
        if (same(n->name, n->name_len, globals[i].name, globals[i].len)) {
            *is_global = true;
            return &globals[i];
        }
    compile_error(n->line, "undefined variable '%.*s'", n->name_len, n->name);
    return NULL;
}

static void declare(Node *n, Type type) {
    bool global = current == functions[0] && scope == 0;
    Symbol s = { n->name, n->name_len, scope, 0, type, n->is_const };
    if (global) {
        for (int i = 0; i < global_count; i++)
            if (same(s.name, s.len, globals[i].name, globals[i].len))
                compile_error(n->line, "'%.*s' is already declared", s.len, s.name);
        if (global_count > UINT16_MAX) compile_error(n->line, "too many global variables");
        globals = xrealloc(globals, sizeof(Symbol) * (global_count + 1));
        s.slot = global_count;
        globals[global_count++] = s;
    } else {
        for (int i = local_count - 1; i >= 0 && locals[i].depth == scope; i--)
            if (same(s.name, s.len, locals[i].name, locals[i].len))
                compile_error(n->line, "'%.*s' is already declared in this scope", s.len, s.name);
        if (local_count == MAX_LOCALS) compile_error(n->line, "too many local variables");
        s.slot = local_count;
        locals[local_count++] = s;
        if (local_count > current->max_locals) current->max_locals = local_count;
    }
    n->slot = s.slot;
    n->is_global = global;
}

static void begin_scope(void) { scope++; }
static void end_scope(void) {
    scope--;
    while (local_count > 0 && locals[local_count - 1].depth > scope) local_count--;
}

static Type call(Node *n) {
    Builtin bi = builtin_of(n->name, n->name_len);
    if (bi != BI_NONE) {
        n->builtin = bi;
        if (bi == BI_PRINT) {
            if (n->count > 255) compile_error(n->line, "too many arguments");
            for (int i = 0; i < n->count; i++) value_of(n->items[i]);
            return TY_VOID;
        }
        int arity = bi == BI_CLOCK ? 0 : 1;
        if (n->count != arity)
            compile_error(n->line, "'%.*s' expects %d argument(s)", n->name_len, n->name, arity);
        if (bi == BI_CLOCK) return TY_FLOAT;
        Type t = value_of(n->items[0]);
        if (bi == BI_STR) return TY_STRING;
        if (bi == BI_LEN) {
            if (t != TY_STRING) compile_error(n->line, "len expects a string");
            return TY_INT;
        }
        if (t == TY_BOOL) compile_error(n->line, "cannot convert bool to a number");
        return bi == BI_INT ? TY_INT : TY_FLOAT;
    }
    for (int i = 1; i < function_count; i++) {
        Node *f = functions[i];
        if (!same(n->name, n->name_len, f->name, f->name_len)) continue;
        if (n->count != f->count)
            compile_error(n->line, "'%.*s' expects %d argument(s), got %d",
                          n->name_len, n->name, f->count, n->count);
        for (int j = 0; j < n->count; j++) require(n->items[j], f->items[j]->declared, "argument");
        n->slot = i;
        return f->declared;
    }
    compile_error(n->line, "undefined function '%.*s'", n->name_len, n->name);
    return TY_NONE;
}

static Type binary(Node *n) {
    Type a = value_of(n->a), b = value_of(n->b);
    if (a != b)
        compile_error(n->line, "type mismatch: %s and %s (convert with int(), float() or str())",
                      type_str(a), type_str(b));
    bool number = a == TY_INT || a == TY_FLOAT;
    switch (n->op) {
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

static Type expr(Node *n) {
    bool global;
    Symbol *s;
    switch (n->kind) {
        case N_INT: return n->type = TY_INT;
        case N_FLOAT: return n->type = TY_FLOAT;
        case N_BOOL: return n->type = TY_BOOL;
        case N_STRING: return n->type = TY_STRING;
        case N_VAR:
            s = lookup(n, &global);
            n->slot = s->slot;
            n->is_global = global;
            return n->type = s->type;
        case N_ASSIGN:
            s = lookup(n, &global);
            if (s->is_const)
                compile_error(n->line, "cannot assign to const '%.*s'", n->name_len, n->name);
            n->slot = s->slot;
            n->is_global = global;
            require(n->a, s->type, "assigned value");
            return n->type = s->type;
        case N_UNARY: {
            Type t = value_of(n->a);
            if (n->op == T_NOT && t != TY_BOOL) compile_error(n->line, "'!' needs a bool");
            if (n->op == T_MINUS && t != TY_INT && t != TY_FLOAT)
                compile_error(n->line, "'-' needs a number");
            return n->type = t;
        }
        case N_BINARY: return n->type = binary(n);
        case N_LOGICAL:
            require(n->a, TY_BOOL, "left side");
            require(n->b, TY_BOOL, "right side");
            return n->type = TY_BOOL;
        case N_CALL: return n->type = call(n);
        default: compile_error(n->line, "internal: not an expression");
    }
    return TY_NONE;
}

static void stmt(Node *n) {
    switch (n->kind) {
        case N_LET: {
            Type t = value_of(n->a);
            if (n->declared != TY_NONE && n->declared != t)
                compile_error(n->line, "declared %s but value is %s",
                              type_str(n->declared), type_str(t));
            declare(n, t);
            break;
        }
        case N_EXPR: expr(n->a); break;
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
            loop_depth++;
            stmt(n->b);
            loop_depth--;
            break;
        case N_FOR:
            begin_scope();
            if (n->a) stmt(n->a);
            if (n->b) require(n->b, TY_BOOL, "condition");
            if (n->c) stmt(n->c);
            loop_depth++;
            stmt(n->d);
            loop_depth--;
            end_scope();
            break;
        case N_BREAK: case N_CONTINUE:
            if (!loop_depth) compile_error(n->line, "break/continue outside a loop");
            break;
        case N_RETURN:
            if (current == functions[0]) compile_error(n->line, "return outside a function");
            if (current->declared == TY_VOID) {
                if (n->a) compile_error(n->line, "a void function cannot return a value");
            } else {
                if (!n->a) compile_error(n->line, "missing return value");
                require(n->a, current->declared, "return value");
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
    current = f;
    local_count = 0;
    scope = 1;
    for (int i = 0; i < f->count; i++) declare(f->items[i], f->items[i]->declared);
    stmt(f->a);
    if (f->declared != TY_VOID && !always_returns(f->a))
        compile_error(f->line, "'%.*s' must return a value on every path", f->name_len, f->name);
    current = functions[0];
    local_count = 0;
    scope = 0;
}

Program check_program(Node *root) {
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
        if (builtin_of(f->name, f->name_len) != BI_NONE)
            compile_error(f->line, "'%.*s' is a built-in function", f->name_len, f->name);
        for (int j = 1; j < function_count; j++)
            if (same(f->name, f->name_len, functions[j]->name, functions[j]->name_len))
                compile_error(f->line, "function '%.*s' is already defined", f->name_len, f->name);
        if (function_count > UINT16_MAX) compile_error(f->line, "too many functions");
        functions[function_count++] = f;
    }

    /* source order: a function sees only the globals declared above it */
    current = script;
    scope = local_count = loop_depth = global_count = 0;
    for (int i = 0; i < root->count; i++) {
        if (root->items[i]->kind == N_FN) check_function(root->items[i]);
        else stmt(root->items[i]);
    }
    Program p = { functions, function_count, global_count };
    return p;
}
