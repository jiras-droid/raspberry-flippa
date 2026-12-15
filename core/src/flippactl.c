/* flippactl - command-line client for the flippa control socket.
 *   flippactl list | status [name] | start <name> | stop [name] | rescan | ...
 * Socket: $FLIPPA_CTL or /run/flippa/ctl.sock */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    const char *path = getenv("FLIPPA_CTL");
    if (!path) path = "/run/flippa/ctl.sock";
    char line[256] = "";
    size_t o = 0;
    for (int i = 1; i < argc; i++)
        o += (size_t)snprintf(line + o, o < sizeof line ? sizeof line - o : 0, "%s%s", i > 1 ? " " : "", argv[i]);
    if (argc < 2) snprintf(line, sizeof line, "help");
    if (o >= sizeof line) { fprintf(stderr, "command too long\n"); return 2; }

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un su = { .sun_family = AF_UNIX };
    snprintf(su.sun_path, sizeof su.sun_path, "%s", path);
    if (fd < 0 || connect(fd, (struct sockaddr *)&su, sizeof su) != 0) {
        perror(path);
        fprintf(stderr, "is flippa running? (systemctl status flippa)\n");
        return 1;
    }
    strcat(line, "\n");
    if (write(fd, line, strlen(line)) < 0) { perror("write"); return 1; }
    shutdown(fd, SHUT_WR);
    char buf[4096];
    ssize_t r;
    int err = 0, first = 1;
    while ((r = read(fd, buf, sizeof buf)) > 0) {
        if (first && r >= 3 && !strncmp(buf, "ERR", 3)) err = 1;
        first = 0;
        fwrite(buf, 1, (size_t)r, stdout);
    }
    close(fd);
    return err;
}
