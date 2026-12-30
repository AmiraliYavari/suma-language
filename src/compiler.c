/* Suma code generator: typed AST -> bytecode */
#include "suma.h"

typedef struct Loop {
    struct Loop *outer;
    int *breaks, *continues;
    int break_count, continue_count;
} Loop;

static Chunk *chunk;
static Loop *loop;

static void emit(uint8_t byte, int line) {
    if (chunk->count == chunk->capacity) {
        chunk->capacity = chunk->capacity ? chunk->capacity * 2 : 64;
        chunk->code = xrealloc(chunk->code, chunk->capacity);
        chunk->lines = xrealloc(chunk->lines, sizeof(int) * chunk->capacity);
    }
    chunk->code[chunk->count] = byte;
    chunk->lines[chunk->count++] = line;
}

static void emit16(int v, int line) { emit((v >> 8) & 0xff, line); emit(v & 0xff, line); }

static void constant(Value v, int line) {
    if (chunk->const_count > UINT16_MAX) compile_error(line, "too many constants in one function");
    if (chunk->const_count == chunk->const_capacity) {
        chunk->const_capacity = chunk->const_capacity ? chunk->const_capacity * 2 : 16;
        chunk->constants = xrealloc(chunk->constants, sizeof(Value) * chunk->const_capacity);
    }
    chunk->constants[chunk->const_count] = v;
    emit(OP_CONST, line);
    emit16(chunk->const_count++, line);
}

static int jump(uint8_t op, int line) {
    emit(op, line);
    emit16(0, line);
    return chunk->count - 2;
}

static void patch(int at) {
    int offset = chunk->count - at - 2;
    if (offset > UINT16_MAX) compile_error(chunk->lines[at], "jump is too large");
    chunk->code[at] = (offset >> 8) & 0xff;
    chunk->code[at + 1] = offset & 0xff;
}

static void loop_back(int start, int line) {
    emit(OP_LOOP, line);
    int offset = chunk->count - start + 2;
    if (offset > UINT16_MAX) compile_error(line, "loop body is too large");
    emit16(offset, line);
}

static void gen(Node *n);
static void for_in(Node *n);

static void variable(Symbol *s, bool set, int line) {
    if (s->is_global) {
        emit(set ? OP_SET_GLOBAL : OP_GET_GLOBAL, line);
        emit16(s->slot, line);
    } else {
        emit(set ? OP_SET_LOCAL : OP_GET_LOCAL, line);
        emit(s->slot, line);
    }
}

static void arithmetic(TokenType token, Type t, int line) {
    bool f = t == TY_FLOAT;
    OpCode op;
    switch (token) {
        case T_PLUS: op = t == TY_STRING ? OP_CONCAT : f ? OP_ADD_F : OP_ADD_I; break;
        case T_MINUS: op = f ? OP_SUB_F : OP_SUB_I; break;
        case T_STAR: op = f ? OP_MUL_F : OP_MUL_I; break;
        case T_SLASH: op = f ? OP_DIV_F : OP_DIV_I; break;
        case T_PERCENT: op = OP_MOD_I; break;
        case T_EQ: op = OP_EQ; break;
        case T_NE: op = OP_NE; break;
        case T_LT: op = f ? OP_LT_F : OP_LT_I; break;
        case T_LE: op = f ? OP_LE_F : OP_LE_I; break;
        case T_GT: op = f ? OP_GT_F : OP_GT_I; break;
        default: op = f ? OP_GE_F : OP_GE_I; break;
    }
    emit(op, line);
}

static void assign(Node *n) {
    Node *target = n->a;
    bool compound = n->op != T_ASSIGN;
    if (target->kind == N_VAR) {
        if (compound) variable(target->sym, false, n->line);
        gen(n->b);
        if (compound) arithmetic(n->op, n->type, n->line);
        variable(target->sym, true, n->line);
    } else if (target->kind == N_FIELD) {
        gen(target->a);
        if (compound) {
            emit(OP_DUP, n->line);
            emit(OP_GET_FIELD, n->line); emit(target->slot, n->line);
        }
        gen(n->b);
        if (compound) arithmetic(n->op, n->type, n->line);
        emit(OP_SET_FIELD, n->line); emit(target->slot, n->line);
    } else { /* a[i] op= v evaluates a and i once */
        gen(target->a);
        gen(target->b);
        if (compound) { emit(OP_DUP2, n->line); emit(OP_GET_INDEX, n->line); }
        gen(n->b);
        if (compound) arithmetic(n->op, n->type, n->line);
        emit(OP_SET_INDEX, n->line);
    }
}

static void loop_body(Node *cond, Node *body, Node *step, int line) {
    Loop current = { loop, NULL, NULL, 0, 0 };
    loop = &current;
    int start = chunk->count, exit_jump = -1;
    if (cond) { gen(cond); exit_jump = jump(OP_JUMP_IF_FALSE, line); }
    gen(body);
    for (int i = 0; i < current.continue_count; i++) patch(current.continues[i]);
    if (step) gen(step);
    loop_back(start, line);
    if (exit_jump >= 0) patch(exit_jump);
    for (int i = 0; i < current.break_count; i++) patch(current.breaks[i]);
    free(current.breaks);
    free(current.continues);
    loop = current.outer;
}

/* hidden locals hold the array and the position */
static void for_in(Node *n) {
    Loop current = { loop, NULL, NULL, 0, 0 };
    int line = n->line;
    gen(n->a);
    if (is_map(n->a->type)) { emit(OP_BUILTIN, line); emit(BI_KEYS, line); emit(1, line); }
    variable(n->iter, true, line);
    emit(OP_POP, line);
    constant(int_v(0), line);
    variable(n->index, true, line);
    emit(OP_POP, line);
    loop = &current;
    int start = chunk->count;
    variable(n->index, false, line);
    variable(n->iter, false, line);
    emit(OP_BUILTIN, line); emit(BI_LEN, line); emit(1, line);
    emit(OP_LT_I, line);
    int exit_jump = jump(OP_JUMP_IF_FALSE, line);
    variable(n->iter, false, line);
    variable(n->index, false, line);
    emit(OP_GET_INDEX, line);
    variable(n->sym, true, line);
    emit(OP_POP, line);
    gen(n->d);
    for (int i = 0; i < current.continue_count; i++) patch(current.continues[i]);
    variable(n->index, false, line);
    constant(int_v(1), line);
    emit(OP_ADD_I, line);
    variable(n->index, true, line);
    emit(OP_POP, line);
    loop_back(start, line);
    patch(exit_jump);
    for (int i = 0; i < current.break_count; i++) patch(current.breaks[i]);
    free(current.breaks);
    free(current.continues);
    loop = current.outer;
}

static void add_jump(int **list, int *count, int at) {
    *list = xrealloc(*list, sizeof(int) * (*count + 1));
    (*list)[(*count)++] = at;
}

static void gen(Node *n) {
    Value v = {0};
    switch (n->kind) {
        case N_INT: v.tag = V_INT; v.as.i = n->ival; constant(v, n->line); break;
        case N_FLOAT: v.tag = V_FLOAT; v.as.f = n->fval; constant(v, n->line); break;
        case N_BOOL: v.tag = V_BOOL; v.as.b = n->ival; constant(v, n->line); break;
        case N_STRING:
            constant(obj_v(string_new(n->sval, n->sval_len)), n->line);
            break;
        case N_VAR: variable(n->sym, false, n->line); break;
        case N_ASSIGN: assign(n); break;
        case N_ARRAY:
            for (int i = 0; i < n->count; i++) {
                gen(n->items[i]);
            }
            emit(OP_ARRAY, n->line);
            emit16(n->count, n->line);
            break;
        case N_MAP:
            for (int i = 0; i < n->count; i++) gen(n->items[i]);
            emit(OP_MAP, n->line);
            emit16(n->count / 2, n->line);
            break;
        case N_STRUCT:
            emit(OP_STRUCT, n->line);
            emit16(n->type, n->line);
            for (int i = 0; i < n->count; i++) {
                emit(OP_DUP, n->line);
                gen(n->items[i]->a);
                emit(OP_SET_FIELD, n->line); emit(n->items[i]->slot, n->line);
                emit(OP_POP, n->line);
            }
            break;
        case N_FIELD: gen(n->a); emit(OP_GET_FIELD, n->line); emit(n->slot, n->line); break;
        case N_INDEX: gen(n->a); gen(n->b); emit(OP_GET_INDEX, n->line); break;
        case N_UNARY:
            gen(n->a);
            emit(n->op == T_NOT ? OP_NOT : n->type == TY_FLOAT ? OP_NEG_F : OP_NEG_I, n->line);
            break;
        case N_BINARY:
            gen(n->a);
            gen(n->b);
            arithmetic(n->op, n->a->type, n->line);
            break;
        case N_LOGICAL: { /* short circuit */
            gen(n->a);
            int no = jump(OP_JUMP_IF_FALSE, n->line);
            v.tag = V_BOOL;
            if (n->op == T_AND) gen(n->b);
            else { v.as.b = true; constant(v, n->line); }
            int end = jump(OP_JUMP, n->line);
            patch(no);
            if (n->op == T_AND) { v.as.b = false; constant(v, n->line); }
            else gen(n->b);
            patch(end);
            break;
        }
        case N_CALL:
            for (int i = 0; i < n->count; i++) gen(n->items[i]);
            if (n->builtin) { emit(OP_BUILTIN, n->line); emit(n->builtin - 1, n->line); }
            else { emit(OP_CALL, n->line); emit16(n->slot, n->line); }
            emit(n->count, n->line);
            break;
        case N_LET:
            gen(n->a);
            variable(n->sym, true, n->line);
            emit(OP_POP, n->line);
            break;
        case N_EXPR: gen(n->a); emit(OP_POP, n->line); break;
        case N_BLOCK:
            for (int i = 0; i < n->count; i++)
                if (n->items[i]->kind != N_FN) gen(n->items[i]);
            break;
        case N_IF: {
            gen(n->a);
            int no = jump(OP_JUMP_IF_FALSE, n->line);
            gen(n->b);
            if (n->c) {
                int end = jump(OP_JUMP, n->line);
                patch(no);
                gen(n->c);
                patch(end);
            } else patch(no);
            break;
        }
        case N_WHILE: loop_body(n->a, n->b, NULL, n->line); break;
        case N_FOR:
            if (n->a) gen(n->a);
            loop_body(n->b, n->d, n->c, n->line);
            break;
        case N_FOR_IN: for_in(n); break;
        case N_BREAK:
            add_jump(&loop->breaks, &loop->break_count, jump(OP_JUMP, n->line));
            break;
        case N_CONTINUE:
            add_jump(&loop->continues, &loop->continue_count, jump(OP_JUMP, n->line));
            break;
        case N_RETURN:
            if (n->a) gen(n->a);
            else constant(v, n->line);
            emit(OP_RETURN, n->line);
            break;
        case N_FN: break;
    }
}

Module compile_program(Program program) {
    Module m = { xmalloc(sizeof(Function) * program.function_count),
                 program.function_count, program.global_count };
    memset(m.functions, 0, sizeof(Function) * program.function_count);
    for (int i = 0; i < program.function_count; i++) {
        Node *f = program.functions[i];
        Function *out = &m.functions[i];
        out->name = xmalloc(f->name_len + 1);
        memcpy(out->name, f->name, f->name_len);
        out->name[f->name_len] = '\0';
        out->arity = f->count;
        out->max_locals = f->max_locals;
        chunk = &out->chunk;
        loop = NULL;
        gen(f->a);
        Value nil = {0};
        constant(nil, f->line);
        emit(OP_RETURN, f->line);
    }
    return m;
}
