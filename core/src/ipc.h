/* ipc.h - line protocol from vipera-runner (child) to the core (parent).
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
#ifndef VIPERA_IPC_H
#define VIPERA_IPC_H
#define VP_IPC_LINE_MAX 512
#define VP_ENV_STATUS_FD "VIPERA_STATUS_FD"
#define VP_ENV_NAME      "VIPERA_MODULE_NAME"
#define VP_ENV_CAPS      "VIPERA_CAPS"
#define VP_ENV_DATA      "VIPERA_DATA_DIR"

/* runner exit codes */
#define VP_RUNNER_OK        0
#define VP_RUNNER_FAILED    2
#define VP_RUNNER_ABI       3
#define VP_RUNNER_LOAD      4
#endif
