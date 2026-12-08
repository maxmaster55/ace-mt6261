/*
 * ace_audio.h - MDI audio entry points of the Ace MT6261D firmware (MAUI).
 *
 * Used by the player module (src/main_ace_os.c). Static RE only; nothing here
 * has run on the phone yet. Evidence for every line: re/audio/README.md.
 * Markers follow src/ace_os.h: "V" = read from the code, "I" = inferred
 * (from call sites, MAUI numbering, or arithmetic in callers).
 *
 * All functions are Thumb, in ALICE (0x10212000..0x1045C860), so the
 * IDB address equals the runtime address (the ZIMAGE -0x3500 rebase does not
 * apply). Every call must be made on the MMI task: these functions send ILMs to
 * MED (module 192) as MOD_MMI (145) and block on the MMI/MED event group.
 * Completion callbacks arrive later through the MMI protocol-event queue, so the
 * player must keep yielding to the MMI loop, as it already does through its
 * tick timer.
 */
#ifndef ACE_AUDIO_H
#define ACE_AUDIO_H

#include <stdint.h>
#include "ace_os.h"     /* ACE_OS_FN */

/* ---- result codes (values V: sub_10376D70 maps MED results to these; names I
 * from MAUI mdi_audio.h numbering, which matches -9014 RESUME / -9015 BLOCKED
 * as used by the stock music player) ------------------------------------- */
#define ACE_MDI_AUDIO_SUCCESS        0
#define ACE_MDI_AUDIO_FAIL       (-9001)  /* every unmapped MED result          */
#define ACE_MDI_AUDIO_BUSY       (-9002)  /* recording, or a call is active     */
#define ACE_MDI_AUDIO_END_OF_FILE (-9005) /* callback: normal end of playback   */
#define ACE_MDI_AUDIO_TERMINATED (-9006)  /* callback: stopped or pre-empted    */
#define ACE_MDI_AUDIO_RESUME     (-9014)  /* background owner may resume        */
#define ACE_MDI_AUDIO_BLOCKED    (-9015)
#define ACE_MDI_AUDIO_NO_PAUSE   (-9024)  /* MED pause returned 24 (I: name)    */

/* play_style (I: MAUI DEVICE_AUDIO_PLAY_*; V: style 0 triggers the crescendo
 * timer in sub_1035CB84, and the music player passes 2 for a single play). */
#define ACE_AUD_PLAY_CRESCENDO 0
#define ACE_AUD_PLAY_INFINITE  1
#define ACE_AUD_PLAY_ONCE      2

/* Output path: both stock players pass 4 (V). Meaning I: MDI_DEVICE_SPEAKER2,
 * which routes to the earpiece jack or the loudspeaker automatically. */
#define ACE_AUD_PATH_DEFAULT   4

/* Volume byte (V: sub_1035DCE0). Bits 0-5 hold the level. 0x80 means the level
 * is used directly (0..15, which the stock video player uses). 0x40 means
 * level-1, where 0 is mute (the music player uses 0xC0|v). Without 0x80 the
 * level is a 0..6 index into a table. */
#define ACE_AUD_VOL_EX(lvl)    ((uint8_t)(0x80u | ((lvl) & 0x0Fu)))

/* Volume type for media playback (V: the stock video and music players use 6). */
#define ACE_AUD_VOL_TYPE_MEDIA 6

/* Formats for play-from-memory (V: the extension map at runtime 0xF033C04C,
 * IDB 0xF033F54C). Play-file derives the format from the extension only:
 * .MP3=5, .AMR=3, .AAC=6, .WAV=13, .MID/.MIDI=17, .IMY=18, .MP2=32, .PCM=7,
 * .DVI=11, .VM=2. There is NO entry for .MP4/.3GP/.M4A, so those return -1. */
#define ACE_MED_FMT_AMR  3
#define ACE_MED_FMT_DAF  5   /* MP3 */
#define ACE_MED_FMT_AAC  6   /* ADTS */
#define ACE_MED_FMT_WAV 13

/* Completion callback, called on the MMI task (V: 0x1039A53C, handler of
 * protocol event 17786 = PLAY_FINISH_IND). The firmware clears its handler slot
 * before calling. It is also called *synchronously* with -9006 from inside
 * stop/play when an earlier play is pre-empted (V: 0x103680F0, 0x1036775C). */
typedef void (*ace_mdi_cb)(int result, void *user_data);

/* mdi_audio_play_file_portion_with_vol_path (V: 0x103652EC). Blocking request
 * (msg 17782, the path is copied into the message, max 512 bytes; then wait for
 * event 1). Returns 0 or a -90xx code. start_ms/end_ms: 0 = from start / to end
 * (V: flags are set only when != 0); unit ms (I: the music player passes
 * the value returned by get_progress_time and steps it by 1000).
 * cache: NULL, or a 2048-byte buffer that stays valid while playing (V: size
 * constant in 0x1033CDC0/0x1030AA88; it speeds up seeking in DAF files). */
#define ACE_MDI_PATH_MAX_BYTES 512u   /* path bytes copied into the request, incl. NUL (V) */
typedef int (*ace_mdi_play_file_fn)(const uint16_t *ucs2_path,
                                    uint32_t start_ms, uint32_t end_ms,
                                    uint8_t play_style, void *cache,
                                    ace_mdi_cb cb, void *user_data,
                                    uint8_t volume, uint8_t path);
#define ACE_MDI_PlayFilePortion ACE_OS_FN(ace_mdi_play_file_fn, 0x103652ECu)

/* mdi_audio_play_string_portion_with_vol_path (V: 0x103A88A0, msg 17778).
 * Plays from memory. The buffer must hold the whole stream and stay valid
 * until the play is stopped or ends (I: MED reads it in place, through
 * source mode 3 in 0x1027B498). blocking=1 waits for MED's result. */
typedef int (*ace_mdi_play_mem_fn)(const void *data, uint32_t len, uint8_t format,
                                   uint32_t start_ms, uint32_t end_ms,
                                   uint8_t play_style, ace_mdi_cb cb, void *user_data,
                                   uint8_t volume, uint8_t path, uint8_t blocking);
#define ACE_MDI_PlayMemPortion  ACE_OS_FN(ace_mdi_play_mem_fn, 0x103A88A0u)

/* Stop functions. Each acts only if the matching kind is playing or paused,
 * calls the callback with -9006, then sends a blocking stop
 * (V: 0x103680F0 file: msg 17784 / 0x10373AC0 memory: msg 17780). */
typedef int (*ace_mdi_void_fn)(void);
#define ACE_MDI_StopFile        ACE_OS_FN(ace_mdi_void_fn, 0x103680F0u)
#define ACE_MDI_StopMem         ACE_OS_FN(ace_mdi_void_fn, 0x10373AC0u)

/* mdi_audio_pause / mdi_audio_resume (V: 0x10431838 / 0x10431890; blocking
 * msgs 20558 / 20560). On success the state goes 1<->2 and (cb, user) REPLACE
 * the stored completion handler, so pass the same pair again. */
typedef int (*ace_mdi_pause_fn)(ace_mdi_cb cb, void *user_data);
#define ACE_MDI_Pause           ACE_OS_FN(ace_mdi_pause_fn, 0x10431838u)
#define ACE_MDI_Resume          ACE_OS_FN(ace_mdi_pause_fn, 0x10431890u)

/* mdi_audio_get_progress_time (V: 0x10421B6C; blocking msg 20579, MED handler
 * 0x1022AA4C calls player->get_param(2) and returns the value through
 * 0xF012E6D4). It only works while a file or memory play is playing or paused;
 * otherwise it returns -9001 and *ms = 0. Unit ms (I). Each call is one round
 * trip to MED, so poll it a few times a second at most. */
typedef int (*ace_mdi_progress_fn)(uint32_t *ms);
#define ACE_MDI_GetProgressTime ACE_OS_FN(ace_mdi_progress_fn, 0x10421B6Cu)

/* mdi_audio_get_duration (V: 0x1033537C(path, &ms); blocking msg 20578). */
typedef int (*ace_mdi_duration_fn)(const uint16_t *ucs2_path, uint32_t *ms);
#define ACE_MDI_GetDuration     ACE_OS_FN(ace_mdi_duration_fn, 0x1033537Cu)

/* mdi_audio_set_volume(type, vol) (V: 0x10378816 -> 0x103AFF30, msg 17767,
 * blocking). This is the global media volume and also affects the music player. */
typedef void (*ace_mdi_set_volume_fn)(uint8_t type, uint8_t volume);
#define ACE_MDI_SetVolume       ACE_OS_FN(ace_mdi_set_volume_fn, 0x10378816u)

/* mdi_audio_set_mute(type, on) (V: 0x1034F460 -> 0x103CEF0C, msg 20570,
 * not blocking). The stock video player mutes type 6 with it and unmutes on exit. */
typedef void (*ace_mdi_set_mute_fn)(uint8_t type, uint8_t mute);
#define ACE_MDI_SetMute         ACE_OS_FN(ace_mdi_set_mute_fn, 0x1034F460u)

/* Background play (V): suspend 0x1037A614 clears the flag at 0xF0149CF4 and,
 * unless a call is active, stops every MDI play (0x1037692C). Resume 0x1037A11C
 * sets the flag and arms the 3 s timer 7607 that lets e.g. the music
 * player resume. The stock video player calls suspend on entry and resume on
 * exit. */
#define ACE_MDI_SuspendBackground ACE_OS_FN(ace_mdi_void_fn, 0x1037A614u)
#define ACE_MDI_ResumeBackground  ACE_OS_FN(ace_mdi_void_fn, 0x1037A11Cu)

/* MDI audio state (V: globals at 0xF0149CEC). Read-only use; for diagnostics.
 * +3 state: 0 idle, 1 play, 2 paused, 3 record, 4 record-paused.
 * +4 kind:  3 memory play, 4 file play, 5/6 record, 7 background/FM. */
#define ACE_MDI_STATE  (*(const volatile uint8_t *)0xF0149CEFu)
#define ACE_MDI_KIND   (*(const volatile uint8_t *)0xF0149CF0u)

#endif /* ACE_AUDIO_H */
