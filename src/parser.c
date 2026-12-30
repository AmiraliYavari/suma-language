/* Suma parser: tokens -> AST (recursive descent + precedence climbing) */
#include "suma.h"
#include <errno.h>
#include <stdarg.h>

#define MAX_DEPTH 500

static Token tok, prev;
static int depth;

void compile_error(int line, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "[line %d] error: ", line);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
    va_end(args);
    exit(65);
}

void *xmalloc(size_t size) { return xrealloc(NULL, size); }

void *xrealloc(void *ptr, size_t size) {
    void *p = realloc(ptr, size ? size : 1);
    if (!p) { fputs("suma: out of memory\n", stderr); exit(70); }
    return p;
}

static void advance(void) { prev = tok; tok = lexer_next(); }

static bool accept(TokenType t) {
    if (tok.type != t) return false;
    advance();
    return true;
}

static void expect(TokenType t, const char *what) {
    if (!accept(t)) compile_error(tok.line, "expected %s", what);
}

static Node *node(NodeKind kind, int line) {
    Node *n = xmalloc(sizeof *n);
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->line = line;
    return n;
}

static void push_item(Node *n, Node *item) {
    n->items = xrealloc(n->items, sizeof(Node *) * (n->count + 1));
    n->items[n->count++] = item;
}

static void enter(void) {
    if (++depth > MAX_DEPTH) compile_error(tok.line, "code is nested too deeply");
}

static Node *expression(void);
static Node *statement(void);
static Node *block(void);

static Node *string_literal(void) {
    Node *n = node(N_STRING, prev.line);
    n->sval = xmalloc(prev.length);
    const char *p = prev.start + 1, *end = prev.start + prev.length - 1;
    while (p < end) {
        char c = *p++;
        if (c == '\\') {
            c = *p++;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'r') c = '\r';
            else if (c != '"' && c != '\\') compile_error(prev.line, "unknown escape '\\%c'", c);
        }
        n->sval[n->sval_len++] = c;
    }
    return n;
}

static Node *primary(void) {
    if (accept(T_INT)) {
        Node *n = node(N_INT, prev.line);
        errno = 0;
        n->ival = strtoll(prev.start, NULL, 10);
        if (errno == ERANGE) compile_error(prev.line, "integer literal is too large");
        return n;
    }
    if (accept(T_FLOAT)) {
        Node *n = node(N_FLOAT, prev.line);
        n->fval = strtod(prev.start, NULL);
        return n;
    }
    if (accept(T_TRUE) || accept(T_FALSE)) {
        Node *n = node(N_BOOL, prev.line);
        n->ival = prev.type == T_TRUE;
        return n;
    }
    if (accept(T_STRING)) return string_literal();
    if (accept(T_IDENT)) {
        Token name = prev;
        Node *n = node(N_VAR, name.line);
        n->name = name.start;
        n->name_len = name.length;
        if (accept(T_LPAREN)) {
            n->kind = N_CALL;
            if (tok.type != T_RPAREN)
                do push_item(n, expression()); while (accept(T_COMMA));
            expect(T_RPAREN, "')' after arguments");
        }
        return n;
    }
    if (accept(T_LPAREN)) {
        Node *n = expression();
        expect(T_RPAREN, "')'");
        return n;
    }
    compile_error(tok.line, "expected an expression");
    return NULL;
}

static Node *unary(void) {
    if (tok.type == T_MINUS || tok.type == T_NOT) {
        advance();
        Node *n = node(N_UNARY, prev.line);
        n->op = prev.type;
        enter();
        n->a = unary();
        depth--;
        return n;
    }
    return primary();
}

static int precedence(TokenType t) {
    switch (t) {
        case T_OR: return 1;
        case T_AND: return 2;
        case T_EQ: case T_NE: return 3;
        case T_LT: case T_LE: case T_GT: case T_GE: return 4;
        case T_PLUS: case T_MINUS: return 5;
        case T_STAR: case T_SLASH: case T_PERCENT: return 6;
        default: return 0;
    }
}

static Node *binary(int min) {
    Node *left = unary();
    for (;;) {
        int p = precedence(tok.type);
        if (p == 0 || p < min) return left;
        advance();
        Node *n = node(prev.type == T_AND || prev.type == T_OR ? N_LOGICAL : N_BINARY, prev.line);
        n->op = prev.type;
        n->a = left;
        n->b = binary(p + 1);
        left = n;
    }
}

static Node *expression(void) {
    enter();
    Node *left = binary(1);
    if (tok.type == T_ASSIGN || (tok.type >= T_PLUS_EQ && tok.type <= T_SLASH_EQ)) {
        advance();
        TokenType op = prev.type;
        if (left->kind != N_VAR) compile_error(prev.line, "invalid assignment target");
        Node *value = expression();
        if (op != T_ASSIGN) { /* x += v  ->  x = x + v */
            Node *read = node(N_VAR, left->line);
            read->name = left->name;
            read->name_len = left->name_len;
            Node *math = node(N_BINARY, left->line);
            math->op = op == T_PLUS_EQ ? T_PLUS : op == T_MINUS_EQ ? T_MINUS
                     : op == T_STAR_EQ ? T_STAR : T_SLASH;
            math->a = read;
            math->b = value;
            value = math;
        }
        left->kind = N_ASSIGN;
        left->a = value;
    }
    depth--;
    return left;
}

static Type type_name(void) {
    expect(T_IDENT, "a type name");
    static const struct { const char *word; Type type; } types[] = {
        {"int", TY_INT}, {"float", TY_FLOAT}, {"bool", TY_BOOL},
        {"string", TY_STRING}, {"void", TY_VOID},
    };
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++)
        if ((int)strlen(types[i].word) == prev.length &&
            memcmp(types[i].word, prev.start, prev.length) == 0)
            return types[i].type;
    compile_error(prev.line, "unknown type '%.*s'", prev.length, prev.start);
    return TY_NONE;
}

static Node *var_decl(void) {
    bool is_const = prev.type == T_CONST;
    Node *n = node(N_LET, prev.line);
    n->is_const = is_const;
    expect(T_IDENT, "a variable name");
    n->name = prev.start;
    n->name_len = prev.length;
    if (accept(T_COLON)) n->declared = type_name();
    expect(T_ASSIGN, "'=' (variables must be initialized)");
    n->a = expression();
    expect(T_SEMI, "';'");
    return n;
}

static Node *block(void) {
    expect(T_LBRACE, "'{'");
    Node *n = node(N_BLOCK, prev.line);
    enter();
    while (tok.type != T_RBRACE && tok.type != T_EOF) push_item(n, statement());
    depth--;
    expect(T_RBRACE, "'}'");
    return n;
}

static Node *if_statement(void) {
    Node *n = node(N_IF, prev.line);
    expect(T_LPAREN, "'(' after if");
    n->a = expression();
    expect(T_RPAREN, "')'");
    n->b = block();
    if (accept(T_ELSE)) {
        if (accept(T_IF)) { enter(); n->c = if_statement(); depth--; }
        else n->c = block();
    }
    return n;
}

static Node *expr_statement(void) {
    Node *n = node(N_EXPR, tok.line);
    n->a = expression();
    return n;
}

static Node *statement(void) {
    if (accept(T_LET) || accept(T_CONST)) return var_decl();
    if (accept(T_IF)) return if_statement();
    if (tok.type == T_LBRACE) return block();
    if (accept(T_WHILE)) {
        Node *n = node(N_WHILE, prev.line);
        expect(T_LPAREN, "'(' after while");
        n->a = expression();
        expect(T_RPAREN, "')'");
        n->b = block();
        return n;
    }
    if (accept(T_FOR)) {
        Node *n = node(N_FOR, prev.line);
        expect(T_LPAREN, "'(' after for");
        if (accept(T_LET)) n->a = var_decl();
        else if (!accept(T_SEMI)) { n->a = expr_statement(); expect(T_SEMI, "';'"); }
        if (tok.type != T_SEMI) n->b = expression();
        expect(T_SEMI, "';'");
        if (tok.type != T_RPAREN) n->c = expr_statement();
        expect(T_RPAREN, "')'");
        n->d = block();
        return n;
    }
    if (accept(T_BREAK) || accept(T_CONTINUE)) {
        Node *n = node(prev.type == T_BREAK ? N_BREAK : N_CONTINUE, prev.line);
        expect(T_SEMI, "';'");
        return n;
    }
    if (accept(T_RETURN)) {
        Node *n = node(N_RETURN, prev.line);
        if (tok.type != T_SEMI) n->a = expression();
        expect(T_SEMI, "';'");
        return n;
    }
    if (tok.type == T_FN) compile_error(tok.line, "functions can only be declared at top level");
    Node *n = expr_statement();
    expect(T_SEMI, "';'");
    return n;
}

static Node *function(void) {
    Node *n = node(N_FN, prev.line);
    expect(T_IDENT, "a function name");
    n->name = prev.start;
    n->name_len = prev.length;
    expect(T_LPAREN, "'('");
    if (tok.type != T_RPAREN) {
        do {
            expect(T_IDENT, "a parameter name");
            Node *p = node(N_VAR, prev.line);
            p->name = prev.start;
            p->name_len = prev.length;
            expect(T_COLON, "':' and a type after the parameter");
            p->declared = type_name();
            if (p->declared == TY_VOID) compile_error(p->line, "a parameter cannot be void");
            if (n->count == MAX_PARAMS) compile_error(p->line, "too many parameters");
            push_item(n, p);
        } while (accept(T_COMMA));
    }
    expect(T_RPAREN, "')'");
    n->declared = accept(T_COLON) ? type_name() : TY_VOID;
    n->a = block();
    return n;
}

Node *parse_program(const char *source) {
    lexer_init(source);
    depth = 0;
    advance();
    Node *root = node(N_BLOCK, 1);
    while (tok.type != T_EOF)
        push_item(root, accept(T_FN) ? function() : statement());
    return root;
}
