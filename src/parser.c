/* Suma parser: tokens -> AST (recursive descent + precedence climbing) */
#include "suma.h"
#include <errno.h>
#include <stdarg.h>

#define MAX_FILES 256
static char *files[MAX_FILES];
static int file_count;

/* "line 3" for the main file, "lib.suma line 3" for imports */
const char *location(int line) {
    static char buf[600];
    int file = line >> 20;
    if (file) snprintf(buf, sizeof buf, "%s line %d", files[file], line & 0xfffff);
    else snprintf(buf, sizeof buf, "line %d", line);
    return buf;
}

char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, len = 0, n;
    char *buf = xmalloc(cap);
    while ((n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
        len += n;
        if (len + 1 == cap) buf = xrealloc(buf, cap *= 2);
    }
    bool failed = ferror(f) != 0;
    fclose(f);
    if (failed) { free(buf); return NULL; }
    buf[len] = '\0';
    return buf;
}

#define MAX_DEPTH 500

static Token tok, prev;
static int depth;
static Node *pending; /* a variable that was read ahead */

void compile_error(int line, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "[%s] error: ", location(line));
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
static Node *expression_after(Token name);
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
    if (pending) { Node *n = pending; pending = NULL; return n; }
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
        Node *n = node(N_VAR, prev.line);
        n->name = prev.start;
        n->name_len = prev.length;
        if (accept(T_LBRACE)) { /* struct literal: Point { x: 1, y: 2 } */
            n->kind = N_STRUCT;
            n->declared = type_struct(n->name, n->name_len, n->line);
            while (tok.type != T_RBRACE) {
                expect(T_IDENT, "a field name");
                Node *f = node(N_FIELD, prev.line);
                f->name = prev.start;
                f->name_len = prev.length;
                expect(T_COLON, "':' after the field name");
                f->a = expression();
                push_item(n, f);
                if (!accept(T_COMMA)) break;
            }
            expect(T_RBRACE, "'}' after struct fields");
        }
        return n;
    }
    if (accept(T_LBRACE)) { /* map literal: {"a": 1} */
        Node *n = node(N_MAP, prev.line);
        while (tok.type != T_RBRACE) {
            push_item(n, expression());
            expect(T_COLON, "':' between key and value");
            push_item(n, expression());
            if (!accept(T_COMMA)) break;
        }
        expect(T_RBRACE, "'}' after map entries");
        return n;
    }
    if (accept(T_LBRACKET)) {
        Node *n = node(N_ARRAY, prev.line);
        while (tok.type != T_RBRACKET) {
            push_item(n, expression());
            if (!accept(T_COMMA)) break;
        }
        expect(T_RBRACKET, "']' after array elements");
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

static void arguments(Node *call) {
    if (tok.type != T_RPAREN)
        do push_item(call, expression()); while (accept(T_COMMA));
    expect(T_RPAREN, "')' after arguments");
}

static Node *postfix(void) {
    Node *n = primary();
    int chain = 0;
    for (;;) {
        if (accept(T_LPAREN)) {
            if (n->kind != N_VAR) compile_error(prev.line, "only functions can be called");
            n->kind = N_CALL;
            arguments(n);
        } else if (accept(T_LBRACKET)) {
            Node *i = node(N_INDEX, prev.line);
            i->a = n;
            i->b = expression();
            expect(T_RBRACKET, "']' after index");
            n = i;
        } else if (accept(T_DOT)) { /* a.field, or a.method(x) */
            expect(T_IDENT, "a name after '.'");
            Node *m = node(N_FIELD, prev.line);
            m->name = prev.start;
            m->name_len = prev.length;
            if (accept(T_LPAREN)) {
                m->kind = N_CALL;
                m->op = T_DOT;
                push_item(m, n);
                arguments(m);
            } else m->a = n;
            n = m;
        } else return n;
        if (++chain > MAX_DEPTH) compile_error(prev.line, "expression chain is too long");
    }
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
    return postfix();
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
        if (left->kind != N_VAR && left->kind != N_INDEX && left->kind != N_FIELD)
            compile_error(prev.line, "invalid assignment target");
        Node *n = node(N_ASSIGN, prev.line);
        n->op = op == T_PLUS_EQ ? T_PLUS : op == T_MINUS_EQ ? T_MINUS
              : op == T_STAR_EQ ? T_STAR : op == T_SLASH_EQ ? T_SLASH : T_ASSIGN;
        n->a = left;
        n->b = expression();
        left = n;
    }
    depth--;
    return left;
}

static Type type_name(void) {
    if (accept(T_LBRACKET)) {
        enter();
        Type elem = type_name();
        depth--;
        if (elem == TY_VOID) compile_error(prev.line, "an array cannot hold void");
        expect(T_RBRACKET, "']' in array type");
        return type_array(elem);
    }
    if (accept(T_LBRACE)) { /* map type: {string: int} */
        enter();
        Type key = type_name();
        if (key != TY_INT && key != TY_STRING)
            compile_error(prev.line, "map keys must be int or string");
        expect(T_COLON, "':' in map type");
        Type value = type_name();
        depth--;
        if (value == TY_VOID) compile_error(prev.line, "a map cannot hold void");
        expect(T_RBRACE, "'}' in map type");
        return type_map(key, value);
    }
    expect(T_IDENT, "a type name");
    for (Type t = TY_VOID; t < TY_PRIMITIVES; t++)
        if ((int)strlen(type_str(t)) == prev.length &&
            memcmp(type_str(t), prev.start, prev.length) == 0)
            return t;
    return type_struct(prev.start, prev.length, prev.line);
}

static Node *var_decl(void) {
    TokenType keyword = prev.type;
    Node *n = node(N_LET, prev.line);
    n->op = keyword;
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

static Node *expression_after(Token name) {
    pending = node(N_VAR, name.line);
    pending->name = name.start;
    pending->name_len = name.length;
    return expression();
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
        if (tok.type == T_IDENT) { /* for (x in array) */
            Token name = tok;
            advance();
            if (accept(T_IN)) {
                n->kind = N_FOR_IN;
                n->name = name.start;
                n->name_len = name.length;
                n->a = expression();
                expect(T_RPAREN, "')'");
                n->d = block();
                return n;
            }
            n->a = node(N_EXPR, name.line);
            n->a->a = expression_after(name);
            expect(T_SEMI, "';'");
        }
        else if (accept(T_LET)) n->a = var_decl();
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

static void struct_decl(void) {
    expect(T_IDENT, "a struct name");
    Type t = type_struct(prev.start, prev.length, prev.line);
    if (type_info(t)->defined)
        compile_error(prev.line, "struct '%.*s' is already defined", prev.length, prev.start);
    type_info(t)->defined = true;
    expect(T_LBRACE, "'{'");
    while (tok.type != T_RBRACE) {
        expect(T_IDENT, "a field name");
        Token name = prev;
        expect(T_COLON, "':' and a type after the field name");
        Type ft = type_name(); /* may grow the type table */
        TypeInfo *info = type_info(t);
        if (ft == TY_VOID) compile_error(name.line, "a field cannot be void");
        if (ft == t) compile_error(name.line, "a struct cannot contain itself; use an array");
        if (info->field_count == MAX_FIELDS) compile_error(name.line, "too many fields");
        for (int i = 0; i < info->field_count; i++)
            if (info->field_lens[i] == name.length &&
                memcmp(info->field_names[i], name.start, name.length) == 0)
                compile_error(name.line, "duplicate field '%.*s'", name.length, name.start);
        info->field_names[info->field_count] = name.start;
        info->field_lens[info->field_count] = name.length;
        info->field_types[info->field_count++] = ft;
        if (!accept(T_COMMA) && !accept(T_SEMI)) break;
    }
    expect(T_RBRACE, "'}' after struct fields");
}

static Node *function(void) {
    Node *n = node(N_FN, prev.line);
    expect(T_IDENT, "a function name");
    n->name = prev.start;
    n->name_len = prev.length;
    Type receiver = TY_NONE;
    if (accept(T_DOT)) { /* fn Type.method(self, ...) */
        receiver = type_struct(n->name, n->name_len, n->line);
        expect(T_IDENT, "a method name");
        size_t len = (size_t)n->name_len + 1 + prev.length;
        char *full = xmalloc(len + 1);
        snprintf(full, len + 1, "%.*s.%.*s", n->name_len, n->name, prev.length, prev.start);
        n->name = full;
        n->name_len = (int)len;
    }
    expect(T_LPAREN, "'('");
    if (receiver) {
        expect(T_IDENT, "'self' as the first parameter");
        if (prev.length != 4 || memcmp(prev.start, "self", 4) != 0)
            compile_error(prev.line, "the first parameter of a method must be 'self'");
        Node *p = node(N_VAR, prev.line);
        p->name = prev.start;
        p->name_len = prev.length;
        p->declared = receiver;
        push_item(n, p);
        if (tok.type != T_RPAREN) expect(T_COMMA, "',' or ')'");
    }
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

static void parse_file(Node *root, int file, const char *source);

/* import "path.suma"; is resolved next to the importing file, once per file */
static void import(Node *root) {
    int line = prev.line;
    expect(T_STRING, "a file name after import");
    Node *name = string_literal();
    expect(T_SEMI, "';' after import");
    const char *from = files[line >> 20];
    const char *slash = strrchr(from, '/');
    const char *back = strrchr(from, '\\');
    if (back && (!slash || back > slash)) slash = back;
    int dir = slash && name->sval[0] != '/' ? (int)(slash - from + 1) : 0;
    char *path = xmalloc((size_t)dir + name->sval_len + 1);
    memcpy(path, from, dir);
    memcpy(path + dir, name->sval, name->sval_len);
    path[dir + name->sval_len] = '\0';
    for (int i = 0; i < file_count; i++)
        if (strcmp(files[i], path) == 0) return;
    if (file_count == MAX_FILES) compile_error(line, "too many imported files");
    char *source = read_file(path);
    if (!source) compile_error(line, "cannot import '%s'", path);
    files[file_count] = path;

    LexerState lexer = lexer_save();
    Token saved_tok = tok, saved_prev = prev;
    parse_file(root, file_count++, source);
    lexer_restore(lexer);
    tok = saved_tok;
    prev = saved_prev;
}

static void parse_file(Node *root, int file, const char *source) {
    lexer_init(source, file);
    advance();
    while (tok.type != T_EOF) {
        if (accept(T_STRUCT)) struct_decl();
        else if (accept(T_IMPORT)) import(root);
        else push_item(root, accept(T_FN) ? function() : statement());
    }
}

Node *parse_program(const char *source, const char *path) {
    files[0] = (char *)path;
    file_count = 1;
    depth = 0;
    Node *root = node(N_BLOCK, 1);
    parse_file(root, 0, source);
    return root;
}
