/* Suma virtual machine (stack based) with a mark-and-sweep GC */
#include "suma.h"
#include <inttypes.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <stdarg.h>

#define STACK_MAX (64 * 1024)
#define FRAMES_MAX 2000
#ifndef GC_MIN
#define GC_MIN (1024 * 1024)
#endif

typedef struct { Function *fn; uint8_t *ip; Value *base; } Frame;

static Value stack[STACK_MAX];
static Value *sp = stack;
static Frame frames[FRAMES_MAX];
static int frame_count;
static Value *globals;
static Module *mod;

static ObjString *objects;
static size_t allocated, next_gc = GC_MIN;

ObjString *string_new(const char *chars, int length) {
    size_t size = sizeof(ObjString) + (size_t)length + 1;
    ObjString *s = xmalloc(size);
    s->next = objects;
    s->marked = false;
    s->length = length;
    if (chars) memcpy(s->chars, chars, length);
    s->chars[length] = '\0';
    objects = s;
    allocated += size;
    return s;
}

static void mark(Value v) { if (v.tag == V_STRING) v.as.s->marked = true; }

/* Call only while every live value is still reachable from the roots. */
static void maybe_collect(void) {
    if (allocated < next_gc) return;
    for (Value *v = stack; v < sp; v++) mark(*v);
    for (int i = 0; i < mod->global_count; i++) mark(globals[i]);
    for (int i = 0; i < mod->function_count; i++) {
        Chunk *c = &mod->functions[i].chunk;
        for (int j = 0; j < c->const_count; j++) mark(c->constants[j]);
    }
    ObjString **link = &objects;
    while (*link) {
        ObjString *s = *link;
        if (s->marked) { s->marked = false; link = &s->next; continue; }
        *link = s->next;
        allocated -= sizeof(ObjString) + (size_t)s->length + 1;
        free(s);
    }
    next_gc = allocated * 2 > GC_MIN ? allocated * 2 : GC_MIN;
}

static void runtime_error(const char *fmt, ...) {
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
        fprintf(stderr, "  [line %d] in %s\n", f->fn->chunk.lines[at], f->fn->name);
    }
    exit(70);
}

static void push(Value v) {
    if (sp >= stack + STACK_MAX) runtime_error("stack overflow");
    *sp++ = v;
}
static Value pop(void) { return *--sp; }

static Value int_v(int64_t i) { Value v = { V_INT, { .i = i } }; return v; }
static Value float_v(double f) { Value v = { V_FLOAT, { .f = f } }; return v; }
static Value bool_v(bool b) { Value v = { V_BOOL, { .i = 0 } }; v.as.b = b; return v; }
static Value str_v(ObjString *s) { Value v = { V_STRING, { .s = s } }; return v; }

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

static bool equal(Value a, Value b) {
    switch (a.tag) {
        case V_INT: return a.as.i == b.as.i;
        case V_FLOAT: return a.as.f == b.as.f;
        case V_BOOL: return a.as.b == b.as.b;
        case V_STRING:
            return a.as.s->length == b.as.s->length &&
                   memcmp(a.as.s->chars, b.as.s->chars, a.as.s->length) == 0;
        default: return true;
    }
}

/* writes the text form of a non-string value */
static int format(Value v, char *buf, size_t size) {
    if (v.tag == V_INT) return snprintf(buf, size, "%" PRId64, v.as.i);
    if (v.tag == V_BOOL) return snprintf(buf, size, "%s", v.as.b ? "true" : "false");
    int n = snprintf(buf, size, "%.14g", v.as.f);
    if (isfinite(v.as.f) && !strpbrk(buf, ".e")) n += snprintf(buf + n, size - n, ".0");
    return n;
}

static void builtin(Builtin id, int argc) {
    Value *args = sp - argc;
    Value result = {0};
    char buf[64];
    switch (id) {
        case BI_PRINT:
            for (int i = 0; i < argc; i++) {
                if (i) putchar(' ');
                if (args[i].tag == V_STRING)
                    fwrite(args[i].as.s->chars, 1, args[i].as.s->length, stdout);
                else { format(args[i], buf, sizeof buf); fputs(buf, stdout); }
            }
            putchar('\n');
            break;
        case BI_STR:
            if (args[0].tag == V_STRING) result = args[0];
            else {
                int n = format(args[0], buf, sizeof buf);
                maybe_collect();
                result = str_v(string_new(buf, n));
            }
            break;
        case BI_LEN: { /* counts Unicode code points, not bytes */
            int64_t n = 0;
            for (int i = 0; i < args[0].as.s->length; i++)
                if (((unsigned char)args[0].as.s->chars[i] & 0xC0) != 0x80) n++;
            result = int_v(n);
            break;
        }
        case BI_INT:
        case BI_FLOAT: {
            Value v = args[0];
            if (v.tag == V_STRING) {
                const char *s = v.as.s->chars;
                char *end;
                errno = 0;
                if (id == BI_INT) v = int_v(strtoll(s, &end, 10));
                else v = float_v(strtod(s, &end));
                if (end == s || *end || errno == ERANGE)
                    runtime_error("cannot convert \"%s\" to a number", s);
            }
            if (id == BI_FLOAT)
                result = v.tag == V_INT ? float_v((double)v.as.i) : v;
            else if (v.tag == V_FLOAT) {
                if (!(v.as.f >= -9223372036854775808.0 && v.as.f < 9223372036854775808.0))
                    runtime_error("float is out of int range");
                result = int_v((int64_t)v.as.f);
            } else result = v;
            break;
        }
        case BI_CLOCK: result = float_v((double)clock() / CLOCKS_PER_SEC); break;
        default: runtime_error("unknown built-in");
    }
    sp = args;
    push(result);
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
                maybe_collect(); /* operands are still on the stack */
                ObjString *a = sp[-2].as.s, *b = sp[-1].as.s;
                if (a->length > (1 << 29) || b->length > (1 << 29))
                    runtime_error("string is too long");
                ObjString *s = string_new(NULL, a->length + b->length);
                memcpy(s->chars, a->chars, a->length);
                memcpy(s->chars + a->length, b->chars, b->length);
                sp -= 2;
                push(str_v(s));
                break;
            }
            case OP_NOT: sp[-1].as.b = !sp[-1].as.b; break;
            case OP_EQ: case OP_NE: {
                bool negate = f->ip[-1] == OP_NE;
                Value b = pop(), a = pop();
                push(bool_v(equal(a, b) != negate));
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
                builtin(id, argc);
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
