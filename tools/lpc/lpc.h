/*
 * lpc — the compiler of LPS, lightparser's description language.
 *
 * This header is lpc's library: everything but its main. Like the verifier
 * and the engine, the library takes all its memory from the caller and calls
 * no function of liblightc.a, so it compiles hosted too and the fuzzers can
 * link it (docs/design.md, D10). It includes nothing but the compiler's
 * freestanding headers. Only main.c reads and writes files, through sys.h.
 *
 * What exists so far is ROADMAP 1.1 to 1.5. lpc_parse reads one file into
 * a tree, or stops at the first error. lpc_check resolves a program's
 * names, gives every term its kind and type and refuses what the language
 * does about names and types; lpc_layout lays out the C types its units
 * need; lpc_analyze checks that the grammar decides by the next token and
 * always makes progress, and builds the alternations' dispatches;
 * lpc_bound bounds what each unit and protocol can use. lpc_run, the
 * reference interpreter, runs a program over an input, and counts what it
 * uses against those bounds. docs/language.md is the language they read;
 * where the two disagree, the reference decides.
 */

#ifndef LPC_H
#define LPC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* --- Memory --------------------------------------------------------------- */

/* All of lpc's memory: one block from the caller, handed out in order and
 * never freed. Running out is an error like any other, reported where it
 * happened. */
typedef struct {
    uint8_t *base;
    size_t   size;
    size_t   used;
} lpc_memory;

/* Use the `size` bytes at `base`, which must stay valid as long as anything
 * allocated from them is used. */
static inline void lpc_memory_init(lpc_memory *memory, void *base, size_t size) {
    memory->base = (uint8_t *)base;
    memory->size = size;
    memory->used = 0;
}

/* `size` bytes, zeroed and aligned to 8, or NULL when there is no room. */
void *lpc_allocate(lpc_memory *memory, size_t size);

/* --- Sources and errors ---------------------------------------------------- */

/* A file's text, as read. `id` tells the files of one compile apart. */
typedef struct {
    const char    *path;
    const uint8_t *text;
    uint32_t       length;
    uint32_t       id;
} lpc_source;

/* The longest source lpc reads: offsets are 32 bits, with room to spare. */
#define LPC_MAX_SOURCE (16u << 20)

/* A place in a source: the file's id and the byte offset in it. */
typedef struct {
    uint32_t file;
    uint32_t offset;
} lpc_pos;

/* The file of what no file declares, such as the predefined names. */
#define LPC_NO_FILE UINT32_MAX

/* An error: where it is, how many bytes of the source it covers (0 at the
 * end of a file), and what's wrong, as text that needs nothing added. A
 * note, when `note` isn't NULL, points at a second place, such as the first
 * declaration of a name declared twice. */
typedef struct {
    lpc_pos     pos;
    uint32_t    length;
    const char *message;
    lpc_pos     note_pos;
    uint32_t    note_length;
    const char *note;
} lpc_error;

/* --- The syntax tree ------------------------------------------------------- */

/* Bytes: a name or a literal's bytes. Names point into the source; a
 * literal's bytes are decoded, in lpc's memory. */
typedef struct {
    const uint8_t *data;
    uint32_t       length;
} lpc_bytes;

/* A set of bytes, bit b of bits[b / 64] for byte b. */
typedef struct {
    uint64_t bits[4];
} lpc_byteset;

static inline void lpc_byteset_add(lpc_byteset *set, unsigned byte) {
    set->bits[byte >> 6] |= (uint64_t)1 << (byte & 63);
}

static inline bool lpc_byteset_has(const lpc_byteset *set, unsigned byte) {
    return (set->bits[byte >> 6] >> (byte & 63)) & 1;
}

/* The tokens a decision looks at: the 256 bytes, and the end of the region,
 * which LPC_TOKEN_END stands for. */
#define LPC_TOKEN_END 256u

typedef struct {
    lpc_byteset bytes;
    bool        end;
} lpc_tokens;

static inline bool lpc_tokens_has(const lpc_tokens *set, unsigned token) {
    return token == LPC_TOKEN_END ? set->end : lpc_byteset_has(&set->bytes, token);
}

/* How an alternation or a choice decides (docs/language.md, Repetition,
 * choice and determinism): by the next token, once it has matched the
 * literal bytes its alternatives start with in common. Node 0 is where the
 * decision starts, and every node is reached after `depth` such bytes. An
 * entry of `next` is an alternative's index, which goes on from there,
 * at byte `depth` of its literal or after it; LPC_DISPATCH_NODE | k, which
 * consumes the byte and goes to node k; or LPC_DISPATCH_NONE, a
 * MISMATCH. A token no alternative takes goes to the one there that can be
 * nothing, if there is one, so that what comes after fails on it. */
#define LPC_DISPATCH_NONE UINT32_MAX
#define LPC_DISPATCH_NODE 0x80000000u

typedef struct {
    uint32_t depth;
    uint32_t next[257];      /* by token */
} lpc_dispatch_node;

typedef struct {
    uint32_t           count;
    lpc_dispatch_node *nodes;
} lpc_dispatch;

/* The fewest bytes a term that can never match consumes. */
#define LPC_NEVER UINT64_MAX

typedef struct lpc_expr lpc_expr;
typedef struct lpc_term lpc_term;
typedef struct lpc_type lpc_type;
typedef struct lpc_decl lpc_decl;
typedef struct lpc_member lpc_member;

/* A list of expressions: arguments, delimiters, the keys of a match arm. */
typedef struct lpc_expr_list {
    struct lpc_expr_list *next;
    lpc_expr             *expr;
    lpc_expr             *where;   /* a call's `l where p`, or NULL */
} lpc_expr_list;

/* The number types: u8 to f64le, and the forms with a byte order read at
 * run time, u16(o) to f64(o). */
typedef enum {
    LPC_ORDER_NONE,      /* one byte: u8, i8 */
    LPC_ORDER_BIG,
    LPC_ORDER_LITTLE,
    LPC_ORDER_RUNTIME,   /* u32(o): the order is an expression */
} lpc_order;

typedef enum {
    LPC_NUMBER_UNSIGNED,
    LPC_NUMBER_SIGNED,
    LPC_NUMBER_FLOAT,
} lpc_number_format;

typedef struct {
    uint8_t width;       /* bytes: 1, 2, 3, 4 or 8 */
    uint8_t format;      /* lpc_number_format */
    uint8_t order;       /* lpc_order */
} lpc_number;

/* --- Expressions --- */

typedef enum {
    LPC_E_INT,           /* value; `is_char` for 'x' */
    LPC_E_STRING,        /* bytes */
    LPC_E_BOOL,          /* value: 0 or 1 */
    LPC_E_NAME,          /* name */
    LPC_E_IT,
    LPC_E_ACC,
    LPC_E_INDEX,
    LPC_E_MATCHED,
    LPC_E_LEFT,
    LPC_E_MORE,
    LPC_E_CLASS,         /* class: a [...] literal, for `in` and the trims */
    LPC_E_UNARY,         /* op, a */
    LPC_E_BINARY,        /* op, a, b */
    LPC_E_IF,            /* a: the condition, b: then, c: else */
    LPC_E_CALL,          /* name, args */
    LPC_E_FIELD,         /* a.name */
    LPC_E_SUBSCRIPT,     /* a[b] */
    LPC_E_AS,            /* a as term */
    LPC_E_IS,            /* a is name */
    LPC_E_IN,            /* a in class, or a in name */
} lpc_expr_kind;

typedef enum {
    LPC_OP_NEG, LPC_OP_NOT,
    LPC_OP_OR, LPC_OP_AND,
    LPC_OP_EQ, LPC_OP_NE, LPC_OP_IEQ,
    LPC_OP_LT, LPC_OP_LE, LPC_OP_GT, LPC_OP_GE,
    LPC_OP_ADD, LPC_OP_SUB, LPC_OP_MUL, LPC_OP_DIV, LPC_OP_MOD,
    LPC_OP_AND_BITS, LPC_OP_SHL, LPC_OP_SHR, LPC_OP_POW,
} lpc_op;

struct lpc_expr {
    uint8_t        kind;     /* lpc_expr_kind */
    uint8_t        op;       /* lpc_op */
    bool           is_char;
    lpc_pos        pos;
    uint64_t       value;
    lpc_bytes      name;     /* a name, a field, a tag, a built-in's name */
    lpc_bytes      bytes;    /* a string's bytes */
    lpc_byteset    class;
    lpc_expr      *a, *b, *c;
    lpc_term      *term;     /* `as` */
    lpc_expr_list *args;

    /* Set by lpc_check. */
    lpc_type       *type;     /* NULL for a name that isn't a value, such as an enum's */
    lpc_decl       *decl;     /* a global name's declaration */
    struct lpc_param *param;  /* a parameter's */
    lpc_member     *member;   /* a field's, let's or tag's: a name's, or .name's */
    bool            is_const; /* its value is known: folded, or bytes for a span */
    bool            is_fixed; /* known once each call's constant arguments are */
    bool            flexible; /* an integer constant that takes the other operand's type */
    uint64_t        folded;   /* a constant's value: an integer's bits, or a bool */
};

/* --- Terms --- */

typedef enum {
    LPC_Q_NONE,
    LPC_Q_OPTIONAL,      /* ? */
    LPC_Q_STAR,          /* * */
    LPC_Q_PLUS,          /* + */
    LPC_Q_RANGE,         /* {min,max}, or {min,} when max is NULL */
    LPC_Q_EXACT,         /* {count}: min is the count */
} lpc_quant_kind;

typedef struct {
    uint8_t   kind;      /* lpc_quant_kind */
    lpc_expr *min;
    lpc_expr *max;
} lpc_quant;

typedef enum {
    LPC_I_FIELD,         /* name: term; */
    LPC_I_TERM,          /* term; */
    LPC_I_LET,           /* let name = expr; */
    LPC_I_CHECK,         /* check [name:] expr; name.length is 0 without a name */
} lpc_item_kind;

typedef struct lpc_item {
    struct lpc_item *next;
    uint8_t          kind;   /* lpc_item_kind */
    lpc_pos          pos;
    lpc_bytes        name;
    lpc_term        *term;
    lpc_expr        *expr;
    lpc_member      *member; /* set by lpc_check: a field's or a let's */
} lpc_item;

/* An arm of a choice (tag: term;) or of a match (keys => tag: term;). A
 * match arm with no keys is the `_` arm. */
typedef struct lpc_arm {
    struct lpc_arm *next;
    lpc_pos         pos;
    lpc_expr_list  *keys;
    lpc_bytes       tag;
    lpc_term       *term;
} lpc_arm;

typedef enum {
    LPC_T_STRING,        /* bytes; icase for i"..." */
    LPC_T_CLASS,         /* class: one byte of it */
    LPC_T_REF,           /* name, args */
    LPC_T_NUMBER,        /* number; order for u32(o) */
    LPC_T_DIGITS,        /* dec, hex or oct: digits; quant */
    LPC_T_BYTES,         /* bytes; count for bytes[n]; delims for bytes until(...) */
    LPC_T_RECORD,        /* items */
    LPC_T_SEQ,           /* terms */
    LPC_T_ALT,           /* terms: t1 | t2 | ... */
    LPC_T_REPEAT,        /* body, quant */
    LPC_T_SEP,           /* body: the element, sep: the separator, quant */
    LPC_T_CHOICE,        /* arms */
    LPC_T_MATCH,         /* expr, arms */
    LPC_T_IF,            /* expr, body */
    LPC_T_SIZED,         /* number: the length's type; min and max, or NULL; body */
    LPC_T_IN,            /* count for in[n], or delims for in until(...); body */
    LPC_T_SPAN,          /* body */
    LPC_T_SKIP,          /* body */
    LPC_T_PAD,           /* count; pad_any, or the byte in bytes */
    LPC_T_END,
    LPC_T_EMPTY,
} lpc_term_kind;

typedef enum {
    LPC_DIGITS_DEC,
    LPC_DIGITS_HEX,
    LPC_DIGITS_OCT,
} lpc_digits;

struct lpc_term {
    lpc_term      *next;     /* in a sequence's or an alternation's list */
    uint8_t        kind;     /* lpc_term_kind */
    uint8_t        digits;   /* lpc_digits */
    bool           icase;
    bool           pad_any;
    lpc_pos        pos;
    lpc_bytes      name;
    lpc_bytes      bytes;
    lpc_byteset    class;
    lpc_number     number;
    lpc_quant      quant;
    lpc_expr      *expr;     /* match's subject, if's condition, a number's order */
    lpc_expr      *count;    /* bytes[n], in[n], pad(n, ...) */
    lpc_expr      *min, *max; /* sized<..., min..max> */
    lpc_expr_list *args;
    lpc_expr_list *delims;   /* until(...) */
    lpc_term      *terms;    /* a sequence's or an alternation's */
    lpc_term      *body;
    lpc_term      *sep;
    lpc_item      *items;
    lpc_arm       *arms;

    /* Set by lpc_check. */
    uint8_t         value_kind; /* lpc_kind */
    lpc_type       *type;       /* its value's: none for void, bool for presence, span for text */
    lpc_decl       *decl;       /* the rule or class a reference names */

    /* Set by lpc_analyze. */
    lpc_term       *parent;     /* the term it's in; NULL at the top of a rule, a unit or an `as` */
    lpc_decl       *owner;      /* the rule or unit it's written in */
    lpc_tokens      first;      /* the tokens it can start with */
    lpc_tokens      follow;     /* the tokens that can come right after it */
    bool            nullable;   /* it can match nothing, whatever comes next */
    bool            reads_end;  /* bytes, left or end in its own region: it needs that region's end */
    uint64_t        fewest;     /* the fewest bytes it consumes, or LPC_NEVER */
    lpc_dispatch   *dispatch;   /* an alternation's or a choice's */
};

/* --- Byte classes in class declarations --- */

typedef enum {
    LPC_C_LITERAL,       /* [...] */
    LPC_C_NAME,          /* a class's name */
    LPC_C_UNION,         /* a + b */
    LPC_C_DIFFERENCE,    /* a - b */
} lpc_class_kind;

typedef struct lpc_class_expr {
    uint8_t                kind;   /* lpc_class_kind */
    lpc_pos                pos;
    lpc_byteset            set;
    lpc_bytes              name;
    struct lpc_class_expr *a, *b;
} lpc_class_expr;

/* --- Protocol statements --- */

typedef enum {
    LPC_S_LET,           /* let name = [in[count]] unit[(args)]; */
    LPC_S_SKIP,          /* skip unit[(args)]; */
    LPC_S_SKIP_UNTIL,    /* skip until(delims); */
    LPC_S_DELIVER,       /* deliver name; */
    LPC_S_DATA,          /* data(expr); */
    LPC_S_DATA_UNTIL,    /* data until(delims); */
    LPC_S_DATA_TO_END,
    LPC_S_SKIP_TO_END,
    LPC_S_RUN,           /* run unit[(args)] [until(delims)]; */
    LPC_S_SIGNAL,        /* signal name; */
    LPC_S_ALIGN,         /* align(expr, "b" | any); */
    LPC_S_CHECK,         /* check [name:] expr; */
    LPC_S_VAR,           /* var name = expr; */
    LPC_S_ASSIGN,        /* name = expr; */
    LPC_S_IF,            /* if (expr) body [else orelse] */
    LPC_S_LOOP,          /* loop body */
    LPC_S_WHILE,         /* while (expr) body */
    LPC_S_BREAK,
    LPC_S_END,
} lpc_stmt_kind;

typedef struct lpc_stmt {
    struct lpc_stmt *next;
    uint8_t          kind;   /* lpc_stmt_kind */
    bool             pad_any;
    lpc_pos          pos;
    lpc_bytes        name;   /* the bound, delivered, assigned or checked name, or the signal's */
    lpc_bytes        target; /* the unit or protocol a let, skip or run names */
    lpc_bytes        bytes;  /* align's byte */
    lpc_expr        *expr;
    lpc_expr        *count;  /* let's in[count] */
    lpc_expr_list   *args;
    lpc_expr_list   *delims;
    struct lpc_stmt *body;   /* if's, loop's and while's block */
    struct lpc_stmt *orelse; /* if's else: a block, or one if statement */
    lpc_decl        *decl;   /* set by lpc_check: the unit or protocol of target */
} lpc_stmt;

/* --- Declarations --- */

typedef enum {
    LPC_TYPE_U64,
    LPC_TYPE_I64,
    LPC_TYPE_BOOL,
    LPC_TYPE_SPAN,
} lpc_param_type;

typedef struct lpc_param {
    struct lpc_param *next;
    lpc_pos           pos;
    lpc_bytes         name;
    uint8_t           type;  /* lpc_param_type */
    bool              is_const; /* set by lpc_check: used where a constant must be */
    lpc_type         *value_type; /* set by lpc_check: u64, i64, bool or span */
} lpc_param;

typedef struct lpc_enum_member {
    struct lpc_enum_member *next;
    lpc_pos                 pos;
    lpc_bytes               name;
    lpc_expr               *value;
} lpc_enum_member;

typedef enum {
    LPC_D_IMPORT,        /* path in bytes */
    LPC_D_CONST,         /* name = expr */
    LPC_D_ENUM,          /* name : width { members } */
    LPC_D_CLASS,         /* name = class */
    LPC_D_RULE,          /* name(params) = term */
    LPC_D_UNIT,          /* name(params) limit expr [depth depth] = term */
    LPC_D_PROTOCOL,      /* name(params) [depth depth] { body } */
} lpc_decl_kind;

struct lpc_decl {
    struct lpc_decl *next;
    uint8_t          kind;   /* lpc_decl_kind */
    uint8_t          width;  /* an enum's, in bytes: 1, 2, 4 or 8 */
    lpc_pos          pos;
    lpc_bytes        name;
    lpc_bytes        bytes;  /* an import's path */
    lpc_param       *params;
    lpc_expr        *expr;   /* a const's value, a unit's limit */
    lpc_expr        *depth;
    lpc_term        *term;
    lpc_class_expr  *class;
    lpc_enum_member *members;
    lpc_stmt        *body;

    /* An import's file: set by whoever reads the files, before lpc_check. */
    struct lpc_file *imported;

    /* Set by lpc_check. */
    uint32_t         index;      /* among the program's declarations */
    uint8_t          state;      /* lpc_check's own */
    uint8_t          value_kind; /* a rule's or unit's: lpc_kind */
    bool             recursive;  /* a rule or protocol that can reach itself */
    lpc_type        *type;       /* a rule's or unit's value, as a term's */
    lpc_type        *shell;      /* a rule's record or variant, made before its term is checked */
    lpc_byteset      set;        /* a class's bytes */
    void            *lookup;     /* an enum's members, by name */
    lpc_decl       **deps;       /* the declarations it names */
    uint32_t         dep_count;

    /* Set by lpc_bound, for a unit or protocol: what any input can make it
     * use, counted as docs/vm.md's Memory says. */
    uint64_t         memory;     /* value memory: the output area and the construction stack */
    uint64_t         retained;   /* a unit's: what its value keeps once parsed */
    uint64_t         skipped;    /* a unit's: the memory skip u can use, its value dropped */
    uint64_t         pinned;     /* a unit's: the most bytes it consumes */
    uint64_t         window;     /* the most window in use at once */
    uint64_t         room;       /* the window to give: for a protocol, window and the largest unit again */
    uint64_t         examined;   /* the most times one byte is examined */
};

/* A file: its declarations, in order. */
typedef struct lpc_file {
    const lpc_source *source;
    lpc_decl         *decls;
} lpc_file;

/* --- Parsing --------------------------------------------------------------- */

/* Parse `source` into a tree in `memory`. Returns the tree, or NULL with the
 * first error in `error`. Nothing in the source is trusted: a source of any
 * bytes either parses or fails with an error, within the memory given and
 * with the parser's nesting limited, so no input can exhaust the stack. */
lpc_file *lpc_parse(const lpc_source *source, lpc_memory *memory, lpc_error *error);

/* How deep terms, expressions and blocks may nest in a source. */
#define LPC_MAX_NESTING 200

/* --- Types ------------------------------------------------------------------ */

/* What a term's value is (docs/language.md, Void, text and structured
 * terms). */
typedef enum {
    LPC_KIND_VOID = 1,   /* no value: literals, empty, end, pad, skip */
    LPC_KIND_PRESENCE,   /* t? of a void t: text in a sequence, a bool held alone */
    LPC_KIND_TEXT,       /* the span of the bytes it matched */
    LPC_KIND_VALUE,      /* a structured value, of its type */
} lpc_kind;

typedef enum {
    LPC_TY_BOOL,
    LPC_TY_INT,          /* width, is_signed */
    LPC_TY_FLOAT,        /* width: 4 or 8 */
    LPC_TY_SPAN,
    LPC_TY_RECORD,       /* name, members: its fields and lets */
    LPC_TY_VARIANT,      /* name, members: its arms */
    LPC_TY_LIST,         /* element */
    LPC_TY_OPTIONAL,     /* element */
} lpc_type_kind;

/* A field or let of a record, or an arm of a variant. */
struct lpc_member {
    lpc_member *next;
    lpc_pos     pos;
    lpc_bytes   name;       /* the field's, the let's or the arm's tag */
    lpc_type   *type;       /* NULL for an arm with no value */
    bool        is_let;
    struct lpc_item *item;  /* set by lpc_bound: the field or let it is */

    /* Set by lpc_layout. */
    bool        by_pointer; /* held by pointer, since it holds the type it's in */
    uint32_t    offset;     /* in its struct; an arm's is the union's */
    uint32_t    pad_before; /* padding bytes before it, or before its has_ */
    uint32_t    pad_index;  /* that padding's name: _pad0, _pad1... */
};

struct lpc_type {
    uint8_t     kind;       /* lpc_type_kind */
    uint8_t     width;      /* INT and FLOAT: the bytes it's read from: 1, 2, 3, 4 or 8 */
    bool        is_signed;
    uint8_t     state;      /* lpc_layout's own */
    lpc_pos     pos;        /* RECORD and VARIANT: where it's written */
    lpc_bytes   name;       /* its C name without the format's prefix */
    lpc_type   *element;    /* LIST and OPTIONAL */
    lpc_member *members;    /* RECORD and VARIANT, in order */
    uint32_t    member_count;
    lpc_type   *next;       /* the program's types, then lpc_layout's C types */
    lpc_decl   *owner;      /* the rule or unit whose shell it is, if it is one */
    lpc_type   *list;       /* the list of this type, once there is one */
    lpc_type   *optional;   /* the optional of this type, once there is one */
    void       *lookup;     /* lpc_check's index of the members, by name */
    bool        by_pointer; /* OPTIONAL laid out alone: holds its element by pointer */

    /* Set by lpc_layout. */
    uint32_t    mark;         /* lpc_layout's own */
    uint32_t    size;
    uint32_t    align;
    uint32_t    value_offset; /* VARIANT: where its arms start; OPTIONAL: where its value is */
    uint32_t    pad_after;    /* padding at the end */
    uint32_t    pad_index;    /* that padding's name */
};

/* --- Checking ------------------------------------------------------------- */

/* A name the program declares by using it, such as a signal's. */
typedef struct lpc_name {
    struct lpc_name *next;
    lpc_pos          pos;
    lpc_bytes        name;
} lpc_name;

/* One format: the file named for it, and every file it imports. */
typedef struct {
    lpc_file  *root;
    lpc_bytes  name;            /* the C prefix, as http1 for http1.lps */

    /* Set by lpc_check. */
    lpc_decl **decls;           /* every declaration: the predefined, then the files', the root's last */
    uint32_t   decl_count;
    lpc_type  *types;           /* its records, variants, lists and optionals, in the order made */
    lpc_name  *checks;          /* its named checks, in the order written */
    lpc_name  *signals;         /* its signals, each once, in the order first written */

    /* Set by lpc_layout, which lays out every type: the C types the units'
     * values need, in the order a header defines them. */
    lpc_type  *ctypes;
} lpc_program;

/* Resolve every name of `program`'s files, give every term its kind and
 * type, and check them (docs/language.md, What lpc refuses: the cases about
 * names and types). Imports' `imported` must be set. The files' trees take
 * what it finds, so a tree is checked once, for one program. False with the
 * first error in `error`. */
bool lpc_check(lpc_program *program, lpc_memory *memory, lpc_error *error);

/* Lay out the C types of the values `program`'s units give, after
 * lpc_check: sizes, alignments, offsets and padding, the same on x86_64
 * and aarch64. False with the first error in `error`. */
bool lpc_layout(lpc_program *program, lpc_memory *memory, lpc_error *error);

/* Analyze `program`'s grammar, after lpc_check: every term's first and
 * follow tokens and the fewest bytes it consumes, and every alternation's
 * and choice's dispatch, its literal alternatives left-factored. Refuses
 * (docs/language.md, What lpc refuses) a decision the next token can't
 * make, a repetition or protocol loop that can go round without consuming
 * a byte, bytes, left or end where the region's end is unknown, and a rule
 * or unit that can never match or never fit its limit. False with the
 * first error in `error`. */
bool lpc_analyze(lpc_program *program, lpc_memory *memory, lpc_error *error);

/* Compute every unit's and protocol's bounds, after lpc_analyze: the most
 * value memory and window any input can make it use, and the most times it
 * examines one byte (docs/vm.md, Memory). What it needs to work them out
 * it takes from `memory`, past what's used, and gives back. False with the
 * first error: a bound past 2^56 bytes, or memory nothing bounds. */
bool lpc_bound(lpc_program *program, lpc_memory *memory, lpc_error *error);

/* --- The reference interpreter -------------------------------------------- */

/* What a parse does, as lp_step reports it: lpc_run's events, and why one
 * failed (include/lightparser/lightparser.h, LP_* and LP_REASON_*). */
typedef enum {
    LPC_EV_NEED_INPUT = 1, /* the input given has run out, and hasn't ended */
    LPC_EV_VALUE,          /* deliver */
    LPC_EV_DATA,           /* data, data until or data_to_end */
    LPC_EV_SIGNAL,
    LPC_EV_RELEASE,        /* a delivered value's block has ended */
    LPC_EV_DONE,
    LPC_EV_ERROR,
} lpc_event_kind;

typedef enum {
    LPC_REASON_MISMATCH = 1,
    LPC_REASON_TRUNCATED,
    LPC_REASON_LIMIT,
    LPC_REASON_COUNT,
    LPC_REASON_REGION,
    LPC_REASON_CHECK,
    LPC_REASON_ARITH,
    LPC_REASON_DEPTH,
    LPC_REASON_MEMORY,
} lpc_reason;

typedef struct {
    uint8_t         kind;    /* lpc_event_kind */
    const lpc_decl *unit;    /* VALUE and RELEASE */
    const void     *value;   /* VALUE and RELEASE: the unit's value, in its C layout; NULL for none */
    uint64_t        serial;  /* VALUE and RELEASE: which unit a protocol bound, from 1 in order */
    lpc_bytes       signal;  /* SIGNAL */
    uint64_t        offset;  /* DATA: where its bytes are in the input */
    uint64_t        length;  /* DATA */
} lpc_event;

/* Why a parse failed, and where (docs/language.md, Errors). */
typedef struct {
    uint8_t         reason;   /* lpc_reason */
    uint64_t        offset;   /* in the input, of the byte where it was found */
    const lpc_decl *unit;     /* the unit being parsed, or NULL in a protocol's statement */
    const lpc_decl *rule;     /* the innermost rule being parsed, or NULL */
    lpc_bytes       check;    /* CHECK: the check's or let's name, or none */
    bool            unnamed;  /* CHECK: a check with no name, named after its line: pos's */
    lpc_pos         pos;      /* the term, expression or statement that found it */
    const char     *internal; /* set when the interpreter itself failed, and nothing else is */
} lpc_fault;

/* An argument of the unit or protocol lpc_run starts. */
typedef struct {
    uint8_t   type;      /* lpc_param_type */
    uint64_t  value;     /* a u64, an i64's bits or a bool */
    lpc_bytes bytes;     /* a span */
} lpc_arg;

typedef struct {
    void (*event)(void *context, const lpc_event *event);
    void *context;
} lpc_events;

/* What a run used, counted as docs/vm.md's Memory says the engine uses it,
 * for lpc_bound's bounds to be checked against. */
typedef struct {
    uint64_t memory;     /* the most value memory in use at once */
    uint64_t window;     /* the most window in use at once */
    uint64_t examined;   /* the most times one byte was examined */
} lpc_counts;

/* Run `start`, a unit or protocol of a program lpc_check, lpc_layout and
 * lpc_analyze accepted, over the `length` bytes at `input`, giving each
 * event to `events`: docs/language.md read directly, over the syntax tree.
 * The engine must do as it does on every input (docs/testing.md, The
 * oracle). A unit is parsed as lp_parse would, as the whole of the input. The
 * input has ended when `ended`; otherwise lpc_run goes as far as the bytes
 * given decide, and stops with LPC_EV_NEED_INPUT, so that a run over each
 * prefix of an input gives a prefix of its events. The values, and what the
 * events point to, are in `memory`. Returns the last event's kind: DONE,
 * ERROR, with *fault saying why, or NEED_INPUT; or 0 when the interpreter
 * itself failed, with fault->internal saying why. Unless `counts` is NULL,
 * it says what the run used, the parse up to a failure included: the
 * counting takes a byte of `memory` for each byte of input. */
uint8_t lpc_run(const lpc_program *program, const lpc_decl *start,
                const lpc_arg *args, uint32_t arg_count,
                const uint8_t *input, size_t length, bool ended,
                lpc_memory *memory, const lpc_events *events, lpc_fault *fault, lpc_counts *counts);

/* --- Output ---------------------------------------------------------------- */

/* Where lpc writes text: `write` is called with each piece, in order. */
typedef struct {
    void (*write)(void *context, const uint8_t *bytes, size_t length);
    void *context;
} lpc_sink;

/* Write `file`'s tree as S-expressions, one declaration a line: the form the
 * parser's tests compare (tests/lpc/). */
void lpc_dump(const lpc_file *file, const lpc_sink *out);

/* Write `program`'s C types as lpc_layout laid them out: each struct with
 * its size and alignment, then each member's offset, size, C type and name,
 * padding included. tests/lpc/ compares it, and tests/test_lpc.c writes the
 * same from tests/http1.h. */
void lpc_dump_layout(const lpc_program *program, const lpc_sink *out);

/* Write `event` as one line, a VALUE's value after it on lines of its own,
 * walking the value's C layout: every field, list and arm, spans with their
 * offset in the `length` bytes at `input` when they're there, and DATA as
 * its offset and length. The same events give the same text, so tests
 * compare it (tests/corpus/). */
void lpc_dump_event(const lpc_event *event, const uint8_t *input, size_t length, const lpc_sink *out);

/* The name of an lpc_reason: MISMATCH and the rest. */
const char *lpc_reason_name(uint8_t reason);

#endif /* LPC_H */
