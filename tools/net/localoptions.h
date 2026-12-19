/* dropbear build options for the RCD330 remote shell (tools/net/build.sh).
 * Keys only, no passwords; root is the only account on the unit. */
#define DROPBEAR_SVR_PASSWORD_AUTH 0
#define DROPBEAR_CLI_PASSWORD_AUTH 0
#define DROPBEAR_SFTPSERVER 0
#define DROPBEAR_X11FWD 0
#define DROPBEAR_SVR_AGENTFWD 0
#define DROPBEAR_CLI_AGENTFWD 0
#define DROPBEAR_SVR_LOCALSTREAMFWD 0
#define DROPBEAR_CLI_LOCALSTREAMFWD 0
#define DO_MOTD 0
#define INETD_MODE 0
/* scp and the other names of the multi-call binary are links made at start in the
 * scratch directory (hb_net.sh), which is therefore on the path */
#define DEFAULT_PATH "/usr/bin:/bin:/usr/sbin:/sbin:/opt:/dev/shm/hbnet/bin:/tmp/hbnet/bin"
#define DEFAULT_ROOT_PATH "/usr/sbin:/usr/bin:/sbin:/bin:/opt:/dev/shm/hbnet/bin:/tmp/hbnet/bin"
