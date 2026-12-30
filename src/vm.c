/* Suma virtual machine (stack based) with a mark-and-sweep GC */
#include "suma.h"
#include <stdarg.h>

#define STACK_MAX (64 * 1024)
#define FRAMES_MAX 2000

typedef struct { Function *fn; uint8_t *ip; Value *base; } Frame;

static Value stack[STACK_MAX];
static Value *sp = stack;
static Frame frames[FRAMES_MAX];
static int frame_count;
static Value *globals;
static Module *mod;

void runtime_error(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    fflush(stdout);
    fputs("runtime error: ", stderr);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
    va_end(args);
    int shown = 0;
    for (int i = frame_count - 1; i >= 0 && shown < 10; i--, shown++) {
        Frame *f = &frames[i];
        int at = (int)(f->ip - f->fn->chunk.code) - 1;
        fprintf(stderr, "  [%s] in %s\n", location(f->fn->chunk.lines[at]), f->fn->name);
    }
    exit(70);
}

void vm_collect(void) {
    if (!gc_due()) return;
    for (Value *v = stack; v < sp; v++) gc_mark(*v);
    for (int i = 0; i < mod->global_count; i++) gc_mark(globals[i]);
    for (int i = 0; i < mod->function_count; i++) {
        Chunk *c = &mod->functions[i].chunk;
        for (int j = 0; j < c->const_count; j++) gc_mark(c->constants[j]);
    }
    gc_sweep();
}

static void push(Value v) {
    if (sp >= stack + STACK_MAX) runtime_error("stack overflow");
    *sp++ = v;
}
static Value pop(void) { return *--sp; }

static void call(int index) {
    Function *fn = &mod->functions[index];
    if (frame_count == FRAMES_MAX) runtime_error("stack overflow (recursion too deep)");
    Value *base = sp - fn->arity;
    if (base + fn->max_locals >= stack + STACK_MAX) runtime_error("stack overflow");
    Value nil = {0};
    while (sp < base + fn->max_locals) *sp++ = nil;
    Frame f = { fn, fn->chunk.code, base };
    frames[frame_count++] = f;
}

static Value *element(Value array, Value index) {
    ObjArray *a = AS_ARRAY(array);
    if (index.as.i < 0 || index.as.i >= a->count)
        runtime_error("index %lld is out of bounds (length %d)", (long long)index.as.i, a->count);
    return &a->items[index.as.i];
}

int vm_run(Module *module) {
    mod = module;
    globals = xmalloc(sizeof(Value) * (mod->global_count + 1));
    memset(globals, 0, sizeof(Value) * (mod->global_count + 1));
    call(0);
    Frame *f = &frames[0];

#define READ() (*f->ip++)
#define READ16() (f->ip += 2, (uint16_t)((f->ip[-2] << 8) | f->ip[-1]))
/* integer math wraps around (two's complement) instead of being undefined */
#define INT_OP(op) do { int64_t b = pop().as.i, a = pop().as.i; \
        push(int_v((int64_t)((uint64_t)a op (uint64_t)b))); } while (0)
#define FLOAT_OP(op) do { double b = pop().as.f, a = pop().as.f; push(float_v(a op b)); } while (0)
#define COMPARE(field, op) do { Value b = pop(), a = pop(); \
        push(bool_v(a.as.field op b.as.field)); } while (0)

    for (;;) {
        switch (READ()) {
            case OP_CONST: { int i = READ16(); push(f->fn->chunk.constants[i]); break; }
            case OP_POP: pop(); break;
            case OP_GET_LOCAL: { int i = READ(); push(f->base[i]); break; }
            case OP_SET_LOCAL: { int i = READ(); f->base[i] = sp[-1]; break; }
            case OP_GET_GLOBAL: {
                int i = READ16();
                if (globals[i].tag == V_NIL)
                    runtime_error("global variable used before it was initialized");
                push(globals[i]);
                break;
            }
            case OP_SET_GLOBAL: { int i = READ16(); globals[i] = sp[-1]; break; }
            case OP_ADD_I: INT_OP(+); break;
            case OP_SUB_I: INT_OP(-); break;
            case OP_MUL_I: INT_OP(*); break;
            case OP_DIV_I:
            case OP_MOD_I: {
                bool div = f->ip[-1] == OP_DIV_I;
                int64_t b = pop().as.i, a = pop().as.i;
                if (b == 0) runtime_error("division by zero");
                if (b == -1) push(int_v(div ? (int64_t)(0 - (uint64_t)a) : 0));
                else push(int_v(div ? a / b : a % b));
                break;
            }
            case OP_NEG_I: sp[-1].as.i = (int64_t)(0 - (uint64_t)sp[-1].as.i); break;
            case OP_ADD_F: FLOAT_OP(+); break;
            case OP_SUB_F: FLOAT_OP(-); break;
            case OP_MUL_F: FLOAT_OP(*); break;
            case OP_DIV_F: FLOAT_OP(/); break;
            case OP_NEG_F: sp[-1].as.f = -sp[-1].as.f; break;
            case OP_CONCAT: {
                vm_collect(); /* operands are still on the stack */
                ObjString *a = AS_STRING(sp[-2]), *b = AS_STRING(sp[-1]);
                if (a->length > (1 << 29) || b->length > (1 << 29))
                    runtime_error("string is too long");
                ObjString *s = string_new(NULL, a->length + b->length);
                memcpy(s->chars, a->chars, a->length);
                memcpy(s->chars + a->length, b->chars, b->length);
                sp -= 2;
                push(obj_v(s));
                break;
            }
            case OP_DUP: push(sp[-1]); break;
            case OP_DUP2: push(sp[-2]); push(sp[-2]); break;
            case OP_ARRAY: {
                int n = READ16();
                vm_collect();
                ObjArray *a = array_new();
                for (int i = 0; i < n; i++) array_push(a, sp[i - n]);
                sp -= n;
                push(obj_v(a));
                break;
            }
            case OP_STRUCT: {
                Type t = READ16();
                vm_collect();
                ObjArray *s = array_new();
                s->obj.kind = O_STRUCT;
                s->type = t;
                Value nil = {0};
                for (int i = 0; i < type_info(t)->field_count; i++) array_push(s, nil);
                push(obj_v(s));
                break;
            }
            case OP_GET_FIELD: {
                int i = READ();
                sp[-1] = AS_ARRAY(sp[-1])->items[i];
                break;
            }
            case OP_SET_FIELD: {
                int i = READ();
                Value x = pop(), s = pop();
                AS_ARRAY(s)->items[i] = x;
                push(x);
                break;
            }
            case OP_MAP: {
                int n = READ16();
                vm_collect();
                ObjMap *m = map_new();
                for (int i = 0; i < n; i++) map_set(m, sp[2 * (i - n)], sp[2 * (i - n) + 1]);
                sp -= 2 * n;
                push(obj_v(m));
                break;
            }
            case OP_GET_INDEX: {
                Value i = pop(), a = pop();
                if (a.as.o->kind == O_MAP) {
                    int at = map_find(AS_MAP(a), i);
                    if (at < 0) {
                        Buffer b = {0};
                        value_format(&b, i);
                        runtime_error("key \"%s\" is not in the map", b.data);
                    }
                    push(AS_MAP(a)->values[at]);
                } else push(*element(a, i));
                break;
            }
            case OP_SET_INDEX: {
                Value x = pop(), i = pop(), a = pop();
                if (a.as.o->kind == O_MAP) map_set(AS_MAP(a), i, x);
                else *element(a, i) = x;
                push(x);
                break;
            }
            case OP_NOT: sp[-1].as.b = !sp[-1].as.b; break;
            case OP_EQ: case OP_NE: {
                bool negate = f->ip[-1] == OP_NE;
                Value b = pop(), a = pop();
                push(bool_v(values_equal(a, b) != negate));
                break;
            }
            case OP_LT_I: COMPARE(i, <); break;
            case OP_LE_I: COMPARE(i, <=); break;
            case OP_GT_I: COMPARE(i, >); break;
            case OP_GE_I: COMPARE(i, >=); break;
            case OP_LT_F: COMPARE(f, <); break;
            case OP_LE_F: COMPARE(f, <=); break;
            case OP_GT_F: COMPARE(f, >); break;
            case OP_GE_F: COMPARE(f, >=); break;
            case OP_JUMP: { int o = READ16(); f->ip += o; break; }
            case OP_JUMP_IF_FALSE: { int o = READ16(); if (!pop().as.b) f->ip += o; break; }
            case OP_LOOP: { int o = READ16(); f->ip -= o; break; }
            case OP_CALL: {
                int i = READ16();
                f->ip++; /* skip argc, verified by the checker */
                call(i);
                f = &frames[frame_count - 1];
                break;
            }
            case OP_BUILTIN: {
                Builtin id = (Builtin)READ();
                int argc = READ();
                Value result = builtin_call(id, sp - argc, argc);
                sp -= argc;
                push(result);
                break;
            }
            case OP_RETURN: {
                Value result = pop();
                sp = f->base;
                if (--frame_count == 0) return 0;
                push(result);
                f = &frames[frame_count - 1];
                break;
            }
            default: runtime_error("bad opcode");
        }
    }
}
