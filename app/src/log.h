#ifndef NEST_HA_LOG_H
#define NEST_HA_LOG_H
#include <stdio.h>

extern int g_verbose;

#define LOGI(...) do { fprintf(stderr, "[I] " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define LOGE(...) do { fprintf(stderr, "[E] " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define LOGD(...) do { if (g_verbose) { fprintf(stderr, "[D] " __VA_ARGS__); fputc('\n', stderr); } } while (0)

#endif
