#pragma once
#include <stdint.h>

#define AUDIO_BLOCK 256
// Return 0 once ready. Each write paces one 48 kHz block. A failure stops the service.
int audio_out_open(void);
// No new speaker service in ShellUI before this audio_ms() (0: any time). Reconnecting to one already running is
// never held. audiod sets it when the speaker drops and after a sleep (Rest Mode, store #19).
extern uint32_t audio_out_inject_after;
// 1: one new speaker service may be started with a game open. Rest Mode restarts ShellUI, and the service in it is gone
// after the wake: without this, no app sound until the game closes. audiod sets it when phoned ended it for Rest Mode.
extern int audio_out_midgame;
void audio_out_close(void);   // closes the ports this client used; the service keeps running
int audio_out_write(const int16_t tv[2 * AUDIO_BLOCK], const int16_t pad[AUDIO_BLOCK]);
