/* Suma built-in functions. args stay on the VM stack, so they are GC roots.
   A built-in that allocates calls vm_collect() once, before allocating. */
#include "suma.h"
#include <errno.h>
#include <math.h>
#include <time.h>

/* signature: parameters > result. i int, f float, b bool, s string, S [string],
   v void. An empty string marks a generic built-in handled by the checker. */
const BuiltinInfo builtins[BI_COUNT] = {
    {"print", ""}, {"str", ""}, {"int", ""}, {"float", ""}, {"len", ""},
    {"clock", ">f"}, {"push", ""}, {"pop", ""}, {"range", ""},
    {"has", ""}, {"keys", ""}, {"remove", ""},
    {"input", ">s"}, {"args", ">S"}, {"exit", "i>v"}, {"assert", "bs>v"},
    {"sqrt", "f>f"}, {"pow", "ff>f"}, {"floor", "f>f"}, {"ceil", "f>f"},
    {"abs", ""}, {"min", ""}, {"max", ""}, {"random", "ii>i"}, {"sort", ""},
    {"substr", "sii>s"}, {"find", "ss>i"}, {"split", "ss>S"}, {"join", "Ss>s"},
    {"upper", "s>s"}, {"lower", "s>s"}, {"trim", "s>s"}, {"replace", "sss>s"},
    {"chr", "i>s"}, {"ord", "s>i"},
    {"read_file", "s>s"}, {"write_file", "ss>b"},
};

static int script_argc;
static char **script_argv;

void builtins_set_args(int argc, char **argv) {
    script_argc = argc;
    script_argv = argv;
}

static Value str_n(const char *s, size_t n) {
    if (n > (1 << 29)) runtime_error("string is too long");
    return obj_v(string_new(s, (int)n));
}

static Value from_buffer(Buffer *b) {
    Value v = str_n(b->data ? b->data : "", b->len);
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

/* UTF-8: byte offset of code point n (or the end of the string) */
static int offset_of(const ObjString *s, int64_t n) {
    int i = 0;
    while (i < s->length && n > 0) {
        i++;
        while (i < s->length && ((unsigned char)s->chars[i] & 0xC0) == 0x80) i++;
        n--;
    }
    return i;
}

static int64_t codepoints(const char *s, int bytes) {
    int64_t n = 0;
    for (int i = 0; i < bytes; i++)
        if (((unsigned char)s[i] & 0xC0) != 0x80) n++;
    return n;
}

static int find_bytes(const ObjString *s, const ObjString *sub, int from) {
    for (int i = from; i + sub->length <= s->length; i++)
        if (memcmp(s->chars + i, sub->chars, sub->length) == 0) return i;
    return -1;
}

static int compare(const void *x, const void *y) {
    const Value *a = x, *b = y;
    if (a->tag == V_INT) return (a->as.i > b->as.i) - (a->as.i < b->as.i);
    if (a->tag == V_FLOAT) return (a->as.f > b->as.f) - (a->as.f < b->as.f);
    const ObjString *s = AS_STRING(*a), *t = AS_STRING(*b);
    int n = s->length < t->length ? s->length : t->length;
    int c = memcmp(s->chars, t->chars, n);
    return c ? c : (s->length > t->length) - (s->length < t->length);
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
            return from_buffer(&b);
        }
        case BI_INT:
        case BI_FLOAT: return to_number(id, args[0]);
        case BI_LEN:
            if (args[0].as.o->kind == O_ARRAY) return int_v(AS_ARRAY(args[0])->count);
            if (args[0].as.o->kind == O_MAP) return int_v(AS_MAP(args[0])->count);
            return int_v(codepoints(AS_STRING(args[0])->chars, AS_STRING(args[0])->length));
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
        case BI_HAS: return bool_v(map_find(AS_MAP(args[0]), args[1]) >= 0);
        case BI_KEYS: {
            vm_collect();
            ObjArray *a = array_new();
            ObjMap *m = AS_MAP(args[0]);
            for (int i = 0; i < m->count; i++) array_push(a, m->keys[i]);
            return obj_v(a);
        }
        case BI_REMOVE: return bool_v(map_remove(AS_MAP(args[0]), args[1]));
        case BI_INPUT: {
            Buffer b = {0};
            int c;
            fflush(stdout);
            while ((c = getchar()) != EOF && c != '\n') {
                char ch = (char)c;
                buffer_add(&b, &ch, 1);
            }
            if (b.len && b.data[b.len - 1] == '\r') b.len--;
            vm_collect();
            return from_buffer(&b);
        }
        case BI_ARGS: {
            vm_collect();
            ObjArray *a = array_new();
            for (int i = 0; i < script_argc; i++)
                array_push(a, str_n(script_argv[i], strlen(script_argv[i])));
            return obj_v(a);
        }
        case BI_EXIT: fflush(stdout); exit((int)args[0].as.i);
        case BI_ASSERT:
            if (!args[0].as.b) runtime_error("assertion failed: %s", AS_STRING(args[1])->chars);
            return nil;
        case BI_SQRT: return float_v(sqrt(args[0].as.f));
        case BI_POW: return float_v(pow(args[0].as.f, args[1].as.f));
        case BI_FLOOR: return float_v(floor(args[0].as.f));
        case BI_CEIL: return float_v(ceil(args[0].as.f));
        case BI_ABS:
            if (args[0].tag == V_FLOAT) return float_v(fabs(args[0].as.f));
            return int_v(args[0].as.i < 0 ? (int64_t)(0 - (uint64_t)args[0].as.i) : args[0].as.i);
        case BI_MIN: return compare(&args[0], &args[1]) <= 0 ? args[0] : args[1];
        case BI_MAX: return compare(&args[0], &args[1]) >= 0 ? args[0] : args[1];
        case BI_RANDOM: {
            static bool seeded;
            if (!seeded) { srand((unsigned)time(NULL)); seeded = true; }
            int64_t lo = args[0].as.i, hi = args[1].as.i;
            if (hi <= lo) runtime_error("random(lo, hi) needs lo < hi");
            uint64_t r = 0;
            for (int i = 0; i < 5; i++) r = (r << 15) ^ (uint64_t)(rand() & 0x7fff);
            return int_v((int64_t)((uint64_t)lo + r % ((uint64_t)hi - (uint64_t)lo)));
        }
        case BI_SORT: {
            ObjArray *a = AS_ARRAY(args[0]);
            if (a->count > 1) qsort(a->items, a->count, sizeof(Value), compare);
            return nil;
        }
        case BI_SUBSTR: {
            ObjString *s = AS_STRING(args[0]);
            if (args[1].as.i < 0 || args[2].as.i < 0) runtime_error("substr needs positive numbers");
            int from = offset_of(s, args[1].as.i);
            int to = from;
            for (int64_t n = args[2].as.i; n > 0 && to < s->length; n--) {
                to++;
                while (to < s->length && ((unsigned char)s->chars[to] & 0xC0) == 0x80) to++;
            }
            vm_collect();
            return str_n(s->chars + from, to - from);
        }
        case BI_FIND: {
            int at = find_bytes(AS_STRING(args[0]), AS_STRING(args[1]), 0);
            return int_v(at < 0 ? -1 : codepoints(AS_STRING(args[0])->chars, at));
        }
        case BI_SPLIT: {
            ObjString *s = AS_STRING(args[0]), *sep = AS_STRING(args[1]);
            if (!sep->length) runtime_error("split separator cannot be empty");
            vm_collect();
            ObjArray *a = array_new();
            int from = 0, at;
            while ((at = find_bytes(s, sep, from)) >= 0) {
                array_push(a, str_n(s->chars + from, at - from));
                from = at + sep->length;
            }
            array_push(a, str_n(s->chars + from, s->length - from));
            return obj_v(a);
        }
        case BI_JOIN: {
            Buffer b = {0};
            ObjArray *a = AS_ARRAY(args[0]);
            vm_collect();
            for (int i = 0; i < a->count; i++) {
                if (i) buffer_add(&b, AS_STRING(args[1])->chars, AS_STRING(args[1])->length);
                buffer_add(&b, AS_STRING(a->items[i])->chars, AS_STRING(a->items[i])->length);
            }
            return from_buffer(&b);
        }
        case BI_UPPER:
        case BI_LOWER: { /* ASCII letters only */
            vm_collect();
            ObjString *s = AS_STRING(args[0]), *r = string_new(s->chars, s->length);
            for (int i = 0; i < r->length; i++) {
                char c = r->chars[i];
                if (id == BI_UPPER && c >= 'a' && c <= 'z') r->chars[i] = c - 32;
                if (id == BI_LOWER && c >= 'A' && c <= 'Z') r->chars[i] = c + 32;
            }
            return obj_v(r);
        }
        case BI_TRIM: {
            ObjString *s = AS_STRING(args[0]);
            int from = 0, to = s->length;
            while (from < to && strchr(" \t\r\n", s->chars[from])) from++;
            while (to > from && strchr(" \t\r\n", s->chars[to - 1])) to--;
            vm_collect();
            return str_n(s->chars + from, to - from);
        }
        case BI_REPLACE: {
            ObjString *s = AS_STRING(args[0]), *old = AS_STRING(args[1]), *new = AS_STRING(args[2]);
            if (!old->length) runtime_error("replace cannot search for an empty string");
            Buffer b = {0};
            int from = 0, at;
            vm_collect();
            while ((at = find_bytes(s, old, from)) >= 0) {
                buffer_add(&b, s->chars + from, at - from);
                buffer_add(&b, new->chars, new->length);
                from = at + old->length;
            }
            buffer_add(&b, s->chars + from, s->length - from);
            return from_buffer(&b);
        }
        case BI_CHR: {
            int64_t c = args[0].as.i;
            if (c < 1 || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
                runtime_error("invalid code point");
            char u[4];
            int n;
            if (c < 0x80) { u[0] = (char)c; n = 1; }
            else if (c < 0x800) { u[0] = (char)(0xC0 | (c >> 6)); n = 2; }
            else if (c < 0x10000) { u[0] = (char)(0xE0 | (c >> 12)); n = 3; }
            else { u[0] = (char)(0xF0 | (c >> 18)); n = 4; }
            for (int i = 1; i < n; i++) u[i] = (char)(0x80 | ((c >> (6 * (n - 1 - i))) & 0x3F));
            vm_collect();
            return str_n(u, n);
        }
        case BI_ORD: {
            ObjString *s = AS_STRING(args[0]);
            if (!s->length) runtime_error("ord of an empty string");
            unsigned char c = (unsigned char)s->chars[0];
            int n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
            int64_t cp = n == 1 ? c : c & (0x3F >> (n - 1));
            for (int i = 1; i < n && i < s->length; i++) cp = (cp << 6) | (s->chars[i] & 0x3F);
            return int_v(cp);
        }
        case BI_READ_FILE: {
            vm_collect();
            char *text = read_file(AS_STRING(args[0])->chars);
            if (!text) runtime_error("cannot read file \"%s\"", AS_STRING(args[0])->chars);
            Value v = str_n(text, strlen(text));
            free(text);
            return v;
        }
        case BI_WRITE_FILE: {
            FILE *f = fopen(AS_STRING(args[0])->chars, "wb");
            if (!f) return bool_v(false);
            ObjString *s = AS_STRING(args[1]);
            bool ok = fwrite(s->chars, 1, s->length, f) == (size_t)s->length;
            return bool_v(fclose(f) == 0 && ok);
        }
        default: runtime_error("unknown built-in");
    }
    return nil;
}
