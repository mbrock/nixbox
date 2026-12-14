#pragma once
// A bun.exe child process on pipes, shared by the IPC and T3 probes (ipc.c).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

typedef struct {
    HANDLE process, in, out; // child, our write end of its stdin, our read end of its stdout
    char buffer[65536];
    size_t start, end;
    double spawned_at;
} Child;

double now_us(void);
// Starts `bun.exe SCRIPT` from the package, stderr to OUTPUT_DIR/bun-LABEL.err.
int start_child(FILE *report, Child *c, const wchar_t *package_dir, const wchar_t *output_dir,
                const wchar_t *label, const wchar_t *script);
int wait_ready(FILE *report, Child *c, const char *label); // reads the child's "ready ..." line
int write_line(Child *c, const char *line);
char *read_line(Child *c); // without its newline; NULL at end of stream
int compare_double(const void *a, const void *b);
DWORD exit_within(Child *c, DWORD ms, double *took);
void close_child(Child *c);
DWORD WINAPI watchdog(void *process); // ends the child after 120 s
