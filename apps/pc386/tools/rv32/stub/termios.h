/* misc.c's serial console, which nobody uses here */
struct termios { int c_lflag; };
#define ICANON 0
#define ECHO 0
#define TCSANOW 0
#define tcgetattr(a, b) 0
#define tcsetattr(a, b, c) 0
#define ISIG 0
