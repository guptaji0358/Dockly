/* The whole contract between Dockly's C++ code and the Rust DLL (dockly_native.dll).
 *
 * Rules
 *  - C ABI only. Symbols start with dn_. Fixed-width integer types.
 *  - The caller owns every buffer. No allocation crosses the boundary.
 *  - Every call that can fail returns a dn status; results go through out-pointers.
 *  - Nothing unwinds across the boundary: a Rust panic becomes DN_ERR_PANIC.
 *  - Single structs begin with struct_size, which the caller sets to sizeof(the struct) before
 *    the call. Arrays pass the element size, which must match exactly.
 *  - Long-lived state is a numeric handle with dn_*_open / dn_*_close. A closed or unknown handle
 *    is refused with DN_ERR_ARG.
 *  - Text is NUL-terminated UTF-8 in fixed-size fields, cut at a character boundary if too long.
 *  - Every function is safe to call from any thread.
 *  - Changing a signature, a layout or the meaning of a field bumps DN_ABI_VERSION.
 *
 * Keep this file in step with src/lib.rs and the #[repr(C)] structs beside it.
 */
#ifndef DOCKLY_NATIVE_H
#define DOCKLY_NATIVE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DN_ABI_VERSION 11u

#define DN_OK 0
#define DN_ERR_ARG (-1)   /* null or misaligned pointer, unknown kind or handle */
#define DN_ERR_SIZE (-2)  /* struct_size too small, or element size wrong */
#define DN_ERR_OS (-3)    /* a Windows call failed */
#define DN_ERR_PANIC (-4) /* internal error in the library */
#define DN_ERR_MORE (-5)  /* the array is too small; *count says how many elements are needed */
#define DN_ERR_LIMIT (-6) /* too many open handles */

typedef struct dn_system_info {
    uint32_t struct_size;
    uint32_t logical_processors; /* all processor groups */
    uint32_t physical_cores;
    uint32_t processor_packages;
    uint64_t total_physical_bytes;
    uint64_t available_physical_bytes;
    uint32_t os_major;
    uint32_t os_minor;
    uint32_t os_build;
    uint32_t memory_load_percent; /* 0..100 */
} dn_system_info;

/* This process's memory. The address space totals come from a region walk that is not atomic.
 * native_* count only the DLL's own heap, not Qt or C++ allocations. */
typedef struct dn_memory_info {
    uint32_t struct_size;
    uint32_t handle_count;
    uint64_t working_set_bytes;
    uint64_t peak_working_set_bytes;
    uint64_t private_bytes;     /* committed private memory (commit charge) */
    uint64_t peak_commit_bytes;
    uint64_t page_faults;
    uint64_t committed_private_bytes; /* heaps, stacks, other private regions */
    uint64_t committed_mapped_bytes;  /* mapped files and shared memory */
    uint64_t committed_image_bytes;   /* loaded EXE and DLL images */
    uint64_t reserved_bytes;
    uint64_t free_bytes;
    uint64_t largest_free_block_bytes;
    uint64_t free_block_count;
    uint64_t native_live_bytes;
    uint64_t native_peak_bytes;
    uint64_t native_allocations;
    uint64_t native_frees;
} dn_memory_info;

/* dn_device.kind */
#define DN_DEVICE_STORAGE 1u   /* drive letters */
#define DN_DEVICE_USB 2u
#define DN_DEVICE_HID 3u
#define DN_DEVICE_SERIAL 4u    /* COM ports */
#define DN_DEVICE_BLUETOOTH 5u
#define DN_DEVICE_NETWORK 6u   /* adapters, virtual ones included */
#define DN_DEVICE_DISPLAY 7u   /* GPUs and virtual display adapters */
#define DN_DEVICE_SENSOR 8u

/* dn_device.flags */
#define DN_FLAG_STARTED 1u   /* driver running; for storage: volume readable */
#define DN_FLAG_PROBLEM 2u   /* Windows reports a problem code in .problem */
#define DN_FLAG_REMOVABLE 4u /* removable or optical drive */
#define DN_FLAG_REMOTE 8u    /* network drive; not queried further */
#define DN_FLAG_HAS_SIZE 16u /* total_bytes and free_bytes are valid */
#define DN_FLAG_VIDEO_MEMORY 32u /* DISPLAY: total_bytes is dedicated video memory (DXGI); free_bytes is 0 */

#define DN_NAME_LEN 256
#define DN_ID_LEN 512
#define DN_DETAIL_LEN 128

typedef struct dn_device {
    uint32_t kind;
    uint32_t flags;
    uint32_t problem;
    uint16_t vendor_id;  /* from VID_xxxx in the id, else 0 */
    uint16_t product_id; /* from PID_xxxx in the id, else 0 */
    uint64_t total_bytes;
    uint64_t free_bytes;
    char name[DN_NAME_LEN];
    char id[DN_ID_LEN];         /* device instance id, or "C:\" for storage; may hold serial numbers */
    char detail[DN_DETAIL_LEN]; /* manufacturer, or the file system for storage */
} dn_device;

typedef struct dn_watch_counts {
    uint32_t struct_size;
    uint32_t reserved;
    uint64_t arrivals; /* device instances started since dn_watch_open */
    uint64_t removals; /* device instances removed since dn_watch_open */
} dn_watch_counts;

/* The ABI version the DLL was built with. Compare with DN_ABI_VERSION before any other call. */
uint32_t dn_abi_version(void);

/*
 * Card identity and tags. Unlike the rest of this file, lhcore links against these directly.
 * Text is UTF-16 with a length and no NUL; an input pointer may be null when its length is 0.
 * The result follows the dn_device_list convention: *count receives the length in code units,
 * and out is written only when all of it fits (otherwise DN_ERR_MORE).
 * A target must already be trimmed, and a file path cleaned with QDir::cleanPath.
 */
int32_t dn_item_normalized_target(const uint16_t *target, uint32_t target_len,
                                  uint16_t *out, uint32_t capacity, uint32_t *count);
int32_t dn_item_normalized_launch(const uint16_t *target, uint32_t target_len,
                                  const uint16_t *args, uint32_t args_len,
                                  uint16_t *out, uint32_t capacity, uint32_t *count);
/* tags are joined with commas */
int32_t dn_item_parse_tags(const uint16_t *text, uint32_t text_len,
                           uint16_t *out, uint32_t capacity, uint32_t *count);

/* Background Process Guard, dry run: the gate decision for each attributed process. Pure: nothing
 * is terminated or modified. C++ collects the facts and writes the sentences; the bits below are
 * the gates that failed. Blocker bits are in the order the C++ side reports them. */
typedef struct dn_guard_policy {
    uint64_t now_filetime;       /* current time in FILETIME ticks (age gate) */
    uint32_t master_on;          /* nonzero: master switch on */
    int32_t current_session_id;  /* the user's session; negative when unknown */
} dn_guard_policy;

typedef struct dn_guard_proc {
    uint32_t pid;
    uint32_t cls;              /* 2 = Candidate-background; anything else is kept */
    uint64_t created;          /* FILETIME ticks; 0 when unreadable */
    uint32_t has_card;         /* nonzero: the card has an explicit policy */
    uint32_t card_guard_on;
    uint32_t exe_allowed;      /* nonzero: normalised exe path is on the card's allow-list */
    int32_t min_age_seconds;
    uint32_t has_facts;        /* nonzero: access facts were collected */
    int32_t session_id;        /* -1 when unreadable */
    uint32_t query_denied;
    uint32_t terminate_access; /* DN_TRI_* */
} dn_guard_proc;

#define DN_TRI_UNKNOWN 0u
#define DN_TRI_YES 1u
#define DN_TRI_NO 2u

#define DN_GUARD_KEEP 0u
#define DN_GUARD_OBSERVE 1u
#define DN_GUARD_WOULD_STOP 2u /* proposal only: every gate passed */

#define DN_BLOCK_MASTER_OFF (1u << 0)
#define DN_BLOCK_NO_POLICY (1u << 1)
#define DN_BLOCK_CARD_GUARD_OFF (1u << 2)
#define DN_BLOCK_EXE_NOT_ALLOWED (1u << 3)
#define DN_BLOCK_NO_IDENTITY (1u << 4)
#define DN_BLOCK_NO_FACTS (1u << 5)
#define DN_BLOCK_QUERY_DENIED (1u << 6)
#define DN_BLOCK_SESSION_UNKNOWN (1u << 7)
#define DN_BLOCK_SESSION_ZERO (1u << 8)
#define DN_BLOCK_OTHER_SESSION (1u << 9)
#define DN_BLOCK_TERMINATE_DENIED (1u << 10)
#define DN_BLOCK_TERMINATE_UNVERIFIED (1u << 11)
#define DN_BLOCK_TOO_YOUNG (1u << 12)

typedef struct dn_guard_decision {
    uint32_t action;   /* DN_GUARD_* */
    uint32_t blockers; /* DN_BLOCK_* bits */
} dn_guard_decision;

/* Decides procs[0..count) into out[0..count). procs and out may be null when count is 0.
 * out is written only on DN_OK. */
int32_t dn_guard_decide(const dn_guard_policy *policy, const dn_guard_proc *procs, uint32_t count,
                        dn_guard_decision *out);

/* Process identity for polling: pid + creation time (FILETIME ticks; 0 when unreadable). */
typedef struct dn_poll_record {
    uint32_t pid;
    uint32_t reserved;
    uint64_t created;
} dn_poll_record;

#define DN_POLL_NONE 0u
#define DN_POLL_STARTED 1u   /* after-poll only: new process */
#define DN_POLL_UNCERTAIN 2u /* after-poll only: creation time unreadable, not called new */
#define DN_POLL_EXITED 3u    /* before-poll only: gone in the later poll */

/* Compares two polls. Flags are written per record (after_flags[i] for after[i], before_flags[j]
 * for before[j]); *uncertain receives the number of unreadable after-records. Pointers may be
 * null when their count is 0. Outputs are written only on DN_OK. */
int32_t dn_guard_diff(const dn_poll_record *before, uint32_t before_count,
                      const dn_poll_record *after, uint32_t after_count,
                      uint8_t *before_flags, uint8_t *after_flags, uint32_t *uncertain);

/* Process attribution: which card owns each process and what role it has. Pure decisions; C++ does
 * the path and name comparisons and writes the sentences. */
#define DN_PROC_HAS_WINDOW 1u
#define DN_PROC_IS_SCM 2u     /* this process is \system32\services.exe */
#define DN_PROC_SHARED_DIR 4u /* its executable's folder is shared by many programs */

#define DN_CARD_PACKAGED 1u

/* signals per (process, card) pair */
#define DN_SIG_EXACT 1u
#define DN_SIG_PACKAGE 2u
#define DN_SIG_UNDER_DIR 4u
#define DN_SIG_PUBLISHER 8u

typedef struct dn_attr_proc {
    uint32_t pid;
    uint32_t ppid;
    uint64_t created; /* FILETIME ticks; 0 when unreadable */
    uint32_t flags;   /* DN_PROC_* */
    uint32_t reserved;
} dn_attr_proc;

#define DN_WHY_UNOWNED 0u
#define DN_WHY_MAIN 1u
#define DN_WHY_ESSENTIAL 2u
#define DN_WHY_CANDIDATE 3u
#define DN_WHY_WINDOW 4u
#define DN_WHY_SERVICE 5u
#define DN_WHY_MAIN_CHILD 6u
#define DN_WHY_SHARED_DIR 7u
#define DN_WHY_WINDOW_BELOW 8u
#define DN_WHY_NO_ANCHOR 9u

typedef struct dn_attr_verdict {
    int32_t parent;      /* index of the valid parent, else -1 */
    int32_t owner;       /* card index, else -1 */
    uint32_t cls;        /* 0 Main, 1 Essential, 2 Candidate-background, 3 Unknown */
    uint32_t why;        /* DN_WHY_* */
    int32_t anchor;      /* DN_WHY_MAIN_CHILD: index of the Main ancestor, else -1 */
    uint32_t via_parent; /* nonzero: the parent relationship completed the attribution */
} dn_attr_verdict;

/* procs and out hold proc_count elements, cards holds card_count DN_CARD_* bytes, signal_bits and tied
 & tied[p * card_count + c] is set to 1 when
 * card c is one of several that tie for process p. A pointer may be null when its length is 0.
 * Outputs are written only on DN_OK. */
int32_t dn_attribute(const dn_attr_proc *procs, uint32_t proc_count, const uint8_t *cards, uint32_t card_count,
                     const uint8_t *signal_bits, uint8_t *tied, dn_attr_verdict *out);

/* Guard, around execution and recovery. Pure decisions; C++ talks to Windows and writes the text. */
#define DN_OPEN_AMBIGUOUS (1u << 0)
#define DN_OPEN_HAS_WINDOW (1u << 1)
#define DN_OPEN_HAS_FACTS (1u << 2)
#define DN_OPEN_QUERY_DENIED (1u << 3)
#define DN_OPEN_HAS_CREATED (1u << 4)
#define DN_OPEN_MASTER_ON (1u << 5)
#define DN_OPEN_CARD_GUARD_ON (1u << 6)
#define DN_OPEN_ENABLED (1u << 7)
#define DN_OPEN_SELECTED (1u << 8)
#define DN_OPEN_FORCE_ACK (1u << 9)
#define DN_OPEN_CAN_TERMINATE (1u << 10)

/* dn_guard_open answers: 1..6 protected, 7..12 observed, 13..14 eligible */
#define DN_ANSWER_PROTECT_MAIN 1u
#define DN_ANSWER_PROTECT_ESSENTIAL 2u
#define DN_ANSWER_PROTECT_SHARED 3u
#define DN_ANSWER_PROTECT_UNKNOWN 4u
#define DN_ANSWER_PROTECT_WINDOW 5u
#define DN_ANSWER_PROTECT_UNINSPECTABLE 6u
#define DN_ANSWER_OBSERVE_GUARD_OFF 7u
#define DN_ANSWER_OBSERVE_DISABLED 8u
#define DN_ANSWER_OBSERVE_NOT_SELECTED 9u
#define DN_ANSWER_OBSERVE_NOT_ACKNOWLEDGED 10u
#define DN_ANSWER_OBSERVE_NO_TERMINATE 11u
#define DN_ANSWER_OBSERVE_NO_CONTROL 12u
#define DN_ANSWER_ELIGIBLE_LOWER 13u
#define DN_ANSWER_ELIGIBLE_FORCE 14u

typedef struct dn_open_proc {
    uint32_t cls;               /* 0 Main, 1 Essential, 2 Candidate-background, 3 Unknown */
    uint32_t flags;             /* DN_OPEN_* */
    int32_t session_id;         /* -1 when unreadable */
    int32_t current_session_id; /* negative when unknown */
    uint32_t control;           /* picked by the user: 0 none, 1 lower priority, 2 force stop */
} dn_open_proc;

/* procs and out hold count elements and may be null when count is 0. out is written only on DN_OK. */
int32_t dn_guard_open(const dn_open_proc *procs, uint32_t count, uint32_t *out);

#define DN_ID_FACT_ACCESS_DENIED (1u << 0)
#define DN_ID_FACT_UNREADABLE (1u << 1)
#define DN_ID_FACT_ALIVE (1u << 2)
#define DN_ID_FACT_BOTH_PATHS (1u << 3)
#define DN_ID_FACT_SAME_PATH (1u << 4)
#define DN_ID_IS_SAME 0
#define DN_ID_IS_EXITED 1
#define DN_ID_IS_DENIED 2
#define DN_ID_IS_NOT_QUERYABLE 3
#define DN_ID_IS_FIELDS_UNREADABLE 4
#define DN_ID_IS_PID_REUSED 5
#define DN_ID_IS_OTHER_EXE 6
/* Returns DN_ID_IS_*, or a negative status. Only DN_ID_IS_SAME permits acting on the process. */
int32_t dn_guard_identity(uint32_t facts, uint64_t inspected_created, uint64_t live_created);

#define DN_RESTORE_STATE_APPLIED (1u << 0)
#define DN_RESTORE_PRESENT (1u << 1)
#define DN_RESTORE_IS_ORIGINAL (1u << 2)
#define DN_RESTORE_WAS_REMOVED (1u << 3)
#define DN_RESTORE_IS_APPLIED (1u << 4)
/* source is Guard::StartupSource. Returns Guard::RestoreVerdict (0 safe, 1 already restored,
 * 2 re-created, 3 modified, 4 removed, 5 managed by Windows, 6 unsupported, 7 not applied),
 * or a negative status. */
int32_t dn_guard_restore(uint32_t source, uint32_t facts);

/* The calls below take UTF-16 text with a length and no NUL; text results follow the list rules of
 * dn_device_list with 2-byte items. */

/* Quick-search order of one hit: lower comes first. Negative = status. */
int32_t dn_search_rank(const uint16_t *name, uint32_t name_len, const uint16_t *needle, uint32_t needle_len,
                       uint32_t favorite);

int32_t dn_site_normalize_host(const uint16_t *input, uint32_t input_len, uint16_t *out, uint32_t capacity,
                               uint32_t *count);
/* 1 when the rule covers the host (itself or a subdomain), 0 when not, negative = status. */
int32_t dn_site_host_matches(const uint16_t *host, uint32_t host_len, const uint16_t *rule, uint32_t rule_len);
#define DN_GROUP_BY_PATH 1u
#define DN_GROUP_BY_SUBDOMAIN 2u
/* Empty result: the link cannot be placed in a group. */
int32_t dn_site_group_name(uint32_t group_by, const uint16_t *site, uint32_t site_len, const uint16_t *host,
                           uint32_t host_len, const uint16_t *matched, uint32_t matched_len, const uint16_t *path,
                           uint32_t path_len, uint16_t *out, uint32_t capacity, uint32_t *count);
int32_t dn_site_label(const uint16_t *host, uint32_t host_len, uint16_t *out, uint32_t capacity, uint32_t *count);

#define DN_DOCK_IN_EDGE (1u << 0)
#define DN_DOCK_BUTTON_HELD (1u << 1)
#define DN_DOCK_AT_WALL (1u << 2)
#define DN_DOCK_CALM_APP (1u << 3)
#define DN_DOCK_IN_DOCK (1u << 4)
#define DN_DOCK_APPROACHING (1u << 5)
/* One 100 ms tick of pointer evidence. 1 = open now, 0 = not yet, negative = status. */
int32_t dn_dock_intent(double score, double speed, uint32_t facts, double *new_score);
#define DN_LEAVE_STAY 0
#define DN_LEAVE_HIDE 1
#define DN_LEAVE_AWAY 2 /* off the dock: keep timing */
/* away_ms is negative while the clock is not running. */
int32_t dn_dock_leave(uint32_t facts, double distance, double speed, int64_t away_ms);

#define DN_NAME_EMPTY (1u << 0)
#define DN_NAME_HAS_SPACE (1u << 1)
#define DN_NAME_HAS_UPPER (1u << 2)
#define DN_NAME_HAS_LOWER (1u << 3)
#define DN_NAME_ENDS_EXE (1u << 4)
#define DN_NAME_MATCHES_EXE (1u << 5)
#define DN_NAME_PATHLIKE (1u << 6)
#define DN_NAME_VERSIONISH (1u << 7)
#define DN_NAME_OS_TEXT (1u << 8)
#define DN_NAME_GUID (1u << 9)
int32_t dn_name_quality(uint32_t facts, uint32_t length);
/* units holds the candidates' letters and digits one after another. *chosen is an index or -1. */
int32_t dn_name_pick(const int32_t *scores, const uint32_t *lengths, uint32_t count, const uint16_t *units,
                     uint32_t units_len, int32_t *chosen);
/* *score of 0 or less: not the program. */
int32_t dn_exe_score(const uint16_t *app, uint32_t app_len, const uint16_t *publisher, uint32_t publisher_len,
                     const uint16_t *base, uint32_t base_len, const uint16_t *description,
                     uint32_t description_len, uint32_t nested, int32_t *score);
#define DN_MERGE_PACKAGED (1u << 0)
#define DN_MERGE_NO_ARGS (1u << 1)
/* into[i] is the earlier entry that entry i is folded into, or -1. dirs holds the install folders one
 * after another. */
int32_t dn_merge_plan(const uint32_t *names, const uint32_t *args, const uint32_t *facts,
                      const uint32_t *dir_lengths, uint32_t count, const uint16_t *dirs, uint32_t dirs_len,
                      int32_t *into);

/* Scanner and browser rules. The plain "int32_t f(string)" calls answer 0 or a positive value, or a
 * negative status. Case folding and file access stay with the caller where an argument says "lower". */
int32_t dn_noise_name(const uint16_t *name, uint32_t len);
int32_t dn_noise_target(const uint16_t *lower_file_name, uint32_t len);
/* base: lower-case file name without its last extension; path: lower case with "/". */
int32_t dn_installer_file(const uint16_t *base, uint32_t base_len, const uint16_t *path, uint32_t path_len);
int32_t dn_installer_description(const uint16_t *lower_text, uint32_t len);
/* Length to keep of a trimmed name after one round of removing architecture and version. */
int32_t dn_undecorated_length(const uint16_t *name, uint32_t len);
int32_t dn_exe_name(const uint16_t *name, uint32_t name_len, const uint16_t *squashed_name,
                    uint32_t squashed_name_len, const uint16_t *squashed_base, uint32_t squashed_base_len);
int32_t dn_product_folder(const uint16_t *lower_folder, uint32_t len, uint32_t starts_with_digit);
/* 1: *start and *end are the percent signs of the next "%name%" at or after from. 0: none. */
int32_t dn_env_span(const uint16_t *value, uint32_t len, uint32_t from, uint32_t *start, uint32_t *end);
/* 1: spans = exe start, exe end, arguments start, arguments end, inside value. 0: names no .exe. */
int32_t dn_registry_command(const uint16_t *value, uint32_t len, uint32_t *spans);
int32_t dn_packaged_target(const uint16_t *trimmed_target, uint32_t len);
int32_t dn_aumid_start(const uint16_t *id, uint32_t len);
int32_t dn_aumid_like(const uint16_t *id, uint32_t len);

/* source is AppSource. */
int32_t dn_source_prior(uint32_t source);
#define DN_RECORD_NO_LAUNCH (1u << 0)
#define DN_RECORD_NOISE (1u << 1)
#define DN_RECORD_NO_ARGS (1u << 2)
/* First grouping pass. into[i] is the record that founded record i's group (i for a new one),
 * -1 without a launch target, -2 for noise. Equal keys / bases mean equal launch with / without
 * arguments. */
int32_t dn_group_plan(const uint32_t *sources, const uint32_t *facts, const uint32_t *keys, const uint32_t *bases,
                      uint32_t count, int32_t *into);

#define DN_ENGINE_OTHER 0
#define DN_ENGINE_CHROMIUM 1
#define DN_ENGINE_GECKO 2
int32_t dn_browser_engine(const uint16_t *lower_file_name, uint32_t len);
/* Known browser executables in probe order; DN_ERR_ARG past the last one. */
int32_t dn_browser_exe(uint32_t index, int32_t *engine, uint16_t *out, uint32_t capacity, uint32_t *count);

/* Add-item rules. A typed link, trimmed, with "https://" added when it names no scheme. */
int32_t dn_url_complete(const uint16_t *input, uint32_t input_len, uint16_t *out, uint32_t capacity,
                        uint32_t *count);
/* A web card's automatic name: host without "www.", or target when that leaves nothing. */
int32_t dn_web_name(const uint16_t *host, uint32_t host_len, const uint16_t *target, uint32_t target_len,
                    uint16_t *out, uint32_t capacity, uint32_t *count);
/* LH::Category of a dropped file from its lower-case extension, or a negative status. */
int32_t dn_drop_category(const uint16_t *extension, uint32_t extension_len, int32_t hint);

/* Quick-search "#" filters. Splits a query whose trimmed form starts with "#": out receives the
 * filter word in lower case, *picked is nonzero once a space follows it, and *needle_start /
 * *needle_len give the trimmed search text inside query. */
int32_t dn_filter_parse(const uint16_t *query, uint32_t query_len, uint32_t *picked, uint32_t *needle_start,
                        uint32_t *needle_len, uint16_t *out, uint32_t capacity, uint32_t *count);
/* 1 when the filter named name / alias is offered for the typed word, 0 when not, negative = status. */
int32_t dn_filter_offers(const uint16_t *word, uint32_t word_len, const uint16_t *name, uint32_t name_len,
                         const uint16_t *alias, uint32_t alias_len);
/* units holds the strings one after another: name and alias of each category, then each tag; lengths
 * has 2 * categories + tags entries. *chosen is a category index, categories + a tag index, or -1. */
int32_t dn_filter_choose(const uint16_t *word, uint32_t word_len, uint32_t categories, uint32_t tags,
                         const uint32_t *lengths, const uint16_t *units, uint32_t units_len, int32_t *chosen);

/* Browser bridge: what to do with the bytes received so far. Offsets point into data. */
#define DN_BRIDGE_WAIT 0u
#define DN_BRIDGE_TOO_LARGE 1u
#define DN_BRIDGE_BAD_LENGTH 2u
#define DN_BRIDGE_BAD_HOST 3u
#define DN_BRIDGE_PREFLIGHT 4u
#define DN_BRIDGE_HELLO 5u
#define DN_BRIDGE_BAD_NONCE 6u
#define DN_BRIDGE_UNAUTHORIZED 7u
#define DN_BRIDGE_PING 8u
#define DN_BRIDGE_MATCH 9u
#define DN_BRIDGE_SITE 10u
#define DN_BRIDGE_ADD 11u
#define DN_BRIDGE_NOT_FOUND 12u
#define DN_BRIDGE_MAX_REQUEST (256u * 1024u)
typedef struct dn_bridge_request {
    uint32_t struct_size;
    uint32_t action; /* DN_BRIDGE_* */
    uint32_t body_start;
    uint32_t body_len;
    uint32_t nonce_start; /* DN_BRIDGE_HELLO only */
    uint32_t nonce_len;
    uint32_t origin_start; /* length 0 unless the origin is a browser extension */
    uint32_t origin_len;
} dn_bridge_request;
int32_t dn_bridge_read(const uint8_t *data, uint32_t len, const uint8_t *token, uint32_t token_len,
                       dn_bridge_request *out);

/* Step machines (src/flow*.rs). Set struct_size, flow, flags and grace_ms, zero the rest. Each call
 * returns the next command; perform it and pass its answer as reply. DN_CMD_FINISH ends the flow. */
#define DN_FLOW_CLOSED 1u
#define DN_FLOW_OPEN 2u
#define DN_FLOW_DISABLE 3u
#define DN_FLOW_RESTORE 4u
#define DN_FLOW_RECOVER 5u
typedef struct dn_flow {
    uint32_t struct_size;
    uint32_t flow; /* DN_FLOW_* */
    uint32_t flags;
    int32_t grace_ms;
    uint32_t stage;
    int32_t waited_ms;
    int32_t asked;
} dn_flow;
typedef struct dn_flow_step {
    uint32_t command; /* DN_CMD_* */
    uint32_t outcome; /* executor: Guard::Outcome; startup: DN_STARTUP_* */
    uint32_t reason;  /* DN_WHY_*, on FINISH */
    int32_t value;
} dn_flow_step;
int32_t dn_flow_next(dn_flow *state, int32_t reply, dn_flow_step *step);

#define DN_EXEC_IN_CLOSED_CARD (1u << 0)
#define DN_EXEC_ALLOW_FORCE (1u << 1)
#define DN_EXEC_CONTROL_LOWER (1u << 0)
#define DN_EXEC_CONTROL_FORCE (1u << 1)
#define DN_EXEC_FORCE_ACK (1u << 2)
#define DN_EXEC_HAS_STORE (1u << 3)
#define DN_STARTUP_CONSENT (1u << 0)
#define DN_STARTUP_SOURCE_SHIFT 8

#define DN_CMD_FINISH 0u
#define DN_CMD_CANCELLED 1u      /* reply 1 yes */
#define DN_CMD_REOPENED 2u       /* reply 1 yes */
#define DN_CMD_IDENTITY 3u       /* reply DN_ID_IS_* */
#define DN_CMD_REQUEST_CLOSE 4u  /* reply windows asked */
#define DN_CMD_SLEEP 5u          /* sleep value ms */
#define DN_CMD_PEEK 6u           /* reply DN_PEEK_* */
#define DN_CMD_FORCE 7u          /* reply 1 terminated */
#define DN_CMD_PRIORITY 8u       /* reply the priority class, 0 unreadable */
#define DN_CMD_STORE 9u          /* save class value; reply 1 saved */
#define DN_CMD_SET_LOWER 10u     /* reply the previous class, -1 failed */
#define DN_CMD_RESTORE_IDLE 11u  /* set class value again */
#define DN_PEEK_THERE 0
#define DN_PEEK_GONE 1
#define DN_PEEK_LOST 2
#define DN_CMD_READ 20u          /* reply DN_READ_* */
#define DN_CMD_ATTRIBUTE 21u     /* reply DN_ATTR_* */
#define DN_CMD_RECORD 22u        /* reply 1 stored as planned */
#define DN_CMD_REMOVE 23u        /* reply 1 removed */
#define DN_CMD_READ_AFTER 24u    /* reply 1 still present */
#define DN_CMD_FIND 25u          /* reply 1 the recovery entry exists */
#define DN_CMD_VERDICT 26u       /* reply Guard::RestoreVerdict */
#define DN_CMD_LOAD 27u          /* reply 1 the protected original was read */
#define DN_CMD_WRITE 28u         /* reply 1 written */
#define DN_CMD_VERIFY 29u        /* reply 1 the original is back */
#define DN_CMD_MARK_REMOVE_FAILED 30u
#define DN_CMD_MARK_VERIFY_FAILED 31u
#define DN_CMD_MARK_APPLIED 32u
#define DN_CMD_MARK_ALREADY_RESTORED 33u
#define DN_CMD_MARK_RESTORED 34u
#define DN_CMD_EVENT_RESTORE_UNVERIFIED 35u
#define DN_CMD_EVENT_CONFLICT 36u
#define DN_CMD_MARK_RECOVERED_APPLIED 37u
#define DN_CMD_MARK_RECOVERED_ABANDONED 38u
#define DN_READ_FAILED 0
#define DN_READ_ABSENT 1
#define DN_READ_PRESENT 2
#define DN_STARTUP_NOT_DONE 0u
#define DN_STARTUP_OK 1u
#define DN_STARTUP_CONFLICT 2u

#define DN_WHY_CARD_OPEN 1u
#define DN_WHY_QUITTING 2u
#define DN_WHY_REOPENED 3u
#define DN_WHY_NOT_ACTED 4u
#define DN_WHY_LOST 5u
#define DN_WHY_EXITED_AFTER_ASK 6u
#define DN_WHY_STILL_RUNNING 7u
#define DN_WHY_NO_WINDOW 8u
#define DN_WHY_NOT_FORCED_REOPENED 9u
#define DN_WHY_NOT_FORCED_IDENTITY 10u
#define DN_WHY_FORCED_CLOSED 11u
#define DN_WHY_FORCE_FAILED 12u
#define DN_WHY_NOT_ACKNOWLEDGED 13u
#define DN_WHY_NOT_SAVED 14u
#define DN_WHY_ALREADY_LOW 15u
#define DN_WHY_LOWERED 16u
#define DN_WHY_LOWER_FAILED 17u
#define DN_WHY_FORCED_OPEN 18u
#define DN_WHY_LOST_TRACK 19u
#define DN_WHY_NO_CONSENT 40u
#define DN_WHY_SOURCE 41u
#define DN_WHY_ABSENT 42u
#define DN_WHY_NOT_ATTRIBUTED 43u
#define DN_WHY_NOT_RECORDED 44u
#define DN_WHY_REMOVE_FAILED 45u
#define DN_WHY_STILL_PRESENT 46u
#define DN_WHY_DISABLED 47u
#define DN_WHY_NO_ENTRY 48u
#define DN_WHY_UNREADABLE 49u
#define DN_WHY_ALREADY_RESTORED 50u
#define DN_WHY_ORIGINAL_UNREADABLE 51u
#define DN_WHY_WRITE_FAILED 52u
#define DN_WHY_UNVERIFIED 53u
#define DN_WHY_RESTORED 54u
#define DN_WHY_KEPT_NEWER 55u
#define DN_WHY_LEFT_PLANNED 56u
#define DN_WHY_RECOVERED_APPLIED 57u
#define DN_WHY_RECOVERED_ABANDONED 58u

#define DN_PLAN_MANAGED_BY_WINDOWS 1
#define DN_PLAN_NEEDS_ELEVATION 2
#define DN_PLAN_NOT_SUPPORTED 3
#define DN_PLAN_RESTORABLE 4
#define DN_PLAN_NOT_PRESENT 5
/* source is Guard::StartupSource. Returns DN_PLAN_*, or a negative status. */
int32_t dn_startup_plan(uint32_t source, uint32_t present);

#define DN_ATTR_UNSUPPORTED_SOURCE 1
#define DN_ATTR_NO_PROGRAM 2
#define DN_ATTR_NO_CARD 3
#define DN_ATTR_SEVERAL_CARDS 4
#define DN_ATTR_ONE_CARD 5
/* cards has one byte per card: bit 0 its executable matches, bit 1 its install folder does.
 * Returns DN_ATTR_*, or a negative status; *first is the first matching card. */
int32_t dn_startup_attribute(uint32_t source, uint32_t has_program, const uint8_t *cards, uint32_t count,
                             uint32_t *first);

/* Fills *out with a read-only snapshot.
 * out must point to a writable object of at least out->struct_size bytes.
 * On any status other than DN_OK, *out is left unchanged. The same holds for the two calls below
 * that take a single struct. */
int32_t dn_system_info_read(dn_system_info *out);
int32_t dn_memory_info_read(dn_memory_info *out);

/* Lists the present devices of one kind. items may be null when capacity is 0. item_size must be
 * sizeof(dn_device). *count receives the number found on DN_OK and DN_ERR_MORE; items are written
 * only on DN_OK. The list can change between calls, so retry on DN_ERR_MORE.
 * May take milliseconds; do not call it every frame. */
int32_t dn_device_list(uint32_t kind, dn_device *items, uint32_t capacity, uint32_t item_size,
                       uint32_t *count);

/* Watches for devices being connected and removed. Poll with dn_watch_read; nothing calls back.
 * Close every handle before unloading the DLL. *handle is written only on DN_OK. */
int32_t dn_watch_open(uint64_t *handle);
int32_t dn_watch_read(uint64_t handle, dn_watch_counts *out);
int32_t dn_watch_close(uint64_t handle);

#ifdef __cplusplus
}
#endif

#endif /* DOCKLY_NATIVE_H */
