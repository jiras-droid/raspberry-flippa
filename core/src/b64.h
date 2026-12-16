#ifndef VIPERA_B64_H
#define VIPERA_B64_H
#include <stddef.h>
size_t b64_enc_len(size_t n);
size_t b64_encode(const void *in, size_t n, char *out);
long   b64_decode(const char *in, size_t n, void *out, size_t outcap);
#endif
