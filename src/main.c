/* Suma command line: suma file.suma */
#include "suma.h"

#ifdef _WIN32
/* declared by hand: <windows.h> has its own TokenType that clashes with ours */
__declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned int codepage);
#endif

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "suma: cannot open '%s'\n", path); exit(66); }
    size_t cap = 4096, len = 0;
    char *buf = xmalloc(cap);
    size_t n;
    while ((n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
        len += n;
        if (len + 1 == cap) buf = xrealloc(buf, cap *= 2);
    }
    if (ferror(f)) { fprintf(stderr, "suma: cannot read '%s'\n", path); exit(74); }
    fclose(f);
    buf[len] = '\0';
    return buf;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(65001); /* UTF-8, so Persian text prints correctly */
#endif
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        puts("Suma " SUMA_VERSION);
        return 0;
    }
    if (argc != 2) {
        fputs("usage: suma <file.suma>\n", stderr);
        return 64;
    }
    char *source = read_file(argv[1]);
    Program program = check_program(parse_program(source));
    Module module = compile_program(program);
    return vm_run(&module);
}
