/* DG_sound_module for the RCD330: DOOM sound effects, mixed in software and played through
 * `aplay` (the unit's ALSA player) over a pipe. DOOM is a static musl binary and cannot
 * link the unit's glibc libasound, so instead of talking to ALSA directly we fork
 *     aplay -q -t raw -f S16_LE -c 2 -r 11025 -D <device>
 * and write mixed 16-bit stereo PCM to its stdin; aplay owns the device and its buffering
 * paces us. A mixer thread does blocking writes so the game loop never stalls on audio.
 * Latency is kept low by shrinking both buffers that sit ahead of a new sound: the kernel
 * pipe (F_SETPIPE_SZ, default 64 KB ~= 1.5 s at 11025 Hz) and aplay's ALSA ring buffer
 * (-B/-F). Without this the mixer fills ~1 s of silence ahead and SFX lag badly.
 *
 * SFX only (v1). Music is a no-op module: DOOM music is MUS/MIDI and needs a synth (OPL),
 * which this engine build does not include. Built with -DFEATURE_SOUND; see tools/homebrew/
 * apps/doom/build.sh. Sound device defaults to plughw:0,2 (the ESAI through the i.MX6 hardware ASRC
 * -- the path the stock media player uses, HW-resamples our 11025 Hz cleanly; see the
 * audio-output map), overridable with $HB_DOOM_ADEV.
 */
#include "doomtype.h"
#include "i_sound.h"
#include "w_wad.h"
#include "z_zone.h"

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#ifndef F_SETPIPE_SZ
#define F_SETPIPE_SZ 1031
#endif

/* Config globals that i_sound.c (I_BindSoundVariables) expects the sfx backend to define;
 * normally in i_sdlsound.c. We do our own nearest-neighbour resample, so these are inert. */
int   use_libsamplerate = 0;
float libsamplerate_scale = 0.65f;

#define OUT_RATE    11025          /* DOOM SFX native rate; aplay/plughw resamples to hw */
#define FRAC        16
#define NUM_CH      32             /* >= snd_channels */
#define MIX_FRAMES  512            /* frames per aplay write (~46 ms) */

typedef struct {
    int           active;
    const uint8_t *data;           /* 8-bit unsigned PCM samples */
    uint32_t      len;             /* number of samples */
    uint32_t      pos;             /* fixed-point index (<<FRAC) */
    uint32_t      step;            /* (sfx_rate<<FRAC)/OUT_RATE */
    int           lvol, rvol;      /* 0..127 */
} channel_t;

static channel_t    s_ch[NUM_CH];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t    s_thread;
static int          s_pipe = -1;       /* write end to aplay */
static pid_t        s_aplay = -1;
static volatile int s_run;
static boolean      s_prefix;

static void split_vol(int vol, int sep, int *lv, int *rv)
{
    if (sep < 0) sep = 0; if (sep > 254) sep = 254;     /* 0 left .. 254 right, 127 ~centre */
    *lv = vol * (254 - sep) / 254;
    *rv = vol * sep / 254;
}

/* ---- mixer thread: mix active channels, blocking-write to aplay ---- */
static void *mixer(void *arg)
{
    static int16_t out[MIX_FRAMES * 2];
    (void)arg;
    while (s_run) {
        int i, f;
        memset(out, 0, sizeof out);
        pthread_mutex_lock(&s_lock);
        for (i = 0; i < NUM_CH; i++) {
            channel_t *c = &s_ch[i];
            if (!c->active) continue;
            for (f = 0; f < MIX_FRAMES; f++) {
                uint32_t idx = c->pos >> FRAC;
                int s;
                if (idx >= c->len) { c->active = 0; break; }
                s = (int)c->data[idx] - 128;             /* unsigned 8-bit -> signed */
                out[f * 2]     += (int16_t)(s * c->lvol / 2);   /* /2 headroom vs 127 */
                out[f * 2 + 1] += (int16_t)(s * c->rvol / 2);
                c->pos += c->step;
            }
        }
        pthread_mutex_unlock(&s_lock);
        if (s_pipe >= 0) {
            const char *p = (const char *)out;
            size_t left = sizeof out;
            while (left) {
                ssize_t n = write(s_pipe, p, left);
                if (n <= 0) { s_run = 0; break; }        /* aplay gone: stop (EPIPE etc.) */
                p += n; left -= (size_t)n;
            }
        }
    }
    return NULL;
}

static boolean I_RCD_InitSound(boolean use_sfx_prefix)
{
    const char *dev = getenv("HB_DOOM_ADEV");
    char rate[16];
    int pfd[2];
    if (!dev || !dev[0]) dev = "plughw:0,2";   /* ESAI via HW ASRC; the stock media path */
    if (pipe(pfd) != 0) return false;
    fcntl(pfd[1], F_SETPIPE_SZ, 8192);   /* ~0.18 s max queued, vs ~1.5 s at the 64 KB default */
    s_aplay = fork();
    if (s_aplay < 0) { close(pfd[0]); close(pfd[1]); return false; }
    if (s_aplay == 0) {                                  /* child: aplay reads the pipe */
        dup2(pfd[0], 0);
        close(pfd[0]); close(pfd[1]);
        snprintf(rate, sizeof rate, "%d", OUT_RATE);
        execlp("aplay", "aplay", "-q", "-t", "raw", "-f", "S16_LE", "-c", "2",
               "-r", rate, "-B", "160000", "-F", "40000", "-D", dev, (char *)NULL);
        _exit(127);
    }
    close(pfd[0]);
    s_pipe = pfd[1];
    signal(SIGPIPE, SIG_IGN);                            /* a dead aplay must not kill DOOM */
    s_prefix = use_sfx_prefix;
    s_run = 1;
    if (pthread_create(&s_thread, NULL, mixer, NULL) != 0) { s_run = 0; return false; }
    return true;
}

static void I_RCD_ShutdownSound(void)
{
    s_run = 0;
    if (s_pipe >= 0) { close(s_pipe); s_pipe = -1; }
    pthread_join(s_thread, NULL);
    if (s_aplay > 0) { kill(s_aplay, SIGTERM); waitpid(s_aplay, NULL, 0); s_aplay = -1; }
}

static int I_RCD_GetSfxLumpNum(sfxinfo_t *sfx)
{
    char name[16];
    if (s_prefix) snprintf(name, sizeof name, "ds%s", sfx->name);
    else          snprintf(name, sizeof name, "%s", sfx->name);
    return W_GetNumForName(name);
}

static int I_RCD_StartSound(sfxinfo_t *sfxinfo, int channel, int vol, int sep)
{
    const uint8_t *lump;
    uint32_t rate, length, lumplen;
    int lv, rv;
    if (channel < 0 || channel >= NUM_CH) return -1;
    lump = W_CacheLumpNum(sfxinfo->lumpnum, PU_STATIC);
    lumplen = (uint32_t)W_LumpLength(sfxinfo->lumpnum);
    if (!lump || lumplen < 8 || lump[0] != 0x03 || lump[1] != 0x00) return -1;   /* DMX */
    rate   = (lump[3] << 8) | lump[2];
    length = (lump[7] << 24) | (lump[6] << 16) | (lump[5] << 8) | lump[4];
    if (rate == 0) rate = OUT_RATE;
    if (length > lumplen - 8) length = lumplen - 8;
    split_vol(vol, sep, &lv, &rv);
    pthread_mutex_lock(&s_lock);
    s_ch[channel].data   = lump + 8;         /* samples follow the 8-byte header */
    s_ch[channel].len    = length;
    s_ch[channel].pos    = 0;
    s_ch[channel].step   = (rate << FRAC) / OUT_RATE;
    s_ch[channel].lvol   = lv;
    s_ch[channel].rvol   = rv;
    s_ch[channel].active = 1;
    pthread_mutex_unlock(&s_lock);
    return channel;
}

static void I_RCD_StopSound(int channel)
{
    if (channel < 0 || channel >= NUM_CH) return;
    pthread_mutex_lock(&s_lock);
    s_ch[channel].active = 0;
    pthread_mutex_unlock(&s_lock);
}

static boolean I_RCD_SoundIsPlaying(int channel)
{
    if (channel < 0 || channel >= NUM_CH) return false;
    return s_ch[channel].active ? true : false;
}

static void I_RCD_UpdateSoundParams(int channel, int vol, int sep)
{
    int lv, rv;
    if (channel < 0 || channel >= NUM_CH) return;
    split_vol(vol, sep, &lv, &rv);
    pthread_mutex_lock(&s_lock);
    s_ch[channel].lvol = lv;
    s_ch[channel].rvol = rv;
    pthread_mutex_unlock(&s_lock);
}

static void I_RCD_UpdateSound(void) { }          /* mixing runs in the thread */
static void I_RCD_CacheSounds(sfxinfo_t *s, int n) { (void)s; (void)n; }

/* sound devices this module serves; snd_sfxdevice defaults to SNDDEVICE_SB */
static snddevice_t s_devs[] = {
    SNDDEVICE_SB, SNDDEVICE_PAS, SNDDEVICE_GUS, SNDDEVICE_WAVEBLASTER,
    SNDDEVICE_SOUNDCANVAS, SNDDEVICE_AWE32,
};

sound_module_t DG_sound_module = {
    s_devs, sizeof s_devs / sizeof s_devs[0],
    I_RCD_InitSound, I_RCD_ShutdownSound, I_RCD_GetSfxLumpNum, I_RCD_UpdateSound,
    I_RCD_UpdateSoundParams, I_RCD_StartSound, I_RCD_StopSound, I_RCD_SoundIsPlaying,
    I_RCD_CacheSounds,
};

/* ---- music: no-op (no OPL/MIDI synth in this build) ---- */
static boolean M_Init(void) { return true; }
static void M_Shutdown(void) { }
static void M_SetVol(int v) { (void)v; }
static void M_Pause(void) { }
static void M_Resume(void) { }
static void *M_Register(void *d, int l) { (void)d; (void)l; return NULL; }
static void M_Unregister(void *h) { (void)h; }
static void M_Play(void *h, boolean loop) { (void)h; (void)loop; }
static void M_Stop(void) { }
static boolean M_Playing(void) { return false; }
static void M_Poll(void) { }

static snddevice_t m_devs[] = { SNDDEVICE_GENMIDI, SNDDEVICE_GUS };

music_module_t DG_music_module = {
    m_devs, sizeof m_devs / sizeof m_devs[0],
    M_Init, M_Shutdown, M_SetVol, M_Pause, M_Resume,
    M_Register, M_Unregister, M_Play, M_Stop, M_Playing, M_Poll,
};

void I_InitTimidityConfig(void) { }      /* dummy.c omits this when FEATURE_SOUND is set */
