#ifndef VIPERA_IPC_H
#define VIPERA_IPC_H
#include "vipera/module.h"
#define VP_IPC_LINE_MAX 512
#define VP_IPC_DATA_LINE_MAX (VP_PUBLISH_MAX * 4 / 3 + 64)
#define VP_ENV_STATUS_FD "VIPERA_STATUS_FD"
#define VP_ENV_NAME      "VIPERA_MODULE_NAME"
#define VP_ENV_CAPS      "VIPERA_CAPS"
#define VP_ENV_DATA      "VIPERA_DATA_DIR"
#define VP_ENV_INPUT_FD  "VIPERA_INPUT_FD"

#define VP_RUNNER_OK        0
#define VP_RUNNER_FAILED    2
#define VP_RUNNER_ABI       3
#define VP_RUNNER_LOAD      4
#endif
