/* Suma lexer: source text -> tokens */
#include "suma.h"
#include <ctype.h>

static const char *cur;
static int line;

LexerState lexer_save(void) { LexerState s = { cur, line }; return s; }
void lexer_restore(LexerState s) { cur = s.cur; line = s.line; }

void lexer_init(const char *source, int file) {
    cur = source;
    line = (file << 20) + 1;
    if (strncmp(cur, "\xEF\xBB\xBF", 3) == 0) cur += 3; /* UTF-8 BOM */
}

static Token make(TokenType type, const char *start) {
    Token t = { type, start, (int)(cur - start), line };
    return t;
}

static bool match(char c) {
    if (*cur != c) return false;
    cur++;
    return true;
}

static void skip_space(void) {
    for (;;) {
        if (*cur == ' ' || *cur == '\t' || *cur == '\r') cur++;
        else if (*cur == '\n') { line++; cur++; }
        else if (cur[0] == '/' && cur[1] == '/') {
            while (*cur && *cur != '\n') cur++;
        } else if (cur[0] == '/' && cur[1] == '*') {
            int start = line;
            cur += 2;
            while (*cur && !(cur[0] == '*' && cur[1] == '/')) {
                if (*cur == '\n') line++;
                cur++;
            }
            if (!*cur) compile_error(start, "unterminated block comment");
            cur += 2;
        } else return;
    }
}

static TokenType keyword(const char *s, int n) {
    static const struct { const char *word; TokenType type; } words[] = {
        {"let", T_LET}, {"const", T_CONST}, {"fn", T_FN}, {"struct", T_STRUCT}, {"import", T_IMPORT}, {"return", T_RETURN},
        {"if", T_IF}, {"else", T_ELSE}, {"while", T_WHILE}, {"for", T_FOR}, {"in", T_IN},
        {"break", T_BREAK}, {"continue", T_CONTINUE},
        {"true", T_TRUE}, {"false", T_FALSE},
    };
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if ((int)strlen(words[i].word) == n && memcmp(words[i].word, s, n) == 0)
            return words[i].type;
    return T_IDENT;
}

Token lexer_next(void) {
    skip_space();
    const char *start = cur;
    if (!*cur) return make(T_EOF, start);
    char c = *cur++;

    if (isalpha((unsigned char)c) || c == '_') {
        while (isalnum((unsigned char)*cur) || *cur == '_') cur++;
        return make(keyword(start, (int)(cur - start)), start);
    }
    if (isdigit((unsigned char)c)) {
        TokenType type = T_INT;
        while (isdigit((unsigned char)*cur)) cur++;
        if (*cur == '.' && isdigit((unsigned char)cur[1])) {
            type = T_FLOAT;
            cur++;
            while (isdigit((unsigned char)*cur)) cur++;
        }
        return make(type, start);
    }
    if (c == '"') {
        while (*cur && *cur != '"' && *cur != '\n') {
            if (*cur == '\\' && cur[1] && cur[1] != '\n') cur++;
            cur++;
        }
        if (*cur != '"') compile_error(line, "unterminated string");
        cur++;
        return make(T_STRING, start);
    }
    switch (c) {
        case '(': return make(T_LPAREN, start);
        case ')': return make(T_RPAREN, start);
        case '{': return make(T_LBRACE, start);
        case '}': return make(T_RBRACE, start);
        case '[': return make(T_LBRACKET, start);
        case ']': return make(T_RBRACKET, start);
        case ',': return make(T_COMMA, start);
        case '.': return make(T_DOT, start);
        case ';': return make(T_SEMI, start);
        case ':': return make(T_COLON, start);
        case '%': return make(T_PERCENT, start);
        case '+': return make(match('=') ? T_PLUS_EQ : T_PLUS, start);
        case '-': return make(match('=') ? T_MINUS_EQ : T_MINUS, start);
        case '*': return make(match('=') ? T_STAR_EQ : T_STAR, start);
        case '/': return make(match('=') ? T_SLASH_EQ : T_SLASH, start);
        case '=': return make(match('=') ? T_EQ : T_ASSIGN, start);
        case '!': return make(match('=') ? T_NE : T_NOT, start);
        case '<': return make(match('=') ? T_LE : T_LT, start);
        case '>': return make(match('=') ? T_GE : T_GT, start);
        case '&': if (match('&')) return make(T_AND, start); break;
        case '|': if (match('|')) return make(T_OR, start); break;
    }
    compile_error(line, "unexpected character");
    return make(T_EOF, start);
}
