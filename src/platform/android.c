#include "platform/android.h"
#include "core/config.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

zx_status_t zx_proc_get_exe(pid_t pid, char *buf, size_t cap) {
    if (pid <= 0 || buf == NULL || cap == 0) {
        return ZX_ERR_INVALID_ARG;
    }
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    ssize_t n = readlink(path, buf, cap - 1);
    if (n < 0) {
        return ZX_ERR_IO;
    }
    buf[n] = '\0';
    return ZX_OK;
}

zx_status_t zx_proc_get_comm(pid_t pid, char *buf, size_t cap) {
    if (pid <= 0 || buf == NULL || cap == 0) {
        return ZX_ERR_INVALID_ARG;
    }
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/comm", pid);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return ZX_ERR_IO;
    }
    if (fgets(buf, (int)cap, fp) == NULL) {
        fclose(fp);
        return ZX_ERR_IO;
    }
    fclose(fp);
    buf[strcspn(buf, "\r\n")] = '\0';
    return ZX_OK;
}

pid_t zx_proc_get_ppid(pid_t pid) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/status", pid);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return -1;
    }
    char line[256];
    pid_t ppid = -1;
    while (fgets(line, sizeof(line), fp) != NULL) {
        if (strncmp(line, "PPid:", 5) == 0) {
            ppid = (pid_t)strtol(line + 5, NULL, 10);
            break;
        }
    }
    fclose(fp);
    return ppid;
}

pid_t zx_proc_get_tracer_pid(pid_t pid) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/status", pid);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return -1;
    }
    char line[256];
    pid_t tracer = 0;
    while (fgets(line, sizeof(line), fp) != NULL) {
        if (strncmp(line, "TracerPid:", 10) == 0) {
            tracer = (pid_t)strtol(line + 10, NULL, 10);
            break;
        }
    }
    fclose(fp);
    return tracer;
}

char zx_proc_get_state(pid_t pid) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/status", pid);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return '\0';
    }
    char line[256];
    char state_ch = '\0';
    while (fgets(line, sizeof(line), fp) != NULL) {
        if (strncmp(line, "State:", 6) == 0) {
            const char *p = line + 6;
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            state_ch = *p;
            break;
        }
    }
    fclose(fp);
    return state_ch;
}

bool zx_proc_has_zygote_cmdline(pid_t pid) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return false;
    }
    char cmd[128] = {0};
    size_t n = fread(cmd, 1, sizeof(cmd) - 1, fp);
    fclose(fp);
    if (n == 0) {
        return false;
    }
    cmd[n] = '\0';
    return (strcmp(cmd, "zygote") == 0 ||
            strcmp(cmd, "zygote64") == 0 ||
            strcmp(cmd, "usap32") == 0 ||
            strcmp(cmd, "usap64") == 0);
}

bool zx_proc_has_library_mapped(pid_t pid, const char *lib_substr) {
    if (pid <= 0 || lib_substr == NULL || lib_substr[0] == '\0') {
        return false;
    }
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/maps", pid);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) {
        return false;
    }
    char line[512];
    bool found = false;
    while (fgets(line, sizeof(line), fp) != NULL) {
        if (strstr(line, lib_substr) != NULL) {
            found = true;
            break;
        }
    }
    fclose(fp);
    return found;
}

static bool is_numeric_name(const char *s) {
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    for (const char *p = s; *p != '\0'; p++) {
        if (!isdigit((unsigned char)*p)) {
            return false;
        }
    }
    return true;
}

size_t zx_proc_find_zygotes(bool is_64bit, pid_t *out_pids, size_t max_pids) {
    if (out_pids == NULL || max_pids == 0) {
        return 0;
    }

    DIR *dir = opendir("/proc");
    if (dir == NULL) {
        return 0;
    }

    const char *expected_exe = is_64bit ? "/system/bin/app_process64"
                                        : "/system/bin/app_process32";
    size_t count = 0;
    struct dirent *ent = NULL;

    while ((ent = readdir(dir)) != NULL && count < max_pids) {
        if (!is_numeric_name(ent->d_name)) {
            continue;
        }
        pid_t pid = (pid_t)strtol(ent->d_name, NULL, 10);
        if (pid <= 1) {
            continue;
        }
        char exe[ZX_MAX_PATH];
        if (zx_proc_get_exe(pid, exe, sizeof(exe)) != ZX_OK) {
            continue;
        }
        if (strcmp(exe, expected_exe) != 0) {
            continue;
        }
        if (!zx_proc_has_zygote_cmdline(pid)) {
            continue;
        }
        out_pids[count++] = pid;
    }

    closedir(dir);
    return count;
}
