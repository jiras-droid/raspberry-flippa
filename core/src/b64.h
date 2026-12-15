/* b64.h - base64 for the module<->phone data channel (binary-safe over the
 * line-based runner pipe and JSON/SSE). */
#ifndef VIPERA_B64_H
#define VIPERA_B64_H
#include <stddef.h>
size_t b64_enc_len(size_t n);                              /* without NUL */
size_t b64_encode(const void *in, size_t n, char *out);    /* writes NUL, returns length */
long   b64_decode(const char *in, size_t n, void *out, size_t outcap); /* bytes or -1 */
#endif
