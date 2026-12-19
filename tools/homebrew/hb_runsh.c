/* hb_runsh: a homebrew-app shim that runs a shell script shipped in the same app dir.
 *
 * The launcher's app loader only execs ELF binaries (it checks e_machine == EM_ARM), so a
 * shell script cannot be an app's `app` directly. This tiny static ELF is the `app`; it
 * execs /bin/sh on a script that lives beside it in the app dir. It lets any homebrew
 * shell tool (e.g. the USB-Ethernet/SSH bring-up tools/net/hb_net.sh) be run from a drive
 * through the launcher, with no reflash.
 *
 * The loader chdir's to the drive app dir and sets HB_APPDIR before exec, and splits the
 * app.ini `args=` line on spaces into our argv. So:
 *
 *     homebrew/apps/netshell/
 *         app          this binary (built by tools/homebrew/build.sh)
 *         app.ini      name=Network shell (SSH)
 *                      args=hb_net.sh start
 *         hb_net.sh    the script to run (copied from tools/net/hb_net.sh)
 *
 * runs `/bin/sh hb_net.sh start` with the app dir as cwd. argv[1] is the script (relative
 * to the app dir, or absolute); argv[2..] are passed through as its arguments. With no
 * argument it defaults to run.sh. Output goes to stdout/stderr, which the loader captures
 * into the app's run report.
 *
 * Build: static, musl, ARMv7 soft-float (same as the other homebrew apps). No libm, no UI.
 */
#include <unistd.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *script = (argc > 1 && argv[1][0]) ? argv[1] : "run.sh";
    char *av[64];
    int n = 0, i;

    av[n++] = "sh";
    av[n++] = (char *)script;
    for (i = 2; i < argc && n < 62; i++)
        av[n++] = argv[i];
    av[n] = NULL;

    fprintf(stderr, "hb_runsh: exec /bin/sh %s", script);
    for (i = 2; i < argc; i++) fprintf(stderr, " %s", argv[i]);
    fputc('\n', stderr);

    execv("/bin/sh", av);           /* on success does not return */
    perror("hb_runsh: execv /bin/sh");
    return 127;
}
