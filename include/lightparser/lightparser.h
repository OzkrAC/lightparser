#ifndef LIGHTPARSER_H
#define LIGHTPARSER_H

/*
 * lightparser: formats described as data, parsed by one verified engine.
 *
 * DRAFT. This is the API that docs/ designs. Nothing implements it yet, and
 * it will change until the engine exists (ROADMAP.md). It compiles against
 * lightc's headers, so programs can be written against it, as
 * examples/serve.c is.
 *
 * A program uses it in three steps:
 *
 *   1. Load a compiled format once: lp_format_load checks the array lpc
 *      wrote, which the program is built with, using the verifier, so
 *      nothing in it is trusted.
 *   2. Parse a stream with lp_start and lp_step, reading input straight into
 *      the room lp_input gives, or parse bytes already in memory with
 *      lp_parse.
 *   3. Read the values through the structs of the header lpc generated for
 *      the format.
 *
 * Nothing here makes a system call, allocates, or calls code of the
 * program's: the program gives the engine all the memory it uses
 * (docs/guarantees.md, G1).
 */

#include <lightc/types.h>
#include <lightc/format.h>
#include <stdbool.h>

/* --- Bytes ---------------------------------------------------------------- */

/* A span: `length` bytes at `data`. Spans in values point into the input. */
typedef struct {
    const uint8_t *data;
    size_t         length;
} lp_bytes;

/* Room for input: where the next bytes go, and how many fit. */
typedef struct {
    uint8_t *data;
    size_t   length;
} lp_space;

/* No unit, rule or check: the value of lp_error's fields that don't apply. */
#define LP_NONE UINT32_MAX

/* --- Arguments ------------------------------------------------------------ */

/* The type of an argument: lp_arg's kind. */
enum {
    LP_ARG_U64 = 1,
    LP_ARG_I64,
    LP_ARG_BOOL,
    LP_ARG_BYTES,
};

/* An argument for a parameter of the unit or protocol a parse starts with,
 * such as the boundary of a MIME multipart. Arguments come in the order the
 * format declares the parameters, and each must have its parameter's type.
 * Bytes are copied into the engine's memory, so they needn't outlive the
 * call that passes them. */
typedef struct {
    uint32_t kind;       /* LP_ARG_* */
    uint32_t _reserved;
    union {
        uint64_t u64;
        int64_t  i64;
        bool     boolean;
        lp_bytes bytes;
    };
} lp_arg;

/* --- Compiled formats ----------------------------------------------------- */

/* A compiled format the verifier has accepted. Its contents are private. It
 * points into the compiled bytes given to lp_format_load, which must outlive
 * it. Once loaded it is only read, so threads can share it. */
typedef struct {
    uint64_t _private[24];
} lp_format;

/* Check `size` bytes of a compiled format with the verifier and make
 * `format` ready to use. `layout_id` is the <FORMAT>_LAYOUT_ID of the
 * generated header the program was built with, so that its structs describe
 * the values this format produces. Gives LC_ERR_BADMSG when the verifier
 * refuses the bytes, and LC_ERR_INVAL when the layout ids differ. */
[[nodiscard]]
lc_result lp_format_load(lp_format *format, const void *compiled, size_t size,
                         uint64_t layout_id);

/* The most memory and window a unit or protocol can need: what lp_start and
 * lp_parse must be given so that no input fails with LP_REASON_MEMORY. */
typedef struct {
    size_t memory;
    size_t window;   /* 0 for a unit parsed by lp_parse */
} lp_needs;

/* What `unit` of `format` needs at most, for lp_parse. Gives LC_ERR_INVAL
 * for a unit that doesn't exist. */
[[nodiscard]]
lc_result lp_unit_needs(const lp_format *format, uint32_t unit, lp_needs *needs);

/* What `protocol` of `format` needs at most, for lp_start. Gives
 * LC_ERR_INVAL for a protocol that doesn't exist. */
[[nodiscard]]
lc_result lp_protocol_needs(const lp_format *format, uint32_t protocol,
                            lp_needs *needs);

/* --- Errors ---------------------------------------------------------------- */

/* Why a parse failed: lp_error's reason. */
enum {
    LP_REASON_MISMATCH = 1,  /* a byte the format doesn't allow there */
    LP_REASON_TRUNCATED,     /* the input ended inside a unit */
    LP_REASON_LIMIT,         /* a unit longer than its limit, or than the window */
    LP_REASON_COUNT,         /* more repetitions than the format allows */
    LP_REASON_REGION,        /* a length past its enclosing region, or bytes left over in one */
    LP_REASON_CHECK,         /* a check that failed, or an element or arm that isn't there */
    LP_REASON_ARITH,         /* arithmetic that overflowed or divided by zero, a number past 2^64-1 */
    LP_REASON_DEPTH,         /* nesting deeper than the unit's depth */
    LP_REASON_MEMORY,        /* the memory given ran out */
};

/* What went wrong, and where. */
typedef struct {
    int32_t  error;      /* LC_ERR_BADMSG; LC_ERR_MSGSIZE for LIMIT and COUNT; LC_ERR_NOMEM for MEMORY; 0 for none */
    uint32_t reason;     /* LP_REASON_* */
    uint64_t offset;     /* the offset in the input of the byte where it was found */
    uint32_t unit;       /* the unit being parsed, or LP_NONE in a protocol statement */
    uint32_t rule;       /* the rule being parsed, or LP_NONE */
    uint32_t check;      /* for LP_REASON_CHECK, the check, let or query; LP_NONE otherwise */
    uint32_t _reserved;
} lp_error;

/* Add a line that says what `error` is to `out`, naming its unit, rule and
 * check when the compiled format kept their names, and giving their numbers
 * when it didn't. */
void lp_error_describe(const lp_format *format, const lp_error *error, lc_format *out);

/* --- Parsing a stream ----------------------------------------------------- */

/* What lp_step stopped for: lp_event's kind. */
enum {
    LP_NEED_INPUT = 1,  /* read into lp_input's room and lp_commit, or lp_finish_input */
    LP_VALUE,           /* a unit's value, from `deliver` */
    LP_DATA,            /* streamed bytes, from `data` */
    LP_SIGNAL,          /* a `signal` of the protocol */
    LP_RELEASE,         /* a delivered value whose block has ended: don't use it after this */
    LP_DONE,            /* the protocol has ended, and so has the input */
    LP_ERROR,           /* the parse failed: see lp_last_error */
};

/* One event of a parse. */
typedef struct {
    uint32_t    kind;    /* LP_NEED_INPUT ... LP_ERROR */
    uint32_t    id;      /* LP_VALUE, LP_RELEASE: the unit. LP_SIGNAL: the signal */
    const void *value;   /* LP_VALUE, LP_RELEASE: the value, a struct of the generated header */
    lp_bytes    data;    /* LP_DATA: the bytes, valid until the next lp_step */
} lp_event;

/* The state of one parse of a stream. Its contents are private, and it
 * holds no pointer into the C stack, so it can be moved between calls. */
typedef struct {
    uint64_t _private[48];
} lp_state;

/* Start parsing a stream with `protocol` of `format`, passing the
 * `arg_count` arguments at `args` (NULL and 0 for a protocol without
 * parameters). The engine keeps its stacks, the values it builds and copies
 * of the byte arguments in the `memory_size` bytes at `memory`, and the
 * input in the `window_size` bytes at `window`. Both stay the engine's
 * until the parse is done with. lp_protocol_needs gives how much of each is
 * enough for any input, to which the memory adds the byte arguments'
 * lengths. Gives LC_ERR_INVAL for a protocol that doesn't exist or
 * arguments that don't match its parameters, and LC_ERR_NOMEM when the
 * memory can't hold the engine's stacks, which the verifier sized. */
[[nodiscard]]
lc_result lp_start(lp_state *state, const lp_format *format, uint32_t protocol,
                   const lp_arg *args, uint32_t arg_count,
                   void *memory, size_t memory_size,
                   uint8_t *window, size_t window_size);

/* The room in the window for the next bytes of input: read(2), recv or
 * lio_read straight into it, then call lp_commit. It is empty only while a
 * unit fills the whole window, which then fails with LP_REASON_LIMIT. */
lp_space lp_input(lp_state *state);

/* Say that `count` bytes, at most the length lp_input gave, were written at
 * the start of its room. */
void lp_commit(lp_state *state, size_t count);

/* Copy as many of the `length` bytes at `bytes` as fit into the window and
 * commit them, returning how many that was. For input that is already in
 * memory elsewhere, and for tests that feed one byte at a time. */
size_t lp_feed(lp_state *state, const void *bytes, size_t length);

/* Say that the input has ended: no bytes will follow those committed. */
void lp_finish_input(lp_state *state);

/* Run the parse until the next event. After LP_DONE it returns LP_DONE
 * again, and after LP_ERROR, LP_ERROR (docs/guarantees.md, G7). */
[[nodiscard]]
lp_event lp_step(lp_state *state);

/* The error that LP_ERROR reported, or one whose .error is 0. */
[[nodiscard]]
lp_error lp_last_error(const lp_state *state);

/* --- Parsing bytes in memory ---------------------------------------------- */

/* Parse the `length` bytes at `bytes` as one `unit` of `format`, which must
 * use every byte, passing the `arg_count` arguments at `args` (NULL and 0
 * for a unit without parameters). The value and its lists go in the
 * `memory_size` bytes at `memory`, and its spans point into `bytes`; both
 * must outlive the value. On success .value points to the value, a struct
 * of the generated header. On failure .error is that of *error, which says
 * what went wrong, and LC_ERR_INVAL means a unit that doesn't exist or
 * arguments that don't match its parameters. */
[[nodiscard]]
lc_result_ptr lp_parse(const lp_format *format, uint32_t unit,
                       const lp_arg *args, uint32_t arg_count,
                       const uint8_t *bytes, size_t length,
                       void *memory, size_t memory_size, lp_error *error);

/* --- Emitting (a later phase: docs/design.md, "Bytes back out") ----------- */

/* Write `value`, a value of `unit`, as bytes into the `capacity` bytes at
 * `buffer`, with the `arg_count` arguments at `args` for the unit's
 * parameters, checking it as a parse would: classes, ranges, lengths and
 * checks. The engine uses the `memory_size` bytes at `memory` for its
 * stacks. Gives the number of bytes written; LC_ERR_BADMSG when the value
 * breaks the format, with *error saying where; and LC_ERR_NOSPC when it
 * doesn't fit. */
[[nodiscard]]
lc_result lp_emit(const lp_format *format, uint32_t unit,
                  const lp_arg *args, uint32_t arg_count, const void *value,
                  uint8_t *buffer, size_t capacity,
                  void *memory, size_t memory_size, lp_error *error);

#endif /* LIGHTPARSER_H */
