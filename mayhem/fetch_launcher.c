// File-input launcher for fetch: runs fetch's real main() once on one input file.
//
// fetch is a single translation unit whose functions are all static and whose
// globals (logo rows, info lines, the stdin mouse buffer) are never reset, so
// each input must be its own process. This launcher includes fetch.c with main
// renamed (the pattern upstream's tests/shared.c uses), stages the input where
// fetch reads it, and calls the real main once with a bounded frame count.
//
// Scratch: a fresh directory from mkdtemp() under $TMPDIR (default /tmp) that
// holds the fake $HOME (~/.config/fetch/{config,logo.txt}) and the PATH dir.
// It is removed at exit, so no state survives between inputs.
//
// FETCH_FUZZ_MODE selects the input surface (one binary per mode):
//   1 config     input -> $HOME/.config/fetch/config,   fetch --frames 1
//   2 logo       input -> $HOME/.config/fetch/logo.txt, fetch --frames 1 --no-info
//   3 fastfetch  input is the stdout of a `fastfetch` stub on PATH,
//                fetch --logo arch --frames 1 --no-info
//   4 cli        input split on NUL/newline into up to 16 argv strings,
//                followed by --frames 1
//   5 mouse      input is stdin (SGR 1006 mouse escapes), fetch --no-info --frames 3
#ifndef FETCH_VERSION
#define FETCH_VERSION "mayhem"
#endif
#ifndef FETCH_CODENAME
#define FETCH_CODENAME "mayhem"
#endif
#ifndef FETCH_ARCH
#define FETCH_ARCH "x86_64"
#endif
#ifndef FETCH_OS
#define FETCH_OS "Linux"
#endif
#define main fetch_program_main
#include "../fetch.c"
#undef main

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef FETCH_FUZZ_MODE
#error "define FETCH_FUZZ_MODE (1..5)"
#endif

static char scratch[PATH_MAX];
static pid_t owner_pid;

static void rm_tree(const char *dir) {
  DIR *d = opendir(dir);
  if (d) {
    struct dirent *e;
    char child[PATH_MAX];
    while ((e = readdir(d)) != NULL) {
      if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
        continue;
      snprintf(child, sizeof(child), "%s/%s", dir, e->d_name);
      struct stat st;
      if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode))
        rm_tree(child);
      else
        unlink(child);
    }
    closedir(d);
  }
  rmdir(dir);
}

static void remove_scratch(void) {
  // Only the launcher process cleans up, never a forked child.
  if (scratch[0] && getpid() == owner_pid)
    rm_tree(scratch);
}

static void die(const char *what) {
  perror(what);
  exit(2);
}

static void write_file(const char *path, const unsigned char *data, size_t len) {
  FILE *f = fopen(path, "wb");
  if (!f) die(path);
  if (len && fwrite(data, 1, len, f) != len) die(path);
  if (fclose(f) != 0) die(path);
}

static unsigned char *read_input(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) die(path);
  size_t cap = 4096, n = 0;
  unsigned char *buf = malloc(cap + 1);
  if (!buf) die("malloc");
  size_t r;
  while ((r = fread(buf + n, 1, cap - n, f)) > 0) {
    n += r;
    if (n == cap) {
      cap *= 2;
      buf = realloc(buf, cap + 1);
      if (!buf) die("realloc");
    }
  }
  fclose(f);
  buf[n] = '\0';
  *len = n;
  return buf;
}

static void redirect_stdin(const char *path) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) die(path);
  if (dup2(fd, STDIN_FILENO) < 0) die("dup2");
  if (fd != STDIN_FILENO) close(fd);
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: %s <input-file>\n", argv[0]);
    return 2;
  }
  size_t len = 0;
  unsigned char *input = read_input(argv[1], &len);

  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/tmp";
  snprintf(scratch, sizeof(scratch), "%s/fetch-fuzz.XXXXXX", tmp);
  if (!mkdtemp(scratch)) die("mkdtemp");
  owner_pid = getpid();
  atexit(remove_scratch);

  char home[PATH_MAX], cfgdir[PATH_MAX], bindir[PATH_MAX], path[PATH_MAX];
  snprintf(home, sizeof(home), "%s/home", scratch);
  snprintf(bindir, sizeof(bindir), "%s/bin", scratch);
  if (mkdir(home, 0700) || mkdir(bindir, 0700)) die("mkdir");
  snprintf(path, sizeof(path), "%s/.config", home);
  if (mkdir(path, 0700)) die("mkdir");
  snprintf(cfgdir, sizeof(cfgdir), "%s/.config/fetch", home);
  if (mkdir(cfgdir, 0700)) die("mkdir");

  // Deterministic environment: no real fastfetch/rpm/lspci etc. on PATH, so
  // the run depends on the input, not on host tools.
  setenv("HOME", home, 1);
  setenv("PATH", bindir, 1);
  setenv("TERM", "xterm-256color", 1);
  unsetenv("SHELL");
  unsetenv("WAYLAND_DISPLAY");
  unsetenv("DISPLAY");
  unsetenv("TERM_PROGRAM");
  if (!getenv("USER")) setenv("USER", "mayhem", 1);

  char *args[40];
  int n = 0;
  args[n++] = "fetch";

#if FETCH_FUZZ_MODE == 1
  snprintf(path, sizeof(path), "%s/config", cfgdir);
  write_file(path, input, len);
  redirect_stdin("/dev/null");
  args[n++] = "--frames"; args[n++] = "1";
#elif FETCH_FUZZ_MODE == 2
  snprintf(path, sizeof(path), "%s/logo.txt", cfgdir);
  write_file(path, input, len);
  redirect_stdin("/dev/null");
  args[n++] = "--frames"; args[n++] = "1"; args[n++] = "--no-info";
#elif FETCH_FUZZ_MODE == 3
  // fetch runs `fastfetch ...` via execvp/popen; the stub prints the input.
  static char data[PATH_MAX], stub[PATH_MAX], script[PATH_MAX + 64];
  snprintf(data, sizeof(data), "%s/fastfetch-output", scratch);
  write_file(data, input, len);
  snprintf(stub, sizeof(stub), "%s/fastfetch", bindir);
  snprintf(script, sizeof(script), "#!/bin/sh\nexec /bin/cat '%s'\n", data);
  write_file(stub, (const unsigned char *)script, strlen(script));
  if (chmod(stub, 0700)) die("chmod");
  redirect_stdin("/dev/null");
  args[n++] = "--logo"; args[n++] = "arch";
  args[n++] = "--frames"; args[n++] = "1"; args[n++] = "--no-info";
#elif FETCH_FUZZ_MODE == 4
  // Up to 16 argv strings separated by NUL or newline. Options that make the
  // run wall-clock bound (--duration, --benchmark's 1000 frames) or unbounded
  // (--frames 0) are dropped; the trailing --frames 1 bounds the render loop.
  redirect_stdin("/dev/null");
  unsigned char *p = input, *end = input + len;
  int user = 0;
  while (p < end && user < 16) {
    unsigned char *q = p;
    while (q < end && *q != '\0' && *q != '\n') q++;
    *q = '\0';
    char *a = (char *)p;
    p = q + 1;
    if (!strcmp(a, "--duration") || !strcmp(a, "--benchmark") ||
        !strcmp(a, "--frames")) {
      // skip the option; its value (if any) is skipped too
      if (strcmp(a, "--benchmark") && p < end) {
        unsigned char *r = p;
        while (r < end && *r != '\0' && *r != '\n') r++;
        p = r + 1;
      }
      continue;
    }
    args[n++] = a;
    user++;
  }
  args[n++] = "--frames"; args[n++] = "1";
#elif FETCH_FUZZ_MODE == 5
  redirect_stdin(argv[1]);
  args[n++] = "--no-info"; args[n++] = "--frames"; args[n++] = "3";
#else
#error "unknown FETCH_FUZZ_MODE"
#endif
  args[n] = NULL;

  // A config or logo.txt the input does not provide is simply absent.
  int rc = fetch_program_main(n, args);
  fflush(stdout);
  return rc;
}
