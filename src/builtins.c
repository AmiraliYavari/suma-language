/* Suma built-in functions. args stay on the VM stack, so they are GC roots. */
#include "suma.h"
#include <errno.h>
#include <time.h>

static Value new_string(Buffer *b) {
    Value v = obj_v(string_new(b->data, (int)b->len));
    free(b->data);
    return v;
}

static Value to_number(Builtin id, Value v) {
    if (v.tag == V_OBJ) {
        const char *s = AS_STRING(v)->chars;
        char *end;
        errno = 0;
        if (id == BI_INT) v = int_v(strtoll(s, &end, 10));
        else v = float_v(strtod(s, &end));
        if (end == s || *end || errno == ERANGE)
            runtime_error("cannot convert \"%s\" to a number", s);
    }
    if (id == BI_FLOAT) return v.tag == V_INT ? float_v((double)v.as.i) : v;
    if (v.tag == V_FLOAT) {
        if (!(v.as.f >= -9223372036854775808.0 && v.as.f < 9223372036854775808.0))
            runtime_error("float is out of int range");
        return int_v((int64_t)v.as.f);
    }
    return v;
}

Value builtin_call(Builtin id, Value *args, int argc) {
    Value nil = {0};
    switch (id) {
        case BI_PRINT: {
            Buffer b = {0};
            for (int i = 0; i < argc; i++) {
                if (i) buffer_add(&b, " ", 1);
                value_format(&b, args[i]);
            }
            buffer_add(&b, "\n", 1);
            fwrite(b.data, 1, b.len, stdout);
            free(b.data);
            return nil;
        }
        case BI_STR: {
            Buffer b = {0};
            vm_collect();
            value_format(&b, args[0]);
            return new_string(&b);
        }
        case BI_INT:
        case BI_FLOAT: return to_number(id, args[0]);
        case BI_LEN: {
            if (args[0].as.o->kind == O_ARRAY) return int_v(AS_ARRAY(args[0])->count);
            int64_t n = 0; /* Unicode code points, not bytes */
            for (int i = 0; i < AS_STRING(args[0])->length; i++)
                if (((unsigned char)AS_STRING(args[0])->chars[i] & 0xC0) != 0x80) n++;
            return int_v(n);
        }
        case BI_CLOCK: return float_v((double)clock() / CLOCKS_PER_SEC);
        case BI_PUSH: array_push(AS_ARRAY(args[0]), args[1]); return nil;
        case BI_POP: {
            ObjArray *a = AS_ARRAY(args[0]);
            if (!a->count) runtime_error("pop from an empty array");
            return a->items[--a->count];
        }
        case BI_RANGE: {
            int64_t from = args[0].as.i, to = args[1].as.i;
            if (to > from && (uint64_t)to - (uint64_t)from > 50000000)
                runtime_error("range is too large");
            vm_collect();
            ObjArray *a = array_new();
            for (int64_t i = from; i < to; i++) array_push(a, int_v(i));
            return obj_v(a);
        }
        default: runtime_error("unknown built-in");
    }
    return nil;
}
