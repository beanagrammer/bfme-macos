/* movewin <title-substring> <x> <y>: move the first visible top-level window whose
   title contains the substring, without activating it. Exits 1 if none matched. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *needle;
static HWND found;

static BOOL CALLBACK match(HWND h, LPARAM lp) {
  char t[512];
  (void)lp;
  if (!IsWindowVisible(h)) return TRUE;
  GetWindowTextA(h, t, sizeof t);
  if (strstr(t, needle)) { found = h; return FALSE; }
  return TRUE;
}

int main(int argc, char **argv) {
  if (argc != 4) { fprintf(stderr, "usage: movewin <title> <x> <y>\n"); return 2; }
  needle = argv[1];
  EnumWindows(match, 0);
  if (!found) { fprintf(stderr, "movewin: no window titled *%s*\n", needle); return 1; }
  SetWindowPos(found, NULL, atoi(argv[2]), atoi(argv[3]), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  printf("movewin: moved %p to %s,%s\n", (void *)found, argv[2], argv[3]);
  return 0;
}
