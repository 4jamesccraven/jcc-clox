#include "compiler.h"
#include "common.h"
#include "scanner.h"
#include <stdio.h>

void compile(const char* source) {
    init_scanner(source);

    // We use a boolean sentinal instead of -1 since nystrom uses i32 for `line`.
    usize line = 0;
    bool first = true;

    loop {
        Token token = scan_token();
        if (first || token.line != line) {
            printf("%4zu ", line);
            line = token.line;
            first = false;
        } else {
            printf("   | ");
        }
        printf("%2d '%.*s'\n", token.type, (i32)token.length, token.start);

        if (token.type == TOKEN_EOF)
            break;
    }
}
