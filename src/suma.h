/* Suma Language - shared definitions */
#ifndef SUMA_H
#define SUMA_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SUMA_VERSION "0.1.0"
#define MAX_LOCALS 256
#define MAX_PARAMS 32

/* ---------- Tokens ---------- */
typedef enum {
    T_EOF, T_IDENT, T_INT, T_FLOAT, T_STRING,
    T_LET, T_CONST, T_FN, T_RETURN, T_IF, T_ELSE, T_WHILE, T_FOR,
    T_BREAK, T_CONTINUE, T_TRUE, T_FALSE,
    T_LPAREN, T_RPAREN, T_LBRACE, T_RBRACE, T_COMMA, T_SEMI, T_COLON,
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

void lexer_init(const char *source);
Token lexer_next(void);

/* ---------- Types ---------- */
typedef enum { TY_NONE, TY_VOID, TY_INT, TY_FLOAT, TY_BOOL, TY_STRING } Type;

/* ---------- AST ---------- */
typedef enum {
    N_INT, N_FLOAT, N_BOOL, N_STRING, N_VAR, N_ASSIGN, N_UNARY, N_BINARY,
    N_LOGICAL, N_CALL,
    N_LET, N_EXPR, N_BLOCK, N_IF, N_WHILE, N_FOR, N_BREAK, N_CONTINUE,
    N_RETURN, N_FN
} NodeKind;

typedef enum { BI_NONE, BI_PRINT, BI_STR, BI_INT, BI_FLOAT, BI_LEN, BI_CLOCK } Builtin;

typedef struct Node Node;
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
    Node **items;         /* block statements, call args, fn params */
    int count;
    int slot;             /* variable slot or function index */
    bool is_global;
    bool is_const;
    Builtin builtin;
    int max_locals;       /* N_FN only */
};

Node *parse_program(const char *source);

typedef struct {
    Node **functions;     /* functions[0] is the top-level script */
    int function_count;
    int global_count;
} Program;

Program check_program(Node *root);

/* ---------- Values ---------- */
typedef struct Obj {
    struct Obj *next;
    bool marked;
    int length;
    char chars[];         /* the only heap object for now is the string */
} ObjString;

typedef enum { V_NIL, V_INT, V_FLOAT, V_BOOL, V_STRING } ValueTag;

typedef struct {
    ValueTag tag;
    union { int64_t i; double f; bool b; ObjString *s; } as;
} Value;

/* ---------- Bytecode ---------- */
typedef enum {
    OP_CONST, OP_POP,
    OP_GET_LOCAL, OP_SET_LOCAL, OP_GET_GLOBAL, OP_SET_GLOBAL,
    OP_ADD_I, OP_SUB_I, OP_MUL_I, OP_DIV_I, OP_MOD_I, OP_NEG_I,
    OP_ADD_F, OP_SUB_F, OP_MUL_F, OP_DIV_F, OP_NEG_F,
    OP_CONCAT, OP_NOT, OP_EQ, OP_NE,
    OP_LT_I, OP_LE_I, OP_GT_I, OP_GE_I,
    OP_LT_F, OP_LE_F, OP_GT_F, OP_GE_F,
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
ObjString *string_new(const char *chars, int length);

void *xmalloc(size_t size);
void *xrealloc(void *ptr, size_t size);
void compile_error(int line, const char *fmt, ...);

#endif
