#pragma once

/* Play an earcon or canned phrase. Storage files override the copies
 * linked into the app. Names: wake, done, error, timer, offline, setup,
 * updating, time. */
void sounds_play(const char *name);
void sounds_play_why(const char *name, const char *why);
