#include "scanner.h"
#include "common.h"
#include <ctype.h>
#include <string.h>

static bool is_digit(char c) {
    return isdigit((unsigned char)c);
}

static bool is_alpha(char c) {
    return isalpha((unsigned char)c) || c == '_';
}

typedef struct {
    const char* start;
    const char* current;
    usize line;
} Scanner;

Scanner scanner;

void init_scanner(const char* source) {
    scanner.start = source;
    scanner.current = source;
    scanner.line = 1;
}

static bool is_at_end(void) {
    return *scanner.current == '\0';
}

static Token make_token(TokenType type) {
    Token token;

    token.type = type;
    token.start = scanner.start;
    token.length = (usize)(scanner.current - scanner.start);
    token.line = scanner.line;

    return token;
}

static char advance(void) {
    char c = *scanner.current;
    scanner.current += 1;
    return c;
}

static char peek(void) {
    return *scanner.current;
}

static char peek_next(void) {
    if (is_at_end())
        return '\0';
    return scanner.current[1];
}

static bool match(char expected) {
    if (is_at_end())
        return false;

    if (*scanner.current != expected)
        return false;

    scanner.current++;
    return true;
}

static Token error_token(const char* message) {
    Token token;

    token.type = TOKEN_ERROR;
    token.start = message;
    token.length = strlen(message);
    token.line = scanner.line;

    return token;
}

static void skip_whitespace(void) {
    loop {
        char c = peek();

        switch (c) {
            case ' ':
            case '\r':
            case '\t':
                advance();
                break;
            case '\n':
                scanner.line += 1;
                advance();
                break;
            case '/':
                if (peek_next() == '/') {
                    // Consume the full line.
                    while (peek() != '\n' && !is_at_end())
                        advance();
                } else {
                    return;
                }
                break;

            default:
                return;
        }
    }
}

static TokenType check_keyword(usize start, usize length, const char* rest, TokenType type) {
    usize source_len = (usize)(scanner.current - scanner.start);
    usize target_len = start + length;
    bool len_guard = source_len == target_len;

    // This is the same check as the book, but decomposed. This makes it easier to understand.
    bool is_type = (len_guard && memcmp(scanner.start + start, rest, length) == 0);

    return is_type ? type : TOKEN_IDENTIFIER;
}

static TokenType identifier_type(void) {
    switch (scanner.start[0]) {
        case 'a':
            return check_keyword(1, 2, "nd", TOKEN_AND);
        case 'c':
            return check_keyword(1, 4, "lass", TOKEN_CLASS);
        case 'e':
            return check_keyword(1, 3, "lse", TOKEN_ELSE);
        case 'f':
            if (scanner.current - scanner.start > 1) {
                switch (scanner.start[1]) {
                    case 'a':
                        return check_keyword(2, 3, "lse", TOKEN_FALSE);
                    case 'o':
                        return check_keyword(2, 1, "r", TOKEN_FOR);
                    case 'u':
                        return check_keyword(2, 1, "n", TOKEN_FUN);
                }
            }
            break;
        case 'i':
            return check_keyword(1, 1, "f", TOKEN_IF);
        case 'n':
            return check_keyword(1, 2, "il", TOKEN_NIL);
        case 'o':
            return check_keyword(1, 1, "r", TOKEN_OR);
        case 'p':
            return check_keyword(1, 4, "rint", TOKEN_PRINT);
        case 'r':
            return check_keyword(1, 4, "eturn", TOKEN_RETURN);
        case 's':
            return check_keyword(1, 5, "uper", TOKEN_SUPER);
        case 't':
            if (scanner.current - scanner.start > 1) {
                switch (scanner.start[1]) {
                    case 'h':
                        return check_keyword(2, 2, "is", TOKEN_THIS);
                    case 'r':
                        return check_keyword(2, 2, "ue", TOKEN_TRUE);
                }
            }
            break;
        case 'v':
            return check_keyword(1, 2, "ar", TOKEN_VAR);
        case 'w':
            return check_keyword(1, 4, "hile", TOKEN_WHILE);
    }

    return TOKEN_IDENTIFIER;
}

static Token identifier_token(void) {
    while (is_alpha(peek()) || is_digit(peek()))
        advance();
    return make_token(identifier_type());
}

static Token number_token(void) {
    // Consume integer part
    while (is_digit(peek()))
        advance();

    // Consume fractional part, if present
    if (peek() == '.' && is_digit(peek_next())) {
        advance(); // the `.`

        while (is_digit(peek()))
            advance();
    }

    return make_token(TOKEN_NUMBER);
}

static Token string_token(void) {
    while (peek() != '"' && !is_at_end()) {
        // Keep track of new lines.
        if (peek() == '\n')
            scanner.line += 1;
        // Keep going regardless.
        advance();
    }

    if (is_at_end())
        return error_token("unterminated string literal.");

    // `"`
    advance();
    return make_token(TOKEN_STRING);
}

Token scan_token(void) {
    skip_whitespace();

    scanner.start = scanner.current;

    if (is_at_end())
        return make_token(TOKEN_EOF);

    char c = advance();

    if (is_alpha(c))
        return identifier_token();
    if (is_digit(c))
        return number_token();

    switch (c) {
        // 1
        case '(':
            return make_token(TOKEN_LEFT_PAREN);
        case ')':
            return make_token(TOKEN_RIGHT_PAREN);
        case '{':
            return make_token(TOKEN_LEFT_BRACE);
        case '}':
            return make_token(TOKEN_RIGHT_BRACE);
        case ';':
            return make_token(TOKEN_SEMICOLON);
        case ',':
            return make_token(TOKEN_COMMA);
        case '.':
            return make_token(TOKEN_DOT);
        case '-':
            return make_token(TOKEN_MINUS);
        case '+':
            return make_token(TOKEN_PLUS);
        case '/':
            return make_token(TOKEN_SLASH);
        case '*':
            return make_token(TOKEN_STAR);
        // {1,2}
        case '!':
            return make_token(match('=') ? TOKEN_BANG_EQUAL : TOKEN_BANG);
        case '=':
            return make_token(match('=') ? TOKEN_EQUAL_EQUAL : TOKEN_EQUAL);
        case '<':
            return make_token(match('=') ? TOKEN_LESS_EQUAL : TOKEN_LESS);
        case '>':
            return make_token(match('=') ? TOKEN_GREATER_EQUAL : TOKEN_GREATER);
        // 2+
        case '"':
            return string_token();
    }

    return error_token("unexpected character.");
}
