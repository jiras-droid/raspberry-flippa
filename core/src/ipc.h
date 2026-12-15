/* ipc.h - line protocol from vipera-runner (child) to the core (parent).
 * One message per line. Writes are serialised with a mutex in the runner,
 * so lines from different threads never interleave.
 *
 *   HB                        heartbeat
 *   STATE <RUNNING|STOPPING>  lifecycle change
 *   PROG <pct> <text>         progress (also a heartbeat)
 *   STAT <pct> <text>         periodic module_status() snapshot
 *   LOG <level> <text>        log line from the module
 *   EXIT <rc>                 run()/cleanup finished with this result
 *   PUB <channel> <base64>    data for the phone (VP_PUBLISH)
 *
 * And from the core to the runner, on fd 4 (VIPERA_INPUT_FD):
 *   IN <channel> <base64>     data the phone sent to this module (VP_RECV)
 */
#ifndef VIPERA_IPC_H
#define VIPERA_IPC_H
#include "vipera/module.h"
#define VP_IPC_LINE_MAX 512          /* LOG/PROG/STAT lines */
#define VP_IPC_DATA_LINE_MAX (VP_PUBLISH_MAX * 4 / 3 + 64)   /* PUB/IN lines */
#define VP_ENV_STATUS_FD "VIPERA_STATUS_FD"
#define VP_ENV_NAME      "VIPERA_MODULE_NAME"
#define VP_ENV_CAPS      "VIPERA_CAPS"
#define VP_ENV_DATA      "VIPERA_DATA_DIR"
#define VP_ENV_INPUT_FD  "VIPERA_INPUT_FD"

/* runner exit codes */
#define VP_RUNNER_OK        0
#define VP_RUNNER_FAILED    2
#define VP_RUNNER_ABI       3
#define VP_RUNNER_LOAD      4
#endif
