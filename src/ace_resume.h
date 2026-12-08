#ifndef ACE_RESUME_H
#define ACE_RESUME_H

/* Resume-position store: a fixed-size table persisted as one small file
 * (X:\aceplayer.res). Portable; the OS layer only reads/writes the bytes.
 * Entries are keyed by ace_ucs2_hash(path); least-recently-stored is evicted.
 * It also keeps the player's media volume. Version 1 files (same layout
 * without the volume word) load with their positions and no volume. */

#include <stdint.h>

#define ACE_RESUME_SLOTS 32
#define ACE_RESUME_MAGIC    0x32534552u /* "RES2" */
#define ACE_RESUME_MAGIC_V1 0x31534552u /* "RES1": no volume word */
#define ACE_RESUME_VOL_UNSET 0xFFFFFFFFu
#define ACE_RESUME_MAX_POS_MS  0x7FFFFFFFu  /* larger stored positions are dropped on load */
#define ACE_RESUME_CLOCK_LIMIT 0xFFFFFFF0u  /* clock at/above: stamps renumbered 1..n */

typedef struct {
    uint32_t magic;
    uint32_t clock;                 /* store counter: the newest stamp; < ACE_RESUME_CLOCK_LIMIT */
    uint32_t hash[ACE_RESUME_SLOTS];
    uint32_t pos_ms[ACE_RESUME_SLOTS];
    uint32_t stamp[ACE_RESUME_SLOTS]; /* 0 = empty slot */
    uint32_t volume;                /* last media volume, ACE_RESUME_VOL_UNSET if none */
} ace_resume_db_t;

void ace_resume_init(ace_resume_db_t *db);

/* Validate bytes loaded from disk; resets the table if they are not ours.
 * Entries with a position above ACE_RESUME_MAX_POS_MS are dropped; a clock
 * at the limit (or behind a stamp) is renormalised keeping the LRU order. */
void ace_resume_load(ace_resume_db_t *db, const void *bytes, uint32_t len);

/* Stored position for this hash, 0 if none. */
uint32_t ace_resume_get(const ace_resume_db_t *db, uint32_t hash);

/* Store (pos_ms == 0 clears the entry). */
void ace_resume_put(ace_resume_db_t *db, uint32_t hash, uint32_t pos_ms);

/* Stored volume, or dflt if none was stored or it exceeds max. */
uint32_t ace_resume_get_volume(const ace_resume_db_t *db, uint32_t dflt, uint32_t max);

/* Position to resume from: stored position unless it is within 5 s of either
 * end of the clip (then 0, i.e. start over), rewound 2 s for context. */
uint32_t ace_resume_start_ms(uint32_t stored_ms, uint32_t duration_ms);

#endif
