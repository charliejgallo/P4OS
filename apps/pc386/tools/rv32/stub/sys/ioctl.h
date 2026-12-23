#define FIONREAD 0
#define TIOCGWINSZ 0
struct winsize { int ws_row, ws_col; };
#define ioctl(...) (-1)
