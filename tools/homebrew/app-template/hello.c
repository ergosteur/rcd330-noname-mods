/* hello.c - minimal homebrew app skeleton (native UI, using hb_ui.h).
 *
 * A homebrew "app" is a static ARM ELF named `app` in homebrew/apps/<name>/ on a drive;
 * the launcher's Apps menu copies it to tmpfs and runs it with the framebuffer and
 * touchscreen handed over (see docs/running-homebrew-apps.md). This is the smallest
 * useful native app: it clears the screen, draws some text, and exits on the on-screen
 * back button or the hardware close key.
 *
 * To make your own:
 *   1. cp tools/homebrew/app-template/hello.c tools/homebrew/<name>.c  and edit.
 *   2. Add it to tools/homebrew/build.sh (a line like hb_inputtest's; IFLAGS if you want
 *      the VW UI font via stb_truetype, else LFLAGS_BASE for the fallback font).
 *   3. tools/homebrew/build.sh --ssh build-host
 *   4. Stage it: homebrew/apps/<name>/app  (+ optional app.ini) on the drive.
 *
 * For a shell tool rather than a C app, do not write C at all: use the hb_runsh shim
 * (tools/homebrew/hb_runsh.c) as `app` and ship your script beside it. See the README.
 *
 * Input/exit contract: the launcher sends SIGINT/SIGTERM when the hardware close key or
 * chord is pressed; handle it and return so touch and the screen are restored to hmi.
 * This app does NOT grab the keypad, so the launcher's close key still works as a backstop;
 * call touch_open() (it EVIOCGRABs the touchscreen) only if you want touch to yourself.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "hb_ui.h"          /* fb_open/close, touch_open/close/poll, rect, text(f),
                               draw_title, draw_back_button, W, H, C_*, F_*, btn_hit, g_tfd */

static volatile sig_atomic_t g_quit;
static void on_quit(int sig) { (void)sig; g_quit = 1; }

int main(void)
{
    int sx, sy, taps = 0;
    const char *appdir = getenv("HB_APPDIR");   /* the drive app dir; cwd is already here */

    if (fb_open()) { logf_("hello: no framebuffer"); return 1; }
    touch_open();                                /* grabs the touchscreen (EVIOCGRAB) */
    signal(SIGINT, on_quit);
    signal(SIGTERM, on_quit);

    while (!g_quit) {
        if (g_tfd >= 0 && touch_poll(&sx, &sy)) {
            if (btn_hit(BTNC_X, BACK_Y, sx, sy)) break;    /* on-screen back button: exit */
            taps++;
        }
        rect(0, 0, W, H, C_BLACK);                         /* clear the screen */
        draw_title("Hello, homebrew");
        textf(48, 120, F_LIST, C_WHITE, "HB_APPDIR = %s", appdir ? appdir : "(unset)");
        textf(48, 160, F_SMALL, C_GREY, "taps so far: %d", taps);
        text(48, 200, F_SMALL, C_GREY, "Tap the back button (top right), or press the close key, to exit.");
        draw_back_button();
        present();
        usleep(16000);
    }

    touch_close();
    fb_close(1);                                           /* restore the screen for hmi */
    return 0;
}
