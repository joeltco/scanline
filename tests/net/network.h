// Host socket adapter to exercise the Wii TLS and HTTP code unchanged.
#include <netdb.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#define pollsd pollfd
#define net_gethostbyname gethostbyname
#define net_socket socket
#define net_ioctl ioctl
#define net_connect(a,b,c) (connect(a,b,c) ? -errno : 0)
#define net_poll poll
#define net_recv recv
static inline int net_send(int fd,void *b,size_t n,int flags){return send(fd,b,n,flags);}
#define net_close close
#define net_init_async(a,b) 0
#define net_get_status() 0
#define net_gethostip() 1
#define net_deinit() ((void)0)
