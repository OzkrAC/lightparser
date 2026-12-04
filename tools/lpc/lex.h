/*
 * lex.h — lpc's lexer, shared by the parser and the tests.
 *
 * Tokens are read one at a time. A byte class, [...], is read only when the
 * parser asks for one after a '[' token, since only the parser knows whether
 * that '[' starts a class or a subscript.
 */

#ifndef LPC_LEX_H
#define LPC_LEX_H

#include "lpc.h"

typedef enum {
    LPC_TK_EOF,
    LPC_TK_NAME,         /* a name or a reserved word: see keyword */
    LPC_TK_INT,          /* value */
    LPC_TK_CHAR,         /* 'x': value */
    LPC_TK_STRING,       /* "...": bytes, decoded */
    LPC_TK_ISTRING,      /* i"...": bytes, decoded */
    LPC_TK_SEMI,         /* ; */
    LPC_TK_COLON,        /* : */
    LPC_TK_COMMA,        /* , */
    LPC_TK_DOT,          /* . */
    LPC_TK_DOTDOT,       /* .. */
    LPC_TK_ASSIGN,       /* = */
    LPC_TK_ARROW,        /* => */
    LPC_TK_EQ,           /* == */
    LPC_TK_NE,           /* != */
    LPC_TK_IEQ,          /* ~= */
    LPC_TK_LT,           /* < */
    LPC_TK_LE,           /* <= */
    LPC_TK_GT,           /* > */
    LPC_TK_GE,           /* >= */
    LPC_TK_PLUS,         /* + */
    LPC_TK_MINUS,        /* - */
    LPC_TK_STAR,         /* * */
    LPC_TK_SLASH,        /* / */
    LPC_TK_PERCENT,      /* % */
    LPC_TK_AMP,          /* & */
    LPC_TK_SHL,          /* << */
    LPC_TK_SHR,          /* >> */
    LPC_TK_CARET,        /* ^ */
    LPC_TK_PIPE,         /* | */
    LPC_TK_QUESTION,     /* ? */
    LPC_TK_LPAREN,       /* ( */
    LPC_TK_RPAREN,       /* ) */
    LPC_TK_LBRACKET,     /* [ */
    LPC_TK_RBRACKET,     /* ] */
    LPC_TK_LBRACE,       /* { */
    LPC_TK_RBRACE,       /* } */
} lpc_token_kind;

/* The reserved words: no declaration, field, parameter, tag or variable can
 * be named one (docs/language.md, Files, imports and lexical rules). The
 * declaration words, limit, depth and data are not reserved: the parser
 * knows them by their place. */
typedef enum {
    LPC_KW_NONE,
    /* terms */
    LPC_KW_BYTES, LPC_KW_SEP, LPC_KW_CHOICE, LPC_KW_MATCH, LPC_KW_IF,
    LPC_KW_SIZED, LPC_KW_IN, LPC_KW_SPAN, LPC_KW_SKIP, LPC_KW_PAD,
    LPC_KW_END, LPC_KW_EMPTY, LPC_KW_DEC, LPC_KW_HEX, LPC_KW_OCT,
    LPC_KW_UNTIL, LPC_KW_NUMBER, LPC_KW_BOOL, LPC_KW_UNDERSCORE,
    /* expressions */
    LPC_KW_AND, LPC_KW_OR, LPC_KW_NOT, LPC_KW_TRUE, LPC_KW_FALSE,
    LPC_KW_IT, LPC_KW_ACC, LPC_KW_INDEX, LPC_KW_MATCHED, LPC_KW_LEFT,
    LPC_KW_MORE, LPC_KW_AS, LPC_KW_IS, LPC_KW_WHERE, LPC_KW_THEN,
    LPC_KW_ELSE,
    /* records and protocols */
    LPC_KW_LET, LPC_KW_CHECK, LPC_KW_VAR, LPC_KW_DELIVER, LPC_KW_RUN,
    LPC_KW_SIGNAL, LPC_KW_ALIGN, LPC_KW_LOOP, LPC_KW_WHILE, LPC_KW_BREAK,
    LPC_KW_DATA_TO_END, LPC_KW_SKIP_TO_END,
} lpc_keyword;

typedef struct {
    uint8_t    kind;       /* lpc_token_kind */
    uint8_t    keyword;    /* lpc_keyword, for LPC_TK_NAME */
    bool       adjacent;   /* nothing between it and the token before it */
    uint32_t   offset;
    uint32_t   length;
    uint64_t   value;      /* an integer's or a char's */
    lpc_number number;     /* for LPC_KW_NUMBER: which number type */
    lpc_bytes  bytes;      /* a string's bytes, decoded; a name's text */
} lpc_token;

typedef struct {
    const lpc_source *source;
    lpc_memory       *memory;
    lpc_error        *error;
    uint32_t          at;        /* the next byte to read */
    uint32_t          last_end;  /* where the last token ended */
} lpc_lexer;

/* Start reading `source`. Errors go to `error`. */
void lpc_lex_init(lpc_lexer *lexer, const lpc_source *source, lpc_memory *memory,
                  lpc_error *error);

/* Read the next token into `token`. False on an error, which is in the
 * lexer's error. */
bool lpc_lex_next(lpc_lexer *lexer, lpc_token *token);

/* Read the rest of a byte class whose '[' was the last token read, up to and
 * with its ']'. The class is in `set`; `end` is the offset after the ']'. */
bool lpc_lex_class(lpc_lexer *lexer, lpc_byteset *set, uint32_t *end);

/* The reserved word `text` is, and its number type for LPC_KW_NUMBER; or
 * LPC_KW_NONE. */
lpc_keyword lpc_keyword_of(const uint8_t *text, uint32_t length, lpc_number *number);

/* Whether `text` is a name or a reserved word as the lexer reads them. */
bool lpc_is_word(const uint8_t *text, uint32_t length);

#endif /* LPC_LEX_H */
