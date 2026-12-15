/* modmgr.c - Module Manager implementation. See modmgr.h. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "b64.h"
#include "conf.h"
#include "core.h"
#include "ipc.h"
#include "log.h"
#include "modmgr.h"

#define MM_MAX 128

static module_t g_mods[MM_MAX];
static int g_n;
static int g_changed = 1, g_changed_ev = 1;
static mm_publish_hook_t g_pub_hook;
#define RBUF_CAP (VP_IPC_DATA_LINE_MAX + 64)
#define INPIPE_SZ (256 * 1024)

static void changed(void) { g_changed = 1; g_changed_ev = 1; }
int mm_take_changed(void) { int c = g_changed; g_changed = 0; return c; }
int mm_take_changed_ev(void) { int c = g_changed_ev; g_changed_ev = 0; return c; }
void mm_set_publish_hook(mm_publish_hook_t fn) { g_pub_hook = fn; }
int mm_count(void) { return g_n; }
module_t *mm_at(int i) { return (i >= 0 && i < g_n) ? &g_mods[i] : NULL; }

module_t *mm_find(const char *name)
{
    for (int i = 0; i < g_n; i++)
        if (strcmp(g_mods[i].name, name) == 0) return &g_mods[i];
    return NULL;
}

static int is_active(const module_t *m)
{
    return m->state == VP_STATE_STARTING || m->state == VP_STATE_RUNNING ||
           m->state == VP_STATE_STOPPING;
}

int mm_active_count(void)
{
    int n = 0;
    for (int i = 0; i < g_n; i++) n += is_active(&g_mods[i]);
    return n;
}

const char *mm_state_name(vp_state_t s)
{
    static const char *n[] = { "IDLE", "STARTING", "RUNNING", "STOPPING", "EXITED_OK",
                               "FAILED", "CRASHED", "TIMEOUT", "DISABLED" };
    return ((unsigned)s < sizeof n / sizeof n[0]) ? n[s] : "?";
}

const char *mm_state_short(vp_state_t s)
{
    static const char *n[] = { "IDLE", "START", "RUN", "STOP", "OK",
                               "FAIL", "CRASH", "T/O", "OFF" };
    return ((unsigned)s < sizeof n / sizeof n[0]) ? n[s] : "?";
}

static void mod_log(module_t *m, int level, const char *text)
{
    static const char lv[] = "DIWE";
    char line[600], path[512];
    snprintf(m->log[m->log_head], sizeof m->log[0], "%c %s", lv[level & 3], text);
    m->log_head = (m->log_head + 1) % MM_LOG_LINES;
    if (m->log_n < MM_LOG_LINES) m->log_n++;
    snprintf(path, sizeof path, "%s/logs/modules/%s.log", g_cfg.data_dir, m->name);
    snprintf(line, sizeof line, "%c %s", lv[level & 3], text);
    log_append_file(path, line);
    changed();
}

/* ---- index.toml: enabled flag + display order, maintained by the core --- */
static void index_write(void)
{
    char path[400], tmp[410];
    snprintf(path, sizeof path, "%s/index.toml", g_cfg.modules_dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# Device module index - rewritten by vipera on every rescan.\n"
               "# You may edit 'enabled' and 'order'; other fields are informational.\n\n");
    for (int i = 0; i < g_n; i++) {
        module_t *m = &g_mods[i];
        fprintf(f, "[modules.%s]\nenabled = %s\norder = %d\nversion = \"%s\"\n"
                   "category = \"%s\"\nlegal = \"%s\"\n\n",
                m->name, m->enabled ? "true" : "false", m->order,
                m->version, m->category, m->legal);
    }
    fclose(f);
    rename(tmp, path);
}

int mm_set_enabled(const char *name, int enabled)
{
    module_t *m = mm_find(name);
    if (!m) return -ENOENT;
    m->enabled = enabled;
    if (!enabled && !is_active(m)) m->state = VP_STATE_DISABLED;
    else if (enabled && m->state == VP_STATE_DISABLED) { m->state = VP_STATE_IDLE; m->crashes = 0; }
    index_write();
    changed();
    return 0;
}

static int load_manifest(module_t *m, const char *dir)
{
    char path[512];
    memset(m, 0, sizeof *m);
    m->fd = -1;
    m->in_fd = -1;
    m->progress = -1;
    snprintf(m->dir, sizeof m->dir, "%s", dir);
    snprintf(path, sizeof path, "%s/manifest.toml", dir);
    conf_t *c = conf_new();
    if (conf_load_file(c, path) != 0) { conf_free(c); return -1; }

    const char *base = strrchr(dir, '/');
    snprintf(m->name, sizeof m->name, "%s", conf_get(c, "module.name", base ? base + 1 : dir));
    snprintf(m->version, sizeof m->version, "%s", conf_get(c, "module.version", "0.0.0"));
    snprintf(m->category, sizeof m->category, "%s", conf_get(c, "module.category", "misc"));
    snprintf(m->description, sizeof m->description, "%s", conf_get(c, "module.description", ""));
    m->abi = (int)conf_get_int(c, "module.abi", VP_ABI_MAJOR);
    snprintf(m->so_path, sizeof m->so_path, "%s/%s", dir, conf_get(c, "module.entry", "module.so"));
    snprintf(m->hw, sizeof m->hw, "%s", conf_get(c, "hardware.required", ""));
    snprintf(m->buses, sizeof m->buses, "%s", conf_get(c, "hardware.buses", ""));
    snprintf(m->gpio, sizeof m->gpio, "%s", conf_get(c, "hardware.gpio", ""));
    snprintf(m->radio, sizeof m->radio, "%s", conf_get(c, "radio.mode", "none"));
    snprintf(m->legal, sizeof m->legal, "%s", conf_get(c, "legal.label", "UNLABELED"));
    snprintf(m->caps, sizeof m->caps, "%s", conf_get(c, "permissions.caps", ""));
    m->ram_mb = (int)conf_get_int(c, "resources.ram_mb", 16);
    m->timeout_s = (int)conf_get_int(c, "resources.timeout_s", 0);
    m->heartbeat_s = (int)conf_get_int(c, "resources.heartbeat_s", g_cfg.default_heartbeat_s);
    conf_free(c);

    m->valid = 1;
    struct stat st;
    snprintf(path, sizeof path, "%s/web/ui.js", dir);
    m->has_ui = stat(path, &st) == 0;
    /* transmit/emulate/write capability -> physical confirm or an explicit
     * "confirm" needed before it runs (enforced here, on the Pi) */
    m->gated = strcmp(m->radio, "transmit-capable") == 0 ||
               strcmp(m->legal, "TX-LICENSED") == 0 || strcmp(m->legal, "LAB-ONLY") == 0 ||
               strcmp(m->legal, "OWN-DEVICES-ONLY") == 0;
    if (m->abi != VP_ABI_MAJOR) {
        m->valid = 0;
        snprintf(m->invalid_reason, sizeof m->invalid_reason,
                 "ABI %d != core %d", m->abi, VP_ABI_MAJOR);
    } else if (stat(m->so_path, &st) != 0) {
        m->valid = 0;
        snprintf(m->invalid_reason, sizeof m->invalid_reason, "missing %s",
                 strrchr(m->so_path, '/') + 1);
    }
    return 0;
}

static int cmp_order(const void *a, const void *b)
{
    const module_t *x = a, *y = b;
    if (x->order != y->order) return x->order - y->order;
    return strcmp(x->name, y->name);
}

int mm_rescan(void)
{
    static module_t next[MM_MAX];
    int nn = 0;
    char path[512];
    conf_t *idx = conf_new();
    snprintf(path, sizeof path, "%s/index.toml", g_cfg.modules_dir);
    conf_load_file(idx, path);

    DIR *d = opendir(g_cfg.modules_dir);
    struct dirent *de;
    while (d && (de = readdir(d)) && nn < MM_MAX) {
        if (de->d_name[0] == '.') continue;
        char dir[400];
        snprintf(dir, sizeof dir, "%s/%s", g_cfg.modules_dir, de->d_name);
        struct stat st;
        if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        module_t *m = &next[nn];
        if (load_manifest(m, dir) != 0) continue;
        /* ignore duplicates by name */
        int dup = 0;
        for (int i = 0; i < nn; i++) dup |= !strcmp(next[i].name, m->name);
        if (dup) { LOGW("duplicate module name %s in %s, ignored", m->name, dir); continue; }

        char key[200];
        snprintf(key, sizeof key, "modules.%s.enabled", m->name);
        m->enabled = conf_get_bool(idx, key, 1);
        snprintf(key, sizeof key, "modules.%s.order", m->name);
        m->order = (int)conf_get_int(idx, key, 1000);

        module_t *old = mm_find(m->name);
        if (old && is_active(old)) {
            *m = *old;                          /* never drop a running module */
        } else if (old) {
            m->state = old->state; m->crashes = old->crashes; m->exit_rc = old->exit_rc;
            memcpy(m->log, old->log, sizeof m->log);
            m->log_head = old->log_head; m->log_n = old->log_n;
            snprintf(m->status_text, sizeof m->status_text, "%s", old->status_text);
        }
        if (!m->enabled && !is_active(m)) m->state = VP_STATE_DISABLED;
        else if (m->enabled && m->state == VP_STATE_DISABLED) m->state = VP_STATE_IDLE;
        nn++;
    }
    if (d) closedir(d);
    /* keep running modules whose folder vanished, so we can still stop them */
    for (int i = 0; i < g_n && nn < MM_MAX; i++) {
        int found = 0;
        for (int j = 0; j < nn; j++) found |= !strcmp(next[j].name, g_mods[i].name);
        if (!found && is_active(&g_mods[i])) next[nn++] = g_mods[i];
    }
    conf_free(idx);
    qsort(next, nn, sizeof next[0], cmp_order);
    memcpy(g_mods, next, sizeof(module_t) * nn);
    g_n = nn;
    index_write();
    LOGI("rescan: %d module(s) in %s", g_n, g_cfg.modules_dir);
    changed();
    return g_n;
}

void mm_init(void)
{
    g_n = 0;
    mm_rescan();
}

/* comma-list overlap: "spi0.0,gpio:17" vs "spi0.0" -> 1 */
static int csv_overlap(const char *a, const char *b, char *hit, size_t hitlen)
{
    if (!a || !b || !*a || !*b) return 0;
    char ca[256];
    snprintf(ca, sizeof ca, "%s", a);
    for (char *save, *t = strtok_r(ca, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
        size_t tl = strlen(t);
        const char *p = b;
        while (*p) {
            size_t n = strcspn(p, ",");
            if (n == tl && strncmp(p, t, n) == 0) { snprintf(hit, hitlen, "%s", t); return 1; }
            p += n;
            if (*p) p++;
        }
    }
    return 0;
}

int mm_start(const char *name, int confirmed, char *err, size_t errlen)
{
    module_t *m = mm_find(name);
    if (!m) { snprintf(err, errlen, "no such module"); return -ENOENT; }
    if (!m->valid) { snprintf(err, errlen, "invalid: %s", m->invalid_reason); return -EINVAL; }
    if (!m->enabled) { snprintf(err, errlen, "disabled (enable it first)"); return -EPERM; }
    if (m->gated && !confirmed) {
        snprintf(err, errlen, "confirm: %s can transmit/emulate (%s). Only on hardware you own "
                 "or are authorized to test, within local radio rules.", m->name, m->legal);
        return -EACCES;
    }
    if (is_active(m)) { snprintf(err, errlen, "already running"); return -EALREADY; }
    if (mm_active_count() >= g_cfg.max_active) {
        snprintf(err, errlen, "another module is active (max_active=%d)", g_cfg.max_active);
        return -EBUSY;
    }
    /* resource ownership: refuse overlapping buses / GPIO lines */
    for (int i = 0; i < g_n; i++) {
        module_t *o = &g_mods[i];
        char hit[64];
        if (o == m || !is_active(o)) continue;
        if (csv_overlap(m->buses, o->buses, hit, sizeof hit) ||
            csv_overlap(m->gpio, o->gpio, hit, sizeof hit)) {
            snprintf(err, errlen, "%s is owned by %s", hit, o->name);
            return -EBUSY;
        }
    }

    int p[2], in[2];
    if (pipe2(p, O_CLOEXEC) != 0) { snprintf(err, errlen, "pipe: %s", strerror(errno)); return -errno; }
    if (pipe2(in, O_CLOEXEC) != 0) {
        close(p[0]); close(p[1]);
        snprintf(err, errlen, "pipe: %s", strerror(errno));
        return -errno;
    }
    fcntl(in[1], F_SETPIPE_SZ, INPIPE_SZ);        /* best effort */
    char *rbuf = malloc(RBUF_CAP + 1);
    if (!rbuf) {
        close(p[0]); close(p[1]); close(in[0]); close(in[1]);
        snprintf(err, errlen, "out of memory");
        return -ENOMEM;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]); close(p[1]); close(in[0]); close(in[1]);
        free(rbuf);
        snprintf(err, errlen, "fork: %s", strerror(errno));
        return -errno;
    }
    if (pid == 0) {
        /* child: own process group so we can kill the whole module tree */
        setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        /* move both ends above 9 first so dup2 to 3/4 can't clobber them */
        int st_w = fcntl(p[1], F_DUPFD_CLOEXEC, 10), in_r = fcntl(in[0], F_DUPFD_CLOEXEC, 10);
        dup2(st_w, 3);                         /* dup2 clears CLOEXEC */
        dup2(in_r, 4);
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) dup2(nul, 0);
        char out[512];
        snprintf(out, sizeof out, "%s/logs/modules/%s.stdout", g_cfg.data_dir, m->name);
        int of = open(out, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (of >= 0) { dup2(of, 1); dup2(of, 2); }
        if (g_cfg.module_mem_mb > 0) {
            struct rlimit rl;
            rl.rlim_cur = rl.rlim_max = (rlim_t)g_cfg.module_mem_mb * 1024 * 1024;
            setrlimit(RLIMIT_AS, &rl);
        }
        setenv(VP_ENV_STATUS_FD, "3", 1);
        setenv(VP_ENV_INPUT_FD, "4", 1);
        setenv(VP_ENV_NAME, m->name, 1);
        setenv(VP_ENV_CAPS, m->caps, 1);
        setenv(VP_ENV_DATA, g_cfg.data_dir, 1);
        execl(g_cfg.runner, "vipera-runner", m->so_path, (char *)NULL);
        _exit(127);
    }
    setpgid(pid, pid);
    close(p[1]);
    close(in[0]);
    fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
    fcntl(in[1], F_SETFL, fcntl(in[1], F_GETFL) | O_NONBLOCK);
    m->pid = pid;
    m->fd = p[0];
    m->in_fd = in[1];
    free(m->rbuf);
    m->rbuf = rbuf;
    m->rlen = 0;
    m->state = VP_STATE_STARTING;
    m->progress = -1;
    m->status_text[0] = 0;
    m->kill_reason = 0;
    m->exit_rc = 0;
    m->t_start = m->t_last_hb = now_s();
    LOGI("start %s (pid %d)", m->name, pid);
    mod_log(m, 1, "starting");
    return 0;
}

int mm_stop(const char *name)
{
    int n = 0;
    for (int i = 0; i < g_n; i++) {
        module_t *m = &g_mods[i];
        if (name && strcmp(m->name, name) != 0) continue;
        if (m->state == VP_STATE_STARTING || m->state == VP_STATE_RUNNING) {
            kill(m->pid, SIGTERM);              /* runner calls module_stop() */
            m->state = VP_STATE_STOPPING;
            m->t_stop_req = now_s();
            mod_log(m, 1, "stop requested");
            n++;
        }
    }
    return name && !n ? -ENOENT : n;
}

int mm_send(const char *name, const char *ch, const void *data, size_t len)
{
    module_t *m = mm_find(name);
    if (!m) return -ENOENT;
    if (m->in_fd < 0 || !(m->state == VP_STATE_RUNNING || m->state == VP_STATE_STARTING)) return -ESRCH;
    size_t cl = ch ? strlen(ch) : 0;
    if (cl == 0 || cl >= VP_CHANNEL_MAX || strspn(ch, "abcdefghijklmnopqrstuvwxyz0123456789._-") != cl)
        return -EINVAL;
    if (len > VP_PUBLISH_MAX) return -EMSGSIZE;
    size_t need = 3 + cl + 1 + b64_enc_len(len) + 1;
    /* only write whole lines: check free space in the pipe first */
    int queued = 0, size = fcntl(m->in_fd, F_GETPIPE_SZ);
    if (ioctl(m->in_fd, FIONREAD, &queued) != 0) queued = 0;
    if (size > 0 && (size_t)queued + need > (size_t)size) return -EAGAIN;
    char *line = malloc(need + 1);
    if (!line) return -ENOMEM;
    int h = snprintf(line, need + 1, "IN %s ", ch);
    size_t e = b64_encode(data, len, line + h);
    line[h + e] = '\n';
    size_t off = 0, n = (size_t)h + e + 1;
    while (off < n) {
        ssize_t w = write(m->in_fd, line + off, n - off);
        if (w < 0) { if (errno == EINTR) continue; break; }
        off += (size_t)w;
    }
    free(line);
    return off == n ? 0 : -EAGAIN;
}

static void handle_line(module_t *m, char *line)
{
    m->t_last_hb = now_s();
    if (!strcmp(line, "HB")) return;
    if (!strncmp(line, "STATE ", 6)) {
        if (!strcmp(line + 6, "RUNNING") && m->state == VP_STATE_STARTING) m->state = VP_STATE_RUNNING;
        else if (!strcmp(line + 6, "STOPPING") && m->state != VP_STATE_STOPPING) {
            m->state = VP_STATE_STOPPING;
            m->t_stop_req = now_s();
        }
        changed();
    } else if (!strncmp(line, "PROG ", 5) || !strncmp(line, "STAT ", 5)) {
        char *end;
        m->progress = (int)strtol(line + 5, &end, 10);
        if (*end == ' ') end++;
        if (*end) snprintf(m->status_text, sizeof m->status_text, "%s", end);
        changed();
    } else if (!strncmp(line, "LOG ", 4)) {
        char *end;
        int lvl = (int)strtol(line + 4, &end, 10);
        if (*end == ' ') end++;
        mod_log(m, lvl, end);
    } else if (!strncmp(line, "EXIT ", 5)) {
        m->exit_rc = atoi(line + 5);
    } else if (!strncmp(line, "PUB ", 4)) {
        char *ch = line + 4, *sp = strchr(ch, ' ');
        if (!sp) return;
        *sp = 0;
        if (g_pub_hook) g_pub_hook(m->name, ch, sp + 1);
    }
}

static void drain(module_t *m)
{
    for (;;) {
        if (!m->rbuf) return;
        ssize_t r = read(m->fd, m->rbuf + m->rlen, RBUF_CAP - m->rlen);
        if (r <= 0) break;
        m->rlen += (size_t)r;
        m->rbuf[m->rlen] = 0;
        char *s = m->rbuf, *nl;
        while ((nl = strchr(s, '\n'))) { *nl = 0; handle_line(m, s); s = nl + 1; }
        m->rlen = strlen(s);
        memmove(m->rbuf, s, m->rlen + 1);
        if (m->rlen >= RBUF_CAP) m->rlen = 0;   /* overlong line: drop */
    }
}

void mm_handle_fd(int fd)
{
    for (int i = 0; i < g_n; i++)
        if (g_mods[i].fd == fd) { drain(&g_mods[i]); return; }
}

int mm_fill_pollfds(struct pollfd *p, int max)
{
    int n = 0;
    for (int i = 0; i < g_n && n < max; i++)
        if (g_mods[i].fd >= 0) { p[n].fd = g_mods[i].fd; p[n].events = POLLIN; p[n].revents = 0; n++; }
    return n;
}

static void finish(module_t *m, int wstatus)
{
    if (m->fd >= 0) { drain(m); close(m->fd); m->fd = -1; }
    if (m->in_fd >= 0) { close(m->in_fd); m->in_fd = -1; }
    free(m->rbuf);
    m->rbuf = NULL;
    m->rlen = 0;
    char msg[128];
    if (m->kill_reason == 1) {
        m->state = VP_STATE_TIMEOUT;
        snprintf(msg, sizeof msg, "killed by watchdog");
    } else if (m->kill_reason == 2) {
        m->state = VP_STATE_TIMEOUT;
        snprintf(msg, sizeof msg, "did not stop within %ds, killed", g_cfg.stop_grace_s);
    } else if (WIFSIGNALED(wstatus)) {
        m->state = VP_STATE_CRASHED;
        snprintf(msg, sizeof msg, "crashed: %s", strsignal(WTERMSIG(wstatus)));
    } else if (WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == VP_RUNNER_OK) {
        m->state = VP_STATE_EXITED_OK;
        snprintf(msg, sizeof msg, "exited OK");
    } else {
        m->state = VP_STATE_FAILED;
        snprintf(msg, sizeof msg, "failed: exit %d, rc %d",
                 WIFEXITED(wstatus) ? WEXITSTATUS(wstatus) : -1, m->exit_rc);
    }
    /* clean up anything the module forked */
    kill(-m->pid, SIGKILL);
    m->pid = 0;
    mod_log(m, m->state == VP_STATE_EXITED_OK ? 1 : 3, msg);
    LOGI("%s: %s", m->name, msg);

    if (m->state == VP_STATE_CRASHED || m->state == VP_STATE_TIMEOUT) {
        m->crashes++;
        if (g_cfg.quarantine_after > 0 && m->crashes >= g_cfg.quarantine_after) {
            LOGW("%s quarantined after %d crashes/timeouts", m->name, m->crashes);
            mod_log(m, 2, "quarantined (disabled). 'viperactl enable' to retry");
            m->enabled = 0;
            m->state = VP_STATE_DISABLED;
            index_write();
        }
    } else if (m->state == VP_STATE_EXITED_OK) {
        m->crashes = 0;
    }
    changed();
}

void mm_reap(void)
{
    int st;
    pid_t pid;
    while ((pid = waitpid(-1, &st, WNOHANG)) > 0)
        for (int i = 0; i < g_n; i++)
            if (g_mods[i].pid == pid) { finish(&g_mods[i], st); break; }
}

void mm_tick(void)
{
    double t = now_s();
    for (int i = 0; i < g_n; i++) {
        module_t *m = &g_mods[i];
        if (!m->pid || m->kill_reason) continue;
        if (m->state == VP_STATE_STARTING && t - m->t_start > g_cfg.start_timeout_s) {
            mod_log(m, 3, "init timeout");
            m->kill_reason = 1;
            kill(-m->pid, SIGKILL);
        } else if (m->state == VP_STATE_RUNNING && m->heartbeat_s > 0 &&
                   t - m->t_last_hb > m->heartbeat_s) {
            mod_log(m, 3, "heartbeat lost (hang?)");
            m->kill_reason = 1;
            kill(-m->pid, SIGKILL);
        } else if (m->state == VP_STATE_RUNNING && m->timeout_s > 0 &&
                   t - m->t_start > m->timeout_s) {
            mod_log(m, 2, "run timeout reached, stopping");
            mm_stop(m->name);
        } else if (m->state == VP_STATE_STOPPING && t - m->t_stop_req > g_cfg.stop_grace_s) {
            m->kill_reason = 2;
            kill(-m->pid, SIGKILL);
        }
    }
}

void mm_stop_all_blocking(int grace_s)
{
    mm_stop(NULL);
    double end = now_s() + grace_s;
    while (mm_active_count() > 0 && now_s() < end) {
        usleep(50 * 1000);
        mm_reap();
    }
    for (int i = 0; i < g_n; i++)
        if (g_mods[i].pid) { g_mods[i].kill_reason = 2; kill(-g_mods[i].pid, SIGKILL); }
    usleep(50 * 1000);
    mm_reap();
}
