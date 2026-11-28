#ifndef TESTER_VIZ_H
#define TESTER_VIZ_H

/* JSON sample stream for the browser dashboard in tools/bridge-viz.
 * `viz [hz]` prints one line per sample until q, ESC or Ctrl-C is received. */
void cmd_viz(const char *arg);

#endif /* TESTER_VIZ_H */