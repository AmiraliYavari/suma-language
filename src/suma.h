/* Suma Language - shared definitions */
#ifndef SUMA_H
#define SUMA_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SUMA_VERSION "0.4.0"
#define MAX_LOCALS 256
#define MAX_PARAMS 32
#define MAX_FIELDS 64

/* ---------- Tokens ---------- */
typedef enum {
    T_EOF, T_IDENT, T_INT, T_FLOAT, T_STRING,
    T_LET, T_CONST, T_FN, T_STRUCT, T_IMPORT, T_RETURN, T_IF, T_ELSE, T_WHILE, T_FOR, T_IN,
    T_BREAK, T_CONTINUE, T_TRUE, T_FALSE,
    T_LPAREN, T_RPAREN, T_LBRACE, T_RBRACE, T_LBRACKET, T_RBRACKET,
    T_COMMA, T_DOT, T_SEMI, T_COLON,
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PERCENT,
    T_ASSIGN, T_PLUS_EQ, T_MINUS_EQ, T_STAR_EQ, T_SLASH_EQ,
    T_EQ, T_NE, T_LT, T_LE, T_GT, T_GE, T_AND, T_OR, T_NOT
} TokenType;

typedef struct {
    TokenType type;
    const char *start;
    int length;
    int line;
} Token;

void lexer_init(const char *source, int file);
Token lexer_next(void);

/* ---------- Types (interned: equal types have equal ids) ---------- */
typedef int Type;
enum { TY_NONE, TY_VOID, TY_INT, TY_FLOAT, TY_BOOL, TY_STRING, TY_PRIMITIVES };
typedef enum { K_PRIMITIVE, K_ARRAY, K_STRUCT, K_MAP } TypeKind;
typedef struct {
    TypeKind kind;
    Type elem;                        /* array element, map value */
    Type key;                         /* map key */
    const char *name;                 /* struct name */
    int name_len;
    const char *field_names[MAX_FIELDS];
    int field_lens[MAX_FIELDS];
    Type field_types[MAX_FIELDS];
    int field_count;
    bool defined;
    int line;
} TypeInfo;

TypeInfo *type_info(Type t);
Type type_array(Type elem);
bool is_array(Type t);
bool is_struct(Type t);
Type type_struct(const char *name, int len, int line);
int type_count(void);
Type type_map(Type key, Type value);
bool is_map(Type t);
const char *type_str(Type t);

/* ---------- AST ---------- */
typedef enum {
    N_INT, N_FLOAT, N_BOOL, N_STRING, N_ARRAY, N_MAP, N_STRUCT, N_VAR, N_INDEX, N_FIELD, N_ASSIGN,
    N_UNARY, N_BINARY, N_LOGICAL, N_CALL,
    N_LET, N_EXPR, N_BLOCK, N_IF, N_WHILE, N_FOR, N_FOR_IN, N_BREAK,
    N_CONTINUE, N_RETURN, N_FN
} NodeKind;

typedef struct Node Node;

typedef struct {
    const char *name;
    int len, depth, slot;
    Type type;
    bool is_const, is_global;
} Symbol;

struct Node {
    NodeKind kind;
    int line;
    TokenType op;
    Type type;            /* filled by the checker */
    Type declared;        /* annotation or return type */
    const char *name;
    int name_len;
    int64_t ival;
    double fval;
    char *sval;
    int sval_len;
    Node *a, *b, *c, *d;  /* children */
    Node **items;         /* block statements, elements, call args, params */
    int count;
    Symbol *sym;          /* variable */
    Symbol *iter, *index; /* hidden locals of for-in */
    int slot;             /* function index */
    int builtin;          /* built-in id + 1, or 0 */
    int max_locals;       /* N_FN only */
};

Node *parse_program(const char *source, const char *path);
char *read_file(const char *path);
const char *location(int line);

typedef struct { const char *cur; int line; } LexerState;
LexerState lexer_save(void);
void lexer_restore(LexerState s);

typedef struct {
    Node **functions;     /* functions[0] is the top-level script */
    int function_count;
    int global_count;
} Program;

Program check_program(Node *root);

/* ---------- Built-ins (same order as the table in builtins.c) ---------- */
typedef enum { BI_PRINT, BI_STR, BI_INT, BI_FLOAT, BI_LEN, BI_CLOCK, BI_PUSH,
    BI_POP, BI_RANGE, BI_HAS, BI_KEYS, BI_REMOVE, BI_INPUT, BI_ARGS, BI_EXIT,
    BI_ASSERT, BI_SQRT, BI_POW, BI_FLOOR, BI_CEIL, BI_ABS, BI_MIN, BI_MAX,
    BI_RANDOM, BI_SORT, BI_SUBSTR, BI_FIND, BI_SPLIT, BI_JOIN, BI_UPPER,
    BI_LOWER, BI_TRIM, BI_REPLACE, BI_CHR, BI_ORD, BI_READ_FILE,
    BI_WRITE_FILE, BI_COUNT } Builtin;
typedef struct { const char *name, *signature; } BuiltinInfo;
extern const BuiltinInfo builtins[BI_COUNT];
void builtins_set_args(int argc, char **argv);

/* ---------- Values and heap objects ---------- */
typedef enum { O_STRING, O_ARRAY, O_STRUCT, O_MAP } ObjKind;
typedef struct Obj {
    struct Obj *next;
    ObjKind kind;
    bool marked;
} Obj;

typedef enum { V_NIL, V_INT, V_FLOAT, V_BOOL, V_OBJ } ValueTag;
typedef struct {
    ValueTag tag;
    union { int64_t i; double f; bool b; Obj *o; } as;
} Value;

typedef struct {
    Obj obj;
    int length;
    char chars[];
} ObjString;

typedef struct {
    Obj obj;
    Value *items;
    int count, capacity;
    Type type; /* structs only */
} ObjArray;

/* insertion-ordered hash map with int or string keys */
typedef struct {
    Obj obj;
    Value *keys, *values;
    int count, capacity;
    int *slots; /* entry number + 1, 0 = free */
    int slot_count;
} ObjMap;

#define AS_MAP(v) ((ObjMap *)(v).as.o)
#define AS_STRING(v) ((ObjString *)(v).as.o)
#define AS_ARRAY(v) ((ObjArray *)(v).as.o)

static inline Value int_v(int64_t i) { Value v = { V_INT, { .i = i } }; return v; }
static inline Value float_v(double f) { Value v = { V_FLOAT, { .f = f } }; return v; }
static inline Value bool_v(bool b) { Value v = { V_BOOL, { .i = 0 } }; v.as.b = b; return v; }
static inline Value obj_v(void *o) { Value v = { V_OBJ, { .o = o } }; return v; }

ObjString *string_new(const char *chars, int length);
ObjArray *array_new(void);
void array_push(ObjArray *a, Value v);
bool values_equal(Value a, Value b);
ObjMap *map_new(void);
int map_find(const ObjMap *m, Value key);
void map_set(ObjMap *m, Value key, Value value);
bool map_remove(ObjMap *m, Value key);

typedef struct { char *data; size_t len, cap; } Buffer;
void buffer_add(Buffer *b, const char *s, size_t n);
void value_format(Buffer *b, Value v);

/* The collector runs only from gc_maybe(), so allocations made after it are safe. */
bool gc_due(void);
void gc_mark(Value v);
void gc_sweep(void);

/* ---------- Bytecode ---------- */
typedef enum {
    OP_CONST, OP_POP, OP_DUP, OP_DUP2,
    OP_GET_LOCAL, OP_SET_LOCAL, OP_GET_GLOBAL, OP_SET_GLOBAL,
    OP_ADD_I, OP_SUB_I, OP_MUL_I, OP_DIV_I, OP_MOD_I, OP_NEG_I,
    OP_ADD_F, OP_SUB_F, OP_MUL_F, OP_DIV_F, OP_NEG_F,
    OP_CONCAT, OP_NOT, OP_EQ, OP_NE,
    OP_LT_I, OP_LE_I, OP_GT_I, OP_GE_I,
    OP_LT_F, OP_LE_F, OP_GT_F, OP_GE_F,
    OP_ARRAY, OP_MAP, OP_GET_INDEX, OP_SET_INDEX, OP_STRUCT, OP_GET_FIELD, OP_SET_FIELD,
    OP_JUMP, OP_JUMP_IF_FALSE, OP_LOOP,
    OP_CALL, OP_BUILTIN, OP_RETURN
} OpCode;

typedef struct {
    uint8_t *code;
    int *lines;
    int count, capacity;
    Value *constants;
    int const_count, const_capacity;
} Chunk;

typedef struct {
    Chunk chunk;
    char *name;
    int arity;
    int max_locals;
} Function;

typedef struct {
    Function *functions;
    int function_count;
    int global_count;
} Module;

Module compile_program(Program program);
int vm_run(Module *module);

/* used by the built-ins */
void vm_collect(void);
void runtime_error(const char *fmt, ...);
Value builtin_call(Builtin id, Value *args, int argc);

void *xmalloc(size_t size);
void *xrealloc(void *ptr, size_t size);
void compile_error(int line, const char *fmt, ...);

#endif
