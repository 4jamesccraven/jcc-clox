#include "compiler.h"
#include "chunk.h"
#include "common.h"
#include "object.h"
#include "scanner.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef DEBUG_PRINT_CODE
#include "debug.h"
#endif

typedef struct {
    Token current;
    Token previous;
    bool had_err;
    bool panic_mode;
} Parser;

typedef enum {
    PREC_NONE,
    PREC_ASSIGNMENT,
    PREC_OR,
    PREC_AND,
    PREC_EQUALITY,
    PREC_COMPARISON,
    PREC_TERM,
    PREC_FACTOR,
    PREC_UNARY,
    PREC_CALL,
    PREC_PRIMARY,
} Precedence;

typedef void (*ParseFn)(bool can_assign);

typedef struct {
    ParseFn prefix;
    ParseFn infix;
    Precedence precedence;
} ParseRule;

typedef struct {
    Token name;
    isize depth;
} Local;

typedef struct {
    Local locals[UINT8_COUNT];
    u16 local_count;
    usize scope_depth;
} Compiler;

Parser parser;
Compiler* current = NULL;
Chunk* compiling_chunk;

static Chunk* current_chunk(void) {
    return compiling_chunk;
}

static void error_at(Token* token, const char* message) {
    // Prevent cascading errors.
    if (parser.panic_mode) return;
    parser.panic_mode = true;

    fprintf(stderr, "[line %zu] Error ", token->line);

    if (token->type == TOKEN_EOF) {
        fprintf(stderr, "at end");
    } else if (token->type == TOKEN_ERROR) {
        // nothing.
    } else {
        fprintf(stderr, "at '%.*s'", (i32)token->length, token->start);
    }

    fprintf(stderr, ": %s\n", message);
    parser.had_err = true;
}

static void error(const char* message) {
    error_at(&parser.previous, message);
}

static void error_at_current(const char* message) {
    error_at(&parser.current, message);
}

static void advance(void) {
    parser.previous = parser.current;

    loop {
        parser.current = scan_token();
        if (parser.current.type != TOKEN_ERROR) break;

        error_at_current(parser.current.start);
    }
}

static void consume(TokenType type, const char* message) {
    if (parser.current.type == type) {
        advance();
        return;
    }

    error_at_current(message);
}

static bool check(TokenType type) {
    return parser.current.type == type;
}

static bool match(TokenType type) {
    if (!check(type)) return false;
    advance();
    return true;
}

static void emit_byte(u8 byte) {
    write_chunk(current_chunk(), byte, parser.previous.line);
}

static void emit_bytes(u8 byte1, u8 byte2) {
    emit_byte(byte1);
    emit_byte(byte2);
}

static void emit_loop(usize loop_start) {
    emit_byte(OP_LOOP);

    usize offset = current_chunk()->count - loop_start + 2;
    if (offset > UINT16_MAX) error("loop body too large");

    emit_byte((offset >> 8) & 0xff);
    emit_byte(offset & 0xff);
}

static usize emit_jump(u8 instruction) {
    emit_byte(instruction);
    emit_byte(0xff);
    emit_byte(0xff);
    return current_chunk()->count - 2;
}

static void emit_return(void) {
    emit_byte(OP_RETURN);
}

static u8 make_constant(Value value) {
    usize constant = add_constant(current_chunk(), value);

    if (constant > UINT8_MAX) {
        error("too many constants in one chunk.");
        return 0;
    }

    return (u8)constant;
}

static void emit_constant(Value value) {
    emit_bytes(OP_CONSTANT, make_constant(value));
}

static void patch_jump(usize offset) {
    usize jump = current_chunk()->count - offset - 2;

    if (jump > UINT16_MAX) {
        error("too much code to jump over");
    }

    current_chunk()->code[offset] = (jump >> 8) & 0xff;
    current_chunk()->code[offset + 1] = jump & 0xff;
}

static void init_compiler(Compiler* compiler) {
    compiler->local_count = 0;
    compiler->scope_depth = 0;
    current = compiler;
}

static void end_compiler(void) {
    emit_return();
#ifdef DEBUG_PRINT_CODE
    if (!parser.had_err) {
        disassemble_chunk(current_chunk(), "code");
    }
#endif
}

static void begin_scope(void) {
    current->scope_depth += 1;
}

static void end_scope(void) {
    current->scope_depth -= 1;

    while (
        /* clang-format off */
        current->local_count > 0
            && current->locals[current->local_count - 1].depth >= 0
            && (usize)current->locals[current->local_count - 1].depth > current->scope_depth
        /* clang-format on */
    ) {
        emit_byte(OP_POP);
        current->local_count -= 1;
    }
}

static ParseRule* get_rule(TokenType type);
static void statement(void);
static void declaration(void);

static void parse_precedence(Precedence precedence) {
    advance();
    ParseFn prefix_rule = get_rule(parser.previous.type)->prefix;

    if (prefix_rule == NULL) {
        error("expect expression");
        return;
    }

    bool can_assign = precedence <= PREC_ASSIGNMENT;
    prefix_rule(can_assign);

    while (precedence <= get_rule(parser.current.type)->precedence) {
        advance();
        ParseFn infix_rule = get_rule(parser.previous.type)->infix;
        infix_rule(can_assign);
    }

    if (can_assign && match(TOKEN_EQUAL)) {
        error("invalid assignment target");
    }
}

static u8 identifier_constant(Token* name) {
    return make_constant(OBJ_VAL(copy_string(name->start, name->length)));
}

static bool identifiers_equal(Token* a, Token* b) {
    if (a->length != b->length) return false;
    return memcmp(a->start, b->start, a->length) == 0;
}

static i16 resolve_local(Compiler* compiler, Token* name) {
    for (u16 i = compiler->local_count; i-- > 0;) {
        Local* local = &compiler->locals[i];
        if (identifiers_equal(name, &local->name)) {
            if (local->depth == -1) {
                error("cannot read local variable in its own initialiser");
            }
            return i;
        }
    }

    return -1;
}

static void add_local(Token name) {
    if (current->local_count == UINT8_COUNT) {
        error("too many local variables in function");
        return;
    }

    Local* local = &current->locals[current->local_count++];
    local->name = name;
    local->depth = -1;
}

static void declare_variable(void) {
    if (current->scope_depth == 0) return;

    Token* name = &parser.previous;

    for (u16 i = current->local_count; i-- > 0;) {
        Local* local = &current->locals[i];
        // Check for >= 0 instead of != -1 because we need to cast to avoid -Wsign-compare anyway.
        if (local->depth >= 0 && (usize)local->depth < current->scope_depth) {
            break;
        }

        if (identifiers_equal(name, &local->name)) {
            error("a variable with this name already exists for this scope");
        }
    }

    add_local(*name);
}

static u8 parse_variable(const char* error_message) {
    consume(TOKEN_IDENTIFIER, error_message);

    declare_variable();
    if (current->scope_depth > 0) return 0;

    return identifier_constant(&parser.previous);
}

static void mark_initialised(void) {
    current->locals[current->local_count - 1].depth = current->scope_depth;
}

static void define_variable(u8 global) {
    if (current->scope_depth > 0) {
        mark_initialised();
        return;
    }
    emit_bytes(OP_DEFINE_GLOBAL, global);
}

static void and_(bool can_assign) {
    (void)can_assign;

    usize end_jump = emit_jump(OP_JUMP_IF_FALSE);

    emit_byte(OP_POP);
    parse_precedence(PREC_AND);

    patch_jump(end_jump);
}

static void expression(void) {
    parse_precedence(PREC_ASSIGNMENT);
}

static void block(void) {
    while (!check(TOKEN_RIGHT_BRACE) && !check(TOKEN_EOF)) {
        declaration();
    }

    consume(TOKEN_RIGHT_BRACE, "expect '}' after block");
}

static void var_declaration(void) {
    u8 global = parse_variable("expect variable name");

    if (match(TOKEN_EQUAL)) {
        expression();
    } else {
        emit_byte(OP_NIL);
    }

    consume(TOKEN_SEMICOLON, "expect ';' after variable declaration,");
    define_variable(global);
}

static void expression_statement(void) {
    expression();
    consume(TOKEN_SEMICOLON, "expect ';' after expression");
    emit_byte(OP_POP);
}

static void for_statement(void) {
    begin_scope();

    // initialiser
    consume(TOKEN_LEFT_PAREN, "expect '(' after 'for'");
    if (match(TOKEN_SEMICOLON)) {
    } else if (match(TOKEN_VAR)) {
        var_declaration();
    } else {
        expression_statement();
    }

    // loop condition
    usize loop_start = current_chunk()->count;
    isize exit_jump = -1;
    if (!match(TOKEN_SEMICOLON)) {
        expression();
        consume(TOKEN_SEMICOLON, "expect ';' after loop condition");

        // jump out of loop if false
        exit_jump = (isize)emit_jump(OP_JUMP_IF_FALSE);
        emit_byte(OP_POP); // pop condition
    }

    // increment expr
    if (!match(TOKEN_RIGHT_PAREN)) {
        usize body_jump = emit_jump(OP_JUMP);
        usize increment_start = current_chunk()->count;
        expression();
        emit_byte(OP_POP);
        consume(TOKEN_RIGHT_PAREN, "expect ')' after for clauses");

        emit_loop(loop_start);
        loop_start = increment_start;
        patch_jump(body_jump);
    }

    // loop body
    statement();
    emit_loop(loop_start);

    if (exit_jump != -1) {
        // this cast is safe because the unsigned "happy value" is guaranteed to be less
        // than UINT16_MAX. isize is effectively an i64, so the top 48 bits don't matter
        // for anything other than signed-ness.
        patch_jump((usize)exit_jump);
        emit_byte(OP_POP); // pop condition
    }

    end_scope();
}

static void if_statement(void) {
    consume(TOKEN_LEFT_PAREN, "expect '(' after 'if'");
    expression();
    consume(TOKEN_RIGHT_PAREN, "expect ')' after condition");

    usize then_jump = emit_jump(OP_JUMP_IF_FALSE);
    emit_byte(OP_POP);
    statement();

    usize else_jump = emit_jump(OP_JUMP);
    patch_jump(then_jump);
    emit_byte(OP_POP);

    if (match(TOKEN_ELSE)) statement();
    patch_jump(else_jump);
}

static void print_statement(void) {
    expression();
    consume(TOKEN_SEMICOLON, "expect ';' after value");
    emit_byte(OP_PRINT);
}

static void while_statement(void) {
    usize loop_start = current_chunk()->count;
    consume(TOKEN_LEFT_PAREN, "expect '(' after 'while'");
    expression();
    consume(TOKEN_RIGHT_PAREN, "expect ')' after condition");

    usize exit_jump = emit_jump(OP_JUMP_IF_FALSE);
    emit_byte(OP_POP);
    statement();
    emit_loop(loop_start);

    patch_jump(exit_jump);
    emit_byte(OP_POP);
}

static void synchronise(void) {
    parser.panic_mode = false;

    while (parser.current.type != TOKEN_EOF) {
        if (parser.previous.type == TOKEN_SEMICOLON) return;

        switch (parser.current.type) {
            case TOKEN_CLASS:
            case TOKEN_FUN:
            case TOKEN_VAR:
            case TOKEN_FOR:
            case TOKEN_IF:
            case TOKEN_WHILE:
            case TOKEN_PRINT:
            case TOKEN_RETURN:
                return;
            default:;
        }

        advance();
    }
}

static void declaration(void) {
    if (match(TOKEN_VAR)) {
        var_declaration();
    } else {
        statement();
    }

    if (parser.panic_mode) synchronise();
}

static void statement(void) {
    if (match(TOKEN_PRINT)) {
        print_statement();
    } else if (match(TOKEN_FOR)) {
        for_statement();
    } else if (match(TOKEN_IF)) {
        if_statement();
    } else if (match(TOKEN_WHILE)) {
        while_statement();
    } else if (match(TOKEN_LEFT_BRACE)) {
        begin_scope();
        block();
        end_scope();
    } else {
        expression_statement();
    }
}

static void grouping(bool can_assign) {
    (void)can_assign;

    expression();
    consume(TOKEN_RIGHT_PAREN, "expect ')' after expression.");
}

static void number(bool can_assign) {
    (void)can_assign;

    f64 value = strtod(parser.previous.start, NULL);
    emit_constant(NUMBER_VAL(value));
}

static void or_(bool can_assign) {
    (void)can_assign;

    usize else_jump = emit_jump(OP_JUMP_IF_FALSE);
    usize end_jump = emit_jump(OP_JUMP);

    patch_jump(else_jump);
    emit_byte(OP_POP);

    parse_precedence(PREC_OR);
    patch_jump(end_jump);
}

static void string(bool can_assign) {
    (void)can_assign;

    /* clang-format off */
    emit_constant(OBJ_VAL(copy_string(
        parser.previous.start + 1, parser.previous.length - 2
    )));
    /* clang-format on */
}

static void named_variable(Token name, bool can_assign) {
    u8 get_op, set_op;
    // This is guaranteed to be either -1 if global or 0..=255 if local
    i16 arg = resolve_local(current, &name);

    if (arg != -1) {
        get_op = OP_GET_LOCAL;
        set_op = OP_SET_LOCAL;
    } else {
        arg = identifier_constant(&name);
        get_op = OP_GET_GLOBAL;
        set_op = OP_SET_GLOBAL;
    }

    if (can_assign && match(TOKEN_EQUAL)) {
        expression();
        emit_bytes(set_op, (u8)arg);
    } else {
        emit_bytes(get_op, (u8)arg);
    }
}

static void variable(bool can_assign) {
    named_variable(parser.previous, can_assign);
}

static void unary(bool can_assign) {
    (void)can_assign;

    TokenType operator_type = parser.previous.type;

    // Compile operand.
    parse_precedence(PREC_UNARY);

    switch (operator_type) {
        case TOKEN_BANG:
            emit_byte(OP_NOT);
            break;
        case TOKEN_MINUS:
            emit_byte(OP_NEGATE);
            break;
        default:
            return;
    }
}

static void binary(bool can_assign) {
    (void)can_assign;

    TokenType operator_type = parser.previous.type;
    ParseRule* rule = get_rule(operator_type);
    parse_precedence((Precedence)(rule->precedence + 1));

    switch (operator_type) {
        case TOKEN_BANG_EQUAL:
            emit_bytes(OP_EQUAL, OP_NOT); // `a != b` is the same as `!(a == b)`
            break;
        case TOKEN_EQUAL_EQUAL:
            emit_byte(OP_EQUAL);
            break;
        case TOKEN_GREATER:
            emit_byte(OP_GREATER);
            break;
        case TOKEN_GREATER_EQUAL:
            emit_bytes(OP_LESS, OP_NOT); // `a >= b` is the same as `!(a < b)`
            break;
        case TOKEN_LESS:
            emit_byte(OP_LESS);
            break;
        case TOKEN_LESS_EQUAL:
            emit_bytes(OP_GREATER, OP_NOT); // `a <= b` is the same as `!(a > b)`
            break;
        case TOKEN_PLUS:
            emit_byte(OP_ADD);
            break;
        case TOKEN_MINUS:
            emit_byte(OP_SUBTRACT);
            break;
        case TOKEN_STAR:
            emit_byte(OP_MULTIPLY);
            break;
        case TOKEN_SLASH:
            emit_byte(OP_DIVIDE);
            break;
        default:
            // unreachable;
            return;
    }
}

static void literal(bool can_assign) {
    (void)can_assign;

    switch (parser.previous.type) {
        case TOKEN_FALSE:
            emit_byte(OP_FALSE);
            break;
        case TOKEN_NIL:
            emit_byte(OP_NIL);
            break;
        case TOKEN_TRUE:
            emit_byte(OP_TRUE);
            break;
        default:
            return;
    }
}

// clang-format off
ParseRule rules[] = {
  [TOKEN_LEFT_PAREN]    = {grouping, NULL,   PREC_NONE},
  [TOKEN_RIGHT_PAREN]   = {NULL,     NULL,   PREC_NONE},
  [TOKEN_LEFT_BRACE]    = {NULL,     NULL,   PREC_NONE}, 
  [TOKEN_RIGHT_BRACE]   = {NULL,     NULL,   PREC_NONE},
  [TOKEN_COMMA]         = {NULL,     NULL,   PREC_NONE},
  [TOKEN_DOT]           = {NULL,     NULL,   PREC_NONE},
  [TOKEN_MINUS]         = {unary,    binary, PREC_TERM},
  [TOKEN_PLUS]          = {NULL,     binary, PREC_TERM},
  [TOKEN_SEMICOLON]     = {NULL,     NULL,   PREC_NONE},
  [TOKEN_SLASH]         = {NULL,     binary, PREC_FACTOR},
  [TOKEN_STAR]          = {NULL,     binary, PREC_FACTOR},
  [TOKEN_BANG]          = {unary,    NULL,   PREC_NONE},
  [TOKEN_BANG_EQUAL]    = {NULL,     binary, PREC_EQUALITY},
  [TOKEN_EQUAL]         = {NULL,     NULL,   PREC_NONE},
  [TOKEN_EQUAL_EQUAL]   = {NULL,     binary, PREC_EQUALITY},
  [TOKEN_GREATER]       = {NULL,     binary, PREC_COMPARISON},
  [TOKEN_GREATER_EQUAL] = {NULL,     binary, PREC_COMPARISON},
  [TOKEN_LESS]          = {NULL,     binary, PREC_COMPARISON},
  [TOKEN_LESS_EQUAL]    = {NULL,     binary, PREC_COMPARISON},
  [TOKEN_IDENTIFIER]    = {variable, NULL,   PREC_NONE},
  [TOKEN_STRING]        = {string,   NULL,   PREC_NONE},
  [TOKEN_NUMBER]        = {number,   NULL,   PREC_NONE},
  [TOKEN_AND]           = {NULL,     and_,   PREC_AND},
  [TOKEN_CLASS]         = {NULL,     NULL,   PREC_NONE},
  [TOKEN_ELSE]          = {NULL,     NULL,   PREC_NONE},
  [TOKEN_FALSE]         = {literal,  NULL,   PREC_NONE},
  [TOKEN_FOR]           = {NULL,     NULL,   PREC_NONE},
  [TOKEN_FUN]           = {NULL,     NULL,   PREC_NONE},
  [TOKEN_IF]            = {NULL,     NULL,   PREC_NONE},
  [TOKEN_NIL]           = {literal,  NULL,   PREC_NONE},
  [TOKEN_OR]            = {NULL,     or_,    PREC_OR},
  [TOKEN_PRINT]         = {NULL,     NULL,   PREC_NONE},
  [TOKEN_RETURN]        = {NULL,     NULL,   PREC_NONE},
  [TOKEN_SUPER]         = {NULL,     NULL,   PREC_NONE},
  [TOKEN_THIS]          = {NULL,     NULL,   PREC_NONE},
  [TOKEN_TRUE]          = {literal,  NULL,   PREC_NONE},
  [TOKEN_VAR]           = {NULL,     NULL,   PREC_NONE},
  [TOKEN_WHILE]         = {NULL,     NULL,   PREC_NONE},
  [TOKEN_ERROR]         = {NULL,     NULL,   PREC_NONE},
  [TOKEN_EOF]           = {NULL,     NULL,   PREC_NONE},
};
// clang-format on

static ParseRule* get_rule(TokenType type) {
    return &rules[type];
}

bool compile(const char* source, Chunk* chunk) {
    init_scanner(source);
    Compiler compiler;
    init_compiler(&compiler);
    compiling_chunk = chunk;

    parser.had_err = false;
    parser.panic_mode = false;

    advance();

    while (!match(TOKEN_EOF)) {
        declaration();
    }

    end_compiler();

    return !parser.had_err;
}
