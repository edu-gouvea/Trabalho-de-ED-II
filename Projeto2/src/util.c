/*
 * util.c — Implementacao das funcoes utilitarias (ver util.h).
 */
#include "util.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

double util_agora(void)
{
#ifdef _WIN32
    /* QueryPerformanceCounter e o relogio monotono de alta resolucao do Windows. */
    static LARGE_INTEGER freq;
    LARGE_INTEGER t;
    if (freq.QuadPart == 0)
        QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)freq.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
#endif
}

void util_formatar_mmss(double segundos, char *buf, size_t tam)
{
    if (segundos < 0)
        segundos = 0;
    long total = (long)segundos;
    snprintf(buf, tam, "%02ld:%02ld", total / 60, total % 60);
}

bool util_criar_diretorio_pai(const char *caminho)
{
    char dir[1024];
    const char *barra = strrchr(caminho, '/');
#ifdef _WIN32
    const char *contra = strrchr(caminho, '\\');
    if (contra && (!barra || contra > barra))
        barra = contra;
#endif
    if (!barra || barra == caminho)
        return true; /* arquivo no diretorio atual ou na raiz */

    size_t n = (size_t)(barra - caminho);
    if (n >= sizeof dir) {
        errno = ENAMETOOLONG;
        return false;
    }
    memcpy(dir, caminho, n);
    dir[n] = '\0';

#ifdef _WIN32
    if (_mkdir(dir) == 0 || errno == EEXIST)
        return true;
#else
    if (mkdir(dir, 0755) == 0 || errno == EEXIST)
        return true;
#endif
    return false;
}

unsigned long long util_memoria_disponivel(void)
{
#ifdef __linux__
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f)
        return 0;
    char linha[256];
    unsigned long long kb = 0;
    while (fgets(linha, sizeof linha, f))
        if (sscanf(linha, "MemAvailable: %llu kB", &kb) == 1)
            break;
    fclose(f);
    return kb * 1024ULL;
#else
    return 0;
#endif
}

bool util_mesmo_arquivo(const char *a, const char *b)
{
#ifdef _WIN32
    return strcmp(a, b) == 0;
#else
    struct stat sa, sb;
    if (stat(a, &sa) != 0 || stat(b, &sb) != 0)
        return false;
    return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
#endif
}
