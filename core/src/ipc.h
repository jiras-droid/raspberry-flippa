/* ipc.h - line protocol from flippa-runner (child) to the core (parent).
 * One message per line, each written with a single write() so lines from
 * different threads never interleave (lines are < PIPE_BUF).
 *
 *   HB                        heartbeat
 *   STATE <RUNNING|STOPPING>  lifecycle change
 *   PROG <pct> <text>         progress (also a heartbeat)
 *   STAT <pct> <text>         periodic module_status() snapshot
 *   LOG <level> <text>        log line from the module
 *   EXIT <rc>                 run()/cleanup finished with this result
 */
#ifndef FLIPPA_IPC_H
#define FLIPPA_IPC_H
#define FZ_IPC_LINE_MAX 512
#define FZ_ENV_STATUS_FD "FLIPPA_STATUS_FD"
#define FZ_ENV_NAME      "FLIPPA_MODULE_NAME"
#define FZ_ENV_CAPS      "FLIPPA_CAPS"
#define FZ_ENV_DATA      "FLIPPA_DATA_DIR"

/* runner exit codes */
#define FZ_RUNNER_OK        0
#define FZ_RUNNER_FAILED    2
#define FZ_RUNNER_ABI       3
#define FZ_RUNNER_LOAD      4
#endif
