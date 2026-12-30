/* Suma command line: suma file.suma */
#include "suma.h"

#ifdef _WIN32
/* declared by hand: <windows.h> has its own TokenType that clashes with ours */
__declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned int codepage);
#endif

int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(65001); /* UTF-8, so Persian text prints correctly */
#endif
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        puts("Suma " SUMA_VERSION);
        return 0;
    }
    if (argc < 2) {
        fputs("usage: suma <file.suma> [arguments...]\n", stderr);
        return 64;
    }
    char *source = read_file(argv[1]);
    if (!source) { fprintf(stderr, "suma: cannot open '%s'\n", argv[1]); return 66; }
    builtins_set_args(argc - 2, argv + 2);
    Program program = check_program(parse_program(source, argv[1]));
    Module module = compile_program(program);
    return vm_run(&module);
}
